#include "net/net_bus.h"

#include <cstdint>
#include <cstdio>
#include <iostream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace tps::net;

namespace {

int g_checks = 0;
int g_failures = 0;
const char* g_currentTest = "";

struct Captured {
    uint8_t version = 0;
    uint8_t type = 0;
    int32_t sender = 0;
    std::string payload;
};

std::vector<Captured> g_received;
std::vector<std::string> g_sent;
std::vector<std::string> g_callOrder;

const std::string kMagic("\x01TPS\x02", 5);

void ReportFailure(const char* file, int line, const char* expression) {
    ++g_failures;
    std::cout << "[FAIL] " << g_currentTest << " (" << file << ':' << line << "): " << expression << '\n';
}

#define TPS_CHECK(cond) \
    do { \
        ++g_checks; \
        if (!(cond)) { \
            ReportFailure(__FILE__, __LINE__, #cond); \
        } \
    } while (false)

struct TestCase {
    const char* name;
    void (*fn)();
};

std::vector<TestCase>& Tests() {
    static std::vector<TestCase> tests;
    return tests;
}

struct TestRegistrar {
    TestRegistrar(const char* name, void (*fn)()) { Tests().push_back(TestCase{name, fn}); }
};

#define TPS_TEST(name) \
    void name(); \
    [[maybe_unused]] const TestRegistrar name##_registrar(#name, &name); \
    void name()

Envelope MakeEnv(uint8_t version, MsgType type, int32_t sender, const std::string& payload) {
    Envelope env;
    env.version = version;
    env.type = type;
    env.senderClientIndex = sender;
    env.payload = payload;
    return env;
}

void CheckEnvelope(const Envelope& env, uint8_t version, MsgType type, int32_t sender,
                   const std::string& payload) {
    TPS_CHECK(env.version == version);
    TPS_CHECK(static_cast<uint8_t>(env.type) == static_cast<uint8_t>(type));
    TPS_CHECK(env.senderClientIndex == sender);
    TPS_CHECK(env.payload == payload);
}

void CheckCaptured(const Captured& got, uint8_t type, int32_t sender, const std::string& payload) {
    TPS_CHECK(got.version == 1);
    TPS_CHECK(got.type == type);
    TPS_CHECK(got.sender == sender);
    TPS_CHECK(got.payload == payload);
}

Envelope DecodeOk(const std::string& frame) {
    Envelope env;
    const bool ok = DecodeFrame(frame.c_str(), env);
    TPS_CHECK(ok);
    return env;
}

uint32_t TestCrc32(std::string_view data) {
    uint32_t crc = 0xFFFFFFFFu;
    for (char c : data) {
        crc ^= static_cast<uint8_t>(c);
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc & 1u) != 0u ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
        }
    }
    return ~crc;
}

std::string Hex32(uint32_t value) {
    char buffer[9];
    std::snprintf(buffer, sizeof(buffer), "%08x", static_cast<unsigned>(value));
    return std::string(buffer);
}

std::vector<std::string> SplitAll(const std::string& text, char delimiter) {
    std::vector<std::string> parts;
    size_t start = 0;
    while (true) {
        const size_t pos = text.find(delimiter, start);
        if (pos == std::string::npos) {
            parts.push_back(text.substr(start));
            break;
        }
        parts.push_back(text.substr(start, pos - start));
        start = pos + 1;
    }
    return parts;
}

std::string FrameBody(const std::string& frame) {
    return frame.substr(kMagic.size());
}

std::string BuildRawFrame(const std::string& version, const std::string& type, const std::string& sender,
                          const std::string& escapedPayload) {
    const std::string crcSource = version + "|" + type + "|" + sender + "|" + escapedPayload;
    return kMagic + version + "|" + type + "|" + sender + "|" + Hex32(TestCrc32(crcSource)) + "|" +
           escapedPayload;
}

size_t CrcFieldOffset(const std::string& frame) {
    size_t pos = kMagic.size();
    int separators = 0;
    while (pos < frame.size() && separators < 3) {
        if (frame[pos] == '|') ++separators;
        ++pos;
    }
    return pos;
}

std::string WithCrcField(const std::string& frame, const std::string& newCrc) {
    std::string modified = frame;
    modified.replace(CrcFieldOffset(frame), 8, newCrc);
    return modified;
}

