// URBDRC (RemoteFX USB redirection) client channel handler ([MS-RDPEUSB]).

#include "rtsc/channel/rdpusb_client.h"

#include "rtsc/proto/utf16.h"

#include <algorithm>
#include <utility>

namespace rtsc::channel {

namespace {

std::string Join(const std::vector<std::string>& parts, char sep) {
    std::string out;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i != 0) out.push_back(sep);
        out += parts[i];
    }
    return out;
}

std::vector<uint8_t> BuildResultHeader(uint16_t size, uint32_t usbd_status) {
    rtsc::proto::ByteWriter w;
    w.u16le(size);
    w.u16le(0);  // padding
    w.u32le(usbd_status);
    return w.take();
}

}  // namespace

RdpUsbClient::RdpUsbClient(usb::UsbDeviceEnumerator* enumerator,
                           DrdynvcClient* transport,
                           ITvcProvider* provider)
    : enumerator_(enumerator), transport_(transport), provider_(provider) {
    if (transport_ != nullptr) transport_->AddListener(this);
}

RdpUsbClient::~RdpUsbClient() {
    if (transport_ != nullptr) transport_->RemoveListener(this);
}

void RdpUsbClient::Reset() {
    // The previous session's dynamic channels are gone. Erasing the devices
    // closes their usb::UsbDevice handles; the GUI re-announces them after the
    // new session is ready.
    if (provider_ != nullptr) {
        for (const auto& entry : devices_) {
            if (entry.second.confirmed) {
                provider_->OnDeviceRemoved(entry.first);
            }
        }
    }
    devices_.clear();
    channel_to_device_.clear();
    state_ = State::kIdle;
    started_ = false;
    version_ = 0;
    control_channel_ = 0;
    last_device_channel_ = 0;
    request_completion_ = 0;
    request_completion_valid_ = false;
    next_usb_device_ = 1;
    ResetSessionDiagnostics();
}

void RdpUsbClient::ResetSessionDiagnostics() {
    // The counters are diagnostics for one session; a reconnect starts a new
    // one, so they restart with it.
    channel_created_count_ = 0;
    add_virtual_channel_count_ = 0;
    add_device_count_ = 0;
    transfer_in_count_ = 0;
    transfer_out_count_ = 0;
    urb_completion_count_ = 0;
    no_ack_urb_count_ = 0;
    io_control_count_ = 0;
    io_control_completion_count_ = 0;
    io_control_overflow_count_ = 0;
    close_failure_count_ = 0;
    create_channel_failure_count_ = 0;
    retract_device_count_ = 0;
    control_channel_created_retry_pending_ = false;
}

void RdpUsbClient::Start() {
    if (started_ || transport_ == nullptr) return;
    started_ = true;
    state_ = State::kCapabilityExchange;
    if (control_channel_ != 0) {
        // A previous CHANNEL_CREATED response was refused and its DVC CLOSE
        // also failed. Preserve that still-open channel as a retryable state.
        OnChannelCreated(control_channel_);
        return;
    }
    control_channel_ = transport_->CreateChannel(rtsc::proto::kRdpUsbChannelName);
}

void RdpUsbClient::OnCapsResponse(uint16_t version) {
    version_ = version;
}

void RdpUsbClient::OnChannelCreated(uint32_t channel_id) {
    if (channel_id == control_channel_) {
        if (state_ == State::kCapabilityExchange) {
            rtsc::proto::RdpUsbChannelCreated cc;
            cc.header.interface_id = rtsc::proto::RdpUsbHeader::MakeInterfaceId(
                rtsc::proto::RdpUsbInterface::kClientChannelNotification,
                rtsc::proto::RdpUsbStreamId::kProxy);
            cc.header.function_id =
                static_cast<uint32_t>(rtsc::proto::RdpUsbFunction::kChannelCreated);
            if (!SendControl(cc.encode())) {
                // CHANNEL_CREATED was not accepted. The local DVC state must
                // be released so Start() can explicitly retry instead of
                // remaining permanently gated by started_. A failed CLOSE is
                // observable through close_failure_count_; the DVC transport
                // retains its remote-open state for its own recovery path.
                const bool closed = transport_ != nullptr &&
                                    transport_->CloseChannel(control_channel_);
                if (!closed) {
                    ++close_failure_count_;
                    control_channel_created_retry_pending_ = true;
                    // Keep the channel id and capability state so a subsequent
                    // Start() retries CHANNEL_CREATED on the still-open DVC.
                    started_ = false;
                    return;
                }
                control_channel_ = 0;
                state_ = State::kIdle;
                started_ = false;
                version_ = 0;
                control_channel_created_retry_pending_ = false;
                return;
            }
            state_ = State::kReady;
        }
        return;
    }
    const auto it = channel_to_device_.find(channel_id);
    if (it == channel_to_device_.end()) return;
    Device& d = devices_[it->second];

    rtsc::proto::RdpUsbAddDevice add;
    add.header.interface_id = rtsc::proto::RdpUsbHeader::MakeInterfaceId(
        rtsc::proto::RdpUsbInterface::kClientDeviceSink,
        rtsc::proto::RdpUsbStreamId::kProxy);
    add.header.function_id =
        static_cast<uint32_t>(rtsc::proto::RdpUsbFunction::kAddDevice);
    add.usb_device = d.usb_device;
    if (d.device != nullptr) {
        const usb::UsbDeviceInfo& info = d.device->info();
        add.device_instance_id = rtsc::proto::Utf8ToUtf16Lossy(info.instance_id);
        add.hardware_ids = rtsc::proto::Utf8ToUtf16Lossy(Join(info.hardware_ids, '\0'));
        add.compatibility_ids = rtsc::proto::Utf8ToUtf16Lossy(Join(info.compatibility_ids, '\0'));
        add.container_id = rtsc::proto::Utf8ToUtf16Lossy(info.container_id);
        add.capabilities.supported_usb_version = info.supported_usb_version;
        add.capabilities.device_is_high_speed = info.high_speed ? 1 : 0;
    }
    if (!SendOnChannel(channel_id, add.encode())) {
        // The channel was opened by DVC, but the device announcement was not
        // accepted by the reliable sender. Do not leave a local device that
        // the peer never learned about, and do not notify the provider.
        const uint32_t usb_device = it->second;
        if (transport_ == nullptr || !transport_->CloseChannel(channel_id)) {
            ++close_failure_count_;
            devices_[usb_device].close_pending = true;
            return;
        }
        EraseDevice(usb_device);
        return;
    }
    d.channel_open = true;
    ++add_device_count_;
}

