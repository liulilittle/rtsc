// Connection dialog model. See the header.

#include "connect_dialog_model.h"

namespace rtsc::gui {

int DialogContentBottom(DialogTab tab) {
    // These mirror the FieldBox rows in connect_dialog_win32.cpp:
    //  * passwordless: host/port (y 216 h 30) -> account (y 254 h 30) -> two
    //    hint lines (y 296 / y 318, h 20 each); the second hint ends at 338.
    //  * password: host/port -> domain/account -> password -> width/height/
    //    colour (y 330 h 30) -> tls/clipboard/audio (y 368 h 22) -> microphone/
    //    camera (y 394 h 22); the last row ends at 416.
    if (tab == DialogTab::kPassword) return 420 + 22;
    return 318 + 20;
}

DialogLayout ComputeDialogLayout(DialogTab tab) {
    DialogLayout layout;
    layout.button_top = DialogContentBottom(tab) + kDialogActionGap;
    layout.client_height = layout.button_top + kDialogActionHeight +
                           kDialogBottomMargin;
    return layout;
}

DialogLayout DialogLayoutWithError(DialogTab tab) {
    DialogLayout layout;
    layout.button_top = DialogContentBottom(tab) + kDialogErrorGap +
                        kDialogErrorStripHeight + kDialogActionGap;
    layout.client_height = layout.button_top + kDialogActionHeight +
                           kDialogBottomMargin;
    return layout;
}
namespace {

bool HostHasForbiddenByte(const std::string& host) {
    for (char c : host) {
        if (c == '\r' || c == '\n' || c == '\0' || c == ' ') return true;
    }
    return false;
}

// Strict decimal parse: digits only, no sign, no whitespace, at most 5 digits.
bool ParseUnsigned(const std::string& text, uint32_t& out) {
    if (text.empty() || text.size() > 5) return false;
    uint32_t value = 0;
    for (char c : text) {
        if (c < '0' || c > '9') return false;
        value = value * 10 + static_cast<uint32_t>(c - '0');
    }
    out = value;
    return true;
}

bool ValidateDimension(const std::string& text, const char* label,
                       std::string& error) {
    if (text.empty()) return true;
    uint32_t value = 0;
    if (!ParseUnsigned(text, value) || value < 200 || value > 8192) {
        error = std::string(label) + "需在 200–8192 之间";
        return false;
    }
    return true;
}

bool ValidateColorDepth(const std::string& text, std::string& error) {
    if (text.empty()) return true;
    uint32_t value = 0;
    if (!ParseUnsigned(text, value)) {
        error = "色深不支持";
        return false;
    }
    switch (value) {
        case 4:
        case 8:
        case 15:
        case 16:
        case 24:
        case 32:
            return true;
        default:
            error = "色深不支持";
            return false;
    }
}

}  // namespace

const char* DialogTabId(DialogTab tab) {
    return tab == DialogTab::kPassword ? "password" : "passwordless";
}

DialogTab DialogTabFromId(const std::string& id, DialogTab fallback) {
    if (id == "passwordless") return DialogTab::kPasswordless;
    if (id == "password") return DialogTab::kPassword;
    // "mode" and "tab" share the id set; "免密"/"密码" appear in the tab
    // titles, so the debug channel may also send the Chinese spelling.
    if (id == "免密远控" || id == "免密") return DialogTab::kPasswordless;
    if (id == "密码校验" || id == "密码") return DialogTab::kPassword;
    return fallback;
}

DialogTab InitialDialogTab(const ConnectionRequest& initial) {
    const bool have_target = !initial.host.empty();
    const bool have_login = !initial.user.empty() && !initial.password.empty();
    return have_target && have_login ? DialogTab::kPassword
                                     : DialogTab::kPasswordless;
}

DialogValidation ValidateDialogDraft(const DialogDraft& draft, DialogTab tab) {
    DialogValidation result;
    if (draft.host.empty()) {
        result.error = "请输入主机地址";
        return result;
    }
    if (HostHasForbiddenByte(draft.host)) {
        result.error = "主机地址含非法字符";
        return result;
    }
    if (!draft.port.empty()) {
        uint32_t port = 0;
        if (!ParseUnsigned(draft.port, port) || port < 1 || port > 65535) {
            result.error = "端口需在 1–65535 之间";
            return result;
        }
        result.port = static_cast<uint16_t>(port);
    }
    if (tab == DialogTab::kPassword) {
        if (draft.user.empty()) {
            result.error = "请输入账号";
            return result;
        }
        if (draft.password.empty()) {
            result.error = "请输入密码";
            return result;
        }
    }
    if (!ValidateDimension(draft.width, "宽度", result.error)) return result;
    if (!ValidateDimension(draft.height, "高度", result.error)) return result;
    // Width and height only take effect as a pair (DialogDraftToRequest skips
    // the override when either is empty), so a lone value would be silently
    // dropped after the dialog closed. Reject it here and say so.
    if (draft.width.empty() != draft.height.empty()) {
        result.error = "宽度和高度需同时填写（或都留空）";
        return result;
    }
    if (!ValidateColorDepth(draft.color, result.error)) return result;
    result.ok = true;
    return result;
}

std::string JsonExtractString(const std::string& body, const char* name) {
    // Locate the unescaped member key ""name"" at a value boundary (after
    // '{' or ','), so a sibling member such as "value2" does not shadow
    // "value".
    const std::string key = std::string("\"") + name + "\"";
    size_t pos = 0;
    for (;;) {
        pos = body.find(key, pos);
        if (pos == std::string::npos) return std::string();
        // A key only counts at a value boundary. Whitespace between the
        // boundary token and the key is legal JSON and the debug client
        // pretty-prints, so skip it before testing '{' / ','.
        size_t prev = pos;
        while (prev > 0 && (body[prev - 1] == ' ' || body[prev - 1] == '\t' ||
                            body[prev - 1] == '\r' || body[prev - 1] == '\n')) {
            --prev;
        }
        const bool at_boundary =
            prev == 0 || body[prev - 1] == '{' || body[prev - 1] == ',';
        if (at_boundary) break;
        pos += key.size();
    }
    size_t i = pos + key.size();
    while (i < body.size() && (body[i] == ' ' || body[i] == '\t')) ++i;
    if (i >= body.size() || body[i] != ':') return std::string();
    ++i;
    while (i < body.size() && (body[i] == ' ' || body[i] == '\t')) ++i;
    if (i >= body.size() || body[i] != '"') return std::string();
    ++i;  // opening quote

    std::string out;
    while (i < body.size()) {
        const char c = body[i];
        if (c == '"') return out;  // unescaped closing quote
        if (c == '\\') {
            ++i;
            if (i < body.size()) {
                const char e = body[i];
                switch (e) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'u': {
                        // \uXXXX -> one UTF-8 code point. Kept explicit so a
                        // JSON-escaped Chinese value survives the round trip.
                        if (i + 4 < body.size()) {
                            unsigned cp = 0;
                            bool ok = true;
                            for (int k = 1; k <= 4; ++k) {
                                const char h = body[i + k];
                                unsigned nib = 0;
                                if (h >= '0' && h <= '9') nib = static_cast<unsigned>(h - '0');
                                else if (h >= 'a' && h <= 'f') nib = 10u + static_cast<unsigned>(h - 'a');
                                else if (h >= 'A' && h <= 'F') nib = 10u + static_cast<unsigned>(h - 'A');
                                else { ok = false; break; }
                                cp = (cp << 4) | nib;
                            }
                            if (ok) {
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
                                i += 4;
                                break;
                            }
                        }
                        // Malformed \u: keep it verbatim.
                        out.push_back('\\');
                        out.push_back('u');
                        break;
                    }
                    default:
                        // Unknown escape: keep the backslash and the character
                        // so no data is silently dropped.
                        out.push_back('\\');
                        out.push_back(e);
                        break;
                }
                ++i;
            }
            continue;
        }
        out.push_back(c);
        ++i;
    }
    // Unterminated quoted value: the member is malformed, not readable.
    // Match the legacy ExtractString (absent member -> empty) so a truncated
    // debug body is reported as missing rather than partially filled in.
    return std::string();
}