std::string WithCorruptedCrc(std::string frame) {
    const size_t offset = CrcFieldOffset(frame);
    frame[offset] = (frame[offset] == '0') ? '1' : '0';
    return frame;
}

void InstallObservers() {
    for (uint8_t type = 1; type <= 7; ++type) {
        RegisterHandler(static_cast<MsgType>(type), [type](const Envelope& env) {
            Captured captured;
            captured.version = env.version;
            captured.type = static_cast<uint8_t>(env.type);
            captured.sender = env.senderClientIndex;
            captured.payload = env.payload;
            g_received.push_back(std::move(captured));
            g_callOrder.push_back("primary:" + std::to_string(static_cast<unsigned>(type)));
        });
    }
    RegisterHandler(MsgType::PlanRecallNotify, [](const Envelope&) { g_callOrder.push_back("extra:7"); });
}

void InstallCaptureTransport() {
    SetTransportSendFn([](const std::string& frame) { g_sent.push_back(frame); });
}

void ClearObservations() {
    g_received.clear();
    g_sent.clear();
    g_callOrder.clear();
}

void ResetForTest() {
    Reset();
    SetTransportSendFn(nullptr);
    ClearObservations();
}

TPS_TEST(IsModFrameRequiresExactMagicPrefix) {
    TPS_CHECK(kMagic.size() == 5);
    TPS_CHECK(kMagic[0] == '\x01');
    TPS_CHECK(kMagic[1] == 'T');
    TPS_CHECK(kMagic[2] == 'P');
    TPS_CHECK(kMagic[3] == 'S');
    TPS_CHECK(kMagic[4] == '\x02');
    TPS_CHECK(!IsModFrame(nullptr));
    TPS_CHECK(!IsModFrame(""));
    TPS_CHECK(!IsModFrame("hello team"));
    TPS_CHECK(!IsModFrame("\x01TP"));
    TPS_CHECK(!IsModFrame("\x01TPS\x03normal"));
    TPS_CHECK(!IsModFrame("plain \x01TPS\x02 chat"));
    TPS_CHECK(IsModFrame(kMagic.c_str()));
    const std::string prefixed = kMagic + "tail";
    TPS_CHECK(IsModFrame(prefixed.c_str()));
}

TPS_TEST(EncodeFrameProducesVersionedCompactWireFormat) {
    TPS_CHECK(TestCrc32("123456789") == 0xCBF43926u);
    const std::string frame = EncodeFrame(MakeEnv(1, MsgType::SpeedSync, 2, "abc"));
    TPS_CHECK(!frame.empty());
    TPS_CHECK(frame.size() <= 960);
    TPS_CHECK(frame.compare(0, kMagic.size(), kMagic) == 0);
    TPS_CHECK(frame.find('\r') == std::string::npos);
    TPS_CHECK(frame.find('\n') == std::string::npos);
    TPS_CHECK(frame.find('\0') == std::string::npos);
    const auto fields = SplitAll(FrameBody(frame), '|');
    TPS_CHECK(fields.size() == 5);
    if (fields.size() == 5) {
        TPS_CHECK(fields[0] == "1");
        TPS_CHECK(fields[1] == "2");
        TPS_CHECK(fields[2] == "2");
        TPS_CHECK(fields[3] == Hex32(TestCrc32("1|2|2|abc")));
        TPS_CHECK(fields[4] == "abc");
    }

    const std::string emptyFrame = EncodeFrame(MakeEnv(1, MsgType::Hello, 0, ""));
    const auto emptyFields = SplitAll(FrameBody(emptyFrame), '|');
    TPS_CHECK(emptyFields.size() == 5);
    if (emptyFields.size() == 5) {
        TPS_CHECK(emptyFields[0] == "1");
        TPS_CHECK(emptyFields[1] == "1");
        TPS_CHECK(emptyFields[2] == "0");
        TPS_CHECK(emptyFields[3] == Hex32(TestCrc32("1|1|0|")));
        TPS_CHECK(emptyFields[4].empty());
    }
    Envelope decoded = DecodeOk(emptyFrame);
    CheckEnvelope(decoded, 1, MsgType::Hello, 0, "");
}