void RdpUsbClient::OnChannelData(uint32_t channel_id,
                                 const std::vector<uint8_t>& data) {
    if (channel_id == control_channel_) {
        OnControlMessage(data);
        return;
    }
    OnDeviceMessage(channel_id, data);
}

void RdpUsbClient::OnChannelClosed(uint32_t channel_id) {
    if (channel_id == control_channel_) {
        // The control channel carries the capability exchange; without it the
        // device channels are unusable. Drop the whole session state so a later
        // AddDevice cannot announce into a dead transport.
        control_channel_ = 0;
        state_ = State::kIdle;
        version_ = 0;
        last_device_channel_ = 0;
        request_completion_ = 0;
        request_completion_valid_ = false;
        if (provider_ != nullptr) {
            for (const auto& entry : devices_) {
                if (entry.second.confirmed) {
                    provider_->OnDeviceRemoved(entry.first);
                }
            }
        }
        devices_.clear();
        channel_to_device_.clear();
        // Reset() clears the per-session capability flag and diagnostics too:
        // the operator reads them from FormatRdpusbDiagLine, and a client reused
        // after a reconnect must be able to open a new URBDRC channel (Start()
        // is gated on started_).
        started_ = false;
        next_usb_device_ = 1;
        ResetSessionDiagnostics();
        return;
    }
    const auto it = channel_to_device_.find(channel_id);
    if (it != channel_to_device_.end()) {
        const uint32_t usb_device = it->second;
        const bool confirmed = devices_.at(usb_device).confirmed;
        devices_.erase(it->second);
        channel_to_device_.erase(it);
        // The device channel is gone, so its handle is dropped and the device
        // stops being redirected. The application must learn that just as it
        // does for Reset(), the control-channel close and RemoveDevice().
        if (confirmed && provider_ != nullptr) {
            provider_->OnDeviceRemoved(usb_device);
        }
    }
}

void RdpUsbClient::OnControlMessage(const std::vector<uint8_t>& msg) {
    rtsc::proto::RdpUsbHeader header;
    if (rtsc::proto::RdpUsbHeader::parse(msg.data(), msg.size(), header) !=
        rtsc::proto::Status::Ok) {
        return;
    }
    const uint32_t iface = header.interface_only();
    if (iface == static_cast<uint32_t>(
                    rtsc::proto::RdpUsbInterface::kCapabilitiesNegotiator) &&
        header.function_id ==
            static_cast<uint32_t>(
                rtsc::proto::RdpUsbFunction::kRimExchangeCapabilityRequest)) {
        rtsc::proto::RdpUsbRimExchangeCapability rsp;
        rsp.header.interface_id = rtsc::proto::RdpUsbHeader::MakeInterfaceId(
            rtsc::proto::RdpUsbInterface::kCapabilitiesNegotiator,
            rtsc::proto::RdpUsbStreamId::kNone);
        rsp.header.message_id = header.message_id;
        rsp.capability = rtsc::proto::kRdpUsbRimCapabilityVersion01;
        rsp.result = 0;
        if (!SendControl(rsp.encode(true))) return;
        return;
    }
    if (iface == static_cast<uint32_t>(
                    rtsc::proto::RdpUsbInterface::kServerChannelNotification) &&
        header.function_id ==
            static_cast<uint32_t>(
                rtsc::proto::RdpUsbFunction::kChannelCreated)) {
        rtsc::proto::RdpUsbChannelCreated cc;
        if (rtsc::proto::RdpUsbChannelCreated::parse(msg.data(), msg.size(),
                                                     cc) ==
            rtsc::proto::Status::Ok) {
            ++channel_created_count_;
        }
    }
}

