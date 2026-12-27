#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace tps::net {

enum class MsgType : uint8_t {
    Hello = 1,
    SpeedSync = 2,
    MultiActionSync = 3,
    SyncRuleSync = 4,
    SyncRuleRelease = 5,
    SquadSync = 6,
    PlanRecallNotify = 7,
    Chunk = 8,
};

struct Envelope {
    uint8_t version = 1;
    MsgType type = MsgType::Hello;
    int32_t senderClientIndex = 0;
    std::string payload;
};

using MsgHandler = std::function<void(const Envelope&)>;

// Pure encoding/decoding (supports single-frame & multi-frame chunked messages)
std::string EncodeFrame(const Envelope& env);
std::vector<std::string> EncodeChunkedFrames(const Envelope& env, size_t maxFrameBytes = 768);
bool IsModFrame(const char* rawChatText);
bool DecodeFrame(const char* rawChatText, Envelope& outEnv);

// Runtime lifecycle
void Reset();
void RegisterHandler(MsgType type, MsgHandler handler);
void SetLocalClientIndex(int32_t idx);
int32_t GetLocalClientIndex();
void SetCoopMode(bool isCoop, bool isHost);
void SetTransportSendFn(std::function<void(const std::string&)> sendFn);

// Send a mod message (auto-chunks payloads exceeding frame budget)
void Broadcast(MsgType type, const std::string& payload);

// Called from GameServer::Net_OnClientCommand / GameClient::Net_ProcessCommand hooks.
// Returns true if rawChatText was a TPS control frame and should be hidden from chat UI.
bool HandleIncomingServerChat(const char* rawChatText, int32_t senderClientIndex);
bool HandleIncomingClientChat(const char* rawChatText);

// Peer handshake status (excludes local client index from CountModdedPeers)
bool HasModdedPeer(int32_t clientIndex);
int CountModdedPeers();
uint32_t GetModdedPeerMask(); // bitmask of remote clients known to run TPS (bit = 1 << clientIdx)
void SendHelloHandshake();

} // namespace tps::net