TPS_TEST(RoundTripsEveryMessageTypeAndSenderIndex) {
    for (uint8_t type = 1; type <= 7; ++type) {
        for (int32_t sender = 0; sender < 4; ++sender) {
            const std::string payload = "type=" + std::to_string(static_cast<unsigned>(type)) +
                                        ";sender=" + std::to_string(static_cast<int>(sender));
            const std::string frame = EncodeFrame(MakeEnv(1, static_cast<MsgType>(type), sender, payload));
            TPS_CHECK(!frame.empty());
            TPS_CHECK(IsModFrame(frame.c_str()));
            Envelope decoded = DecodeOk(frame);
            CheckEnvelope(decoded, 1, static_cast<MsgType>(type), sender, payload);
        }
    }
}

TPS_TEST(RoundTripsSpecialCharactersAndUtf8ByteExact) {
    const std::string controls("a\r\nb\0c\\d|e", 10);
    const std::string frame = EncodeFrame(MakeEnv(1, MsgType::MultiActionSync, 1, controls));
    TPS_CHECK(!frame.empty());
    TPS_CHECK(frame.find('\r') == std::string::npos);
    TPS_CHECK(frame.find('\n') == std::string::npos);
    TPS_CHECK(frame.find('\0') == std::string::npos);
    size_t pipeCount = 0;
    for (char c : frame) {
        if (c == '|') ++pipeCount;
    }
    TPS_CHECK(pipeCount == 4);
    const auto fields = SplitAll(FrameBody(frame), '|');
    TPS_CHECK(fields.size() == 5);
    if (fields.size() == 5) {
        TPS_CHECK(fields[4] == "a\\r\\nb\\0c\\\\d\\pe");
    }
    Envelope decoded = DecodeOk(frame);
    CheckEnvelope(decoded, 1, MsgType::MultiActionSync, 1, controls);
    TPS_CHECK(decoded.payload.size() == controls.size());

    const std::vector<std::string> cases = {
        std::string(),
        std::string("\r\n\0", 3),
        "\\n\\r\\0\\\\",
        std::string("nul:\0:end", 9),
        "\xE4\xB8\xAD\xE6\x96\x87",
        "line1\nline2\r\nline3",
    };
    for (const std::string& payload : cases) {
        const std::string encoded = EncodeFrame(MakeEnv(1, MsgType::SyncRuleSync, 3, payload));
        TPS_CHECK(!encoded.empty());
        TPS_CHECK(encoded.find('\r') == std::string::npos);
        TPS_CHECK(encoded.find('\n') == std::string::npos);
        TPS_CHECK(encoded.find('\0') == std::string::npos);
        Envelope out = DecodeOk(encoded);
        CheckEnvelope(out, 1, MsgType::SyncRuleSync, 3, payload);
    }
}

TPS_TEST(EncodeFrameRejectsInvalidEnvelopeFields) {
    TPS_CHECK(!EncodeFrame(MakeEnv(1, MsgType::Hello, 0, "ok")).empty());
    TPS_CHECK(EncodeFrame(MakeEnv(0, MsgType::Hello, 0, "x")).empty());
    TPS_CHECK(EncodeFrame(MakeEnv(2, MsgType::Hello, 0, "x")).empty());
    TPS_CHECK(EncodeFrame(MakeEnv(255, MsgType::Hello, 0, "x")).empty());
    TPS_CHECK(EncodeFrame(MakeEnv(1, static_cast<MsgType>(0), 0, "x")).empty());
    TPS_CHECK(EncodeFrame(MakeEnv(1, static_cast<MsgType>(8), 0, "x")).empty());
    TPS_CHECK(EncodeFrame(MakeEnv(1, static_cast<MsgType>(9), 0, "x")).empty());
    TPS_CHECK(EncodeFrame(MakeEnv(1, static_cast<MsgType>(255), 0, "x")).empty());
    TPS_CHECK(EncodeFrame(MakeEnv(1, MsgType::Hello, -1, "x")).empty());
    TPS_CHECK(EncodeFrame(MakeEnv(1, MsgType::Hello, 4, "x")).empty());
    TPS_CHECK(EncodeFrame(MakeEnv(1, MsgType::Hello, 5, "x")).empty());
    TPS_CHECK(EncodeFrame(MakeEnv(1, MsgType::Hello, 1000, "x")).empty());
}

