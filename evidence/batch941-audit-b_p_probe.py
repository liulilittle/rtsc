"""Independent batch-941 audit-B P probe.

Validation-only: reads product sources and performs in-memory control
mutations. It never writes product files. Baseline is RED when the audited
failure shape is present; --control must turn every predicate GREEN.
"""

from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
GUI = (ROOT / "tools/rtsc_gui/main.cpp").read_text(encoding="utf-8")
WIN32 = (ROOT / "src/ui/window_win32.cpp").read_text(encoding="utf-8")
DRIVER = (ROOT / "src/security/connection_driver.cpp").read_text(encoding="utf-8")
USB = (ROOT / "src/channel/rdpusb_client.cpp").read_text(encoding="utf-8")


def between(text, start, end):
    a = text.index(start)
    b = text.index(end, a + len(start))
    return text[a:b]


def a_bad(gui, win32):
    backoff = between(
        gui,
        "for (int waited = 0; waited < delay_ms; waited += 250)",
        "reconnecting = true;",
    )
    return "PollEvent(" not in backoff and "case WM_CLOSE:" in win32 and "closed_ = true;" in win32


def b_bad(gui, driver):
    initial = between(gui, "channel_rdpdr = client.driver().ChannelIdForName", "cliprdr.Start();")
    reconnect = between(
        gui,
        "// The static virtual channel handlers kept their per-session",
        "// The logon notification belongs to the new session.",
    )
    reset = between(driver, "void ConnectionDriver::ResetForReconnect", "const std::string& ConnectionDriver::phase_name")
    route = between(driver, "void ConnectionDriver::RoutePostConnect", "std::vector<uint8_t> ConnectionDriver::SendApplicationPdu")
    return (
        "ChannelIdForName" in initial
        and "RegisterChannel" in initial
        and "ChannelIdForName" not in reconnect
        and "RegisterChannel" not in reconnect
        and "channel_handlers_ and session_pdu_handler_ are intentionally kept" in reset
        and "channel_handlers_.find(sd.channel_id)" in route
    )


def c_bad(usb):
    add = between(usb, "bool RdpUsbClient::AddDevice", "bool RdpUsbClient::IsDeviceTracked")
    created = between(usb, "void RdpUsbClient::OnChannelCreated", "void RdpUsbClient::OnChannelData")
    send_control = between(usb, "RdpUsbClient::SendControl", "RdpUsbClient::SendOnChannel")
    send_channel = between(usb, "RdpUsbClient::SendOnChannel", "RdpUsbClient::AddDevice")
    return (
        "void RdpUsbClient::SendControl" in usb
        and "void RdpUsbClient::SendOnChannel" in usb
        and "transport_->SendChannelData(control_channel_, msg);" in send_control
        and "transport_->SendChannelData(channel_id, msg);" in send_channel
        and "SendControl(rtsc::proto::BuildRdpUsbAddVirtualChannel());" in add
        and "if (!SendControl(" not in add
        and "SendOnChannel(channel_id, add.encode());" in created
        and "++add_device_count_;" in created
    )


def control_values():
    gui = GUI.replace(
        "for (int waited = 0; waited < delay_ms; waited += 250) {",
        "for (int waited = 0; waited < delay_ms; waited += 250) {\n PollEvent();",
        1,
    )
    marker = "// The static virtual channel handlers kept their per-session"
    at = gui.index(marker)
    reset = gui.index("cliprdr.Reset();", at) + len("cliprdr.Reset();")
    gui = gui[:reset] + " ChannelIdForName(); RegisterChannel();" + gui[reset:]
    usb = USB.replace("void RdpUsbClient::SendControl", "bool RdpUsbClient::SendControl", 1)
    usb = usb.replace("void RdpUsbClient::SendOnChannel", "bool RdpUsbClient::SendOnChannel", 1)
    usb = usb.replace(
        "transport_->SendChannelData(control_channel_, msg);",
        "return transport_->SendChannelData(control_channel_, msg);",
        1,
    )
    usb = usb.replace(
        "transport_->SendChannelData(channel_id, msg);",
        "return transport_->SendChannelData(channel_id, msg);",
        1,
    )
    usb = usb.replace(
        "SendControl(rtsc::proto::BuildRdpUsbAddVirtualChannel());",
        "if (!SendControl(rtsc::proto::BuildRdpUsbAddVirtualChannel())) return false;",
        1,
    )
    usb = usb.replace(
        "SendOnChannel(channel_id, add.encode());\n    ++add_device_count_;",
        "if (!SendOnChannel(channel_id, add.encode())) return;\n    ++add_device_count_;",
        1,
    )
    return gui, usb


def main():
    control = "--control" in sys.argv
    gui, usb = (control_values() if control else (GUI, USB))
    values = [
        ("A backoff close is not pumped", a_bad(gui, WIN32)),
        ("B static channel binding is stale after reconnect", b_bad(gui, DRIVER)),
        ("C USB announce failure is discarded", c_bad(usb)),
    ]
    bad = 0
    for name, hit in values:
        print(f"[{'RED' if hit else 'GREEN'}] {name}")
        bad += int(hit)
    if control:
        return 0 if bad == 0 else 1
    return 0 if bad == 3 else 2


if __name__ == "__main__":
    sys.exit(main())
