// Session setup state machine implementation.
//
// Reference: docs/spec/capabilities.md section 12.

#include "rtsc/proto/session_setup.h"
#include <utility>

#include <cstdio>
#include <filesystem>

#include "rtsc/proto/finalization.h"
#include "rtsc/proto/mcs.h"
#include "rtsc/proto/share.h"
#include "rtsc/proto/utf16.h"

namespace rtsc::proto {

namespace {

// STREAM_LOW: the stream ID used by client-to-server finalization PDUs.
constexpr uint8_t kStreamLow = 0x01;

std::vector<uint8_t> ControlPayload(ControlAction action) {
    ByteWriter w;
    w.u16le(static_cast<uint16_t>(action));
    w.u16le(0);  // grantId (ignored by the server)
    w.u32le(0);  // controlId (ignored by the server)
    return w.take();
}

}  // namespace

namespace {

constexpr uint32_t kLogonInfoV2PadSize = 558;
// TS_LOGON_INFO_VERSION_2::Size is 18 (the fixed part) per the spec dump, but
// some servers report the total 576; both are accepted ([FreeRDP info.c]).
constexpr uint32_t kLogonInfoV2SizeShort = 18;
constexpr uint32_t kLogonInfoV2SizeFull = 576;

// [MS-RDPBCGR] 2.2.10.1.1.2: Domain/UserName are null-terminated UTF-16LE.
// Limits from the fixed TS_LOGON_INFO (v1) fields, as FreeRDP does.
constexpr uint32_t kMaxDomainBytes = 52;
constexpr uint32_t kMaxUserNameBytes = 512;

std::string DecodeUtf16Le(const uint8_t* data, size_t size) {
    std::string out;
    for (size_t i = 0; i + 2 <= size; i += 2) {
        const uint32_t cp = static_cast<uint32_t>(data[i]) |
                            (static_cast<uint32_t>(data[i + 1]) << 8);
        if (cp == 0) break;
        if (cp < 0x80) {
            out.push_back(static_cast<char>(cp));
        } else if (cp < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }
    return out;
}

Status ParseLogonInfoV2(ByteReader& r, SaveSessionInfo& out) {
    uint16_t version = 0;
    uint32_t size = 0;
    uint32_t session_id = 0;
    uint32_t cb_domain = 0;
    uint32_t cb_user = 0;
    if (!r.u16le(version) || version != 1) return Status::InvalidVersion;
    if (!r.u32le(size)) return Status::InvalidLength;
    // Windows Server 2019/2022 send 12 rather than 570 ([FreeRDP info.c]).
    if (size != kLogonInfoV2SizeFull && size != kLogonInfoV2SizeShort) {
        return Status::InvalidLength;
    }
    if (!r.u32le(session_id) || !r.u32le(cb_domain) || !r.u32le(cb_user)) {
        return Status::InvalidLength;
    }
    if (!r.skip(kLogonInfoV2PadSize)) return Status::InvalidLength;
    if (cb_domain > kMaxDomainBytes || cb_user > kMaxUserNameBytes) {
        return Status::InvalidLength;
    }
    if ((cb_domain & 1) != 0 || (cb_user & 1) != 0) {
        return Status::InvalidLength;
    }
    if (r.remaining() < static_cast<size_t>(cb_domain) + cb_user) {
        return Status::InvalidLength;
    }
    const uint8_t* domain = r.cursor();
    if (!r.skip(cb_domain)) return Status::InvalidLength;
    const uint8_t* user = r.cursor();
    if (!r.skip(cb_user)) return Status::InvalidLength;

    out.has_logon = true;
    out.session_id = session_id;
    out.domain = DecodeUtf16Le(domain, cb_domain);
    out.user_name = DecodeUtf16Le(user, cb_user);
    return Status::Ok;
}

Status ParseLogonInfoExtended(ByteReader& r, SaveSessionInfo& out) {
    uint16_t length = 0;
    uint32_t fields_present = 0;
    const size_t length_offset = r.offset();
    if (!r.u16le(length) || !r.u32le(fields_present)) {
        return Status::InvalidLength;
    }
    // Length counts itself: 2 + 4 (FieldsPresent) + the field blocks. It must
    // fit in the remaining body.
    if (length < 6 ||
        r.remaining() < static_cast<size_t>(length) - 6) {
        return Status::InvalidLength;
    }
    const size_t end = length_offset + length;
    if (r.offset() > end) return Status::InvalidLength;
    if ((fields_present & 1u) == 0) {
        return Status::Ok;  // no LOGON_EX_AUTORECONNECTCOOKIE
    }
    uint32_t cb_field = 0;
    uint32_t cb_len = 0;
    uint32_t version = 0;
    uint32_t logon_id = 0;
    if (!r.u32le(cb_field) || cb_field < 28) return Status::InvalidLength;
    if (!r.u32le(cb_len) || cb_len != 28) return Status::InvalidLength;
    if (!r.u32le(version) || !r.u32le(logon_id)) return Status::InvalidLength;
    uint8_t random[16] = {};
    if (!r.bytes(random, sizeof(random))) return Status::InvalidLength;
    if (r.offset() > end) return Status::InvalidLength;

    out.has_auto_reconnect_cookie = true;
    out.auto_reconnect_version = version;
    out.auto_reconnect_logon_id = logon_id;
    out.auto_reconnect_random.assign(random, random + sizeof(random));
    return Status::Ok;
}

}  // namespace

Status ParseSaveSessionInfo(const uint8_t* data, size_t size,
                            SaveSessionInfo& out) {
    ByteReader r(data, size);
    uint32_t info_type = 0;
    if (!r.u32le(info_type)) return Status::InvalidLength;
    switch (info_type) {
        case 0:  // INFOTYPE_LOGON (v1): not decoded
        case 2:  // INFOTYPE_LOGON_PLAINNOTIFY: 576 bytes of padding, no data
            return Status::Ok;
        case 1:  // INFOTYPE_LOGON_LONG
            return ParseLogonInfoV2(r, out);
        case 3:  // INFOTYPE_LOGON_EXTENDED_INFO
            return ParseLogonInfoExtended(r, out);
        default:
            return Status::Ok;  // forward compatibility
    }
}

namespace {

// UTF-8 text -> null-terminated UTF-16LE. Returns false on invalid UTF-8
// (including overlong forms, which could otherwise smuggle a NUL into the
// fixed-size string).
bool Utf8ToUtf16Le(const std::string& text, std::vector<uint8_t>& out) {
    std::u16string units;
    if (!Utf8ToUtf16(text, units)) return false;
    for (const char16_t unit : units) {
        out.push_back(static_cast<uint8_t>(unit & 0xFF));
        out.push_back(static_cast<uint8_t>((unit >> 8) & 0xFF));
    }
    out.push_back(0);
    out.push_back(0);
    return true;
}

}  // namespace

std::vector<uint8_t> EncodeSaveSessionInfoLogon(uint32_t session_id,
                                                const std::string& domain,
                                                const std::string& user) {
    std::vector<uint8_t> domain_utf16;
    std::vector<uint8_t> user_utf16;
    if (!Utf8ToUtf16Le(domain, domain_utf16)) return {};
    if (!Utf8ToUtf16Le(user, user_utf16)) return {};
    if (domain_utf16.size() > kMaxDomainBytes ||
        user_utf16.size() > kMaxUserNameBytes) {
        return {};
    }
    ByteWriter w;
    w.u32le(1);                          // INFOTYPE_LOGON_LONG
    w.u16le(1);                          // SAVE_SESSION_PDU_VERSION_ONE
    w.u32le(kLogonInfoV2SizeFull);       // Size (fixed part, spec value)
    w.u32le(session_id);
    w.u32le(static_cast<uint32_t>(domain_utf16.size()));
    w.u32le(static_cast<uint32_t>(user_utf16.size()));
    for (uint32_t i = 0; i < kLogonInfoV2PadSize; ++i) w.u8(0);
    w.bytes(domain_utf16.data(), domain_utf16.size());
    w.bytes(user_utf16.data(), user_utf16.size());
    return w.take();
}

std::vector<uint8_t> EncodeSaveSessionInfoCookie(uint32_t version,
                                                 uint32_t logon_id,
                                                 const uint8_t random[16]) {
    ByteWriter w;
    w.u32le(3);   // INFOTYPE_LOGON_EXTENDED_INFO
    w.u16le(38);  // Length (includes itself: 2 + 4 + 4 + 28)
    w.u32le(1);   // FieldsPresent = LOGON_EX_AUTORECONNECTCOOKIE
    w.u32le(28);  // TS_LOGON_INFO_FIELD::cbFieldData
    w.u32le(28);  // ARC_SC_PRIVATE_PACKET::cbLen
    w.u32le(version);
    w.u32le(logon_id);
    w.bytes(random, 16);
    return w.take();
}

const char* to_string(SessionPhase phase) {
    switch (phase) {
        case SessionPhase::kInit: return "init";
        case SessionPhase::kWaitDemandActive: return "wait-demand-active";
        case SessionPhase::kConfirmSent: return "confirm-sent";
        case SessionPhase::kFinalizing: return "finalizing";
        case SessionPhase::kActive: return "active";
        case SessionPhase::kDeactivated: return "deactivated";
        case SessionPhase::kClosed: return "closed";
    }
    return "unknown";
}

SessionSetupMachine::SessionSetupMachine(const Config& config)
    : config_(config) {
    state_.user_channel_id = config.user_channel_id;
}

void SessionSetupMachine::Start() {
    state_.phase = SessionPhase::kWaitDemandActive;
}

SessionStep SessionSetupMachine::Fail(const std::string& reason) {
    state_.phase = SessionPhase::kClosed;
    state_.error = reason;
    SessionStep s;
    s.failed = true;
    s.error = reason;
    return s;
}

std::vector<uint8_t> SessionSetupMachine::FrameDataPdu(
    ShareDataPduType type, const std::vector<uint8_t>& payload) const {
    const auto share = BuildSlowPathDataPdu(state_.user_channel_id,
                                            state_.share_id, kStreamLow, type,
                                            payload);
    return McsSendData::build_request(state_.user_channel_id,
                                      config_.io_channel_id, share);
}

SessionStep SessionSetupMachine::OnPdu(const uint8_t* data, size_t size) {
    SessionStep out;
    if (state_.phase == SessionPhase::kClosed) {
        out.failed = true;
        out.error = state_.error;
        return out;
    }
    if (state_.phase == SessionPhase::kInit) {
        // The caller must call Start() after licensing.
        return out;
    }

    McsSendData sd;
    if (McsSendData::parse_indication(data, size, sd) != Status::Ok) {
        return Fail("malformed MCS Send Data PDU");
    }
    if (sd.user_data.empty()) return out;

    // [MS-RDPBCGR] 2.2.8.1.1.1.1: totalLength == 0x8000 marks a T.128 FlowPDU,
    // which MUST be ignored rather than treated as a length mismatch. Every
    // downstream parser checks total_length against the payload size, so the
    // marker has to be recognised here, before any of them runs.
    {
        ShareControlHeader ctrl;
        if (ShareControlHeader::parse(sd.user_data.data(), sd.user_data.size(),
                                  ctrl) == Status::Ok &&
            ctrl.is_flow_pdu()) {
            return out;  // T.128 FlowPDU: ignored by specification
        }
    }

    if (state_.phase == SessionPhase::kWaitDemandActive) {
        // The first share PDU the server sends is the Demand Active PDU. A
        // licensing PDU carries a Basic security header (SEC_LICENSE_PKT) and
        // is not a share PDU; this machine does not run the licensing exchange,
        // so such a PDU is recorded by the caller and skipped here.
        if (sd.user_data.size() >= 2 &&
            (static_cast<uint16_t>(sd.user_data[0]) |
             (static_cast<uint16_t>(sd.user_data[1]) << 8)) ==
                static_cast<uint16_t>(kSecLicensePkt)) {
            return out;  // licensing PDU: not ours to process
        }
        // [MS-RDPBCGR] 2.2.12.1 / capabilities.md 12.2: the optional Monitor
        // Layout PDU is recorded without changing the state, including when it
        // arrives before the Demand Active (both can be coalesced in one read,
        // and this branch used to hand every share PDU to HandleDemandActive,
        // which failed the connection on a perfectly legal decoration).
        {
            ShareDataHeader hdr;
            if (ShareDataHeader::parse(sd.user_data.data(), sd.user_data.size(),
                                      hdr) == Status::Ok &&
                hdr.control.total_length == sd.user_data.size() &&
                // [MS-RDPBCGR] 3.2.5.2: a layout that declares its payload
                // compressed is ignored rather than parsed from the compressed
                // stream, exactly as HandleSharePdu does for this PDU.
                (hdr.compressed_type & kPacketCompressed) == 0 &&
                hdr.pdu_type2 == ShareDataPduType::kMonitorLayout) {
                MonitorLayoutPdu layout;
                if (MonitorLayoutPdu::parse_body(
                        sd.user_data.data() + ShareDataHeader::kSize,
                        sd.user_data.size() - ShareDataHeader::kSize,
                        layout) == Status::Ok &&
                    MonitorLayoutRepresentable(layout.monitors)) {
                    state_.monitors = layout.monitors;
                    state_.has_monitor_layout = true;
                }
                return out;
            }
        }
        // [MS-RDPBCGR] 3.2.5.3.13.1: the received PDU MUST be checked for
        // PDUTYPE_DEMANDACTIVEPDU; "If this is not the case the received PDU
        // SHOULD be ignored." Only a Demand Active may leave S1 -- anything else
        // (a decoration that raced ahead of it) is dropped, not failed.
        {
            ShareControlHeader ctrl;
            if (ShareControlHeader::parse(sd.user_data.data(), sd.user_data.size(),
                                          ctrl) != Status::Ok) {
                return Fail("malformed share control header before activation");
            }
            if (ctrl.type != SharePduType::kDemandActive) return out;
        }
        return HandleDemandActive(sd.user_data.data(), sd.user_data.size());
    }

    if (state_.phase == SessionPhase::kDeactivated) {
        // Deactivation-Reactivation Sequence ([MS-RDPBCGR] 1.3.1.3): after a
        // Deactivate All PDU the server may either drop the connection or
        // re-run the Capability Exchange. Wait for the new Demand Active and
        // re-enter the same path the initial activation used; any other PDU
        // (including a repeated Deactivate All) is ignored until then.
        ShareControlHeader ctrl;
        if (ShareControlHeader::parse(sd.user_data.data(), sd.user_data.size(),
                                      ctrl) != Status::Ok) {
            return Fail("malformed share control header after Deactivate All");
        }
        if (ctrl.type == SharePduType::kDemandActive) {
            return HandleDemandActive(sd.user_data.data(), sd.user_data.size());
        }
        return out;
    }

    return HandleSharePdu(sd.user_data.data(), sd.user_data.size());
}

SessionStep SessionSetupMachine::HandleDemandActive(const uint8_t* data,
                                                    size_t size) {
    SessionStep out;

    DemandActivePdu da;
    if (DemandActivePdu::parse(data, size, da) != Status::Ok) {
        return Fail("malformed Demand Active PDU");
    }
    if (da.total_length != size) {
        return Fail("Demand Active totalLength does not match the PDU size");
    }
    if (da.capabilities.sets.empty()) {
        return Fail("Demand Active carried no capability sets");
    }

    state_.server_channel_id = da.pdu_source;
    state_.share_id = da.share_id;
    state_.server_capabilities = da.capabilities;
    // [MS-RDPBCGR] 1.3.1.3 re-runs the Capability Exchange, and capabilities.md
    // 10.6 lists the per-session stores as rebuilt from this Demand Active. The
    // Monitor Layout is one of them (2.2.12.1 is sent by the server as part of
    // the session it describes): a replayed Demand Active that does not carry a
    // new layout must leave the client single-surface, not painted onto the
    // previous session's virtual desktop.
    state_.monitors.clear();
    state_.has_monitor_layout = false;
    // capabilities.md 10.6: the Server Capabilities store is rebuilt from this
    // Demand Active, and the desktop geometry / color depth are derived from its
    // bitmap capability set (2.2.7.1.2). A replayed PDU that does not carry that
    // set leaves the new session unauthorised: keeping the previous session's
    // 1600x900@32bpp would make ConnectionDriver::desktop_width() report the
    // dropped desktop, and client.cpp resizes the graphics surface and the rail
    // work area from it. Zero is this machine's "not seen" encoding
    // (HandleSharePdu:695 already tests for it), so the driver falls back to the
    // advertised size instead.
    state_.desktop_width = 0;
    state_.desktop_height = 0;
    state_.server_preferred_bpp = 0;
    // The Input capability set (2.2.7.1.6) is rebuilt from the same Demand
    // Active, and its inputFlags gate every client input feature via
    // ConnectionDriver::server_supports_*: a replayed PDU without the set leaves
    // those features unauthorised, so the previous session's flags must not
    state_.server_input_flags = 0;
    // survive (zero makes every gate fail closed).
    // Set Error Info and Save Session Info describe the CURRENT session: the
    // error code is what the front-end prints as the disconnect reason and the
    // logon identity is what it reports as the logged-on account. A replayed
    // Demand Active starts a new session on this connection, so both must be
    // dropped rather than presented as belonging to the new one. The
    state_.has_error_info = false;
    state_.error_info = 0;
    state_.logon_info = SaveSessionInfo{};
    // auto-reconnect cookie is safe to drop: Client::Reconnect reads it before
    // ConnectionDriver::ResetForReconnect rebuilds the machine.

    // The server's answer is authoritative for the desktop size: the client
    // advertises a size, but the Demand Active bitmap capability is what the
    // session actually uses, and a 1:1 lossless view must match it exactly.
    // Both the Bitmap and the Input sets are consumed; the Input flags gate
    // client-sent features, so the scan must not break at the first match.
    for (const auto& set : da.capabilities.sets) {
        if (set.type == CapabilityType::kInput) {
            InputCapabilitySet input;
            if (InputCapabilitySet::parse(set, input) == Status::Ok) {
                state_.server_input_flags = input.input_flags;
            }
            continue;
        }
        if (set.type != CapabilityType::kBitmap) continue;
        BitmapCapabilitySet bmp;
        if (BitmapCapabilitySet::parse(set, bmp) == Status::Ok) {
            state_.desktop_width = bmp.desktop_width;
            state_.desktop_height = bmp.desktop_height;
            // [MS-RDPBCGR] 2.2.7.1.2: the server's preferredBitsPerPixel is
            // authoritative for the session color depth. It also decides whether
            // TS_COLOR fields carry palette indices (<=8bpp) or RGB components,
            // so it must reach the order engine rather than being assumed.
            state_.server_preferred_bpp = bmp.preferred_bits_per_pixel;
        }
    }

    // Build Confirm Active.
    const auto caps = BuildDefaultClientCapabilities(
        config_.desktop_width, config_.desktop_height, config_.color_depth,
        config_.rail_mode, config_.audio_redirect);
    const auto confirm = ConfirmActivePdu::encode(
        state_.user_channel_id, state_.share_id, state_.server_channel_id,
        config_.source_descriptor, caps);
    if (confirm.empty()) {
        return Fail("failed to build the Confirm Active PDU");
    }
    out.to_send.push_back(
        McsSendData::build_request(state_.user_channel_id, config_.io_channel_id,
                                   confirm));

    // Connection Finalization batch, in the mandatory order:
    //   Synchronize -> Control(Cooperate) -> Control(RequestControl) -> FontList
    {
        ByteWriter w;
        w.u16le(SynchronizePdu::kSyncMsgType);
        w.u16le(state_.server_channel_id);
        out.to_send.push_back(
            FrameDataPdu(ShareDataPduType::kSynchronize, w.take()));
    }
    out.to_send.push_back(FrameDataPdu(
        ShareDataPduType::kControl,
        ControlPayload(ControlAction::kCooperate)));
    out.to_send.push_back(FrameDataPdu(
        ShareDataPduType::kControl,
        ControlPayload(ControlAction::kRequestControl)));
    // [MS-RDPBCGR] 2.2.1.17: the Persistent Key List PDU is part of the
    // mandatory Connection Finalization sequence and sits between RequestControl
    // and FontList. An empty list is still sent when no persistent cache exists:
    // it tells the server the client supports the exchange.
    // [MS-RDPBCGR] 1.3.1.3: a Deactivation-Reactivation re-runs Capability
    // Exchange and Connection Finalization "but excluding the Persistent Key
    // List PDU". The list advertises keys of entries stored in this client's
    // on-disk cache, which belongs to the connection rather than to one
    // activation; replaying it after a re-activation would make the server skip
    // sending bitmaps that are keyed identically but belong to the new session's
    // desktop. capabilities.md 12.2 S5 carries the same exclusion.
    if (config_.persistent_key_list_enabled && !reactivated_) {
        PersistentKeyListPdu keys;
        keys.bit_mask = PersistentKeyListPdu::kPersistFirstPdu |
                        PersistentKeyListPdu::kPersistLastPdu;
        // Load the on-disk persistent cache: each Cache*.bin file carries
        // records whose keys we advertise so the server skips re-sending them.
        std::vector<uint32_t> disk_keys1, disk_keys2;
        if (!config_.bitmap_cache_dir.empty()) {
            // Read the RDP8bmp records directly: the format is a magic +
            // version header followed by key1/key2/width/height + BGRX pixels.
            // Only the keys matter for the PDU, so the pixel data is skipped.
            static const char kMagic[8] = {'R', 'D', 'P', '8',
                                           'b', 'm', 'p', '\0'};
            std::error_code ec;
            for (const auto& entry : std::filesystem::directory_iterator(
                     config_.bitmap_cache_dir, ec)) {
                if (ec) break;
                if (!entry.is_regular_file(ec)) continue;
                const std::string name = entry.path().filename().string();
                if (name.rfind("Cache", 0) != 0) continue;
                FILE* f = nullptr;
                if (fopen_s(&f, entry.path().string().c_str(), "rb") != 0 ||
                    f == nullptr) {
                    continue;
                }
                std::fseek(f, 0, SEEK_END);
                const long len = std::ftell(f);
                std::fseek(f, 0, SEEK_SET);
                if (len > 0) {
                    std::vector<uint8_t> blob(static_cast<size_t>(len));
                    const size_t got =
                        std::fread(blob.data(), 1, blob.size(), f);
                    blob.resize(got);
                    if (blob.size() >= 12 &&
                        std::memcmp(blob.data(), kMagic, 8) == 0) {
                        size_t pos = 12;
                        while (pos + 12 <= blob.size()) {
                            const uint32_t k1 =
                                static_cast<uint32_t>(blob[pos]) |
                                (static_cast<uint32_t>(blob[pos + 1]) << 8) |
                                (static_cast<uint32_t>(blob[pos + 2]) << 16) |
                                (static_cast<uint32_t>(blob[pos + 3]) << 24);
                            const uint32_t k2 =
                                static_cast<uint32_t>(blob[pos + 4]) |
                                (static_cast<uint32_t>(blob[pos + 5]) << 8) |
                                (static_cast<uint32_t>(blob[pos + 6]) << 16) |
                                (static_cast<uint32_t>(blob[pos + 7]) << 24);
                            const uint16_t w =
                                static_cast<uint16_t>(blob[pos + 8]) |
                                static_cast<uint16_t>(blob[pos + 9] << 8);
                            const uint16_t h =
                                static_cast<uint16_t>(blob[pos + 10]) |
                                static_cast<uint16_t>(blob[pos + 11] << 8);
                            pos += 12;
                            if (w == 0 || h == 0) break;
                            const size_t pixels =
                                static_cast<size_t>(w) * h * 4;
                            if (pos + pixels > blob.size()) break;
                            pos += pixels;
                            // Deduplicate on the 64-bit key.
                            bool dup = false;
                            for (size_t i = 0; i < disk_keys1.size(); ++i) {
                                if (disk_keys1[i] == k1 && disk_keys2[i] == k2) {
                                    dup = true;
                                    break;
                                }
                            }
                            if (!dup) {
                                disk_keys1.push_back(k1);
                                disk_keys2.push_back(k2);
                            }
                        }
                    }
                }
                std::fclose(f);
            }
        }
        // Fill numEntriesCacheN / totalEntriesCacheN from the loaded keys. The
        // loader stores every record in the requested cell, so a single file is
        // counted under its own cache id only when it was written per-cache;
        // here all keys are advertised as cache 0, which is what the spec's
        // ordering rule requires for a flat list.
const size_t n = disk_keys1.size();
        keys.num_entries[0] = static_cast<uint16_t>(n);
        keys.total_entries[0] = static_cast<uint16_t>(n);
        keys.key1 = std::move(disk_keys1);
        keys.key2 = std::move(disk_keys2);
        // FrameDataPdu wraps the payload in a share data header, so write only
        // the fixed fields + entries here (no header of our own).
        ByteWriter w;
        for (uint16_t v : keys.num_entries) w.u16le(v);
        for (uint16_t v : keys.total_entries) w.u16le(v);
        w.u8(keys.bit_mask);
        w.u8(0);    // pad2
        w.u16le(0);  // pad3
        for (size_t i = 0; i < keys.key1.size(); ++i) {
            w.u32le(keys.key1[i]);
            w.u32le(keys.key2[i]);
        }
        out.to_send.push_back(
            FrameDataPdu(ShareDataPduType::kPersistentKeyList, w.take()));
    }
    {
        ByteWriter w;
        w.u16le(0);                       // numberFonts
        w.u16le(0);                       // totalNumFonts
        w.u16le(FontListPdu::kListFlagsFirst | FontListPdu::kListFlagsLast);
        w.u16le(0x0032);                  // entrySize
        out.to_send.push_back(
            FrameDataPdu(ShareDataPduType::kFontList, w.take()));
    }

    // Refresh Rect ([MS-RDPBCGR] 2.2.11.2) is NOT sent here: it belongs after
    // the server's Font Map completes activation (see HandleSharePdu).

    confirm_sent_ = true;
    reactivated_ = true;
    // S2 -> S3: everything up to Font List has been emitted.
    state_.phase = SessionPhase::kFinalizing;
    return out;
}

SessionStep SessionSetupMachine::HandleSharePdu(const uint8_t* data,
                                                size_t size) {
    SessionStep out;

    ShareControlHeader ctrl;
    if (ShareControlHeader::parse(data, size, ctrl) != Status::Ok) {
        return Fail("malformed share control header");
    }

    switch (ctrl.type) {
        case SharePduType::kDeactivateAll: {
            // [MS-RDPBCGR] 1.3.1.3: a Deactivate All PDU means either the
            // connection will be dropped or a Deactivation-Reactivation
            // Sequence will re-run the Capability Exchange. Enter kDeactivated
            // and let OnPdu decide when the next Demand Active arrives; while
            // deactivated, other share PDUs are ignored.
            state_.phase = SessionPhase::kDeactivated;
            return out;
        }
        case SharePduType::kData:
            break;
        default:
            // Anything else at this stage is ignored (capabilities.md 12.2).
            return out;
    }

    ShareDataHeader hdr;
    if (ShareDataHeader::parse(data, size, hdr) != Status::Ok) {
        return Fail("malformed share data header");
    }    // totalLength is the authoritative PDU size ([MS-RDPBCGR] 2.2.8.1.1.1.2).
    // A decoration PDU that disagrees with the MCS payload is dropped, not
    // failed: malformed decorations must not end the session.
    if (hdr.control.total_length != size) return out;
    // [MS-RDPBCGR] 3.2.5.2: the compression usage information in the share data
    // header MUST be examined, and compressed data MUST be decompressed before it
    // is processed. The graphics path (client.cpp:218) and
    // SlowPathGraphicsUpdate::parse (output.cpp:277) already reject a layout
    // declared compressed; these branches parse their bodies directly, so without
    // the same guard they would record monitor geometry / logon identity / an
    // error code decoded from a compressed stream.
    if ((hdr.compressed_type & kPacketCompressed) != 0) return out;

    switch (hdr.pdu_type2) {
        case ShareDataPduType::kSynchronize:
        case ShareDataPduType::kControl:
            // Recorded implicitly; no state change (12.2).
            return out;
        case ShareDataPduType::kMonitorLayout: {
            // The optional Monitor Layout PDU (2.2.12.1) arrives after the
            // Demand Active PDU. It only records the session layout; it does not
            // change the phase or trigger any reply (capabilities.md 12.2).
            MonitorLayoutPdu layout;
            if (MonitorLayoutPdu::parse_body(data + ShareDataHeader::kSize,
                                             size - ShareDataHeader::kSize,
                                             layout) == Status::Ok &&
                MonitorLayoutRepresentable(layout.monitors)) {
                // A degenerate or unrepresentable union is ignored: truncating
                // it to the 16-bit surface would let monitor rectangles point
                // outside the virtual desktop.
                state_.monitors = layout.monitors;
                state_.has_monitor_layout = true;
            }
            return out;
        }
        case ShareDataPduType::kSaveSessionInfo: {
            // Logon identity and the auto-reconnect cookie ([MS-RDPBCGR]
            // 2.2.10.1.1). Recorded only; the phase does not change. A
            // malformed PDU is ignored so a decoration cannot end the session.
            SaveSessionInfo info;
            if (ParseSaveSessionInfo(data + ShareDataHeader::kSize,
                                     size - ShareDataHeader::kSize,
                                     info) == Status::Ok) {
                if (info.has_logon) {
                    state_.logon_info.has_logon = true;
                    state_.logon_info.session_id = info.session_id;
                    state_.logon_info.domain = info.domain;
                    state_.logon_info.user_name = info.user_name;
                }
                if (info.has_auto_reconnect_cookie) {
                    state_.logon_info.has_auto_reconnect_cookie = true;
                    state_.logon_info.auto_reconnect_version =
                        info.auto_reconnect_version;
                    state_.logon_info.auto_reconnect_logon_id =
                        info.auto_reconnect_logon_id;
                    state_.logon_info.auto_reconnect_random =
                        info.auto_reconnect_random;
                }
            }
            return out;
        }
        case ShareDataPduType::kSetErrorInfo: {
            // 2.2.5.1: share data header (18) + errorInfo (4) + errorInfoData,
            // and the Share Control Header pduSource field MUST be zero. A PDU
            // that carries a channel id instead is malformed: recording it as the
            // session's disconnect reason would report a value the server never
            // actually sent as an error code.
            if (hdr.control.pdu_source != 0 || size < ShareDataHeader::kSize + 4) {
                return out;
            }
            const uint8_t* p = data + ShareDataHeader::kSize;
            state_.error_info = static_cast<uint32_t>(p[0]) |
                                (static_cast<uint32_t>(p[1]) << 8) |
                                (static_cast<uint32_t>(p[2]) << 16) |
                                (static_cast<uint32_t>(p[3]) << 24);
            state_.has_error_info = true;
            return out;  // does not change the state
        }
        case ShareDataPduType::kFontMap:
            // The Font Map PDU is the last PDU of the connection sequence.
            if (state_.phase == SessionPhase::kFinalizing) {
                state_.phase = SessionPhase::kActive;
                out.active = true;
                // Refresh Rect ([MS-RDPBCGR] 2.2.11.2), mirroring mstsc: the
                // client asks the server to send the desktop for the full
                // Demand-Active rectangle as soon as activation completes.
                // Without it a server that suppressed output for an idle
                // console never repaints and the client shows a black desktop.
                RefreshRectPdu refresh;
                RefreshRectPdu::Rect full;
                full.right = static_cast<uint16_t>(state_.desktop_width == 0
                                                       ? 0
                                                       : state_.desktop_width -
                                                             1);
                full.bottom = static_cast<uint16_t>(state_.desktop_height == 0
                                                        ? 0
                                                        : state_.desktop_height -
                                                              1);
                refresh.rectangles.push_back(full);
                out.to_send.push_back(FrameDataPdu(ShareDataPduType::kRefreshRect,
                                                   refresh.encode()));
            }
            return out;
        case ShareDataPduType::kSuppressOutput: {
            // [MS-RDPBCGR] 2.2.11.3.1: the client gates the server's desktop
            // output. With allowDisplayUpdates=1 the PDU names the desktop
            // rectangle and the client answers with a Refresh Rect for it,
            // mirroring mstsc. allowDisplayUpdates=0 keeps the output
            // suppressed and needs no reply. A malformed body is ignored: the
            // session continues.
            SuppressOutputPdu sup;
            if (SuppressOutputPdu::parse(data + ShareDataHeader::kSize,
                                         size - ShareDataHeader::kSize,
                                         sup) != Status::Ok) {
                return out;
            }
            if (sup.allow_display_updates) {
                RefreshRectPdu refresh;
                if (sup.rectangles.empty()) {
                    RefreshRectPdu::Rect full;
                    full.right = static_cast<uint16_t>(
                        state_.desktop_width == 0 ? 0 : state_.desktop_width - 1);
                    full.bottom = static_cast<uint16_t>(
                        state_.desktop_height == 0 ? 0
                                                   : state_.desktop_height - 1);
                    refresh.rectangles.push_back(full);
                } else {
                    refresh.rectangles = sup.rectangles;
                }
                out.to_send.push_back(
                    FrameDataPdu(ShareDataPduType::kRefreshRect,
                                 refresh.encode()));
            }
            return out;
        }
        default:
            // Graphics / input PDUs before Font Map, or anything unlisted: the
            // state machine only reacts to the PDUs above (12.2).
            return out;
    }
}

}  // namespace rtsc::proto