TPS_TEST(DecodeFrameRejectsCorruptionAndMalformedFields) {
    const std::string valid = EncodeFrame(MakeEnv(1, MsgType::SpeedSync, 1, "payload-data"));
    Envelope baseline;
    TPS_CHECK(DecodeFrame(valid.c_str(), baseline));
    CheckEnvelope(baseline, 1, MsgType::SpeedSync, 1, "payload-data");

    auto expectRejected = [](const std::string& candidate) {
        Envelope out = MakeEnv(static_cast<uint8_t>(7), MsgType::PlanRecallNotify, 3, "sentinel");
        const bool ok = DecodeFrame(candidate.c_str(), out);
        TPS_CHECK(!ok);
        TPS_CHECK(out.version == 7);
        TPS_CHECK(out.type == MsgType::PlanRecallNotify);
        TPS_CHECK(out.senderClientIndex == 3);
        TPS_CHECK(out.payload == "sentinel");
    };

    Envelope nullOut;
    TPS_CHECK(!DecodeFrame(nullptr, nullOut));
    expectRejected("");
    expectRejected("hello team");
    expectRejected(kMagic + "garbage");
    expectRejected(kMagic);
    expectRejected(kMagic + "1|2|1|" + std::string(8, '0'));
    expectRejected(valid.substr(0, valid.size() - 1));

    std::string wrongMagic = valid;
    wrongMagic[0] = '\x02';
    expectRejected(wrongMagic);

    expectRejected(WithCorruptedCrc(valid));
    const std::string differentValidCrc = Hex32(TestCrc32("1|2|1|payload-data") ^ 1u);
    expectRejected(WithCrcField(valid, differentValidCrc));
    expectRejected(WithCrcField(valid, "zzzzzzzz"));
    expectRejected(WithCrcField(valid, "1234567"));
    expectRejected(WithCrcField(valid, "123456789"));

    std::string badType = valid;
    badType[kMagic.size() + 2] = '3';
    expectRejected(badType);
    std::string badSender = valid;
    badSender[kMagic.size() + 4] = '2';
    expectRejected(badSender);
    std::string badVersion = valid;
    badVersion[kMagic.size()] = '2';
    expectRejected(badVersion);
    std::string badPayload = valid;
    badPayload.back() = 'e';
    expectRejected(badPayload);

    const size_t crcOffset = CrcFieldOffset(valid);
    std::string upperCrc = valid;
    for (size_t i = 0; i < 8; ++i) {
        char& c = upperCrc[crcOffset + i];
        if (c >= 'a' && c <= 'f') c = static_cast<char>(c - 'a' + 'A');
    }
    Envelope upperDecoded;
    TPS_CHECK(DecodeFrame(upperCrc.c_str(), upperDecoded));
    CheckEnvelope(upperDecoded, 1, MsgType::SpeedSync, 1, "payload-data");

    expectRejected(BuildRawFrame("2", "2", "1", "payload-data"));
    expectRejected(BuildRawFrame("0", "2", "1", "payload-data"));
    expectRejected(BuildRawFrame("01", "2", "1", "payload-data"));
    expectRejected(BuildRawFrame("", "2", "1", "payload-data"));
    expectRejected(BuildRawFrame("1", "0", "1", "x"));
    expectRejected(BuildRawFrame("1", "8", "1", "x"));
    expectRejected(BuildRawFrame("1", "9", "1", "x"));
    expectRejected(BuildRawFrame("1", "10", "1", "x"));
    expectRejected(BuildRawFrame("1", "x", "1", "x"));
    expectRejected(BuildRawFrame("1", "2", "4", "x"));
    expectRejected(BuildRawFrame("1", "2", "-1", "x"));
    expectRejected(BuildRawFrame("1", "2", "00", "x"));
    expectRejected(BuildRawFrame("1", "2", "a", "x"));
    expectRejected(BuildRawFrame("1", "2", "1", "bad\\q"));
    expectRejected(BuildRawFrame("1", "2", "1", "trailing\\"));
    expectRejected(BuildRawFrame("1", "2", "1", "line\nbreak"));
    expectRejected(BuildRawFrame("1", "2", "1", "carriage\rreturn"));
    expectRejected(BuildRawFrame("1", "2", "1", "raw|pipe"));

    Envelope rawDecoded;
    const std::string rawEscaped = BuildRawFrame("1", "6", "2", "a\\r\\nb\\0c\\\\d\\pe");
    TPS_CHECK(DecodeFrame(rawEscaped.c_str(), rawDecoded));
    CheckEnvelope(rawDecoded, 1, MsgType::SquadSync, 2, std::string("a\r\nb\0c\\d|e", 10));
}