void RdpUsbClient::OnDeviceMessage(uint32_t channel_id,
                                   const std::vector<uint8_t>& msg) {
    rtsc::proto::RdpUsbHeader header;
    if (rtsc::proto::RdpUsbHeader::parse(msg.data(), msg.size(), header) !=
        rtsc::proto::Status::Ok) {
        return;
    }
    const uint32_t usb_device = header.interface_only();
    const auto channel_it = channel_to_device_.find(channel_id);
    const bool misrouted = channel_it != channel_to_device_.end() &&
                           channel_it->second != usb_device &&
                           devices_.count(usb_device) != 0;
    if (misrouted) {
        // A device message must arrive on the channel bound to the same USB
        // device its InterfaceId names; a message for a different known device
        // is misrouted and is dropped. Unknown ids keep the historical
        // fail-closed completion path below.
        return;
    }
    auto device_it = channel_it == channel_to_device_.end()
                         ? devices_.end()
                         : devices_.find(channel_it->second);
    if (device_it != devices_.end() && !device_it->second.confirmed &&
        usb_device == device_it->second.usb_device) {
        device_it->second.confirmed = true;
        if (provider_ != nullptr) {
            provider_->OnDeviceAdded(device_it->second.usb_device,
                                     device_it->second.device->info());
        }
    }
    switch (header.function_id) {
        case static_cast<uint32_t>(
            rtsc::proto::RdpUsbFunction::kRegisterRequestCallback): {
            rtsc::proto::RdpUsbRegisterRequestCallback c;
            if (rtsc::proto::RdpUsbRegisterRequestCallback::parse(
                    msg.data(), msg.size(), c) == rtsc::proto::Status::Ok &&
                c.has_request_completion) {
                request_completion_ = c.request_completion;
                request_completion_valid_ = true;
            }
            break;
        }
        case static_cast<uint32_t>(
            rtsc::proto::RdpUsbFunction::kTransferInRequest): {
            rtsc::proto::RdpUsbTransferInRequest req;
            if (rtsc::proto::RdpUsbTransferInRequest::parse(
                    msg.data(), msg.size(), req) == rtsc::proto::Status::Ok) {
                ++transfer_in_count_;
                HandleTransferIn(channel_id, usb_device, req);
            }
            break;
        }
        case static_cast<uint32_t>(
            rtsc::proto::RdpUsbFunction::kTransferOutRequest): {
            rtsc::proto::RdpUsbTransferOutRequest req;
            if (rtsc::proto::RdpUsbTransferOutRequest::parse(
                    msg.data(), msg.size(), req) == rtsc::proto::Status::Ok) {
                ++transfer_out_count_;
                HandleTransferOut(channel_id, usb_device, req);
            }
            break;
        }
        case static_cast<uint32_t>(
            rtsc::proto::RdpUsbFunction::kCancelRequest): {
            rtsc::proto::RdpUsbCancelRequest c;
            if (rtsc::proto::RdpUsbCancelRequest::parse(msg.data(), msg.size(),
                                                        c) ==
                    rtsc::proto::Status::Ok &&
                FindDevice(usb_device) != nullptr) {
                FindDevice(usb_device)->device->CancelRequest(c.request_id);
            }
            break;
        }
        case static_cast<uint32_t>(
            rtsc::proto::RdpUsbFunction::kIoControl):
        case static_cast<uint32_t>(
            rtsc::proto::RdpUsbFunction::kInternalIoControl): {
            rtsc::proto::RdpUsbIoControl io;
            if (rtsc::proto::RdpUsbIoControl::parse(msg.data(), msg.size(),
                                                    io) ==
                rtsc::proto::Status::Ok) {
                ++io_control_count_;
                HandleIoControl(channel_id, usb_device, io);
            }
            break;
        }
        case static_cast<uint32_t>(
            rtsc::proto::RdpUsbFunction::kRetractDevice): {
            ++retract_device_count_;
            RemoveDevice(usb_device);
            break;
        }
        default:
            break;
    }
}

bool RdpUsbClient::SendControl(const std::vector<uint8_t>& msg) {
    if (control_channel_ == 0 || transport_ == nullptr) return false;
    return transport_->SendChannelData(control_channel_, msg);
}

bool RdpUsbClient::SendOnChannel(uint32_t channel_id,
                                 const std::vector<uint8_t>& msg) {
    if (transport_ == nullptr) return false;
    return transport_->SendChannelData(channel_id, msg);
}

bool RdpUsbClient::AddDevice(const usb::UsbDeviceInfo& info) {
    if (!ready() || transport_ == nullptr || enumerator_ == nullptr) return false;
    // Open the device before announcing it: a device the backend cannot open
    // is skipped and never announced to the server.
    std::unique_ptr<usb::UsbDevice> device =
        enumerator_->Open(info.instance_id);
    if (device == nullptr) return false;
    if (!SendControl(rtsc::proto::BuildRdpUsbAddVirtualChannel())) {
        return false;
    }
    ++add_virtual_channel_count_;

    const uint32_t usb_device = next_usb_device_;
    const uint32_t channel_id =
        transport_->CreateChannel(rtsc::proto::kRdpUsbChannelName);
    if (channel_id == 0) {
        ++create_channel_failure_count_;
        // MS-RDPEUSB has no retract for ADD_VIRTUAL_CHANNEL. Duplicate announce
        // behavior after this failure is UNVERIFIED: duplicate ADD_VIRTUAL_CHANNEL.
        return false;
    }
    ++next_usb_device_;

    Device d;
    d.usb_device = usb_device;
    d.channel_id = channel_id;
    d.instance_id = info.instance_id;
    d.device = std::move(device);
    devices_[usb_device] = std::move(d);
    channel_to_device_[channel_id] = usb_device;
    last_device_channel_ = channel_id;
    return true;
}

