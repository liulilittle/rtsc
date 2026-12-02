// Batch 941 audit validation artifact. Product sources are read-only here.
// A failed reliable DVC send is ignored by RdpUsbClient::AddDevice: the local
// device is retained and the call reports success although no ADD message was
// accepted by the transport.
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
                             uint32_t& handle) override {
        handle = 1;
        return true;
    }
    bool SelectInterface(uint32_t, const rtsc::usb::UsbInterfaceInfo&,
                         uint32_t& handle) override {
        handle = 1;
        return true;
    }
    bool ControlTransfer(uint32_t, uint32_t, const std::vector<uint8_t>&,
                         const std::vector<uint8_t>&,
                         rtsc::usb::UrbResult& result) override {
        result.usbd_status = 0;
        return true;
    }
    bool BulkOrInterruptTransfer(uint32_t, uint32_t,
                                 const std::vector<uint8_t>&, uint32_t,
                                 rtsc::usb::UrbResult& result) override {
        result.usbd_status = 0;
        return true;
    }
    bool ResetPipe(uint32_t) override { return true; }
    bool CancelRequest(uint32_t) override { return true; }
    rtsc::usb::UsbDeviceInfo info_;
};

class Enumerator final : public rtsc::usb::UsbDeviceEnumerator {
 public:
    std::vector<rtsc::usb::UsbDeviceInfo> Enumerate() override { return {}; }
    std::unique_ptr<rtsc::usb::UsbDevice> Open(
        const std::string& instance_id) override {
        auto device = std::make_unique<Device>();
        device->info_.instance_id = instance_id;
        return device;
    }
};

void Feed(rtsc::channel::DrdynvcClient& client,
          const std::vector<uint8_t>& pdu) {
    for (const auto& chunk : rtsc::proto::FragmentChannelMessage(pdu)) {
        client.OnChannelData(chunk.data(), chunk.size());
    }
}

}  // namespace

int main() {
    std::vector<std::vector<uint8_t>> accepted;
    rtsc::channel::DrdynvcClient transport(
        nullptr, [&](const std::vector<uint8_t>& chunk) { accepted.push_back(chunk); });
    Enumerator enumerator;
    rtsc::channel::RdpUsbClient client(&enumerator, &transport);
    client.Start();
    const uint32_t control = client.control_channel();
    Feed(transport, rtsc::proto::BuildDynvcPdu(
                       rtsc::proto::DynvcCmd::kCreate, 0, control,
                       {0, 0, 0, 0}));
    transport.SetReliableSendFn([](const std::vector<uint8_t>&) { return false; });
    const size_t before = accepted.size();
    rtsc::usb::UsbDeviceInfo info;
    info.instance_id = "USB\\VID_1234&PID_5678\\01";
    const bool reported = client.AddDevice(info);
    std::printf("reported_success=%d device_count=%zu accepted_delta=%zu "
                "pending_channels=%zu\n",
                reported ? 1 : 0, client.device_count(), accepted.size() - before,
                transport.pending_channels());
    return (reported && client.device_count() != 0 && accepted.size() == before)
               ? 1
               : 0;
}