TPS_TEST(OversizedFramesAreRejected) {
    const std::string maxPayload(940, 'a');
    const std::string maxFrame = EncodeFrame(MakeEnv(1, MsgType::SpeedSync, 0, maxPayload));
    TPS_CHECK(maxFrame.size() == 960);
    TPS_CHECK(IsModFrame(maxFrame.c_str()));
    Envelope decoded = DecodeOk(maxFrame);
    CheckEnvelope(decoded, 1, MsgType::SpeedSync, 0, maxPayload);

    TPS_CHECK(EncodeFrame(MakeEnv(1, MsgType::SpeedSync, 0, std::string(941, 'a'))).empty());
    TPS_CHECK(EncodeFrame(MakeEnv(1, MsgType::SpeedSync, 0, std::string(950, 'a'))).empty());
    TPS_CHECK(EncodeFrame(MakeEnv(1, MsgType::SpeedSync, 0, std::string(100000, 'a'))).empty());

    const std::string expandedFit(470, '\n');
    const std::string fitFrame = EncodeFrame(MakeEnv(1, MsgType::SpeedSync, 0, expandedFit));
    TPS_CHECK(fitFrame.size() == 960);
    Envelope expandedDecoded = DecodeOk(fitFrame);
    CheckEnvelope(expandedDecoded, 1, MsgType::SpeedSync, 0, expandedFit);

    TPS_CHECK(EncodeFrame(MakeEnv(1, MsgType::SpeedSync, 0, std::string(471, '\n'))).empty());
    TPS_CHECK(EncodeFrame(MakeEnv(1, MsgType::SpeedSync, 0, std::string(500, '\n'))).empty());

    const std::string oversized = maxFrame + "aaaa";
    TPS_CHECK(oversized.size() > 960);
    TPS_CHECK(!DecodeFrame(oversized.c_str(), decoded));
    const std::string huge = kMagic + std::string(10000, 'b');
    TPS_CHECK(!DecodeFrame(huge.c_str(), decoded));
}

TPS_TEST(NormalChatPassesThroughBothHooks) {
    TPS_CHECK(!IsModFrame("hello world"));
    TPS_CHECK(!HandleIncomingServerChat("hello world", 2));
    TPS_CHECK(!HandleIncomingClientChat("hello world"));
    TPS_CHECK(!HandleIncomingServerChat("", 1));
    TPS_CHECK(!HandleIncomingClientChat(""));
    TPS_CHECK(g_received.empty());
    TPS_CHECK(CountModdedPeers() == 0);
}

TPS_TEST(SingleplayerBroadcastDispatchesLocallyOnly) {
    InstallCaptureTransport();
    SetLocalClientIndex(2);
    Broadcast(MsgType::SpeedSync, "1.50");
    TPS_CHECK(g_sent.empty());
    TPS_CHECK(g_received.size() == 1);
    if (g_received.size() == 1) CheckCaptured(g_received[0], 2, 2, "1.50");

    ClearObservations();
    Broadcast(MsgType::SquadSync, "squad=1");
    TPS_CHECK(g_sent.empty());
    TPS_CHECK(g_received.size() == 1);
    if (g_received.size() == 1) CheckCaptured(g_received[0], 6, 2, "squad=1");

    ClearObservations();
    SendHelloHandshake();
    TPS_CHECK(g_sent.empty());
    TPS_CHECK(g_received.size() == 1);
    if (g_received.size() == 1) CheckCaptured(g_received[0], 1, 2, "v1");
    TPS_CHECK(CountModdedPeers() == 0);
}

TPS_TEST(AllHandlersForTypeFireInRegistrationOrder) {
    Broadcast(MsgType::PlanRecallNotify, "fanout");
    TPS_CHECK(g_sent.empty());
    TPS_CHECK(g_received.size() == 1);
    if (g_received.size() == 1) CheckCaptured(g_received[0], 7, 0, "fanout");
    TPS_CHECK(g_callOrder.size() == 2);
    if (g_callOrder.size() == 2) {
        TPS_CHECK(g_callOrder[0] == "primary:7");
        TPS_CHECK(g_callOrder[1] == "extra:7");
    }
}