ConnectionRequest DialogDraftToRequest(const DialogDraft& draft,
                                       DialogTab tab) {
    ConnectionRequest req;
    req.host = draft.host;
    const uint32_t parsed_port =
        draft.port.empty() ? 3389 : static_cast<uint32_t>(
                                        ValidateDialogDraft(draft, tab).port);
    req.port = static_cast<uint16_t>(parsed_port == 0 ? 3389 : parsed_port);
    // Shared fields: the account is meaningful on both tabs (a passwordless
    // flow may still name the account the peer should log in to).
    req.user = draft.user;
    if (tab == DialogTab::kPassword) {
        req.domain = draft.domain;
        req.password = draft.password;
        req.tls_insecure = draft.tls_insecure;
        req.clipboard = draft.clipboard;
        req.audio = draft.audio;
        req.microphone = draft.microphone;
        req.camera = draft.camera;
        req.drives = draft.drives;
        req.com_ports = draft.com_ports;
        req.printers = draft.printers;
        req.usb = draft.usb;
        req.usb_spec = draft.usb_spec;
        if (!draft.width.empty() && !draft.height.empty()) {
            uint32_t value = 0;
            if (ParseUnsigned(draft.width, value)) {
                req.width = static_cast<uint16_t>(value);
            }
            if (ParseUnsigned(draft.height, value)) {
                req.height = static_cast<uint16_t>(value);
            }
        }
        uint32_t color = 0;
        if (ParseUnsigned(draft.color, color)) {
            req.color_bpp = static_cast<int>(color);
        }
    }
    return req;
}

