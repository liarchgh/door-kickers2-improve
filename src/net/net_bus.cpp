#include "net/net_bus.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <limits>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace tps::net {
namespace {

constexpr char kMagic[] = "\x01TPS\x02";
constexpr size_t kMagicLen = 5;
constexpr size_t kMaxFrameBytes = 960;
constexpr size_t kPeerSlots = 4;
constexpr size_t kMsgTypeSlots = 9;
constexpr size_t kMaxChunksPerMessage = 32;
constexpr size_t kMaxActiveChunkBuffers = 16;
constexpr size_t kMaxRetiredChunkKeys = 256;
constexpr size_t kFrameOverheadBytes = kMagicLen + 2 + 2 + 2 + 8 + 1;

static_assert(sizeof(kMagic) - 1 == kMagicLen, "magic prefix length mismatch");

bool IsValidMsgType(uint8_t type) {
    return type >= static_cast<uint8_t>(MsgType::Hello) &&
           type <= static_cast<uint8_t>(MsgType::Chunk);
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

bool ParseUint32(std::string_view token, uint32_t& out) {
    if (token.empty()) return false;
    uint64_t value = 0;
    for (char c : token) {
        if (c < '0' || c > '9') return false;
        value = value * 10 + static_cast<uint64_t>(c - '0');
        if (value > std::numeric_limits<uint32_t>::max()) return false;
    }
    out = static_cast<uint32_t>(value);
    return true;
}

size_t EscapedCharCost(char c) {
    switch (c) {
        case '\\':
        case '|':
        case '\r':
        case '\n':
        case '\0':
            return 2;
        default:
            return 1;
    }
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

struct ParsedChunk {
    uint32_t msgId = 0;
    uint8_t origType = 0;
    uint32_t chunkIndex = 0;
    uint32_t totalChunks = 0;
    std::string_view slice;
};

// Chunk payload format: <msgId>:<origType>:<chunkIdx>/<totalChunks>:<slice>
bool ParseChunkPayload(std::string_view payload, ParsedChunk& out) {
    const size_t firstColon = payload.find(':');
    if (firstColon == std::string_view::npos) return false;
    const size_t secondColon = payload.find(':', firstColon + 1);
    if (secondColon == std::string_view::npos) return false;
    const size_t thirdColon = payload.find(':', secondColon + 1);
    if (thirdColon == std::string_view::npos) return false;

    uint32_t msgId = 0;
    uint32_t origType = 0;
    if (!ParseUint32(payload.substr(0, firstColon), msgId)) return false;
    if (!ParseUint32(payload.substr(firstColon + 1, secondColon - firstColon - 1), origType)) return false;

    const std::string_view bounds = payload.substr(secondColon + 1, thirdColon - secondColon - 1);
    const size_t slash = bounds.find('/');
    if (slash == std::string_view::npos) return false;
    uint32_t chunkIndex = 0;
    uint32_t totalChunks = 0;
    if (!ParseUint32(bounds.substr(0, slash), chunkIndex)) return false;
    if (!ParseUint32(bounds.substr(slash + 1), totalChunks)) return false;
    if (totalChunks == 0 || totalChunks > kMaxChunksPerMessage) return false;
    if (chunkIndex >= totalChunks) return false;
    if (origType > std::numeric_limits<uint8_t>::max() ||
        !IsValidMsgType(static_cast<uint8_t>(origType))) {
        return false;
    }

    ParsedChunk parsed;
    parsed.msgId = msgId;
    parsed.origType = static_cast<uint8_t>(origType);
    parsed.chunkIndex = chunkIndex;
    parsed.totalChunks = totalChunks;
    parsed.slice = payload.substr(thirdColon + 1);
    out = parsed;
    return true;
}

struct ChunkBuffer {
    uint8_t origType = 0;
    uint32_t totalChunks = 0;
    std::vector<std::string> slices;
    uint32_t receivedMask = 0;
    uint32_t receivedCount = 0;
    uint64_t lastActivity = 0;
};

struct RuntimeState {
    int32_t localClientIndex = 0;
    bool isCoop = false;
    bool isHost = false;
    std::function<void(const std::string&)> transportSendFn;
    std::array<std::vector<MsgHandler>, kMsgTypeSlots> handlers;
    std::array<bool, kPeerSlots> moddedPeers{};
    std::array<bool, kPeerSlots> helloAcked{};
    std::unordered_map<uint64_t, ChunkBuffer> chunkBuffers;
    std::unordered_set<uint64_t> retiredChunkKeys;
    uint64_t chunkActivity = 0;
    uint32_t nextMsgId = 1;
};

RuntimeState& State() {
    static RuntimeState state;
    return state;
}

void MarkPeer(int32_t clientIndex) {
    if (clientIndex < 0 || clientIndex >= static_cast<int32_t>(kPeerSlots)) return;
    if (clientIndex == State().localClientIndex) return;
    State().moddedPeers[static_cast<size_t>(clientIndex)] = true;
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

void EvictOldestChunkBuffer(RuntimeState& state) {
    auto oldest = state.chunkBuffers.end();
    for (auto it = state.chunkBuffers.begin(); it != state.chunkBuffers.end(); ++it) {
        if (oldest == state.chunkBuffers.end() || it->second.lastActivity < oldest->second.lastActivity) {
            oldest = it;
        }
    }
    if (oldest == state.chunkBuffers.end()) return;
    // Retire evicted keys so late chunks cannot displace live partial messages.
    if (state.retiredChunkKeys.size() >= kMaxRetiredChunkKeys) state.retiredChunkKeys.clear();
    state.retiredChunkKeys.insert(oldest->first);
    state.chunkBuffers.erase(oldest);
}

bool FeedChunkFrame(const Envelope& env, int32_t sender, Envelope& outOriginal) {
    ParsedChunk parsed;
    if (!ParseChunkPayload(env.payload, parsed)) return false;

    RuntimeState& state = State();
    const uint64_t key = (static_cast<uint64_t>(static_cast<uint32_t>(sender)) << 32) | parsed.msgId;
    if (state.retiredChunkKeys.find(key) != state.retiredChunkKeys.end()) return false;
    auto it = state.chunkBuffers.find(key);
    if (it == state.chunkBuffers.end()) {
        while (state.chunkBuffers.size() >= kMaxActiveChunkBuffers) {
            EvictOldestChunkBuffer(state);
        }
        ChunkBuffer fresh;
        fresh.origType = parsed.origType;
        fresh.totalChunks = parsed.totalChunks;
        fresh.slices.resize(parsed.totalChunks);
        it = state.chunkBuffers.emplace(key, std::move(fresh)).first;
    } else if (it->second.origType != parsed.origType || it->second.totalChunks != parsed.totalChunks) {
        return false;
    }

    ChunkBuffer& buffer = it->second;
    buffer.lastActivity = ++state.chunkActivity;
    const uint32_t bit = uint32_t{1} << parsed.chunkIndex;
    if ((buffer.receivedMask & bit) == 0u) {
        buffer.receivedMask |= bit;
        ++buffer.receivedCount;
        buffer.slices[parsed.chunkIndex].assign(parsed.slice.data(), parsed.slice.size());
    }
    if (buffer.receivedCount != buffer.totalChunks) return false;

    size_t totalBytes = 0;
    for (const auto& slice : buffer.slices) totalBytes += slice.size();
    Envelope original;
    original.version = 1;
    original.type = static_cast<MsgType>(buffer.origType);
    original.senderClientIndex = sender;
    original.payload.reserve(totalBytes);
    for (const auto& slice : buffer.slices) original.payload.append(slice);
    state.chunkBuffers.erase(it);
    outOriginal = std::move(original);
    return true;
}

void MaybeReplyHello(const Envelope& env, int32_t sender) {
    if (env.type != MsgType::Hello || env.payload != "v1") return;
    RuntimeState& state = State();
    if (sender < 0 || sender >= static_cast<int32_t>(kPeerSlots) || sender == state.localClientIndex) return;
    const size_t peerSlot = static_cast<size_t>(sender);
    if (state.helloAcked[peerSlot]) return;
    const auto sendFn = state.transportSendFn;
    if (!sendFn) return;

    Envelope ack;
    ack.version = 1;
    ack.type = MsgType::Hello;
    ack.senderClientIndex = state.localClientIndex;
    ack.payload = "v1_ack";
    const auto frames = EncodeChunkedFrames(ack);
    if (frames.empty()) return;
    state.helloAcked[peerSlot] = true;
    for (const auto& frame : frames) sendFn(frame);
}

void ProcessIncomingEnvelope(const Envelope& env, int32_t sender) {
    MarkPeer(sender);
    if (env.type == MsgType::Chunk) {
        Envelope original;
        if (!FeedChunkFrame(env, sender, original)) return;
        MaybeReplyHello(original, sender);
        Dispatch(original);
        return;
    }
    MaybeReplyHello(env, sender);
    Dispatch(env);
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

std::vector<std::string> EncodeChunkedFrames(const Envelope& env, size_t maxFrameBytes) {
    const uint8_t typeVal = static_cast<uint8_t>(env.type);
    if (env.version != 1 || !IsValidMsgType(typeVal)) return {};
    if (env.senderClientIndex < 0 || env.senderClientIndex >= static_cast<int32_t>(kPeerSlots)) return {};

    const std::string single = EncodeFrame(env);
    if (!single.empty() && single.size() <= maxFrameBytes) return {single};
    if (maxFrameBytes == 0) return {};

    const size_t frameBudget = std::min(maxFrameBytes, kMaxFrameBytes);
    RuntimeState& state = State();
    const uint32_t msgId = (state.nextMsgId == 0) ? 1u : state.nextMsgId;
    const std::string msgIdText = std::to_string(msgId);
    const std::string typeText = std::to_string(static_cast<unsigned>(typeVal));

    struct RawSlice {
        size_t offset = 0;
        size_t length = 0;
    };

    // Grow the candidate total until the real header widths fit the payload.
    for (size_t candidateTotal = 1; candidateTotal <= kMaxChunksPerMessage; ++candidateTotal) {
        const std::string totalText = std::to_string(candidateTotal);
        std::vector<RawSlice> slices;
        size_t pos = 0;
        bool tooMany = false;
        bool impossible = false;
        while (pos < env.payload.size()) {
            if (slices.size() >= candidateTotal) {
                tooMany = true;
                break;
            }
            const std::string header = msgIdText + ":" + typeText + ":" + std::to_string(slices.size()) +
                                       "/" + totalText + ":";
            if (kFrameOverheadBytes + header.size() >= frameBudget) {
                impossible = true;
                break;
            }
            const size_t capacity = frameBudget - kFrameOverheadBytes - header.size();
            const size_t start = pos;
            size_t escapedLen = 0;
            while (pos < env.payload.size()) {
                const size_t cost = EscapedCharCost(env.payload[pos]);
                if (escapedLen + cost > capacity) break;
                escapedLen += cost;
                ++pos;
            }
            if (pos == start) {
                impossible = true;
                break;
            }
            slices.push_back(RawSlice{start, pos - start});
        }
        if (impossible) break;
        if (tooMany || slices.empty()) continue;

        const size_t actualTotal = slices.size();
        std::vector<std::string> frames;
        frames.reserve(actualTotal);
        bool encodedAll = true;
        for (size_t i = 0; i < actualTotal; ++i) {
            Envelope chunk;
            chunk.version = 1;
            chunk.type = MsgType::Chunk;
            chunk.senderClientIndex = env.senderClientIndex;
            chunk.payload = msgIdText + ":" + typeText + ":" + std::to_string(i) + "/" +
                            std::to_string(actualTotal) + ":";
            chunk.payload.append(env.payload, slices[i].offset, slices[i].length);
            std::string frame = EncodeFrame(chunk);
            if (frame.empty() || frame.size() > maxFrameBytes || frame.size() > frameBudget) {
                encodedAll = false;
                break;
            }
            frames.push_back(std::move(frame));
        }
        if (!encodedAll) return {};
        state.nextMsgId = (msgId == std::numeric_limits<uint32_t>::max()) ? 1u : msgId + 1;
        return frames;
    }
    return {};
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
    if (typeField.size() != 1 || typeField[0] < '1' || typeField[0] > '8') return false;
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
    state.helloAcked.fill(false);
    state.chunkBuffers.clear();
    state.retiredChunkKeys.clear();
    state.chunkActivity = 0;
    state.nextMsgId = 1;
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

int32_t GetLocalClientIndex() {
    return State().localClientIndex;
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
    const auto frames = EncodeChunkedFrames(env);
    for (const auto& frame : frames) sendFn(frame);
}

bool HandleIncomingServerChat(const char* rawChatText, int32_t senderClientIndex) {
    if (!IsModFrame(rawChatText)) return false;
    Envelope env;
    if (!DecodeFrame(rawChatText, env)) return true;
    // Prefer a valid non-host sender observed by the server so remote clients cannot spoof host (0);
    // fall back to the envelope index when senderClientIndex is 0/placeholder.
    const int32_t peer = (senderClientIndex > 0 && senderClientIndex < static_cast<int32_t>(kPeerSlots))
                             ? senderClientIndex
                             : env.senderClientIndex;
    env.senderClientIndex = peer;
    ProcessIncomingEnvelope(env, peer);
    return true;
}

bool HandleIncomingClientChat(const char* rawChatText) {
    if (!IsModFrame(rawChatText)) return false;
    Envelope env;
    if (!DecodeFrame(rawChatText, env)) return true;
    ProcessIncomingEnvelope(env, env.senderClientIndex);
    return true;
}

bool HasModdedPeer(int32_t clientIndex) {
    if (clientIndex < 0 || clientIndex >= static_cast<int32_t>(kPeerSlots)) return false;
    if (clientIndex == State().localClientIndex) return false;
    return State().moddedPeers[static_cast<size_t>(clientIndex)];
}

int CountModdedPeers() {
    int count = 0;
    const RuntimeState& state = State();
    for (size_t i = 0; i < kPeerSlots; ++i) {
        if (static_cast<int32_t>(i) == state.localClientIndex) continue;
        if (state.moddedPeers[i]) ++count;
    }
    return count;
}

uint32_t GetModdedPeerMask() {
    const RuntimeState& state = State();
    uint32_t mask = 0;
    for (size_t i = 0; i < kPeerSlots; ++i) {
        if (static_cast<int32_t>(i) == state.localClientIndex) continue;
        if (state.moddedPeers[i]) mask |= (1u << i);
    }
    return mask;
}

void SendHelloHandshake() {
    Broadcast(MsgType::Hello, "v1");
}

} // namespace tps::net