bool RdpUsbClient::IsDeviceTracked(const std::string& instance_id) const {
    for (const auto& kv : devices_) {
        if (kv.second.instance_id == instance_id) return true;
    }
    return false;
}

std::vector<std::string> RdpUsbClient::TrackedInstanceIds() const {
    std::vector<std::string> ids;
    ids.reserve(devices_.size());
    for (const auto& kv : devices_) {
        ids.push_back(kv.second.instance_id);
    }
    return ids;
}

uint32_t RdpUsbClient::FindDeviceByInstanceId(
    const std::string& instance_id) const {
    for (const auto& kv : devices_) {
        if (kv.second.instance_id == instance_id) return kv.first;
    }
    return 0;
}

bool RdpUsbClient::RemoveDevice(uint32_t usb_device) {
    const auto it = devices_.find(usb_device);
    if (it == devices_.end()) return false;
    const bool confirmed = it->second.confirmed;
    const uint32_t channel_id = it->second.channel_id;
    if (transport_ != nullptr && channel_id != 0) {
        if (!transport_->CloseChannel(channel_id)) {
            ++close_failure_count_;
            it->second.close_pending = true;
            return false;
        }
    } else {
        ++close_failure_count_;
        it->second.close_pending = true;
        return false;
    }
    EraseDevice(usb_device);
    if (confirmed && provider_ != nullptr) provider_->OnDeviceRemoved(usb_device);
    return true;
}

void RdpUsbClient::EraseDevice(uint32_t usb_device) {
    const auto it = devices_.find(usb_device);
    if (it == devices_.end()) return;
    const uint32_t channel_id = it->second.channel_id;
    channel_to_device_.erase(channel_id);
    devices_.erase(it);
    if (last_device_channel_ == channel_id) last_device_channel_ = 0;
}

bool RdpUsbClient::HasPendingOperations() const {
    if (control_channel_created_retry_pending_) return true;
    for (const auto& entry : devices_) {
        if (entry.second.close_pending) return true;
    }
    return false;
}

bool RdpUsbClient::IsDevicePendingCleanup(uint32_t usb_device) const {
    const auto it = devices_.find(usb_device);
    return it != devices_.end() && it->second.close_pending;
}

void RdpUsbClient::RetryPendingOperations() {
    if (control_channel_created_retry_pending_ && control_channel_ != 0) {
        control_channel_created_retry_pending_ = false;
        OnChannelCreated(control_channel_);
    }
    std::vector<uint32_t> retry_ids;
    for (const auto& entry : devices_) {
        if (entry.second.close_pending) retry_ids.push_back(entry.first);
    }
    for (const uint32_t usb_device : retry_ids) {
        const auto it = devices_.find(usb_device);
        if (it == devices_.end()) continue;
        it->second.close_pending = false;
        (void)RemoveDevice(usb_device);
    }
}

RdpUsbClient::Device* RdpUsbClient::FindDevice(uint32_t usb_device) {
    const auto it = devices_.find(usb_device);
    return it == devices_.end() ? nullptr : &it->second;
}

void RdpUsbClient::HandleTransferIn(
    uint32_t channel_id, uint32_t usb_device,
    const rtsc::proto::RdpUsbTransferInRequest& req) {
    Device* d = FindDevice(usb_device);
    std::vector<uint8_t> result;
    std::vector<uint8_t> output;
    uint32_t usbd_status = static_cast<uint32_t>(
        rtsc::proto::RdpUsbUsbdStatus::kInvalidPipeHandle);
    if (d != nullptr && d->device != nullptr) {
        usb::UrbResult urb{};
        ExecuteUrb(*d, req.ts_urb, req.output_buffer_size, {}, urb, result);
        usbd_status = urb.usbd_status;
        output = urb.output_buffer;
    } else {
        // Unknown or unopened device: the request can never be serviced, but
        // the server must still get a completion or it waits forever.
        result = BuildResultHeader(
            8, static_cast<uint32_t>(
                   rtsc::proto::RdpUsbUsbdStatus::kRequestFailed));
    }
    CompleteUrb(channel_id, req.header.interface_id,
                req.ts_urb.header.request_id,
                static_cast<uint16_t>(req.ts_urb.header.urb_function),
                usbd_status, result, output);
}

void RdpUsbClient::HandleTransferOut(
    uint32_t channel_id, uint32_t usb_device,
    const rtsc::proto::RdpUsbTransferOutRequest& req) {
    Device* d = FindDevice(usb_device);
    std::vector<uint8_t> result;
    std::vector<uint8_t> output;
    uint32_t usbd_status = static_cast<uint32_t>(
        rtsc::proto::RdpUsbUsbdStatus::kInvalidPipeHandle);
    if (d != nullptr && d->device != nullptr) {
        usb::UrbResult urb{};
        ExecuteUrb(*d, req.ts_urb, req.output_buffer_size, req.output_buffer,
                   urb, result);
        usbd_status = urb.usbd_status;
        output = urb.output_buffer;
    } else {
        result = BuildResultHeader(
            8, static_cast<uint32_t>(
                   rtsc::proto::RdpUsbUsbdStatus::kRequestFailed));
    }
    // [MS-RDPEUSB] 2.2.9.1.1: the NoAck bit of a TRANSFER_OUT_REQUEST means
    // the server does not expect a completion. The transfer itself still runs
    // (the write must happen); only the reply is suppressed.
    if (req.ts_urb.header.no_ack) {
        ++no_ack_urb_count_;
        return;
    }
    CompleteUrb(channel_id, req.header.interface_id,
                req.ts_urb.header.request_id,
                static_cast<uint16_t>(req.ts_urb.header.urb_function),
                usbd_status, result, output);
}

