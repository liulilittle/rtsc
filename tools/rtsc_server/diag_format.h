// Per-session diagnostic formatting for the RTSC server. Kept in its own
// translation unit (like tools/rtsc_gui/diag_format.cpp) so a test target can
// link it without pulling in the host's main().
#ifndef RTSC_SERVER_DIAG_FORMAT_H_
#define RTSC_SERVER_DIAG_FORMAT_H_

#include <string>

#include "rtsc/server/session_diag.h"

namespace rtsc::server::diag {

std::string FormatSessionDiagLine(const SessionDiagSample& s);

}  // namespace rtsc::server::diag

#endif  // RTSC_SERVER_DIAG_FORMAT_H_
