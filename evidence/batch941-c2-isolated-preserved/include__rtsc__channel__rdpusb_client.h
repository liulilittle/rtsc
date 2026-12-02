// URBDRC (RemoteFX USB redirection) client channel handler ([MS-RDPEUSB]).
//
// The handler runs on top of a drdynvc transport ([MS-RDPEDYC]): it exchanges
// the channel capability, announces USB devices, and forwards TS_URB requests
// from the server to a physical device through rtsc::usb::UsbDevice.
//
// State machine ([MS-RDPEUSB] 1.3.1):
//   Idle -> CapabilityExchange -> Ready -> (AddVirtualChannel -> AddDevice
//   -> DeviceIo) -> ... -> Idle.

#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "rtsc/channel/drdynvc_client.h"
#include "rtsc/proto/rdpusb.h"
#include "rtsc/usb/usb_device.h"

namespace rtsc::channel {

// ITVCProvider ([MS-RDPEUSB] 3.1): the application callbacks for URBDRC
// device lifecycle events.
class ITvcProvider {
 public:
    virtual ~ITvcProvider() = default;

    virtual void OnDeviceAdded(uint32_t, const usb::UsbDeviceInfo&) {}
    virtual void OnDeviceRemoved(uint32_t) {}
};

class RdpUsbClient : public IDrdynvcListener {
 public:
    // Ownership: the enumerator, transport and provider are borrowed for the
    // lifetime of this object.
    RdpUsbClient(usb::UsbDeviceEnumerator* enumerator,
                 DrdynvcClient* transport,
                 ITvcProvider* provider = nullptr);
    ~RdpUsbClient() override;

    RdpUsbClient(const RdpUsbClient&) = delete;
    RdpUsbClient& operator=(const RdpUsbClient&) = delete;

    // Creates the "URBDRC" control channel and starts the capability exchange.
    void Start();

    // Drops the per-session state after the transport was replaced
    // (auto-reconnect, [MS-RDPBCGR] 1.3.5). The configuration (enumerator,
    // transport, provider) is kept; the capability state, every dynamic
    // channel id and the announced devices are not. A later Start() re-runs
    // the capability exchange; devices must be announced again.
    void Reset();

    // Announces a device: sends ADD_VIRTUAL_CHANNEL on the control channel,
    // opens a per-device dynamic channel and sends ADD_DEVICE on it.
    bool AddDevice(const usb::UsbDeviceInfo& info);
    // Stops redirecting a previously announced device.
    // Returns true only when the local mapping was released. A refused CLOSE
    // leaves the mapping retained for a later retry.
    bool RemoveDevice(uint32_t usb_device);

    // Retries cleanup that was retained after a reliable CLOSE refusal and the
    // retained control-channel CHANNEL_CREATED response. One call performs at
    // most one attempt per retained operation; it never spins on a failing
    // sender.
    void RetryPendingOperations();
    bool HasPendingOperations() const;
    bool IsDevicePendingCleanup(uint32_t usb_device) const;

    // IDrdynvcListener ([MS-RDPEDYC] 2.2).
    void OnCapsResponse(uint16_t version) override;
    void OnChannelCreated(uint32_t channel_id) override;
    void OnChannelData(uint32_t channel_id,
                       const std::vector<uint8_t>& data) override;
    void OnChannelClosed(uint32_t channel_id) override;

    // ---- diagnostics -------------------------------------------------------
    bool started() const { return started_; }
    bool ready() const { return state_ == State::kReady; }
    bool control_channel_open() const { return control_channel_ != 0; }
    uint32_t control_channel() const { return control_channel_; }
    uint32_t last_device_channel() const { return last_device_channel_; }
    uint32_t request_completion() const { return request_completion_; }
    size_t device_count() const { return devices_.size(); }
    unsigned channel_created_count() const { return channel_created_count_; }
    unsigned add_virtual_channel_count() const {
        return add_virtual_channel_count_;
    }
    unsigned add_device_count() const { return add_device_count_; }
    unsigned transfer_in_count() const { return transfer_in_count_; }
    unsigned transfer_out_count() const { return transfer_out_count_; }
    unsigned urb_completion_count() const { return urb_completion_count_; }
    // TRANSFER_OUT_REQUESTs whose TS_URB_HEADER.NoAck bit suppressed the
    // completion ([MS-RDPEUSB] 2.2.9.1.1).
    unsigned no_ack_urb_count() const { return no_ack_urb_count_; }
    unsigned io_control_count() const { return io_control_count_; }
    unsigned io_control_completion_count() const {
        return io_control_completion_count_;
    }
    // IO_CONTROL requests whose backend output exceeded OutputBufferSize; the
    // dynamic virtual channel is terminated per [MS-RDPEUSB] 2.2.6.3.
    unsigned io_control_overflow_count() const {
        return io_control_overflow_count_;
    }
    // Dynamic-channel close requests refused by the reliable sender. The
    // affected local mapping is retained so a caller can retry cleanup.
    unsigned close_failure_count() const { return close_failure_count_; }
    unsigned create_channel_failure_count() const {
        return create_channel_failure_count_;
    }
    unsigned retract_device_count() const { return retract_device_count_; }
    uint16_t version() const { return version_; }