void RdpUsbClient::HandleIoControl(
    uint32_t channel_id, uint32_t usb_device,
    const rtsc::proto::RdpUsbIoControl& req) {
    constexpr uint32_t kE_FAIL = 0x80004005u;
    constexpr uint32_t kErrorInsufficientBuffer = 0x8007007Au;
    Device* d = FindDevice(usb_device);
    std::vector<uint8_t> output;
    uint32_t information = 0;
    uint32_t hresult = kE_FAIL;  // unknown or unopened device
    bool ok = false;
    // OutputBufferSize is a peer-supplied u32 and the STATUS_BUFFER_TOO_SMALL
    // lane mirrors it verbatim into a buffer, so an unbounded value would make
    // the client allocate gigabytes on one request. The completion travels on
    // a DVC message, which cannot exceed kMaxMessageLength anyway.
    if (req.output_buffer_size >
        rtsc::proto::DynvcReassembler::kMaxMessageLength) {
        hresult = kE_FAIL;
        output.clear();
    } else if (d != nullptr && d->device != nullptr) {
        ok = d->device->IoControl(req.io_control_code, req.input_buffer,
                                  req.output_buffer_size, output, information,
                                  hresult);
    }
    if (output.size() > req.output_buffer_size) {
        // [MS-RDPEUSB] 2.2.6.3: the device returned more data than the server
        // allowed, so the client MUST terminate the dynamic virtual channel.
        ++io_control_overflow_count_;
        if (transport_ == nullptr || !transport_->CloseChannel(channel_id)) {
            ++close_failure_count_;
            const auto failed_close = channel_to_device_.find(channel_id);
            if (failed_close != channel_to_device_.end()) {
                devices_[failed_close->second].close_pending = true;
            }
            return;
        }
        const auto channel_it = channel_to_device_.find(channel_id);
        if (channel_it != channel_to_device_.end()) {
            const uint32_t closed_usb_device = channel_it->second;
            const bool confirmed = devices_.at(closed_usb_device).confirmed;
            devices_.erase(closed_usb_device);
            channel_to_device_.erase(channel_it);
            if (last_device_channel_ == channel_id) last_device_channel_ = 0;
            if (confirmed && provider_ != nullptr) {
                provider_->OnDeviceRemoved(closed_usb_device);
            }
        }
        return;
    }
    if (ok) {
        hresult = 0;
        // Success: OutputBufferSize and Information MUST be equal
        // ([MS-RDPEUSB] 2.2.7.1).
        information = static_cast<uint32_t>(output.size());
    } else if (hresult == kErrorInsufficientBuffer) {
        // The special case keeps the requested size in OutputBufferSize and
        // reports the expected size in Information.
        output.assign(req.output_buffer_size, 0);
    } else {
        // Any other failure: OutputBufferSize MUST be 0 and Information is
        // ignored.
        output.clear();
        information = 0;
    }
    rtsc::proto::RdpUsbIoControlCompletion c;
    c.header.interface_id = req.header.interface_id;
    c.header.function_id = static_cast<uint32_t>(
        rtsc::proto::RdpUsbFunction::kIoControlCompletion);
    c.request_id = req.request_id;
    c.hresult = hresult;
    c.information = information;
    c.output_buffer = output;
    if (SendOnChannel(channel_id, c.encode())) {
        ++io_control_completion_count_;
    }
}

