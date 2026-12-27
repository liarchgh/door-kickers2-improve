#include "net/net_bus.h"

namespace tps::net {
std::string EncodeFrame(const Envelope&) { return {}; }
bool IsModFrame(const char*) { return false; }
bool DecodeFrame(const char*, Envelope&) { return false; }
void Reset() {}
void RegisterHandler(MsgType, MsgHandler) {}
void SetLocalClientIndex(int32_t) {}
void SetCoopMode(bool, bool) {}
void SetTransportSendFn(std::function<void(const std::string&)>) {}
void Broadcast(MsgType, const std::string&) {}
bool HandleIncomingServerChat(const char*, int32_t) { return false; }
bool HandleIncomingClientChat(const char*) { return false; }
bool HasModdedPeer(int32_t) { return false; }
int CountModdedPeers() { return 0; }
void SendHelloHandshake() {}
} // namespace tps::net
