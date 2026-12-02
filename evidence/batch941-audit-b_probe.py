"""Batch 941 audit-B structural red probe.

This is a validation-only probe.  It never edits the product tree.  The
baseline mode reads the checked-in source and exits non-zero when the three
audited failure paths are present.  ``--mutation`` applies an in-memory model
of the proposed guards and requires the detector to turn green.  This keeps
the red/green evidence independent of the product test suite.
"""

from __future__ import annotations

import argparse
from pathlib import Path
import sys


ROOT = Path(__file__).resolve().parents[1]
GUI = ROOT / "tools" / "rtsc_gui" / "main.cpp"
WIN32_WINDOW = ROOT / "src" / "ui" / "window_win32.cpp"
DRIVER = ROOT / "src" / "security" / "connection_driver.cpp"
DRIVER_H = ROOT / "include" / "rtsc" / "security" / "connection_driver.h"
USB = ROOT / "src" / "channel" / "rdpusb_client.cpp"


def region(text: str, start: str, end: str) -> str:
    a = text.find(start)
    if a < 0:
        raise AssertionError(f"missing start anchor: {start}")
    b = text.find(end, a + len(start))
    if b < 0:
        raise AssertionError(f"missing end anchor: {end}")
    return text[a:b]


def audit_a(gui: str, win32_window: str) -> bool:
    """Return True when reconnect backoff pumps no window messages."""
    backoff = region(
        gui,
        "for (int waited = 0; waited < delay_ms; waited += 250)",
        "reconnecting = true;",
    )
    has_poll = "PollEvent(" in backoff
    win32_close = "case WM_CLOSE:" in win32_window and "closed_ = true;" in win32_window
    return (not has_poll) and win32_close


def audit_b(gui: str, driver: str, driver_h: str, debug: bool = False) -> bool:
    """Return True when reconnect keeps stale static-channel routing."""
    initial = region(
        gui,
        "channel_rdpdr = client.driver().ChannelIdForName",
        "cliprdr.Start();",
    )
    reconnect = region(
        gui,
        "cliprdr.Reset();",
        "// The logon notification belongs to the new session.",
    )
    reset = region(
        driver,
        "void ConnectionDriver::ResetForReconnect",
        "const std::string& ConnectionDriver::phase_name",
    )
    route = region(
        driver,
        "void ConnectionDriver::RoutePostConnect",
        "std::vector<uint8_t> ConnectionDriver::SendApplicationPdu",
    )
    result = (
        "ChannelIdForName" in initial
        and "RegisterChannel" in initial
        and "ChannelIdForName" not in reconnect
        and "RegisterChannel" not in reconnect
        and "channel_handlers_ and session_pdu_handler_ are intentionally kept" in reset
        and "channel_handlers_.find(sd.channel_id)" in route
    )
    if debug:
        print(
            "B_DEBUG "
            f"initial_id={'ChannelIdForName' in initial} "
            f"initial_reg={'RegisterChannel' in initial} "
            f"reconnect_id={'ChannelIdForName' in reconnect} "
            f"reconnect_reg={'RegisterChannel' in reconnect} "
            f"kept={'channel_handlers_ and session_pdu_handler_ are intentionally kept' in reset} "
            f"route={'channel_handlers_.find(sd.channel_id)' in route}"
        )
    return result


def audit_c(usb: str, debug: bool = False) -> bool:
    """Return True when USB announce writes discard transport failure."""
    add_device = region(usb, "RdpUsbClient::AddDevice", "RdpUsbClient::IsDeviceTracked")
    on_created = region(usb, "RdpUsbClient::OnChannelCreated", "RdpUsbClient::OnChannelData")
    send_control = region(usb, "RdpUsbClient::SendControl", "RdpUsbClient::SendOnChannel")
    send_channel = region(usb, "RdpUsbClient::SendOnChannel", "RdpUsbClient::AddDevice")
    control_void = "void RdpUsbClient::SendControl" in usb
    channel_void = "void RdpUsbClient::SendOnChannel" in usb
    control_discards = "transport_->SendChannelData(control_channel_, msg);" in send_control
    channel_discards = "transport_->SendChannelData(channel_id, msg);" in send_channel
    result = (
        control_void
        and channel_void
        and control_discards
        and channel_discards
        and "SendControl(rtsc::proto::BuildRdpUsbAddVirtualChannel());" in add_device
        and "if (!SendControl(" not in add_device
        and "SendOnChannel(channel_id, add.encode());" in on_created
        and "++add_device_count_;" in on_created
    )
    if debug:
        print(
            "C_DEBUG "
            f"control_void={control_void} channel_void={channel_void} "
            f"control_discards={control_discards} channel_discards={channel_discards} "
            f"add_call={'SendControl(rtsc::proto::BuildRdpUsbAddVirtualChannel());' in add_device} "
            f"add_guard={'if (!SendControl(' in add_device} "
            f"device_send={'SendOnChannel(channel_id, add.encode());' in on_created} "
            f"count={'++add_device_count_;' in on_created}"
        )
    return result