void RdpUsbClient::ExecuteUrb(Device& d, const rtsc::proto::RdpUsbTsUrb& urb,
                              uint32_t output_buffer_size,
                              const std::vector<uint8_t>& output,
                              usb::UrbResult& result,
                              std::vector<uint8_t>& result_body) {
    using rtsc::proto::RdpUsbUrbFunction;
    const auto fn = urb.header.urb_function;
    const std::vector<uint8_t>& body = urb.body;
    result.usbd_status = static_cast<uint32_t>(
        rtsc::proto::RdpUsbUsbdStatus::kInvalidUrbFunction);

    if (fn == RdpUsbUrbFunction::kSelectConfiguration) {
        rtsc::proto::RdpUsbTsUrbSelectConfiguration sel;
        if (rtsc::proto::RdpUsbTsUrbSelectConfiguration::parse(
                body.data(), body.size(), sel) != rtsc::proto::Status::Ok) {
            result_body = BuildResultHeader(8, result.usbd_status);
            return;
        }
        std::vector<usb::UsbInterfaceInfo> ifaces;
        for (const auto& i : sel.interfaces) {
            usb::UsbInterfaceInfo u{};
            u.number = i.interface_number;
            u.alternate_setting = i.alternate_setting;
            if (d.device != nullptr) {
                const usb::UsbDeviceInfo& info = d.device->info();
                u.device_class = info.device_class;
            }
            for (const auto& p : i.pipes) {
                usb::UsbEndpointInfo ep{};
                ep.max_packet_size = p.maximum_packet_size;
                u.endpoints.push_back(ep);
            }
            ifaces.push_back(u);
        }
        if (d.device == nullptr ||
            !d.device->SelectConfiguration(ifaces, d.configuration_handle)) {
            result.usbd_status = static_cast<uint32_t>(
                rtsc::proto::RdpUsbUsbdStatus::kInvalidParameter);
            result_body = BuildResultHeader(8, result.usbd_status);
            return;
        }
        rtsc::proto::RdpUsbTsUrbSelectConfigurationResult r;
        r.configuration_handle = d.configuration_handle;
        for (const auto& i : ifaces) {
            rtsc::proto::RdpUsbTsUsbdInterfaceInformationResult ir;
            ir.interface_number = i.number;
            ir.alternate_setting = i.alternate_setting;
            ir.class_ = i.device_class;
            ir.interface_handle = 0x100 + i.number;
            for (const auto& e : i.endpoints) {
                rtsc::proto::RdpUsbTsUsbdPipeInformationResult pr;
                pr.maximum_packet_size = e.max_packet_size;
                pr.endpoint_address = e.address;
                pr.interval = e.interval;
                pr.pipe_handle = 0x200 + e.address;
                ir.pipes.push_back(pr);
            }
            r.interfaces.push_back(ir);
        }
        const std::vector<uint8_t> rb = r.encode();
        // encode() returns an empty body when a field would not fit its wire
        // width. Writing 8 + size into the u16 result length would wrap and the
        // peer would read a truncated body, so report the failure instead.
        if (rb.empty()) {
            result.usbd_status = static_cast<uint32_t>(
                rtsc::proto::RdpUsbUsbdStatus::kRequestFailed);
            result_body = BuildResultHeader(8, result.usbd_status);
            return;
        }
        result_body = BuildResultHeader(
            static_cast<uint16_t>(8 + rb.size()), 0);
        result_body.insert(result_body.end(), rb.begin(), rb.end());
        result.usbd_status = 0;
        return;
    }

    if (fn == RdpUsbUrbFunction::kSelectInterface) {
        rtsc::proto::RdpUsbTsUrbSelectInterface sel;
        if (rtsc::proto::RdpUsbTsUrbSelectInterface::parse(
                body.data(), body.size(), sel) != rtsc::proto::Status::Ok) {
            result_body = BuildResultHeader(8, result.usbd_status);
            return;
        }
        usb::UsbInterfaceInfo u{};
        u.number = sel.interface.interface_number;
        u.alternate_setting = sel.interface.alternate_setting;
        uint32_t handle = 0;
        if (d.device == nullptr ||
            !d.device->SelectInterface(d.configuration_handle, u, handle)) {
            result.usbd_status = static_cast<uint32_t>(
                rtsc::proto::RdpUsbUsbdStatus::kInvalidParameter);
            result_body = BuildResultHeader(8, result.usbd_status);
            return;
        }
        rtsc::proto::RdpUsbTsUrbSelectInterfaceResult r;
        r.interface.interface_number = u.number;
        r.interface.alternate_setting = u.alternate_setting;
        r.interface.interface_handle = handle;
        const std::vector<uint8_t> rb = r.encode();
        // encode() returns an empty body when a field would not fit its wire
        // width. Writing 8 + size into the u16 result length would wrap and the
        // peer would read a truncated body, so report the failure instead.
        if (rb.empty()) {
            result.usbd_status = static_cast<uint32_t>(
                rtsc::proto::RdpUsbUsbdStatus::kRequestFailed);
            result_body = BuildResultHeader(8, result.usbd_status);
            return;
        }
        result_body = BuildResultHeader(
            static_cast<uint16_t>(8 + rb.size()), 0);
        result_body.insert(result_body.end(), rb.begin(), rb.end());
        result.usbd_status = 0;
        return;
    }

    if (fn == RdpUsbUrbFunction::kPipeRequest) {
        rtsc::proto::RdpUsbTsUrbPipeRequest p;
        if (rtsc::proto::RdpUsbTsUrbPipeRequest::parse(body.data(), body.size(),
                                                       p) !=
            rtsc::proto::Status::Ok) {
            result_body = BuildResultHeader(8, result.usbd_status);
            return;
        }
        const bool ok = d.device != nullptr && d.device->ResetPipe(p.pipe_handle);
        result.usbd_status = ok ? 0 : static_cast<uint32_t>(
                                         rtsc::proto::RdpUsbUsbdStatus::kRequestFailed);
        result_body = BuildResultHeader(8, result.usbd_status);
        return;
    }

    if (fn == RdpUsbUrbFunction::kGetCurrentFrameNumber) {
        rtsc::proto::RdpUsbTsUrbGetCurrentFrameNumberResult r;
        r.frame_number = 0;
        const std::vector<uint8_t> rb = r.encode();
        // encode() returns an empty body when a field would not fit its wire
        // width. Writing 8 + size into the u16 result length would wrap and the
        // peer would read a truncated body, so report the failure instead.
        if (rb.empty()) {
            result.usbd_status = static_cast<uint32_t>(
                rtsc::proto::RdpUsbUsbdStatus::kRequestFailed);
            result_body = BuildResultHeader(8, result.usbd_status);
            return;
        }
        result_body = BuildResultHeader(
            static_cast<uint16_t>(8 + rb.size()), 0);
        result_body.insert(result_body.end(), rb.begin(), rb.end());
        result.usbd_status = 0;
        return;
    }

    if (fn == RdpUsbUrbFunction::kControlTransfer) {
        rtsc::proto::RdpUsbTsUrbControlTransfer c;
        if (rtsc::proto::RdpUsbTsUrbControlTransfer::parse(
                body.data(), body.size(), c) != rtsc::proto::Status::Ok) {
            result_body = BuildResultHeader(8, result.usbd_status);
            return;
        }
        const bool ok = d.device != nullptr &&
                        d.device->ControlTransfer(c.pipe_handle,
                                                  c.transfer_flags,
                                                  c.setup_packet, output,
                                                  result);
        if (!ok) result.usbd_status = static_cast<uint32_t>(
                rtsc::proto::RdpUsbUsbdStatus::kRequestFailed);
        if (result.output_buffer.size() > output_buffer_size) {
            result.output_buffer.resize(output_buffer_size);
        }
        result_body = BuildResultHeader(8, result.usbd_status);
        return;
    }

    // Standard control requests that the server sends as dedicated URB
    // functions ([MS-RDPEUSB] 2.2.9.9/2.2.9.11/2.2.9.13/2.2.9.14). Each one
    // is the same control transfer with a synthesised 8-byte setup packet; the
    // byte layout follows the USB 2.0 standard requests and FreeRDP's
    // urbdrc client (channels/urbdrc/client/data_transfer.c).
    const auto make_setup = [](uint8_t bm_request_type, uint8_t request,
                               uint16_t value, uint16_t index,
                               uint32_t length) {
        const uint16_t len =
            static_cast<uint16_t>(length > 0xFFFFu ? 0xFFFFu : length);
        return std::vector<uint8_t>{
            bm_request_type,
            request,
            static_cast<uint8_t>(value & 0xFF),
            static_cast<uint8_t>((value >> 8) & 0xFF),
            static_cast<uint8_t>(index & 0xFF),
            static_cast<uint8_t>((index >> 8) & 0xFF),
            static_cast<uint8_t>(len & 0xFF),
            static_cast<uint8_t>((len >> 8) & 0xFF)};
    };
    const auto run_control = [&](uint32_t transfer_flags,
                                 const std::vector<uint8_t>& setup,
                                 const std::vector<uint8_t>& input) {
        const bool ok =
            d.device != nullptr &&
            d.device->ControlTransfer(0, transfer_flags, setup, input, result);
        if (!ok) result.usbd_status = static_cast<uint32_t>(
            rtsc::proto::RdpUsbUsbdStatus::kRequestFailed);
        if (result.output_buffer.size() > output_buffer_size) {
            result.output_buffer.resize(output_buffer_size);
        }
        result_body = BuildResultHeader(8, result.usbd_status);
    };
    // USBD_TRANSFER_DIRECTION_IN: the backend's ControlTransfer treats bit 0
    // as the IN direction.
    constexpr uint32_t kTransferIn = 0x1;

    if (fn == RdpUsbUrbFunction::kControlDescriptorRequest) {
        rtsc::proto::RdpUsbTsUrbControlDescriptorRequest desc;
        if (rtsc::proto::RdpUsbTsUrbControlDescriptorRequest::parse(
                body.data(), body.size(), desc) != rtsc::proto::Status::Ok) {
            result_body = BuildResultHeader(8, result.usbd_status);
            return;
        }
        // URB_FUNCTION_GET_DESCRIPTOR_FROM_DEVICE: recipient 0 (device).
        const uint16_t value = static_cast<uint16_t>(
            (static_cast<uint16_t>(desc.descriptor_type) << 8) | desc.index);
        run_control(kTransferIn,
                    make_setup(0x80, 0x06, value, desc.language_id,
                               output_buffer_size),
                    {});
        return;
    }

    if (fn == RdpUsbUrbFunction::kControlGetStatusRequest) {
        rtsc::proto::RdpUsbTsUrbControlGetStatusRequest status;
        if (rtsc::proto::RdpUsbTsUrbControlGetStatusRequest::parse(
                body.data(), body.size(), status) != rtsc::proto::Status::Ok) {
            result_body = BuildResultHeader(8, result.usbd_status);
            return;
        }
        // URB_FUNCTION_GET_STATUS_FROM_DEVICE: recipient 0 (device).
        run_control(kTransferIn,
                    make_setup(0x80, 0x00, 0, status.index,
                               output_buffer_size),
                    {});
        return;
    }

    if (fn == RdpUsbUrbFunction::kControlGetConfigurationRequest) {
        // TS_URB_CONTROL_GET_CONFIGURATION_REQUEST has no URB body; the length
        // comes from the TRANSFER_IN_REQUEST OutputBufferSize.
        run_control(kTransferIn,
                    make_setup(0x80, 0x08, 0, 0, output_buffer_size),
                    {});
        return;
    }

    if (fn == RdpUsbUrbFunction::kControlGetInterfaceRequest) {
        rtsc::proto::RdpUsbTsUrbControlGetInterfaceRequest get_iface;
        if (rtsc::proto::RdpUsbTsUrbControlGetInterfaceRequest::parse(
                body.data(), body.size(), get_iface) !=
            rtsc::proto::Status::Ok) {
            result_body = BuildResultHeader(8, result.usbd_status);
            return;
        }
        // GET_INTERFACE: standard, interface recipient (0x81), wIndex is the
        // interface number.
        run_control(kTransferIn,
                    make_setup(0x81, 0x0A, 0, get_iface.interface,
                               output_buffer_size),
                    {});
        return;
    }

    if (fn == RdpUsbUrbFunction::kControlFeatureRequest) {
        rtsc::proto::RdpUsbTsUrbControlFeatureRequest feat;
        if (rtsc::proto::RdpUsbTsUrbControlFeatureRequest::parse(
                body.data(), body.size(), feat) != rtsc::proto::Status::Ok) {
            result_body = BuildResultHeader(8, result.usbd_status);
            return;
        }
        // 0x000D = URB_FUNCTION_SET_FEATURE_TO_DEVICE: device recipient,
        // standard, host-to-device (no data stage).
        run_control(0x0,
                    make_setup(0x00, 0x03, feat.feature_selector, feat.index,
                               output_buffer_size),
                    {});
        return;
    }

    if (fn == RdpUsbUrbFunction::kControlVendorOrClassRequest) {
        rtsc::proto::RdpUsbTsUrbControlVendorOrClassRequest vendor;
        if (rtsc::proto::RdpUsbTsUrbControlVendorOrClassRequest::parse(
                body.data(), body.size(), vendor) !=
            rtsc::proto::Status::Ok) {
            result_body = BuildResultHeader(8, result.usbd_status);
            return;
        }
        // 0x0017 = URB_FUNCTION_VENDOR_DEVICE: type vendor (0x40), recipient
        // device (0x00). TransferFlags bit 0 selects the IN direction and adds
        // 0x80; an OUT transfer carries its data stage in `output`.
        const bool in = (vendor.transfer_flags & 0x1) != 0;
        const uint8_t bm_request_type =
            static_cast<uint8_t>(0x40 | (in ? 0x80 : 0x00));
        run_control(vendor.transfer_flags,
                    make_setup(bm_request_type, vendor.request, vendor.value,
                               vendor.index, output_buffer_size),
                    in ? std::vector<uint8_t>{} : output);
        return;
    }

    if (fn == RdpUsbUrbFunction::kBulkOrInterruptTransfer) {
        rtsc::proto::RdpUsbTsUrbBulkOrInterruptTransfer b;
        if (rtsc::proto::RdpUsbTsUrbBulkOrInterruptTransfer::parse(
                body.data(), body.size(), b) != rtsc::proto::Status::Ok) {
            result_body = BuildResultHeader(8, result.usbd_status);
            return;
        }
        const bool ok =
            d.device != nullptr &&
            d.device->BulkOrInterruptTransfer(b.pipe_handle,
                                              b.transfer_flags, output,
                                              output_buffer_size, result);
        if (!ok) result.usbd_status = static_cast<uint32_t>(
                rtsc::proto::RdpUsbUsbdStatus::kRequestFailed);
        if (result.output_buffer.size() > output_buffer_size) {
            result.output_buffer.resize(output_buffer_size);
        }
        result_body = BuildResultHeader(8, result.usbd_status);
        return;
    }

    // Remaining control URB functions map onto a control transfer with a
    // synthesised setup packet.
    result.usbd_status = static_cast<uint32_t>(
        rtsc::proto::RdpUsbUsbdStatus::kInvalidUrbFunction);
    result_body = BuildResultHeader(8, result.usbd_status);
}