TPS_TEST(ResetClearsSessionStateButKeepsHandlersAndTransport) {
    SetLocalClientIndex(3);
    SetCoopMode(true, true);
    InstallCaptureTransport();
    SendHelloHandshake();
    TPS_CHECK(g_sent.size() == 1);
    if (g_sent.size() == 1) {
        Envelope sent = DecodeOk(g_sent[0]);
        CheckEnvelope(sent, 1, MsgType::Hello, 3, "v1");
    }

    const std::string peer1 = EncodeFrame(MakeEnv(1, MsgType::Hello, 1, "v1"));
    const std::string peer2 = EncodeFrame(MakeEnv(1, MsgType::Hello, 2, "v1"));
    TPS_CHECK(HandleIncomingClientChat(peer1.c_str()));
    TPS_CHECK(HandleIncomingClientChat(peer2.c_str()));
    TPS_CHECK(CountModdedPeers() == 2);
    ClearObservations();

    Reset();
    TPS_CHECK(CountModdedPeers() == 0);
    for (int32_t idx = 0; idx < 4; ++idx) {
        TPS_CHECK(!HasModdedPeer(idx));
    }

    Broadcast(MsgType::SquadSync, "local-after-reset");
    TPS_CHECK(g_sent.empty());
    TPS_CHECK(g_received.size() == 1);
    if (g_received.size() == 1) CheckCaptured(g_received[0], 6, 0, "local-after-reset");

    g_received.clear();
    SetCoopMode(true, false);
    Broadcast(MsgType::SyncRuleRelease, "7");
    TPS_CHECK(g_sent.size() == 1);
    TPS_CHECK(g_received.empty());
    if (g_sent.size() == 1) {
        Envelope sent = DecodeOk(g_sent[0]);
        CheckEnvelope(sent, 1, MsgType::SyncRuleRelease, 0, "7");
    }
}

TPS_TEST(CoopClientBroadcastUsesTransportWithoutLocalDispatch) {
    SetLocalClientIndex(1);
    SetCoopMode(true, false);
    InstallCaptureTransport();
    const std::string payload("state|1\r\n\0end", 13);
    Broadcast(MsgType::MultiActionSync, payload);
    TPS_CHECK(g_received.empty());
    TPS_CHECK(g_callOrder.empty());
    TPS_CHECK(g_sent.size() == 1);
    if (g_sent.size() == 1) {
        const std::string sentFrame = g_sent[0];
        TPS_CHECK(IsModFrame(sentFrame.c_str()));
        Envelope sent = DecodeOk(sentFrame);
        CheckEnvelope(sent, 1, MsgType::MultiActionSync, 1, payload);
        TPS_CHECK(HandleIncomingClientChat(sentFrame.c_str()));
        TPS_CHECK(g_received.size() == 1);
        if (g_received.size() == 1) CheckCaptured(g_received[0], 3, 1, payload);
        TPS_CHECK(HasModdedPeer(1));
        TPS_CHECK(CountModdedPeers() == 1);
    }
}

TPS_TEST(CoopHostBroadcastSendsAndLoopbackFiresOnce) {
    SetCoopMode(true, true);
    InstallCaptureTransport();
    Broadcast(MsgType::SyncRuleSync, "rules=1,2");
    TPS_CHECK(g_received.empty());
    TPS_CHECK(g_sent.size() == 1);
    if (g_sent.size() == 1) {
        Envelope sent = DecodeOk(g_sent[0]);
        CheckEnvelope(sent, 1, MsgType::SyncRuleSync, 0, "rules=1,2");
        TPS_CHECK(HandleIncomingServerChat(g_sent[0].c_str(), 0));
        TPS_CHECK(g_received.size() == 1);
        if (g_received.size() == 1) CheckCaptured(g_received[0], 4, 0, "rules=1,2");
        TPS_CHECK(CountModdedPeers() == 1);
        TPS_CHECK(HasModdedPeer(0));
    }

    ClearObservations();
    SendHelloHandshake();
    TPS_CHECK(g_sent.size() == 1);
    TPS_CHECK(g_received.empty());
    if (g_sent.size() == 1) {
        Envelope hello = DecodeOk(g_sent[0]);
        CheckEnvelope(hello, 1, MsgType::Hello, 0, "v1");
        TPS_CHECK(HandleIncomingServerChat(g_sent[0].c_str(), 0));
        TPS_CHECK(g_received.size() == 1);
        if (g_received.size() == 1) CheckCaptured(g_received[0], 1, 0, "v1");
        TPS_CHECK(CountModdedPeers() == 1);
    }
}

