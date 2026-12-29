#include "e2e_protocol.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstring>
#include <limits>
#include <system_error>

namespace tps::e2e {
namespace {

constexpr int kVkShift = 0x10;
constexpr int kVkControl = 0x11;
constexpr int kVkMenu = 0x12;
constexpr int kVkLShift = 0xA0;
constexpr int kVkRShift = 0xA1;
constexpr int kVkLControl = 0xA2;
constexpr int kVkRControl = 0xA3;
constexpr int kVkLMenu = 0xA4;
constexpr int kVkRMenu = 0xA5;

constexpr int kVkLButton = 0x01;
constexpr int kVkRButton = 0x02;
constexpr int kVkMButton = 0x04;

char LowerAscii(char c)
{
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

std::string LowerAsciiString(const std::string& text)
{
    std::string lowered = text;
    for (char& c : lowered) {
        c = LowerAscii(c);
    }
    return lowered;
}

bool IsSpaceChar(char c)
{
    switch (c) {
    case ' ':
    case '\t':
    case '\r':
    case '\n':
    case '\v':
    case '\f':
        return true;
    default:
        return false;
    }
}

bool ParseFiniteDouble(const std::string& token, double& out)
{
    if (token.empty()) return false;
    const char* first = token.data();
    const char* last = first + token.size();
    double value = 0.0;
    const auto result = std::from_chars(first, last, value, std::chars_format::general);
    if (result.ec != std::errc() || result.ptr != last || !std::isfinite(value)) {
        return false;
    }
    out = value;
    return true;
}

bool ParseSignedInteger(const std::string& token, long long& out)
{
    if (token.empty()) return false;
    const char* first = token.data();
    const char* last = first + token.size();
    if (*first == '+') {
        ++first;
        if (first == last || *first == '-' || *first == '+') return false;
    }
    long long value = 0;
    const auto result = std::from_chars(first, last, value, 10);
    if (result.ec != std::errc() || result.ptr != last) {
        return false;
    }
    out = value;
    return true;
}

template <typename T>
T ClampInteger(long long value, long long low, long long high)
{
    if (value < low) return static_cast<T>(low);
    if (value > high) return static_cast<T>(high);
    return static_cast<T>(value);
}

enum class VkStatus { Ok, Invalid, OutOfRange };

VkStatus ParseVirtualKey(const std::string& token, int& out)
{
    if (token.empty()) return VkStatus::Invalid;
    bool hex = false;
    size_t pos = 0;
    if (token.size() > 2 && token[0] == '0' && (token[1] == 'x' || token[1] == 'X')) {
        hex = true;
        pos = 2;
        if (pos == token.size()) return VkStatus::Invalid;
    }
    unsigned long long value = 0;
    for (; pos < token.size(); ++pos) {
        const char c = token[pos];
        unsigned digit = 0;
        if (c >= '0' && c <= '9') {
            digit = static_cast<unsigned>(c - '0');
        } else if (hex && c >= 'a' && c <= 'f') {
            digit = static_cast<unsigned>(c - 'a' + 10);
        } else if (hex && c >= 'A' && c <= 'F') {
            digit = static_cast<unsigned>(c - 'A' + 10);
        } else {
            return VkStatus::Invalid;
        }
        value = value * (hex ? 16ull : 10ull) + digit;
        if (value > 0xFFFFull) return VkStatus::OutOfRange;
    }
    if (value < 1ull || value > 254ull) return VkStatus::OutOfRange;
    out = static_cast<int>(value);
    return VkStatus::Ok;
}

bool ParseButton(const std::string& token, bool allowMiddle, MouseBtn& out)
{
    const std::string lowered = LowerAsciiString(token);
    if (lowered == "left") {
        out = MouseBtn::Left;
        return true;
    }
    if (lowered == "right") {
        out = MouseBtn::Right;
        return true;
    }
    if (allowMiddle && lowered == "middle") {
        out = MouseBtn::Middle;
        return true;
    }
    return false;
}

double Clamp01(double value)
{
    if (!(value > 0.0)) return 0.0; // NaN and all non-positive values.
    if (value > 1.0) return 1.0;
    return value;
}

bool IsSafeShotFilename(const std::string& name)
{
    if (name.empty() || name.size() > 128) return false;
    if (name == "." || name.find("..") != std::string::npos) return false;
    if (name.back() == '.') return false;
    if (name.size() < 5) return false;
    const size_t n = name.size();
    if (name[n - 4] != '.' || LowerAscii(name[n - 3]) != 'b' || LowerAscii(name[n - 2]) != 'm' ||
        LowerAscii(name[n - 1]) != 'p') {
        return false;
    }
    for (const char raw : name) {
        const unsigned char c = static_cast<unsigned char>(raw);
        const bool allowed = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                             c == '.' || c == '_' || c == '-';
        if (!allowed) return false;
    }
    std::string base;
    for (const char raw : name) {
        if (raw == '.') break;
        base.push_back(LowerAscii(raw));
    }
    if (base.empty()) return false;
    static const char* const kReserved[] = {"con", "prn", "aux", "nul", "com1", "com2", "com3", "com4",
                                           "com5", "com6", "com7", "com8", "com9", "lpt1", "lpt2", "lpt3",
                                           "lpt4", "lpt5", "lpt6", "lpt7", "lpt8", "lpt9"};
    for (const char* reserved : kReserved) {
        if (base == reserved) return false;
    }
    return true;
}

} // namespace

bool ParseCommandLine(const std::string& line, ParsedCommand& out, std::string& err)
{
    out = ParsedCommand{};
    err.clear();

    const auto fail = [&](const std::string& message) -> bool {
        out = ParsedCommand{};
        err = message;
        return false;
    };

    size_t begin = 0;
    size_t end = line.size();
    while (begin < end && IsSpaceChar(line[begin])) ++begin;
    while (end > begin && IsSpaceChar(line[end - 1])) --end;
    if (begin == end) {
        return true;
    }

    std::vector<std::string> tokens;
    size_t pos = begin;
    while (pos < end) {
        while (pos < end && IsSpaceChar(line[pos])) ++pos;
        if (pos >= end) break;
        const size_t start = pos;
        while (pos < end && !IsSpaceChar(line[pos])) ++pos;
        tokens.push_back(line.substr(start, pos - start));
    }
    if (tokens.empty()) {
        return true;
    }

    const std::string verb = LowerAsciiString(tokens[0]);

    const auto parseCoord = [&](size_t index, double& value, const char* name) -> bool {
        if (!ParseFiniteDouble(tokens[index], value)) {
            err = verb + ": invalid number for " + name + ": '" + tokens[index] + "'";
            out = ParsedCommand{};
            return false;
        }
        value = Clamp01(value);
        return true;
    };

    if (verb == "ping" || verb == "state" || verb == "quit") {
        if (tokens.size() != 1) {
            return fail(verb + " takes no arguments");
        }
        if (verb == "ping") {
            out.kind = CmdKind::Ping;
        } else if (verb == "state") {
            out.kind = CmdKind::State;
        } else {
            out.kind = CmdKind::Quit;
        }
        return true;
    }

    if (verb == "move") {
        if (tokens.size() != 3) {
            return fail("usage: move <nx> <ny>");
        }
        if (!parseCoord(1, out.x1, "nx") || !parseCoord(2, out.y1, "ny")) return false;
        out.kind = CmdKind::Move;
        return true;
    }

    if (verb == "click") {
        if (tokens.size() != 3 && tokens.size() != 4) {
            return fail("usage: click <nx> <ny> [left|right|middle]");
        }
        if (!parseCoord(1, out.x1, "nx") || !parseCoord(2, out.y1, "ny")) return false;
        if (tokens.size() == 4 && !ParseButton(tokens[3], true, out.button)) {
            return fail("click: invalid button '" + tokens[3] + "' (expected left, right or middle)");
        }
        out.kind = CmdKind::Click;
        return true;
    }

    if (verb == "drag") {
        if (tokens.size() < 5 || tokens.size() > 7) {
            return fail("usage: drag <nx1> <ny1> <nx2> <ny2> [steps] [left|right]");
        }
        if (!parseCoord(1, out.x1, "nx1") || !parseCoord(2, out.y1, "ny1") ||
            !parseCoord(3, out.x2, "nx2") || !parseCoord(4, out.y2, "ny2")) {
            return false;
        }
        bool haveSteps = false;
        bool haveButton = false;
        for (size_t i = 5; i < tokens.size(); ++i) {
            MouseBtn button = MouseBtn::Left;
            if (!haveButton && ParseButton(tokens[i], false, button)) {
                out.button = button;
                haveButton = true;
                continue;
            }
            if (!haveSteps && !haveButton) {
                long long rawSteps = 0;
                if (ParseSignedInteger(tokens[i], rawSteps)) {
                    out.steps = ClampInteger<int>(rawSteps, 1, 120);
                    haveSteps = true;
                    continue;
                }
            }
            return fail("drag: invalid optional argument '" + tokens[i] + "' (expected [steps 1..120] [left|right])");
        }
        out.kind = CmdKind::Drag;
        return true;
    }

    if (verb == "wheel") {
        if (tokens.size() != 4) {
            return fail("usage: wheel <nx> <ny> <notches>");
        }
        if (!parseCoord(1, out.x1, "nx") || !parseCoord(2, out.y1, "ny")) return false;
        long long rawNotches = 0;
        if (!ParseSignedInteger(tokens[3], rawNotches)) {
            return fail("wheel: invalid integer notches '" + tokens[3] + "'");
        }
        out.notches = ClampInteger<int>(rawNotches, -100, 100);
        out.kind = CmdKind::Wheel;
        return true;
    }

    if (verb == "key") {
        if (tokens.size() != 2) {
            return fail("usage: key <vk>");
        }
        const VkStatus status = ParseVirtualKey(tokens[1], out.vk);
        if (status == VkStatus::Invalid) {
            return fail("key: invalid virtual key '" + tokens[1] + "'");
        }
        if (status == VkStatus::OutOfRange) {
            return fail("key: virtual key out of range 1..254: '" + tokens[1] + "'");
        }
        out.kind = CmdKind::Key;
        return true;
    }

    if (verb == "chord") {
        if (tokens.size() != 3) {
            return fail("usage: chord <mod_vk> <key_vk>");
        }
        VkStatus status = ParseVirtualKey(tokens[1], out.modVk);
        if (status != VkStatus::Ok) {
            return fail((status == VkStatus::OutOfRange ? "chord: mod_vk out of range 1..254: '"
                                                        : "chord: invalid mod_vk '") +
                        tokens[1] + "'");
        }
        status = ParseVirtualKey(tokens[2], out.vk);
        if (status != VkStatus::Ok) {
            return fail((status == VkStatus::OutOfRange ? "chord: key_vk out of range 1..254: '"
                                                        : "chord: invalid key_vk '") +
                        tokens[2] + "'");
        }
        out.kind = CmdKind::Chord;
        return true;
    }

    if (verb == "mod_click") {
        if (tokens.size() != 4 && tokens.size() != 5) {
            return fail("usage: mod_click <mod_vk> <nx> <ny> [left|right]");
        }
        const VkStatus status = ParseVirtualKey(tokens[1], out.modVk);
        if (status != VkStatus::Ok) {
            return fail((status == VkStatus::OutOfRange ? "mod_click: mod_vk out of range 1..254: '"
                                                        : "mod_click: invalid mod_vk '") +
                        tokens[1] + "'");
        }
        if (!parseCoord(2, out.x1, "nx") || !parseCoord(3, out.y1, "ny")) return false;
        if (tokens.size() == 5 && !ParseButton(tokens[4], false, out.button)) {
            return fail("mod_click: invalid button '" + tokens[4] + "' (expected left or right)");
        }
        out.kind = CmdKind::ModClick;
        return true;
    }

    if (verb == "wait_frames") {
        if (tokens.size() != 2) {
            return fail("usage: wait_frames <count>");
        }
        long long rawFrames = 0;
        if (!ParseSignedInteger(tokens[1], rawFrames)) {
            return fail("wait_frames: invalid integer count '" + tokens[1] + "'");
        }
        out.frames = ClampInteger<int>(rawFrames, 1, 600);
        out.kind = CmdKind::WaitFrames;
        return true;
    }

    if (verb == "shot") {
        if (tokens.size() != 2) {
            return fail(tokens.size() < 2 ? "shot: missing filename" : "shot: unexpected extra arguments");
        }
        if (!IsSafeShotFilename(tokens[1])) {
            return fail("shot: unsafe filename '" + tokens[1] +
                        "' (allowed basename characters: A-Z a-z 0-9 . _ -, no '..' or path separators)");
        }
        out.filename = tokens[1];
        out.kind = CmdKind::Shot;
        return true;
    }

    return fail("unknown command: '" + tokens[0] + "'");
}

ClientPoint NormalizedToClient(double nx, double ny, int clientW, int clientH)
{
    ClientPoint point;
    const double maxX = clientW > 0 ? static_cast<double>(clientW - 1) : 0.0;
    const double maxY = clientH > 0 ? static_cast<double>(clientH - 1) : 0.0;
    const long long px = std::llround(Clamp01(nx) * maxX);
    const long long py = std::llround(Clamp01(ny) * maxY);
    const long long limitX = clientW > 0 ? static_cast<long long>(clientW - 1) : 0;
    const long long limitY = clientH > 0 ? static_cast<long long>(clientH - 1) : 0;
    point.x = static_cast<int>(std::min(std::max(px, 0LL), limitX));
    point.y = static_cast<int>(std::min(std::max(py, 0LL), limitY));
    return point;
}

void VirtualInputState::Reset()
{
    std::memset(keys, 0, sizeof(keys));
    cursorX = 0;
    cursorY = 0;
}

void VirtualInputState::SetKey(int vk, bool down)
{
    if (vk < 0 || vk >= 256) return;
    keys[vk] = down;
    // The generic modifier codes drive both physical sides so every side query agrees.
    if (vk == kVkControl) {
        keys[kVkLControl] = down;
        keys[kVkRControl] = down;
    } else if (vk == kVkShift) {
        keys[kVkLShift] = down;
        keys[kVkRShift] = down;
    } else if (vk == kVkMenu) {
        keys[kVkLMenu] = down;
        keys[kVkRMenu] = down;
    }
}

bool VirtualInputState::IsKeyDown(int vk) const
{
    switch (vk) {
    case kVkControl:
        return keys[kVkControl] || keys[kVkLControl] || keys[kVkRControl];
    case kVkShift:
        return keys[kVkShift] || keys[kVkLShift] || keys[kVkRShift];
    case kVkMenu:
        return keys[kVkMenu] || keys[kVkLMenu] || keys[kVkRMenu];
    case kVkLControl:
        return keys[kVkLControl] || keys[kVkControl];
    case kVkRControl:
        return keys[kVkRControl] || keys[kVkControl];
    case kVkLShift:
        return keys[kVkLShift] || keys[kVkShift];
    case kVkRShift:
        return keys[kVkRShift] || keys[kVkShift];
    case kVkLMenu:
        return keys[kVkLMenu] || keys[kVkMenu];
    case kVkRMenu:
        return keys[kVkRMenu] || keys[kVkMenu];
    default:
        return (vk >= 0 && vk < 256) ? keys[vk] : false;
    }
}

uint32_t VirtualInputState::BuildMouseWParam() const
{
    uint32_t wParam = 0;
    if (IsKeyDown(kVkLButton)) wParam |= 0x0001u;  // MK_LBUTTON
    if (IsKeyDown(kVkRButton)) wParam |= 0x0002u;  // MK_RBUTTON
    if (IsKeyDown(kVkShift)) wParam |= 0x0004u;    // MK_SHIFT
    if (IsKeyDown(kVkControl)) wParam |= 0x0008u;  // MK_CONTROL
    if (IsKeyDown(kVkMButton)) wParam |= 0x0010u;  // MK_MBUTTON
    return wParam;
}

uint32_t BuildKeyLParam(uint32_t scanCode, bool isKeyUp, bool isExtended)
{
    uint32_t lParam = 1u | ((scanCode & 0xFFu) << 16);
    if (isExtended) lParam |= (1u << 24);
    if (isKeyUp) lParam |= (1u << 30) | (1u << 31);
    return lParam;
}

bool IsExtendedVirtualKey(int vk)
{
    switch (vk) {
    case 0xA5: // VK_RMENU
    case 0xA3: // VK_RCONTROL
    case 0x2D: // VK_INSERT
    case 0x2E: // VK_DELETE
    case 0x24: // VK_HOME
    case 0x23: // VK_END
    case 0x21: // VK_PRIOR
    case 0x22: // VK_NEXT
    case 0x25: // VK_LEFT
    case 0x26: // VK_UP
    case 0x27: // VK_RIGHT
    case 0x28: // VK_DOWN
    case 0x6F: // VK_DIVIDE
        return true;
    default:
        return false;
    }
}

size_t BmpRowStride24(int width)
{
    if (width <= 0) return 0;
    return ((static_cast<size_t>(width) * 3u + 3u) & ~size_t(3u));
}

bool EncodeBmp24BottomUp(int width, int height, const uint8_t* bgrPixels, size_t byteCount,
                         std::vector<uint8_t>& outFileBytes, double* outMeanLuma)
{
    if (width <= 0 || height <= 0 || bgrPixels == nullptr) return false;
    const size_t stride = BmpRowStride24(width);
    const size_t pixelWidth = static_cast<size_t>(width);
    const size_t pixelHeight = static_cast<size_t>(height);
    if (stride == 0 || pixelHeight > std::numeric_limits<size_t>::max() / stride) return false;
    const size_t pixelBytes = stride * pixelHeight;
    if (byteCount < pixelBytes) return false;
    if (pixelBytes > static_cast<size_t>(std::numeric_limits<uint32_t>::max() - 54u)) return false;
    const uint32_t fileSize = static_cast<uint32_t>(54u + pixelBytes);

    outFileBytes.assign(54u + pixelBytes, 0u);
    uint8_t* bytes = outFileBytes.data();
    const auto put16 = [&](size_t offset, uint16_t value) {
        bytes[offset] = static_cast<uint8_t>(value & 0xFFu);
        bytes[offset + 1] = static_cast<uint8_t>((value >> 8) & 0xFFu);
    };
    const auto put32 = [&](size_t offset, uint32_t value) {
        bytes[offset] = static_cast<uint8_t>(value & 0xFFu);
        bytes[offset + 1] = static_cast<uint8_t>((value >> 8) & 0xFFu);
        bytes[offset + 2] = static_cast<uint8_t>((value >> 16) & 0xFFu);
        bytes[offset + 3] = static_cast<uint8_t>((value >> 24) & 0xFFu);
    };

    // BITMAPFILEHEADER (14 bytes).
    bytes[0] = 'B';
    bytes[1] = 'M';
    put32(2, fileSize);
    put16(6, 0);
    put16(8, 0);
    put32(10, 54u);

    // BITMAPINFOHEADER (40 bytes); positive height stores the bottom row first, matching glReadPixels.
    put32(14, 40u);
    put32(18, static_cast<uint32_t>(width));
    put32(22, static_cast<uint32_t>(height));
    put16(26, 1u);
    put16(28, 24u);
    put32(30, 0u); // BI_RGB
    put32(34, static_cast<uint32_t>(pixelBytes));
    put32(38, 0u);
    put32(42, 0u);
    put32(46, 0u);
    put32(50, 0u);

    uint8_t* dst = bytes + 54;
    const size_t rowBytes = pixelWidth * 3u;
    double lumaSum = 0.0;
    for (size_t y = 0; y < pixelHeight; ++y) {
        const uint8_t* srcRow = bgrPixels + y * stride;
        std::memcpy(dst + y * stride, srcRow, rowBytes);
        if (outMeanLuma != nullptr) {
            for (size_t x = 0; x < pixelWidth; ++x) {
                const uint8_t b = srcRow[x * 3u + 0u];
                const uint8_t g = srcRow[x * 3u + 1u];
                const uint8_t r = srcRow[x * 3u + 2u];
                lumaSum += 0.114 * static_cast<double>(b) + 0.587 * static_cast<double>(g) +
                           0.299 * static_cast<double>(r);
            }
        }
    }
    if (outMeanLuma != nullptr) {
        *outMeanLuma = lumaSum / (static_cast<double>(pixelWidth) * static_cast<double>(pixelHeight));
    }
    return true;
}

} // namespace tps::e2e
