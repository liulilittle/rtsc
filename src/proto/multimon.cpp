// Multi-monitor support: TS_MONITOR_DEF, Client Monitor Data and the Monitor
// Layout PDU. See multimon.h and [MS-RDPBCGR] 2.2.1.3.6 / 2.2.12.1.

#include "rtsc/proto/multimon.h"

#include "rtsc/proto/bitmap.h"
#include "rtsc/proto/finalization.h"

namespace rtsc::proto {

void MonitorDef::write(ByteWriter& w) const {
    w.u32le(static_cast<uint32_t>(left));
    w.u32le(static_cast<uint32_t>(top));
    w.u32le(static_cast<uint32_t>(right));
    w.u32le(static_cast<uint32_t>(bottom));
    w.u32le(flags);
}

bool MonitorDef::read(ByteReader& r) {
    uint32_t l = 0, t = 0, rr = 0, b = 0;
    if (!r.u32le(l) || !r.u32le(t) || !r.u32le(rr) || !r.u32le(b)) return false;
    if (!r.u32le(flags)) return false;
    left = static_cast<int32_t>(l);
    top = static_cast<int32_t>(t);
    right = static_cast<int32_t>(rr);
    bottom = static_cast<int32_t>(b);
    return true;
}

bool MonitorLayoutRepresentable(const std::vector<MonitorDef>& monitors) {
    if (monitors.empty() || monitors.size() > MonitorDef::kMaxMonitors) {
        return false;
    }
    int64_t min_l = 0, min_t = 0, max_r = 0, max_b = 0;
    bool first = true;
    for (const MonitorDef& m : monitors) {
        const int64_t l = m.left;
        const int64_t t = m.top;
        const int64_t r = m.right;
        const int64_t b = m.bottom;
        if (r < l || b < t) return false;
        if (first) {
            min_l = l;
            min_t = t;
            max_r = r;
            max_b = b;
            first = false;
        } else {
            if (l < min_l) min_l = l;
            if (t < min_t) min_t = t;
            if (r > max_r) max_r = r;
            if (b > max_b) max_b = b;
        }
    }
    const int64_t width = max_r - min_l + 1;
    const int64_t height = max_b - min_t + 1;
    if (width <= 0 || width > 65535 || height <= 0 || height > 65535) {
        return false;
    }
    // The union has to be allocatable, not merely expressible in 16 bits: the
    // virtual desktop surface is bounded by the same pixel budget the pipeline
    // enforces, and a layout this predicate accepts but the pipeline drops
    // would leave the window sized for a desktop that is never created.
    return static_cast<uint64_t>(width) * static_cast<uint64_t>(height) <=\
           kMaxBitmapPixels;
}

std::vector<uint8_t> ClientMonitorData::encode() const {
    ByteWriter body;
    body.u32le(flags);
    body.u32le(static_cast<uint32_t>(monitors.size()));
    for (const auto& m : monitors) m.write(body);
    ByteWriter out;
    GccUserData::write_block(out, kBlock, body.data());
    return out.take();
}

Status ClientMonitorData::parse(const uint8_t* data, size_t size,
                                ClientMonitorData& out) {
    out = ClientMonitorData{};
    if (data == nullptr || size < GccUserDataHeader::kSize) {
        return Status::NeedMoreData;
    }
    ByteReader hr(data, size);
    uint16_t type = 0, len = 0;
    if (!hr.u16le(type) || !hr.u16le(len)) return Status::NeedMoreData;
    if (type != kBlock) return Status::InvalidType;
    if (len < GccUserDataHeader::kSize || static_cast<size_t>(len) > size) {
        return Status::InvalidLength;
    }
    const uint8_t* p = data + GccUserDataHeader::kSize;
    const size_t payload = static_cast<size_t>(len) - GccUserDataHeader::kSize;
    ByteReader r(p, payload);
    if (!r.u32le(out.flags)) return Status::InvalidLength;
    uint32_t count = 0;
    if (!r.u32le(count)) return Status::InvalidLength;
    if (count > MonitorDef::kMaxMonitors) return Status::InvalidLength;
    out.monitors.clear();
    out.monitors.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        MonitorDef m;
        if (!m.read(r)) return Status::InvalidLength;
        out.monitors.push_back(m);
    }
    return Status::Ok;
}

std::vector<uint8_t> MonitorLayoutPdu::encode_body() const {
    ByteWriter w;
    w.u32le(static_cast<uint32_t>(monitors.size()));
    for (const auto& m : monitors) m.write(w);
    return w.take();
}

Status MonitorLayoutPdu::parse_body(const uint8_t* data, size_t size,
                                    MonitorLayoutPdu& out) {
    out = MonitorLayoutPdu{};
    ByteReader r(data, size);
    uint32_t count = 0;
    if (!r.u32le(count)) return Status::NeedMoreData;
    if (count > MonitorDef::kMaxMonitors) return Status::InvalidLength;
    out.monitor_count = count;
    out.monitors.clear();
    out.monitors.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        MonitorDef m;
        if (!m.read(r)) return Status::InvalidLength;
        out.monitors.push_back(m);
    }
    // A trailing byte is a malformed layout: monitorCount must describe the
    // whole body, so the array cannot be silently truncated.
    if (r.remaining() != 0) return Status::InvalidLength;
    return Status::Ok;
}

std::vector<uint8_t> MonitorLayoutPdu::encode(uint16_t pdu_source,
                                             uint32_t share_id,
                                             uint8_t stream_id) const {
    return BuildSlowPathDataPdu(pdu_source, share_id, stream_id, kPduType2,
                                encode_body());
}

Status MonitorLayoutPdu::parse(const uint8_t* data, size_t size,
                               MonitorLayoutPdu& out) {
    out = MonitorLayoutPdu{};
    ShareDataHeader hdr;
    const Status s = ShareDataHeader::parse(data, size, hdr);
    if (s != Status::Ok) return s;
    if (hdr.pdu_type2 != kPduType2) return Status::InvalidType;
    // totalLength is the authoritative PDU size ([MS-RDPBCGR] 2.2.12.1).
    if (hdr.control.total_length != size) return Status::InvalidLength;
    if (size < ShareDataHeader::kSize) return Status::NeedMoreData;
    return parse_body(data + ShareDataHeader::kSize,
                      size - ShareDataHeader::kSize, out);
}

}  // namespace rtsc::proto
