#include "net/net_bus.h"

#include <array>
#include <cstddef>
#include <string_view>
#include <utility>

namespace tps::net {
namespace {

constexpr char kMagic[] = "\x01TPS\x02";
constexpr size_t kMagicLen = 5;
constexpr size_t kMaxFrameBytes = 960;
constexpr size_t kPeerSlots = 4;
constexpr size_t kMsgTypeSlots = 8;

static_assert(sizeof(kMagic) - 1 == kMagicLen, "magic prefix length mismatch");

bool IsValidMsgType(uint8_t type) {
    return type >= static_cast<uint8_t>(MsgType::Hello) &&
           type <= static_cast<uint8_t>(MsgType::PlanRecallNotify);
}

int HexNibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::string ToHex8(uint32_t value) {
    static constexpr char kHexDigits[] = "0123456789abcdef";
    std::string hex(8, '0');
    for (size_t i = 0; i < 8; ++i) {
        hex[7 - i] = kHexDigits[(value >> (i * 4)) & 0xFu];
    }
    return hex;
}

uint32_t Crc32(std::string_view data) {
    uint32_t crc = 0xFFFFFFFFu;
    for (char c : data) {
        crc ^= static_cast<uint8_t>(c);
        for (int bit = 0; bit < 8; ++bit) {
            const uint32_t mask = 0u - (crc & 1u);
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

std::string EscapePayload(const std::string& payload) {
    std::string escaped;
    escaped.reserve(payload.size() + 8);
    for (char c : payload) {
        switch (c) {
            case '\\': escaped += "\\\\"; break;
            case '|': escaped += "\\p"; break;
            case '\r': escaped += "\\r"; break;
            case '\n': escaped += "\\n"; break;
            case '\0': escaped += "\\0"; break;
            default: escaped.push_back(c); break;
        }
    }
    return escaped;
}

bool UnescapePayload(std::string_view escaped, std::string& out) {
    out.clear();
    out.reserve(escaped.size());
    for (size_t i = 0; i < escaped.size(); ++i) {
        const char c = escaped[i];
        if (c == '|' || c == '\r' || c == '\n' || c == '\0') return false;
        if (c != '\\') {
            out.push_back(c);
            continue;
        }
        if (i + 1 >= escaped.size()) return false;
        switch (escaped[++i]) {
            case '\\': out.push_back('\\'); break;
            case 'p': out.push_back('|'); break;
            case 'r': out.push_back('\r'); break;
            case 'n': out.push_back('\n'); break;
            case '0': out.push_back('\0'); break;
            default: return false;
        }
    }
    return true;
}

struct RuntimeState {
    int32_t localClientIndex = 0;
    bool isCoop = false;
    bool isHost = false;
    std::function<void(const std::string&)> transportSendFn;
    std::array<std::vector<MsgHandler>, kMsgTypeSlots> handlers;
    std::array<bool, kPeerSlots> moddedPeers{};
};

RuntimeState& State() {
    static RuntimeState state;
    return state;
}

void MarkPeer(int32_t clientIndex) {
    if (clientIndex >= 0 && clientIndex < static_cast<int32_t>(kPeerSlots)) {
        State().moddedPeers[static_cast<size_t>(clientIndex)] = true;
    }
}

void Dispatch(const Envelope& env) {
    const uint8_t typeVal = static_cast<uint8_t>(env.type);
    if (!IsValidMsgType(typeVal)) return;
    // Snapshot so callbacks may safely register handlers or reset the bus.
    const auto handlers = State().handlers[typeVal];
    for (const auto& handler : handlers) {
        if (handler) handler(env);
    }
}

} // namespace

std::string EncodeFrame(const Envelope& env) {
    const uint8_t typeVal = static_cast<uint8_t>(env.type);
    if (env.version != 1 || !IsValidMsgType(typeVal)) return {};
    if (env.senderClientIndex < 0 || env.senderClientIndex >= static_cast<int32_t>(kPeerSlots)) return {};
    if (env.payload.size() > kMaxFrameBytes) return {};

    const std::string escaped = EscapePayload(env.payload);
    const std::string body = "1|" + std::to_string(static_cast<unsigned>(typeVal)) + "|" +
                             std::to_string(static_cast<int>(env.senderClientIndex)) + "|";
    // Checksum covers the three header fields plus the escaped payload.
    const uint32_t crc = Crc32(body + escaped);
    const std::string frame = std::string(kMagic, kMagicLen) + body + ToHex8(crc) + "|" + escaped;
    if (frame.size() > kMaxFrameBytes) return {};
    return frame;
}

bool IsModFrame(const char* rawChatText) {
    if (rawChatText == nullptr) return false;
    for (size_t i = 0; i < kMagicLen; ++i) {
        if (rawChatText[i] != kMagic[i]) return false;
    }
    return true;
}

bool DecodeFrame(const char* rawChatText, Envelope& outEnv) {
    if (!IsModFrame(rawChatText)) return false;
    const std::string_view raw(rawChatText);
    if (raw.size() > kMaxFrameBytes) return false;

    std::string_view rest = raw.substr(kMagicLen);
    std::string_view versionField;
    std::string_view typeField;
    std::string_view senderField;
    std::string_view crcField;
    auto takeField = [&rest](std::string_view& field) {
        const size_t separator = rest.find('|');
        if (separator == std::string_view::npos) return false;
        field = rest.substr(0, separator);
        rest.remove_prefix(separator + 1);
        return true;
    };
    if (!takeField(versionField) || !takeField(typeField) || !takeField(senderField) || !takeField(crcField)) {
        return false;
    }
    const std::string_view escapedPayload = rest;

    if (versionField.size() != 1 || versionField[0] != '1') return false;
    if (typeField.size() != 1 || typeField[0] < '1' || typeField[0] > '7') return false;
    if (senderField.size() != 1 || senderField[0] < '0' || senderField[0] > '3') return false;
    if (crcField.size() != 8) return false;

    uint32_t expectedCrc = 0;
    for (char c : crcField) {
        const int nibble = HexNibble(c);
        if (nibble < 0) return false;
        expectedCrc = (expectedCrc << 4) | static_cast<uint32_t>(nibble);
    }

    std::string payload;
    if (!UnescapePayload(escapedPayload, payload)) return false;

    std::string crcSource;
    crcSource.reserve(versionField.size() + typeField.size() + senderField.size() + escapedPayload.size() + 3);
    crcSource.append(versionField.data(), versionField.size()).push_back('|');
    crcSource.append(typeField.data(), typeField.size()).push_back('|');
    crcSource.append(senderField.data(), senderField.size()).push_back('|');
    crcSource.append(escapedPayload.data(), escapedPayload.size());
    if (Crc32(crcSource) != expectedCrc) return false;

    Envelope decoded;
    decoded.version = 1;
    decoded.type = static_cast<MsgType>(typeField[0] - '0');
    decoded.senderClientIndex = static_cast<int32_t>(senderField[0] - '0');
    decoded.payload = std::move(payload);
    outEnv = std::move(decoded);
    return true;
}

void Reset() {
    RuntimeState& state = State();
    // Handlers and transport are init-time wiring and intentionally survive lifecycle resets.
    state.moddedPeers.fill(false);
    state.localClientIndex = 0;
    state.isCoop = false;
    state.isHost = false;
}

void RegisterHandler(MsgType type, MsgHandler handler) {
    const uint8_t typeVal = static_cast<uint8_t>(type);
    if (!IsValidMsgType(typeVal) || !handler) return;
    State().handlers[typeVal].push_back(std::move(handler));
}

void SetLocalClientIndex(int32_t idx) {
    State().localClientIndex = (idx >= 0 && idx < static_cast<int32_t>(kPeerSlots)) ? idx : 0;
}

void SetCoopMode(bool isCoop, bool isHost) {
    RuntimeState& state = State();
    state.isCoop = isCoop;
    state.isHost = isHost;
}

void SetTransportSendFn(std::function<void(const std::string&)> sendFn) {
    State().transportSendFn = std::move(sendFn);
}

void Broadcast(MsgType type, const std::string& payload) {
    RuntimeState& state = State();
    Envelope env;
    env.version = 1;
    env.type = type;
    env.senderClientIndex = state.localClientIndex;
    env.payload = payload;

    if (!state.isCoop) {
        Dispatch(env);
        return;
    }
    auto sendFn = state.transportSendFn;
    if (!sendFn) return;
    const std::string frame = EncodeFrame(env);
    if (frame.empty()) return;
    sendFn(frame);
}

bool HandleIncomingServerChat(const char* rawChatText, int32_t senderClientIndex) {
    if (!IsModFrame(rawChatText)) return false;
    Envelope env;
    if (!DecodeFrame(rawChatText, env)) return true;
    // Prefer a valid non-host sender observed by the server; fall back to the envelope index.
    const int32_t peer = (senderClientIndex > 0 && senderClientIndex < static_cast<int32_t>(kPeerSlots))
                             ? senderClientIndex
                             : env.senderClientIndex;
    MarkPeer(peer);
    Dispatch(env);
    return true;
}

bool HandleIncomingClientChat(const char* rawChatText) {
    if (!IsModFrame(rawChatText)) return false;
    Envelope env;
    if (!DecodeFrame(rawChatText, env)) return true;
    MarkPeer(env.senderClientIndex);
    Dispatch(env);
    return true;
}

bool HasModdedPeer(int32_t clientIndex) {
    if (clientIndex < 0 || clientIndex >= static_cast<int32_t>(kPeerSlots)) return false;
    return State().moddedPeers[static_cast<size_t>(clientIndex)];
}

int CountModdedPeers() {
    int count = 0;
    for (bool seen : State().moddedPeers) {
        if (seen) ++count;
    }
    return count;
}

void SendHelloHandshake() {
    Broadcast(MsgType::Hello, "v1");
}

} // namespace tps::net