TPS_TEST(CoopBroadcastNeverEmitsInvalidOrWithoutTransport) {
    SetLocalClientIndex(1);
    SetCoopMode(true, false);
    Broadcast(MsgType::SpeedSync, "2.0");
    TPS_CHECK(g_sent.empty());
    TPS_CHECK(g_received.empty());

    InstallCaptureTransport();
    Broadcast(static_cast<MsgType>(0), "x");
    Broadcast(static_cast<MsgType>(8), "x");
    Broadcast(static_cast<MsgType>(255), "x");
    Broadcast(MsgType::SpeedSync, std::string(941, 'a'));
    Broadcast(MsgType::SpeedSync, std::string(500, '\n'));
    TPS_CHECK(g_sent.empty());
    TPS_CHECK(g_received.empty());

    SetLocalClientIndex(99);
    Broadcast(MsgType::SquadSync, "valid-after-invalid-index");
    TPS_CHECK(g_sent.size() == 1);
    if (g_sent.size() == 1) {
        Envelope sent = DecodeOk(g_sent[0]);
        CheckEnvelope(sent, 1, MsgType::SquadSync, 0, "valid-after-invalid-index");
    }
    TPS_CHECK(g_received.empty());
}

TPS_TEST(HandleIncomingServerChatConsumesAndTracksPeers) {
    const std::string hello = EncodeFrame(MakeEnv(1, MsgType::Hello, 2, "v1"));
    TPS_CHECK(HandleIncomingServerChat(hello.c_str(), 2));
    TPS_CHECK(g_received.size() == 1);
    if (g_received.size() == 1) CheckCaptured(g_received[0], 1, 2, "v1");
    TPS_CHECK(HasModdedPeer(2));
    TPS_CHECK(CountModdedPeers() == 1);

    const std::string release = EncodeFrame(MakeEnv(1, MsgType::SyncRuleRelease, 3, "42"));
    TPS_CHECK(HandleIncomingServerChat(release.c_str(), 3));
    TPS_CHECK(g_received.size() == 2);
    if (g_received.size() == 2) CheckCaptured(g_received[1], 5, 3, "42");
    TPS_CHECK(HasModdedPeer(3));
    TPS_CHECK(CountModdedPeers() == 2);

    TPS_CHECK(!HandleIncomingServerChat("normal chat", 1));
    TPS_CHECK(!HandleIncomingServerChat(nullptr, 1));
    TPS_CHECK(g_received.size() == 2);
    TPS_CHECK(CountModdedPeers() == 2);

    const std::string garbled = kMagic + "garbage";
    TPS_CHECK(HandleIncomingServerChat(garbled.c_str(), 1));
    TPS_CHECK(g_received.size() == 2);
    TPS_CHECK(!HasModdedPeer(1));
    TPS_CHECK(CountModdedPeers() == 2);

    const std::string badCrc = WithCorruptedCrc(EncodeFrame(MakeEnv(1, MsgType::SpeedSync, 1, "2.0")));
    TPS_CHECK(HandleIncomingServerChat(badCrc.c_str(), 1));
    TPS_CHECK(g_received.size() == 2);
    TPS_CHECK(!HasModdedPeer(1));
    TPS_CHECK(CountModdedPeers() == 2);

    // The server hook may only have a placeholder sender index; trust the envelope then.
    const std::string fromEnvelope = EncodeFrame(MakeEnv(1, MsgType::SquadSync, 1, "squad"));
    TPS_CHECK(HandleIncomingServerChat(fromEnvelope.c_str(), 0));
    TPS_CHECK(HasModdedPeer(1));
    TPS_CHECK(CountModdedPeers() == 3);
    TPS_CHECK(g_received.size() == 3);
    if (g_received.size() == 3) CheckCaptured(g_received[2], 6, 1, "squad");
}