void RdpUsbClient::CompleteUrb(uint32_t channel_id, uint32_t interface_id,
                               uint32_t request_id, uint16_t urb_function,
                               uint32_t usbd_status,
                               const std::vector<uint8_t>& result,
                               const std::vector<uint8_t>& output) {
    (void)urb_function;
    (void)usbd_status;
    // The interface id echoes the request frame verbatim (stream bits
    // included); it is never re-stamped here.
    if (!output.empty()) {
        rtsc::proto::RdpUsbUrbCompletion c;
        c.header.interface_id = interface_id;
        c.header.function_id =
            static_cast<uint32_t>(rtsc::proto::RdpUsbFunction::kUrbCompletion);
        c.request_id = request_id;
        c.ts_urb_result = result;
        c.hresult = 0;
        c.output_buffer = output;
        if (!SendOnChannel(channel_id, c.encode())) return;
    } else {
        rtsc::proto::RdpUsbUrbCompletionNoData c;
        c.header.interface_id = interface_id;
        c.header.function_id = static_cast<uint32_t>(
            rtsc::proto::RdpUsbFunction::kUrbCompletionNoData);
        c.request_id = request_id;
        c.ts_urb_result = result;
        c.hresult = 0;
        if (!SendOnChannel(channel_id, c.encode())) return;
    }
    ++urb_completion_count_;
}

}  // namespace rtsc::channel