DialogModel::DialogModel() = default;

DialogModel::DialogModel(const ConnectionRequest& initial) { Seed(initial); }

void DialogModel::Seed(const ConnectionRequest& initial) {
    draft_ = DialogDraft{};
    draft_.host = initial.host;
    draft_.port = std::to_string(initial.port);
    draft_.domain = initial.domain;
    draft_.user = initial.user;
    draft_.password = initial.password;
    draft_.width = initial.width != 0 ? std::to_string(initial.width) : "";
    draft_.height = initial.height != 0 ? std::to_string(initial.height) : "";
    draft_.color = initial.color_bpp != 32
                       ? std::to_string(initial.color_bpp)
                       : std::string();
    draft_.tls_insecure = initial.tls_insecure;
    draft_.clipboard = initial.clipboard;
    draft_.audio = initial.audio;
    draft_.microphone = initial.microphone;
    draft_.camera = initial.camera;
    draft_.drives = initial.drives;
    draft_.com_ports = initial.com_ports;
    draft_.printers = initial.printers;
    tab_ = InitialDialogTab(initial);
    state_ = DialogState::kOpen;
    error_.clear();
}

void DialogModel::SetTab(DialogTab tab) {
    if (tab_ == tab) return;
    tab_ = tab;
    // Switching tabs never reopens a terminal state; a pending error stops
    // applying to the newly shown field set.
    if (state_ == DialogState::kInvalid) {
        state_ = DialogState::kOpen;
        error_.clear();
    }
}

std::string DialogModel::Field(const std::string& name) const {
    if (name == "host") return draft_.host;
    if (name == "port") return draft_.port;
    if (name == "domain") return draft_.domain;
    if (name == "user") return draft_.user;
    if (name == "password") return draft_.password;
    if (name == "width") return draft_.width;
    if (name == "height") return draft_.height;
    if (name == "color" || name == "bpp") return draft_.color;
    if (name == "tls") return draft_.tls_insecure ? "true" : "false";
    if (name == "clipboard") return std::to_string(draft_.clipboard);
    if (name == "audio") return std::to_string(draft_.audio);
    if (name == "microphone") return std::to_string(draft_.microphone);
    if (name == "camera") return std::to_string(draft_.camera);
    if (name == "drives") return std::to_string(draft_.drives);
    if (name == "com" || name == "com_ports")
        return std::to_string(draft_.com_ports);
    if (name == "printers") return std::to_string(draft_.printers);
    if (name == "usb") return std::to_string(draft_.usb);
    if (name == "usb_spec" || name == "usb_devices") return draft_.usb_spec;
    if (name == "tab") return DialogTabId(tab_);
    if (name == "mode") return DialogTabId(tab_);
    return std::string();
}