def mutate(gui: str, driver: str, usb: str) -> tuple[str, str, str]:
    """Apply only in-memory guard-shaped mutations for detector validation."""
    gui = gui.replace(
        "for (int waited = 0; waited < delay_ms; waited += 250) {",
        "for (int waited = 0; waited < delay_ms; waited += 250) {\n"
        "                    rtsc::ui::InputEvent pending_close_event;\n"
        "                    windows[0]->PollEvent(pending_close_event);",
        1,
    )
    reconnect_marker = "// The static virtual channel handlers kept their per-session"
    marker_at = gui.find(reconnect_marker)
    if marker_at >= 0:
        reset_at = gui.find("cliprdr.Reset();", marker_at)
        if reset_at >= 0:
            reset_end = reset_at + len("cliprdr.Reset();")
            gui = (
                gui[:reset_end]
                + "client.driver().ChannelIdForName(kNameRdpdr);\n"
                + "                 client.RegisterChannel(channel_rdpdr, {});\n"
                + gui[reset_end:]
            )

    usb = usb.replace("void RdpUsbClient::SendControl", "bool RdpUsbClient::SendControl", 1)
    usb = usb.replace(
        "transport_->SendChannelData(control_channel_, msg);\n}",
        "return transport_->SendChannelData(control_channel_, msg);\n}",
        1,
    )
    usb = usb.replace("void RdpUsbClient::SendOnChannel", "bool RdpUsbClient::SendOnChannel", 1)
    usb = usb.replace(
        "transport_->SendChannelData(channel_id, msg);\n}",
        "return transport_->SendChannelData(channel_id, msg);\n}",
        1,
    )
    usb = usb.replace(
        "SendControl(rtsc::proto::BuildRdpUsbAddVirtualChannel());",
        "if (!SendControl(rtsc::proto::BuildRdpUsbAddVirtualChannel())) return false;",
        1,
    )
    usb = usb.replace(
        "SendOnChannel(channel_id, add.encode());\n        ++add_device_count_;",
        "if (!SendOnChannel(channel_id, add.encode())) return;\n        ++add_device_count_;",
        1,
    )
    return gui, driver, usb


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--mutation", action="store_true")
    parser.add_argument("--debug", action="store_true")
    args = parser.parse_args()

    gui = GUI.read_text(encoding="utf-8")
    win32_window = WIN32_WINDOW.read_text(encoding="utf-8")
    driver = DRIVER.read_text(encoding="utf-8")
    driver_h = DRIVER_H.read_text(encoding="utf-8")
    usb = USB.read_text(encoding="utf-8")
    if args.mutation:
        gui, driver, usb = mutate(gui, driver, usb)

    findings = [
        ("A GUI close during reconnect backoff", audit_a(gui, win32_window)),
        ("B stale static-channel ids/handlers after reconnect", audit_b(gui, driver, driver_h, args.debug)),
        ("C USB announce send failure is discarded", audit_c(usb, args.debug)),
    ]
    failed = 0
    for name, found in findings:
        state = "RED" if found else "GREEN"
        print(f"[{state}] {name}")
        if found:
            failed += 1
    if args.mutation:
        # A mutation is a detector control: all three modeled guards must make
        # the current failure predicates disappear.
        return 1 if failed else 0
    # Baseline is intentionally red: this probe is an audit witness, not a
    # pass/fail product gate.
    return 0 if failed == 3 else 2


if __name__ == "__main__":
    sys.exit(main())