    // Hot-plug support: the GUI reconciles the enumerator's snapshot against
    // these each frame, announcing newly inserted devices and removing ones
    // that were physically unplugged.
    bool IsDeviceTracked(const std::string& instance_id) const;
    std::vector<std::string> TrackedInstanceIds() const;
    uint32_t FindDeviceByInstanceId(const std::string& instance_id) const;

 private:
    enum class State { kIdle, kCapabilityExchange, kReady };

    struct Device {
        uint32_t usb_device = 0;
        uint32_t channel_id = 0;
        std::string instance_id;
        std::unique_ptr<usb::UsbDevice> device;
        bool channel_open = false;
        bool confirmed = false;
        bool close_pending = false;
        uint32_t configuration_handle = 0;
    };

    void OnControlMessage(const std::vector<uint8_t>& msg);
    void OnDeviceMessage(uint32_t channel_id, const std::vector<uint8_t>& msg);
    bool SendControl(const std::vector<uint8_t>& msg);
    bool SendOnChannel(uint32_t channel_id,
                       const std::vector<uint8_t>& msg);
    void HandleTransferIn(uint32_t channel_id, uint32_t usb_device,
                          const rtsc::proto::RdpUsbTransferInRequest& req);
    void HandleTransferOut(
        uint32_t channel_id, uint32_t usb_device,
        const rtsc::proto::RdpUsbTransferOutRequest& req);
    void HandleIoControl(uint32_t channel_id, uint32_t usb_device,
                         const rtsc::proto::RdpUsbIoControl& req);
    void ExecuteUrb(Device& device, const rtsc::proto::RdpUsbTsUrb& urb,
                    uint32_t output_buffer_size,
                    const std::vector<uint8_t>& output,
                    usb::UrbResult& result,
                    std::vector<uint8_t>& result_body);
    void CompleteUrb(uint32_t channel_id, uint32_t interface_id,
                     uint32_t request_id, uint16_t urb_function,
                     uint32_t usbd_status,
                     const std::vector<uint8_t>& result,
                      const std::vector<uint8_t>& output);
    Device* FindDevice(uint32_t usb_device);
    void EraseDevice(uint32_t usb_device);
    void ResetSessionDiagnostics();

    usb::UsbDeviceEnumerator* enumerator_;
    DrdynvcClient* transport_;
    ITvcProvider* provider_;

    State state_ = State::kIdle;
    bool started_ = false;
    uint16_t version_ = 0;
    uint32_t control_channel_ = 0;
    uint32_t last_device_channel_ = 0;
    uint32_t request_completion_ = 0;
    bool request_completion_valid_ = false;
    uint32_t next_usb_device_ = 1;

    std::map<uint32_t, Device> devices_;       // keyed by usb_device
    std::map<uint32_t, uint32_t> channel_to_device_;  // channel -> usb_device

    unsigned channel_created_count_ = 0;
    unsigned add_virtual_channel_count_ = 0;
    unsigned add_device_count_ = 0;
    unsigned transfer_in_count_ = 0;
    unsigned transfer_out_count_ = 0;
    unsigned urb_completion_count_ = 0;
    unsigned no_ack_urb_count_ = 0;
    unsigned io_control_count_ = 0;
    unsigned io_control_completion_count_ = 0;
    unsigned io_control_overflow_count_ = 0;
    unsigned close_failure_count_ = 0;
    unsigned create_channel_failure_count_ = 0;
    unsigned retract_device_count_ = 0;
    bool control_channel_created_retry_pending_ = false;
};

}  // namespace rtsc::channel
