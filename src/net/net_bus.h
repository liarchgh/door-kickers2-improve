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
};

struct Envelope {
    uint8_t version = 1;
    MsgType type = MsgType::Hello;
    int32_t senderClientIndex = 0;
    std::string payload; // compact ASCII/UTF-8 safe payload
};

using MsgHandler = std::function<void(const Envelope&)>;

// Pure encoding/decoding (unit-testable without game runtime)
// Uses a non-printable magic prefix so normal chat messages are never touched.
std::string EncodeFrame(const Envelope& env);
bool IsModFrame(const char* rawChatText);
bool DecodeFrame(const char* rawChatText, Envelope& outEnv);

// Runtime lifecycle
void Reset();
void RegisterHandler(MsgType type, MsgHandler handler);
void SetLocalClientIndex(int32_t idx);
void SetCoopMode(bool isCoop, bool isHost);
void SetTransportSendFn(std::function<void(const std::string&)> sendFn);

// Send a mod message (in singleplayer dispatches locally immediately; in co-op sends over chat control frame)
void Broadcast(MsgType type, const std::string& payload);

// Called from GameServer::Net_OnClientCommand / GameClient::Net_ProcessCommand hooks.
// Returns true if rawChatText was a TPS control frame and should be hidden from chat UI.
bool HandleIncomingServerChat(const char* rawChatText, int32_t senderClientIndex);
bool HandleIncomingClientChat(const char* rawChatText);

// Peer handshake status
bool HasModdedPeer(int32_t clientIndex);
int CountModdedPeers();
void SendHelloHandshake();

} // namespace tps::net