bool DialogModel::SetField(const std::string& name, const std::string& value) {
    bool known = true;
    if (name == "host") {
        draft_.host = value;
    } else if (name == "port") {
        draft_.port = value;
    } else if (name == "domain") {
        draft_.domain = value;
    } else if (name == "user") {
        draft_.user = value;
    } else if (name == "password") {
        draft_.password = value;
    } else if (name == "width") {
        draft_.width = value;
    } else if (name == "height") {
        draft_.height = value;
    } else if (name == "color" || name == "bpp") {
        draft_.color = value;
    } else if (name == "tls") {
        draft_.tls_insecure = value == "true" || value == "1";
    } else if (name == "clipboard") {
        if (value == "1") {
            draft_.clipboard = 1;
        } else if (value == "0") {
            draft_.clipboard = 2;
        } else {
            draft_.clipboard = 0;
        }
    } else if (name == "audio") {
        if (value == "1") {
            draft_.audio = 1;
        } else if (value == "0") {
            draft_.audio = 2;
        } else {
            draft_.audio = 0;
        }
    } else if (name == "drives" || name == "com" ||
               name == "com_ports" || name == "printers" || name == "usb") {
        const int code = value == "1" ? 1 : (value == "0" ? 2 : 0);
        if (name == "drives") {
            draft_.drives = code;
        } else if (name == "printers") {
            draft_.printers = code;
        } else if (name == "usb") {
            draft_.usb = code;
            if (code != 1) draft_.usb_spec.clear();
        } else {
            draft_.com_ports = code;
        }
    } else if (name == "usb_spec" || name == "usb_devices") {
        // usb_devices is the GUI picker's alias for the same whitelist CSV:
        // setting it also turns USB on so a picked list is never silent.
        if (draft_.usb != 2) {
            draft_.usb_spec = value;
            if (!value.empty()) draft_.usb = 1;
        }
    } else if (name == "microphone" || name == "camera") {
        const int code =
            value == "1" ? 1 : (value == "0" ? 2 : 0);
        if (name == "microphone") {
            draft_.microphone = code;
        } else {
            draft_.camera = code;
        }
    } else if (name == "tab" || name == "mode") {
        SetTab(DialogTabFromId(value, tab_));
    } else {
        known = false;
    }
    if (known && state_ == DialogState::kInvalid) {
        state_ = DialogState::kOpen;
        error_.clear();
    }
    return known;
}

bool DialogModel::BeginConnect() {
    if (state_ == DialogState::kConnecting ||
        state_ == DialogState::kConnected ||
        state_ == DialogState::kCancelled) {
        return false;
    }
    const DialogValidation result = ValidateDialogDraft(draft_, tab_);
    if (!result.ok) {
        state_ = DialogState::kInvalid;
        error_ = result.error;
        return false;
    }
    error_.clear();
    state_ = DialogState::kConnecting;
    return true;
}

void DialogModel::OnConnectFailed(const std::string& error) {
    state_ = DialogState::kFailed;
    error_ = error;
}

void DialogModel::OnConnected() { state_ = DialogState::kConnected; }

void DialogModel::OnCancel() {
    if (state_ == DialogState::kConnected) return;
    state_ = DialogState::kCancelled;
}

ConnectionRequest DialogModel::BuildRequest() const {
    return DialogDraftToRequest(draft_, tab_);
}

}  // namespace rtsc::gui
