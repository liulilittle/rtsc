// Surface Commands ([MS-RDPBCGR] 2.2.9.2), carried by the fast-path SURFCMDS
// update (code 4).
//
// A surface command is a 4-byte header (cmdType + cmdLength, where cmdLength
// includes the header) followed by cmdData. One update may carry several
// commands back to back. This module covers the framing; the Set Surface Bits
// payload (which wraps an Extended Bitmap Data structure) is left opaque for a
// later codec layer.

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "rtsc/proto/byte_order.h"

namespace rtsc::proto {

// TS_SURFCMD.cmdType ([MS-RDPBCGR] 2.2.9.2.1). The structure is
// cmdType(2) + cmdData(variable); there is NO cmdLength field.
// Only 0x0001/0x0004/0x0006 are assigned; 0x0002/0x0003 are unassigned holes.
enum SurfaceCommandType : uint16_t {
    kSetSurfaceBits = 0x0001,
    kFrameMarker = 0x0004,
    kStreamSurfaceBits = 0x0006,
};

// One TS_SURFCMD. `data` is the command's TS_BITMAP_DATA_EX for Set/Stream
// Surface Bits, or frameAction+frameId for Frame Marker.
struct SurfaceCommand {
    uint16_t cmd_type = 0;
    // Destination origin of Set/Stream Surface Bits, as primary-monitor-
    // relative virtual-desktop coordinates ([MS-RDPBCGR] 2.2.9.2.1). Zero for
    // commands that carry no rectangle.
    int16_t dest_left = 0;
    int16_t dest_top = 0;
    std::vector<uint8_t> data;
};

// TS_SURFCMD_FRAMEACTION ([MS-RDPBCGR] 2.2.9.2.3). A Frame Marker carries
// frameAction(2) + frameId(4). Exactly two actions are assigned: 0x0000 opens a
// logical frame and 0x0001 closes it. There is no FIRST/LAST: 0x0002 and 0x0003
// are unassigned surface-command holes (see SurfaceCommandType above) and
// 0x0004 is the Frame Marker command type, not an action. Honouring any of them
// would open or close a frame on a value no server sends.
enum SurfaceFrameAction : uint16_t {
    kFrameActionBegin = 0x0000,
    kFrameActionEnd = 0x0001,
};

// Parses a sequence of TS_SURFCMD structures ([MS-RDPBCGR] 2.2.9.2).
//
// Each command is `cmdType(2) + cmdData(variable)`; the length of cmdData is
// implied by the command type, so a truncated or oversized command is rejected
// rather than guessed:
//   - Set Surface Bits (0x0001) / Stream Surface Bits (0x0006):
//     destLeft(2) + destTop(2) + destRight(2) + destBottom(2) +
//     TS_BITMAP_DATA_EX (bpp, flags, reserved, codecID, width, height,
//     bitmapDataLength, optional exBitmapDataHeader, bitmapData).
//   - Frame Marker (0x0004): frameAction(2) + frameId(4).
//   - 0x0002/0x0003 (unassigned) and any other type are rejected.
// Returns InvalidLength when a command is truncated or the whole buffer is
// consumed by a command that declares more data than remains.
Status ParseSurfaceCommands(const uint8_t* data, size_t size,
                            std::vector<SurfaceCommand>& out);

}  // namespace rtsc::proto
