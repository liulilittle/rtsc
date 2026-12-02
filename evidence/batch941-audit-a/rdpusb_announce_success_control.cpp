// Control for rdpusb_announce_failure_probe.cpp. A reliable sender accepts
// both ADD_VIRTUAL_CHANNEL and CREATE chunks, so the local announcement is
// allowed to proceed.
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "rtsc/channel/drdynvc_client.h"
#include "rtsc/channel/rdpusb_client.h"
#include "rtsc/proto/channel.h"
#include "rtsc/proto/drdynvc.h"

namespace {
class Device final : public rtsc::usb::UsbDevice {
 public:
    bool Open() override { return true; }
    void Close() override {}
    const rtsc::usb::UsbDeviceInfo& info() const override { return info_; }
    bool SelectConfiguration(const std::vector<rtsc::usb::UsbInterfaceInfo>&,
                             uint32_t& h) override { h = 1; return true; }
    bool SelectInterface(uint32_t, const rtsc::usb::UsbInterfaceInfo&,
                         uint32_t& h) override { h = 1; return true; }
    bool ControlTransfer(uint32_t, uint32_t, const std::vector<uint8_t>&,
                         const std::vector<uint8_t>&,
                         rtsc::usb::UrbResult& r) override { r.usbd_status = 0; return true; }
    bool BulkOrInterruptTransfer(uint32_t, uint32_t, const std::vector<uint8_t>&,
                                 uint32_t, rtsc::usb::UrbResult& r) override {
        r.usbd_status = 0; return true;
    }
    bool ResetPipe(uint32_t) override { return true; }
    bool CancelRequest(uint32_t) override { return true; }
    rtsc::usb::UsbDeviceInfo info_;
};
class Enumerator final : public rtsc::usb::UsbDeviceEnumerator {
 public:
    std::vector<rtsc::usb::UsbDeviceInfo> Enumerate() override { return {}; }
    std::unique_ptr<rtsc::usb::UsbDevice> Open(const std::string& id) override {
        auto d = std::make_unique<Device>(); d->info_.instance_id = id; return d;
    }
};
void Feed(rtsc::channel::DrdynvcClient& c, const std::vector<uint8_t>& pdu) {
    for (const auto& chunk : rtsc::proto::FragmentChannelMessage(pdu))
        c.OnChannelData(chunk.data(), chunk.size());
}
}

int main() {
    unsigned accepted = 0;
    rtsc::channel::DrdynvcClient transport(nullptr, [](const std::vector<uint8_t>&) {});
    Enumerator enumerator;
    rtsc::channel::RdpUsbClient client(&enumerator, &transport);
    client.Start();
    const uint32_t control = client.control_channel();
    Feed(transport, rtsc::proto::BuildDynvcPdu(
                       rtsc::proto::DynvcCmd::kCreate, 0, control,
                       {0, 0, 0, 0}));
    transport.SetReliableSendFn([&](const std::vector<uint8_t>&) { ++accepted; return true; });
    rtsc::usb::UsbDeviceInfo info; info.instance_id = "USB\\VID_1234&PID_5678\\01";
    const bool reported = client.AddDevice(info);
    std::printf("reported_success=%d device_count=%zu accepted=%u\n",
                reported ? 1 : 0, client.device_count(), accepted);
    return (reported && client.device_count() == 1 && accepted >= 2) ? 0 : 1;
}