TPS_TEST(HandleIncomingClientChatConsumesAndTracksPeers) {
    TPS_CHECK(!HandleIncomingClientChat(nullptr));
    TPS_CHECK(!HandleIncomingClientChat("ordinary chat message"));
    TPS_CHECK(g_received.empty());
    TPS_CHECK(CountModdedPeers() == 0);

    const std::string garbled = kMagic + "1|2|9|broken";
    TPS_CHECK(HandleIncomingClientChat(garbled.c_str()));
    TPS_CHECK(g_received.empty());
    TPS_CHECK(CountModdedPeers() == 0);

    const std::string hello = EncodeFrame(MakeEnv(1, MsgType::Hello, 1, "v1"));
    TPS_CHECK(HandleIncomingClientChat(hello.c_str()));
    TPS_CHECK(HandleIncomingClientChat(hello.c_str()));
    TPS_CHECK(g_received.size() == 2);
    if (g_received.size() == 2) {
        CheckCaptured(g_received[0], 1, 1, "v1");
        CheckCaptured(g_received[1], 1, 1, "v1");
    }
    TPS_CHECK(HasModdedPeer(1));
    TPS_CHECK(CountModdedPeers() == 1);

    const std::string speed = EncodeFrame(MakeEnv(1, MsgType::SpeedSync, 2, "2.5"));
    TPS_CHECK(HandleIncomingClientChat(speed.c_str()));
    TPS_CHECK(g_received.size() == 3);
    if (g_received.size() == 3) CheckCaptured(g_received[2], 2, 2, "2.5");
    TPS_CHECK(HasModdedPeer(2));
    TPS_CHECK(CountModdedPeers() == 2);

    const std::string badCrc = WithCorruptedCrc(EncodeFrame(MakeEnv(1, MsgType::SquadSync, 3, "squad")));
    TPS_CHECK(HandleIncomingClientChat(badCrc.c_str()));
    TPS_CHECK(g_received.size() == 3);
    TPS_CHECK(!HasModdedPeer(3));
    TPS_CHECK(CountModdedPeers() == 2);

    TPS_CHECK(!HasModdedPeer(-1));
    TPS_CHECK(!HasModdedPeer(4));
    TPS_CHECK(!HasModdedPeer(0));
}

TPS_TEST(HelloHandshakeAndPeerCounting) {
    SetCoopMode(true, true);
    InstallCaptureTransport();
    SendHelloHandshake();
    TPS_CHECK(g_sent.size() == 1);
    TPS_CHECK(g_received.empty());
    TPS_CHECK(CountModdedPeers() == 0);
    TPS_CHECK(!HasModdedPeer(0));
    if (g_sent.size() == 1) {
        Envelope hello = DecodeOk(g_sent[0]);
        CheckEnvelope(hello, 1, MsgType::Hello, 0, "v1");
        TPS_CHECK(HandleIncomingServerChat(g_sent[0].c_str(), 0));
    }
    TPS_CHECK(HasModdedPeer(0));
    TPS_CHECK(CountModdedPeers() == 1);

    for (int32_t peer = 1; peer < 4; ++peer) {
        const std::string frame = EncodeFrame(MakeEnv(1, MsgType::Hello, peer, "v1"));
        TPS_CHECK(HandleIncomingServerChat(frame.c_str(), peer));
    }
    TPS_CHECK(CountModdedPeers() == 4);
    for (int32_t peer = 0; peer < 4; ++peer) {
        TPS_CHECK(HasModdedPeer(peer));
    }
    TPS_CHECK(!HasModdedPeer(4));
    TPS_CHECK(!HasModdedPeer(-1));

    const std::string duplicate = EncodeFrame(MakeEnv(1, MsgType::Hello, 2, "v1"));
    TPS_CHECK(HandleIncomingClientChat(duplicate.c_str()));
    TPS_CHECK(CountModdedPeers() == 4);
    TPS_CHECK(g_received.size() == 5);

    Reset();
    TPS_CHECK(CountModdedPeers() == 0);
    for (int32_t peer = 0; peer < 4; ++peer) {
        TPS_CHECK(!HasModdedPeer(peer));
    }
}

} // namespace

int main() {
    InstallObservers();
    for (const TestCase& test : Tests()) {
        g_currentTest = test.name;
        ResetForTest();
        const int failuresBefore = g_failures;
        test.fn();
        if (g_failures == failuresBefore) {
            std::cout << "[PASS] " << test.name << '\n';
        } else {
            std::cout << "[FAIL] " << test.name << '\n';
        }
    }
    std::cout << (g_failures == 0 ? "[PASS] " : "[FAIL] ") << Tests().size() << " tests, " << g_checks
              << " checks, " << g_failures << " failures\n";
    return g_failures == 0 ? 0 : 1;
}
