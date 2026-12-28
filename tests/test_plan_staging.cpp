#include "features/plan_staging.h"

#include <cstdint>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace {

namespace ps = tps::plan_staging;
namespace fs = std::filesystem;
using tps::FormationType;
using tps::QueuedAction;
using tps::RawActionWP;
using tps::SingleOpAssignMode;
using tps::SingleOpAssignment;
using tps::SquadGroup;
using tps::SquadSplitSegment;
using tps::StagedPlan;
using tps::StagedTrooperPlan;
using tps::SyncParticipant;
using tps::SyncPointMode;
using tps::SyncPointRule;
using tps::TrooperSnapshot;
using tps::Vec3;
using tps::WaypointActionQueue;

int g_checks = 0;
int g_failures = 0;
const char* g_currentTest = "";

void ReportFailure(const char* file, int line, const std::string& message) {
    ++g_failures;
    std::cerr << "[FAIL] " << g_currentTest << " @ " << file << ":" << line << " : " << message << "\n";
}

#define CHECK(cond)                                                       \
    do {                                                                  \
        ++g_checks;                                                       \
        if (!(cond)) ReportFailure(__FILE__, __LINE__, #cond);            \
    } while (false)

#define CHECK_MSG(cond, msg)                                                          \
    do {                                                                              \
        ++g_checks;                                                                   \
        if (!(cond)) ReportFailure(__FILE__, __LINE__, std::string(#cond) + " -- " + (msg)); \
    } while (false)

// ============================================================================
// Deep comparison helpers
// ============================================================================

bool SameVec3(const Vec3& a, const Vec3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; }

template <typename T, typename Same>
bool SameList(const std::vector<T>& a, const std::vector<T>& b, Same same) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (!same(a[i], b[i])) return false;
    }
    return true;
}

bool SameRawAction(const RawActionWP& a, const RawActionWP& b) {
    return a.type == b.type && a.targetId == b.targetId && SameVec3(a.direction, b.direction) &&
           SameVec3(a.v1, b.v1) && SameVec3(a.v2, b.v2) && a.inventoryItem == b.inventoryItem &&
           a.ownerId == b.ownerId && a.flags == b.flags && a.gocode == b.gocode &&
           SameVec3(a.origin, b.origin) && a.wpIndex == b.wpIndex && a.state == b.state &&
           a.waitForClearTime == b.waitForClearTime;
}

bool SameQueuedAction(const QueuedAction& a, const QueuedAction& b) {
    return a.queueItemId == b.queueItemId && a.actionType == b.actionType &&
           a.targetEntityId == b.targetEntityId && a.inventoryItem == b.inventoryItem &&
           SameVec3(a.direction, b.direction) && SameVec3(a.targetPos, b.targetPos) &&
           SameVec3(a.extraVec, b.extraVec) && a.goCode == b.goCode &&
           a.waitForClearTime == b.waitForClearTime;
}

bool SameQueue(const WaypointActionQueue& a, const WaypointActionQueue& b) {
    return a.trooperId == b.trooperId && a.wpIndex == b.wpIndex && SameVec3(a.anchorPos, b.anchorPos) &&
           a.activeIndex == b.activeIndex && a.completed == b.completed &&
           a.hasNativeFirst == b.hasNativeFirst &&
           SameList(a.items, b.items, SameQueuedAction);
}

bool SameParticipant(const SyncParticipant& a, const SyncParticipant& b) {
    return a.trooperId == b.trooperId && a.wpIndex == b.wpIndex && SameVec3(a.anchorPos, b.anchorPos) &&
           a.isTriggerOnly == b.isTriggerOnly && a.arrived == b.arrived;
}

bool SameSyncRule(const SyncPointRule& a, const SyncPointRule& b) {
    return a.syncId == b.syncId && a.label == b.label && a.mode == b.mode && a.delayMs == b.delayMs &&
           a.satisfiedAtMs == b.satisfiedAtMs && a.released == b.released &&
           SameList(a.participants, b.participants, SameParticipant);
}

bool SameSplit(const SquadSplitSegment& a, const SquadSplitSegment& b) {
    return a.splitWpIndex == b.splitWpIndex && a.mergeWpIndex == b.mergeWpIndex &&
           a.autoSyncAtMerge == b.autoSyncAtMerge && a.mergeSyncId == b.mergeSyncId;
}

bool SameSingleOp(const SingleOpAssignment& a, const SingleOpAssignment& b) {
    return a.leaderWpIndex == b.leaderWpIndex && a.targetEntityId == b.targetEntityId &&
           a.actionType == b.actionType && a.mode == b.mode && a.assignedTrooperId == b.assignedTrooperId;
}

bool SameSquad(const SquadGroup& a, const SquadGroup& b) {
    return a.squadId == b.squadId && a.name == b.name && a.memberIds == b.memberIds &&
           a.formation == b.formation && a.spacing == b.spacing && a.active == b.active &&
           SameList(a.splits, b.splits, SameSplit) && SameList(a.singleOps, b.singleOps, SameSingleOp);
}

bool SameTrooperPlan(const StagedTrooperPlan& a, const StagedTrooperPlan& b) {
    return a.trooperId == b.trooperId && a.trooperName == b.trooperName &&
           SameList(a.waypoints, b.waypoints, SameVec3) &&
           SameList(a.nativeActions, b.nativeActions, SameRawAction);
}

bool SamePlan(const StagedPlan& a, const StagedPlan& b) {
    return a.formatVersion == b.formatVersion && a.slotId == b.slotId && a.displayName == b.displayName &&
           a.mapKey == b.mapKey && a.savedAtIso == b.savedAtIso &&
           SameList(a.troopers, b.troopers, SameTrooperPlan) &&
           SameList(a.multiActions, b.multiActions, SameQueue) &&
           SameList(a.syncRules, b.syncRules, SameSyncRule) &&
           SameList(a.squads, b.squads, SameSquad);
}

// ============================================================================
// Test data builders
// ============================================================================

RawActionWP MakeFullActionA() {
    RawActionWP a;
    a.type = 7;
    a.targetId = 0xDEADBEEFu;
    a.direction = Vec3{-1.5f, 0.25f, 0.75f};
    a.v1 = Vec3{10.5f, 20.25f, -30.125f};
    a.v2 = Vec3{100.0f, 0.0f, -0.5f};
    a.inventoryItem = -3;
    a.ownerId = 4000000000u;
    a.flags = 0x12345678u;
    a.gocode = -42;
    a.origin = Vec3{5.5f, 6.25f, 7.125f};
    a.wpIndex = 5;
    a.state = 2;
    a.waitForClearTime = 32767;
    return a;
}

RawActionWP MakeFullActionB() {
    RawActionWP a;
    a.type = -1;
    a.targetId = 0u;
    a.direction = Vec3{0.1f, -0.2f, 0.3f};
    a.v1 = Vec3{-1e-6f, 1e20f, 12345.678f};
    a.v2 = Vec3{0.0f, 0.0f, 0.0f};
    a.inventoryItem = std::numeric_limits<int32_t>::max();
    a.ownerId = 0xFFFFFFFFu;
    a.flags = 0xFFFFFFFFu;
    a.gocode = std::numeric_limits<int32_t>::min();
    a.origin = Vec3{-987.6543f, 3.14159265f, 2.5f};
    a.wpIndex = -1;
    a.state = -7;
    a.waitForClearTime = std::numeric_limits<int16_t>::min();
    return a;
}

QueuedAction MakeQueuedActionA() {
    QueuedAction item;
    item.queueItemId = 501;
    item.actionType = 3;
    item.targetEntityId = 0xFEEDFACEu;
    item.inventoryItem = 9;
    item.direction = Vec3{0.5f, -0.5f, 0.25f};
    item.targetPos = Vec3{12.5f, 3.25f, -8.75f};
    item.extraVec = Vec3{-0.125f, 100.5f, 0.0f};
    item.goCode = -7;
    item.waitForClearTime = 1500;
    return item;
}

QueuedAction MakeQueuedActionB() {
    QueuedAction item;
    item.queueItemId = 502;
    item.actionType = 12;
    item.targetEntityId = 0u;
    item.inventoryItem = -2;
    item.direction = Vec3{0.0f, 1.0f, 0.0f};
    item.targetPos = Vec3{-3.5f, 4.5f, -5.5f};
    item.extraVec = Vec3{6.5f, -7.5f, 8.5f};
    item.goCode = 2147483647;
    item.waitForClearTime = -1;
    return item;
}

StagedPlan MakeBasePlan(const std::string& marker) {
    StagedPlan p;
    p.formatVersion = 1;
    p.slotId = "base_slot";
    p.displayName = "Base " + marker;
    p.mapKey = "base_map";
    p.savedAtIso = "2026-01-01T00:00:00Z";
    return p;
}

StagedPlan MakeTinyPlan(const std::string& marker) {
    StagedPlan p = MakeBasePlan(marker);
    StagedTrooperPlan t;
    t.trooperId = 1;
    t.trooperName = "Name " + marker;
    t.waypoints.push_back(Vec3{1.0f, 2.0f, 3.0f});
    t.nativeActions.push_back(MakeFullActionA());
    p.troopers.push_back(t);
    return p;
}

StagedPlan BuildRichPlan() {
    StagedPlan plan;
    plan.formatVersion = 1;
    plan.slotId = "named_alpha";
    plan.displayName = "中文战术方案：门后突入 \"Alpha\" \\ 😀\n第二行\t制表";
    plan.displayName.push_back('\x01');
    plan.displayName.push_back('\x7F');
    plan.mapKey = "map_alpha";
    plan.savedAtIso = "2026-12-27T08:09:10Z";

    StagedTrooperPlan t1;
    t1.trooperId = 101;
    t1.trooperName = "张小雷·突击手 \"一号\" 😀";
    t1.waypoints = {Vec3{0.0f, 0.0f, 0.0f}, Vec3{1.25f, -2.5f, 0.1f},
                    Vec3{-987.6543f, 12345.678f, 3.14159265f}, Vec3{1e-6f, 1e20f, 2.0f}};
    t1.nativeActions = {MakeFullActionA(), MakeFullActionB()};
    plan.troopers.push_back(t1);

    StagedTrooperPlan t2;
    t2.trooperId = 205;
    t2.trooperName = "李四·狙击手";
    plan.troopers.push_back(t2);

    WaypointActionQueue q1;
    q1.trooperId = 101;
    q1.wpIndex = 2;
    q1.anchorPos = Vec3{1.5f, -2.25f, 0.75f};
    q1.activeIndex = 1;
    q1.completed = false;
    q1.hasNativeFirst = true;
    q1.items = {MakeQueuedActionA(), MakeQueuedActionB()};
    plan.multiActions.push_back(q1);

    WaypointActionQueue q2;
    q2.trooperId = 205;
    q2.wpIndex = -1;
    q2.anchorPos = Vec3{-8.5f, 9.25f, -10.125f};
    q2.activeIndex = 0;
    q2.completed = true;
    plan.multiActions.push_back(q2);

    SyncPointRule r1;
    r1.syncId = 1;
    r1.label = "等待破门：一号就位";
    r1.mode = SyncPointMode::WaitForTarget;
    r1.delayMs = 250;
    r1.satisfiedAtMs = 123456;
    r1.released = true;
    SyncParticipant p1;
    p1.trooperId = 101;
    p1.wpIndex = 2;
    p1.anchorPos = Vec3{1.5f, 2.5f, 3.5f};
    p1.isTriggerOnly = false;
    p1.arrived = true;
    SyncParticipant p2;
    p2.trooperId = 205;
    p2.wpIndex = 0;
    p2.anchorPos = Vec3{-4.5f, 6.5f, 7.5f};
    p2.isTriggerOnly = true;
    p2.arrived = false;
    r1.participants = {p1, p2};
    plan.syncRules.push_back(r1);

    SyncPointRule r2;
    r2.syncId = 2;
    r2.label = "全队屏障 \"B\" \\ line\nbreak";
    r2.mode = SyncPointMode::AllReachBarrier;
    r2.delayMs = 10000;
    r2.satisfiedAtMs = -1;
    r2.released = false;
    SyncParticipant p3;
    p3.trooperId = 101;
    p3.wpIndex = 5;
    p3.anchorPos = Vec3{11.5f, -12.5f, 13.5f};
    p3.isTriggerOnly = false;
    p3.arrived = false;
    SyncParticipant p4;
    p4.trooperId = 205;
    p4.wpIndex = 3;
    p4.anchorPos = Vec3{-14.5f, 15.5f, 16.5f};
    p4.isTriggerOnly = true;
    p4.arrived = true;
    r2.participants = {p3, p4};
    plan.syncRules.push_back(r2);

    SyncPointRule r3;
    r3.syncId = 3;
    r3.label = "空规则";
    r3.mode = SyncPointMode::AllReachBarrier;
    plan.syncRules.push_back(r3);

    SquadGroup s1;
    s1.squadId = 11;
    s1.name = "阿尔法小队 \"Alpha\" 😀";
    s1.memberIds = {101u, 205u};
    s1.formation = FormationType::Wedge;
    s1.spacing = 1.25f;
    s1.active = true;
    SquadSplitSegment split1;
    split1.splitWpIndex = 2;
    split1.mergeWpIndex = -1;
    split1.autoSyncAtMerge = false;
    split1.mergeSyncId = 0;
    SquadSplitSegment split2;
    split2.splitWpIndex = 4;
    split2.mergeWpIndex = 6;
    split2.autoSyncAtMerge = true;
    split2.mergeSyncId = 2;
    s1.splits = {split1, split2};
    SingleOpAssignment op1;
    op1.leaderWpIndex = 3;
    op1.targetEntityId = 0xCAFEBABEu;
    op1.actionType = 9;
    op1.mode = SingleOpAssignMode::AutoBest;
    op1.assignedTrooperId = 101;
    SingleOpAssignment op2;
    op2.leaderWpIndex = -1;
    op2.targetEntityId = 0;
    op2.actionType = 0;
    op2.mode = SingleOpAssignMode::Manual;
    op2.assignedTrooperId = 205;
    s1.singleOps = {op1, op2};
    plan.squads.push_back(s1);

    SquadGroup s2;
    s2.squadId = 12;
    s2.name = "Bravo";
    s2.memberIds = {205u};
    s2.formation = FormationType::Line;
    s2.spacing = 0.5f;
    s2.active = false;
    plan.squads.push_back(s2);

    const FormationType allFormations[] = {FormationType::Column, FormationType::DoubleColumn,
                                           FormationType::Line, FormationType::Wedge,
                                           FormationType::Staggered};
    for (int i = 0; i < 5; ++i) {
        SquadGroup s;
        s.squadId = static_cast<uint32_t>(20 + i);
        s.name = "队列-" + std::to_string(i);
        s.memberIds = {101u, 205u};
        s.formation = allFormations[i];
        s.spacing = 1.0f + 0.25f * static_cast<float>(i);
        s.active = (i % 2) == 0;
        plan.squads.push_back(s);
    }
    return plan;
}

TrooperSnapshot MakeLocalTrooper(uint32_t id, const std::string& name) {
    TrooperSnapshot t;
    t.entityId = id;
    t.name = name;
    t.origin = Vec3{1.0f, 2.0f, 3.0f};
    t.aimDir = Vec3{0.0f, 0.0f, 1.0f};
    t.ownerMask = 1u;
    t.colorIndex = 2u;
    t.controllable = true;
    t.localControlled = true;
    t.crouched = true;
    t.health = 87.5f;
    return t;
}

TrooperSnapshot MakeRemoteTrooper(uint32_t id, const std::string& name) {
    TrooperSnapshot t;
    t.entityId = id;
    t.name = name;
    t.origin = Vec3{-9.0f, -8.0f, -7.0f};
    t.ownerMask = 2u;
    t.colorIndex = 5u;
    t.controllable = true; // Deliberately true: only localControlled decides ownership.
    t.localControlled = false;
    t.health = 100.0f;
    return t;
}

// ============================================================================
// Filesystem / text helpers
// ============================================================================

struct TempDir {
    fs::path path;

    explicit TempDir(const std::string& tag) {
        static int counter = 0;
        ++counter;
        const long long stamp = static_cast<long long>(std::time(nullptr));
        path = fs::temp_directory_path() /
               ("tps_plan_staging_" + tag + "_" + std::to_string(stamp) + "_" + std::to_string(counter));
        std::error_code ec;
        fs::remove_all(path, ec);
        fs::create_directories(path, ec);
    }

    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }

    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
};

std::string ReadText(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) return {};
    std::string data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return data;
}

bool WriteText(const fs::path& path, const std::string& data) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return false;
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
    return out.good();
}

std::vector<fs::path> CollectRegularFiles(const fs::path& root) {
    std::vector<fs::path> files;
    std::error_code ec;
    fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec);
    const fs::recursive_directory_iterator end;
    if (ec) return files;
    for (; it != end; it.increment(ec)) {
        if (ec) break;
        std::error_code fileEc;
        if (it->is_regular_file(fileEc) && !fileEc) files.push_back(it->path());
    }
    return files;
}

bool ReplaceFirst(std::string& text, const std::string& from, const std::string& to) {
    const size_t pos = text.find(from);
    if (pos == std::string::npos) return false;
    text.replace(pos, from.size(), to);
    return true;
}

bool IsAllDigits(const std::string& s, size_t pos, size_t len) {
    if (pos + len > s.size()) return false;
    for (size_t i = 0; i < len; ++i) {
        const char c = s[pos + i];
        if (c < '0' || c > '9') return false;
    }
    return true;
}

int ParseDigits(const std::string& s, size_t pos, size_t len) {
    int value = 0;
    for (size_t i = 0; i < len; ++i) value = value * 10 + (s[pos + i] - '0');
    return value;
}

long long DaysFromCivil(int year, unsigned month, unsigned day) {
    year -= month <= 2 ? 1 : 0;
    const int era = (year >= 0 ? year : year - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(year - era * 400);
    const unsigned shiftedMonth = month > 2 ? month - 3 : month + 9;
    const unsigned doy = (153u * shiftedMonth + 2u) / 5u + day - 1u;
    const unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    return static_cast<long long>(era) * 146097LL + static_cast<long long>(doe) - 719468LL;
}

bool ParseIsoUtcSeconds(const std::string& s, long long& outSeconds) {
    if (s.size() != 20) return false;
    if (s[4] != '-' || s[7] != '-' || s[10] != 'T' || s[13] != ':' || s[16] != ':' || s[19] != 'Z') {
        return false;
    }
    if (!IsAllDigits(s, 0, 4) || !IsAllDigits(s, 5, 2) || !IsAllDigits(s, 8, 2) ||
        !IsAllDigits(s, 11, 2) || !IsAllDigits(s, 14, 2) || !IsAllDigits(s, 17, 2)) {
        return false;
    }
    const int year = ParseDigits(s, 0, 4);
    const int month = ParseDigits(s, 5, 2);
    const int day = ParseDigits(s, 8, 2);
    const int hour = ParseDigits(s, 11, 2);
    const int minute = ParseDigits(s, 14, 2);
    const int second = ParseDigits(s, 17, 2);
    if (month < 1 || month > 12 || day < 1 || day > 31 || hour > 23 || minute > 59 || second > 59) {
        return false;
    }
    outSeconds = DaysFromCivil(year, static_cast<unsigned>(month), static_cast<unsigned>(day)) * 86400LL +
                 static_cast<long long>(hour) * 3600LL + static_cast<long long>(minute) * 60LL + second;
    return true;
}

void ExpectRejected(const std::string& input, const std::string& label) {
    StagedPlan sentinel;
    sentinel.formatVersion = 99;
    sentinel.slotId = "__unchanged__";
    sentinel.displayName = "keep";
    sentinel.mapKey = "keep_map";
    sentinel.troopers.push_back(StagedTrooperPlan{});
    StagedPlan out = sentinel;
    bool accepted = false;
    try {
        accepted = ps::DeserializePlan(input, out);
    } catch (...) {
        ReportFailure(__FILE__, __LINE__, "DeserializePlan threw for: " + label);
        return;
    }
    ++g_checks;
    if (accepted) ReportFailure(__FILE__, __LINE__, "expected rejection: " + label);
    ++g_checks;
    if (!SamePlan(out, sentinel)) ReportFailure(__FILE__, __LINE__, "output mutated on rejection: " + label);
}

// ============================================================================
// Tests
// ============================================================================

void TestSerializeRoundTrip() {
    const StagedPlan rich = BuildRichPlan();
    const std::string json = ps::SerializePlan(rich);

    CHECK(!json.empty());
    CHECK(json.front() == '{');
    CHECK(json.back() == '\n');
    CHECK(json.find("\"formatVersion\": 1") != std::string::npos);
    CHECK(json.find("\"slotId\": \"named_alpha\"") != std::string::npos);
    CHECK(json.find("\"displayName\"") != std::string::npos);
    CHECK(json.find("\"mapKey\": \"map_alpha\"") != std::string::npos);
    CHECK(json.find("\"savedAtIso\": \"2026-12-27T08:09:10Z\"") != std::string::npos);
    CHECK(json.find("\"troopers\"") != std::string::npos);
    CHECK(json.find("\"multiActions\"") != std::string::npos);
    CHECK(json.find("\"syncRules\"") != std::string::npos);
    CHECK(json.find("\"squads\"") != std::string::npos);
    CHECK(json.find("\"gocode\"") != std::string::npos);
    CHECK(json.find("\"waitForClearTime\"") != std::string::npos);
    CHECK(json.find("\"autoSyncAtMerge\"") != std::string::npos);
    CHECK(json.find("\"assignedTrooperId\"") != std::string::npos);
    CHECK(json.find("中文战术方案") != std::string::npos); // UTF-8 stays readable.
    CHECK(json.find("\\\"Alpha\\\"") != std::string::npos);
    CHECK(json.find("\\n") != std::string::npos);
    CHECK(json.find("\\t") != std::string::npos);
    CHECK(json.find("\\u0001") != std::string::npos);
    CHECK(json.find('\x01') == std::string::npos);
    CHECK(json.find('\x7F') == std::string::npos);
    size_t lineCount = 0;
    for (const char c : json) {
        if (c == '\n') ++lineCount;
    }
    CHECK(lineCount > 100); // Pretty printed, human readable.

    StagedPlan out;
    CHECK(ps::DeserializePlan(json, out));
    CHECK(SamePlan(rich, out));
    CHECK(out.troopers.size() == 2u);
    CHECK(out.multiActions.size() == 2u);
    CHECK(out.syncRules.size() == 3u);
    CHECK(out.squads.size() == 7u);
    CHECK(out.troopers[0].waypoints[2].x == -987.6543f);
    CHECK(out.troopers[0].nativeActions[0].waitForClearTime == 32767);
    CHECK(out.troopers[0].nativeActions[1].waitForClearTime == std::numeric_limits<int16_t>::min());
    CHECK(out.troopers[0].nativeActions[1].gocode == std::numeric_limits<int32_t>::min());
    CHECK(out.troopers[1].waypoints.empty());
    CHECK(out.troopers[1].nativeActions.empty());
    CHECK(out.multiActions[1].completed);
    CHECK(out.multiActions[1].items.empty());
    CHECK(out.syncRules[0].released);
    CHECK(out.syncRules[1].participants[1].arrived);
    CHECK(out.squads[0].splits[0].mergeWpIndex == -1);
    CHECK(out.squads[0].singleOps[1].mode == SingleOpAssignMode::Manual);

    // Serialization is deterministic.
    CHECK(ps::SerializePlan(out) == json);

    // Trailing JSON whitespace is accepted.
    StagedPlan trailingOut;
    CHECK(ps::DeserializePlan(json + " \t\r\n", trailingOut));
    CHECK(SamePlan(rich, trailingOut));

    // Empty plan round-trips too.
    StagedPlan emptyPlan = MakeBasePlan("empty");
    const std::string emptyJson = ps::SerializePlan(emptyPlan);
    CHECK(emptyJson.find("\"troopers\": []") != std::string::npos);
    CHECK(emptyJson.find("\"multiActions\": []") != std::string::npos);
    CHECK(emptyJson.find("\"syncRules\": []") != std::string::npos);
    CHECK(emptyJson.find("\"squads\": []") != std::string::npos);
    StagedPlan emptyOut;
    CHECK(ps::DeserializePlan(emptyJson, emptyOut));
    CHECK(SamePlan(emptyPlan, emptyOut));

    // Non-finite floats are not valid JSON; they are safely written as zero.
    StagedPlan odd = MakeTinyPlan("nonfinite");
    const float nanValue = std::numeric_limits<float>::quiet_NaN();
    odd.troopers[0].waypoints[0].x = nanValue;
    const std::string oddJson = ps::SerializePlan(odd);
    CHECK(oddJson.find("nan") == std::string::npos);
    CHECK(oddJson.find("inf") == std::string::npos);
    StagedPlan oddOut;
    CHECK(ps::DeserializePlan(oddJson, oddOut));
    CHECK(oddOut.troopers[0].waypoints[0].x == 0.0f);

    // Backwards compatibility: v1.0 JSON without hasNativeFirst defaults to false.
    StagedPlan legacy = BuildRichPlan();
    legacy.multiActions[0].hasNativeFirst = true;
    std::string legacyJson = ps::SerializePlan(legacy);
    CHECK(ReplaceFirst(legacyJson, "\"hasNativeFirst\": true,\n", ""));
    StagedPlan legacyOut;
    CHECK(ps::DeserializePlan(legacyJson, legacyOut));
    CHECK(legacyOut.multiActions.size() == 2u);
    CHECK(legacyOut.multiActions[0].hasNativeFirst == false);
    CHECK(legacyOut.multiActions[1].hasNativeFirst == false);
}

void TestUnicodeEscapesAndBom() {
    StagedPlan p = MakeTinyPlan(" escapes");
    const std::string rawName = std::string("A\b\f\r\n\t\"\\/") + "中文😀" + std::string(1, '\x01');
    p.displayName = rawName;
    p.slotId = "unicode/slot";
    p.troopers[0].trooperName = "突击队员·中文名😀";
    const std::string json = ps::SerializePlan(p);
    CHECK(json.find("中文😀") != std::string::npos);
    CHECK(json.find("突击队员·中文名😀") != std::string::npos);
    CHECK(json.find("\\b") != std::string::npos);
    CHECK(json.find("\\f") != std::string::npos);
    CHECK(json.find("\\r") != std::string::npos);
    CHECK(json.find("\\n") != std::string::npos);
    CHECK(json.find("\\t") != std::string::npos);
    CHECK(json.find("\\\"") != std::string::npos);
    CHECK(json.find("\\\\") != std::string::npos);
    CHECK(json.find("\\u0001") != std::string::npos);

    StagedPlan out;
    CHECK(ps::DeserializePlan(json, out));
    CHECK(SamePlan(p, out));
    CHECK(out.displayName == rawName);
    CHECK(out.troopers[0].trooperName == "突击队员·中文名😀");

    // \u escapes (including a surrogate pair), \/ and escaped ASCII decode correctly.
    std::string escaped = json;
    const std::string unicodeLiteral = "中文😀";
    const size_t pos = escaped.find(unicodeLiteral);
    CHECK(pos != std::string::npos);
    if (pos != std::string::npos) {
        escaped.replace(pos, unicodeLiteral.size(), "\\u4E2D\\u6587\\uD83D\\uDE00");
    }
    CHECK(ReplaceFirst(escaped, "\"unicode/slot\"", "\"unicode\\/sl\\u006F\\u0074\""));
    StagedPlan escapedOut;
    CHECK(ps::DeserializePlan(escaped, escapedOut));
    CHECK(SamePlan(escapedOut, p));

    // UTF-8 BOM at the start is tolerated.
    StagedPlan bomOut;
    CHECK(ps::DeserializePlan(std::string("\xEF\xBB\xBF") + json, bomOut));
    CHECK(SamePlan(bomOut, p));

    // Invalid UTF-8, lone surrogates, bad escapes and raw control bytes are rejected.
    std::string invalidUtf8 = json;
    const size_t rawPos = invalidUtf8.find("突击队员·中文名😀");
    CHECK(rawPos != std::string::npos);
    if (rawPos != std::string::npos) {
        std::string bad = invalidUtf8;
        bad.replace(rawPos, std::string("突击队员·中文名😀").size(), std::string(1, static_cast<char>(0xFF)));
        ExpectRejected(bad, "raw invalid UTF-8 byte");
        bad = invalidUtf8;
        bad.replace(rawPos, std::string("突击队员·中文名😀").size(), std::string("bad\nname"));
        ExpectRejected(bad, "raw newline control character in string");
        bad = invalidUtf8;
        bad.replace(rawPos, std::string("突击队员·中文名😀").size(), "\\uD83D");
        ExpectRejected(bad, "lone high surrogate");
        bad = invalidUtf8;
        bad.replace(rawPos, std::string("突击队员·中文名😀").size(), "\\uDE00");
        ExpectRejected(bad, "lone low surrogate");
        bad = invalidUtf8;
        bad.replace(rawPos, std::string("突击队员·中文名😀").size(), "\\uD83D\\u0041");
        ExpectRejected(bad, "high surrogate followed by non-surrogate");
        bad = invalidUtf8;
        bad.replace(rawPos, std::string("突击队员·中文名😀").size(), "\\q");
        ExpectRejected(bad, "unknown escape");
        bad = invalidUtf8;
        bad.replace(rawPos, std::string("突击队员·中文名😀").size(), "\\u12G4");
        ExpectRejected(bad, "invalid hex in unicode escape");
        bad = invalidUtf8;
        bad.replace(rawPos, std::string("突击队员·中文名😀").size(), "\\u12");
        ExpectRejected(bad, "truncated unicode escape");

        // Overlong UTF-8 encoding for '/' (C0 AF) is rejected.
        bad = invalidUtf8;
        bad.replace(rawPos, std::string("突击队员·中文名😀").size(), std::string("\xC0\xAF", 2));
        ExpectRejected(bad, "overlong UTF-8");
    }
}

void TestCorruptedInputRejected() {
    const StagedPlan rich = BuildRichPlan();
    const std::string valid = ps::SerializePlan(rich);
    const std::string tiny = ps::SerializePlan(MakeTinyPlan("tiny"));

    ExpectRejected("", "empty input");
    ExpectRejected("   \t\r\n ", "whitespace only");
    ExpectRejected(std::string("\0\0", 2), "binary NUL bytes");
    ExpectRejected("null", "top-level null");
    ExpectRejected("[]", "top-level array");
    ExpectRejected("{}", "empty object");
    ExpectRejected("1", "top-level number");
    ExpectRejected("\"hello\"", "top-level string");
    ExpectRejected("true", "top-level bool");
    ExpectRejected("{\"formatVersion\":1}", "missing fields");
    ExpectRejected("x" + valid, "leading garbage");
    ExpectRejected(valid + "x", "trailing garbage");
    ExpectRejected(valid + "{}", "trailing second object");
    ExpectRejected(valid + ",", "trailing comma at root");

    const size_t length = valid.size();
    CHECK(length > 16u);
    const std::vector<size_t> cuts = {1u, 2u, 10u, length / 4u, length / 3u, length / 2u, length - 3u};
    for (const size_t cut : cuts) {
        ExpectRejected(valid.substr(0, cut), "truncated to " + std::to_string(cut));
    }

    auto rejectedVariant = [&](const std::string& base, const std::string& from, const std::string& to,
                               const std::string& label) {
        std::string mutated = base;
        const bool replaced = ReplaceFirst(mutated, from, to);
        ++g_checks;
        if (!replaced) {
            ReportFailure(__FILE__, __LINE__, "test replacement failed: " + label);
            return;
        }
        ExpectRejected(mutated, label);
    };

    // Wrong format versions and malformed numbers.
    rejectedVariant(valid, "\"formatVersion\": 1", "\"formatVersion\": 2", "version 2");
    rejectedVariant(valid, "\"formatVersion\": 1", "\"formatVersion\": 0", "version 0");
    rejectedVariant(valid, "\"formatVersion\": 1", "\"formatVersion\": 999", "version 999");
    rejectedVariant(valid, "\"formatVersion\": 1", "\"formatVersion\": -1", "negative version");
    rejectedVariant(valid, "\"formatVersion\": 1", "\"formatVersion\": \"1\"", "string version");
    rejectedVariant(valid, "\"formatVersion\": 1", "\"formatVersion\": 1.5", "fractional version");
    rejectedVariant(valid, "\"formatVersion\": 1", "\"formatVersion\": 01", "leading zero number");
    rejectedVariant(valid, "\"formatVersion\": 1", "\"formatVersion\": +1", "leading plus number");
    rejectedVariant(valid, "\"formatVersion\": 1", "\"formatVersion\": 1.", "trailing decimal point");
    rejectedVariant(valid, "\"formatVersion\": 1", "\"formatVersion\": null", "null version");
    rejectedVariant(valid, "\"formatVersion\": 1", "\"formatVersion\": NaN", "NaN literal");
    rejectedVariant(valid, "\"formatVersion\": 1", "\"formatVersion\": Infinity", "Infinity literal");

    // Unknown and duplicate keys, missing fields.
    rejectedVariant(valid, "\"formatVersion\": 1", "\"formatVersion\": 1, \"bogus\": true", "unknown root field");
    rejectedVariant(valid, "\"formatVersion\": 1", "\"formatVersion\": 1, \"formatVersion\": 1", "duplicate root key");
    rejectedVariant(valid, "\"slotId\": \"named_alpha\",", "", "missing slotId");
    rejectedVariant(valid, "\"mapKey\": \"map_alpha\",", "", "missing mapKey");
    rejectedVariant(valid, "\"savedAtIso\": \"2026-12-27T08:09:10Z\",", "", "missing savedAtIso");
    rejectedVariant(valid, "\"displayName\": ", "\"unused\": ", "renamed displayName");
    rejectedVariant(valid, "\"released\": true", "\"released\": true, \"bogus\": 0", "unknown nested field");
    rejectedVariant(valid, "\"released\": true", "\"released\": true, \"released\": false", "duplicate nested key");

    // Wrong value types and integer range violations.
    rejectedVariant(valid, "\"released\": true", "\"released\": 1", "number for bool");
    rejectedVariant(valid, "\"completed\": false", "\"completed\": \"false\"", "string for bool");
    rejectedVariant(valid, "\"wpIndex\": 5", "\"wpIndex\": \"5\"", "string for int");
    rejectedVariant(valid, "\"wpIndex\": 5", "\"wpIndex\": 5.5", "fractional int");
    rejectedVariant(valid, "\"wpIndex\": 5", "\"wpIndex\": 5e0", "exponent for int");
    rejectedVariant(valid, "\"waitForClearTime\": 32767", "\"waitForClearTime\": 40000", "int16 overflow");
    rejectedVariant(valid, "\"waitForClearTime\": 32767", "\"waitForClearTime\": -40000", "int16 underflow");
    rejectedVariant(valid, "\"flags\": 305419896", "\"flags\": 4294967296", "uint32 overflow");
    rejectedVariant(valid, "\"flags\": 305419896", "\"flags\": -1", "negative for uint32");
    rejectedVariant(valid, "\"trooperId\": 101", "\"trooperId\": -5", "negative trooper id");
    rejectedVariant(valid, "\"targetId\": 3735928559", "\"targetId\": 4294967296", "target id overflow");
    rejectedVariant(valid, "\"spacing\": 1.25", "\"spacing\": \"1.25\"", "string for float");
    rejectedVariant(valid, "\"spacing\": 1.25", "\"spacing\": 1e999", "float overflow");
    rejectedVariant(valid, "\"spacing\": 1.25", "\"spacing\": null", "null for float");
    rejectedVariant(valid, "\"troopers\": [", "\"troopers\": {", "object for array");
    rejectedVariant(tiny, "\"multiActions\": []", "\"multiActions\": {}", "object for empty array");
    rejectedVariant(tiny, "\"multiActions\": []", "\"multiActions\": [1]", "wrong array item type");
    rejectedVariant(tiny, "\"multiActions\": []", "\"multiActions\": [,]", "array leading comma");
    rejectedVariant(tiny, "\"squads\": []", "\"squads\": [],", "trailing comma before closing brace");

    // Invalid enums are rejected rather than producing out-of-range enum values.
    rejectedVariant(valid, "\"formation\": 3", "\"formation\": 9", "invalid formation enum");
    rejectedVariant(valid, "\"formation\": 3", "\"formation\": -1", "negative formation enum");
    rejectedVariant(valid, "\"mode\": 0", "\"mode\": 9", "invalid sync mode enum");
    rejectedVariant(valid, "\"mode\": 0", "\"mode\": 1.0", "fractional enum");

    // Strict grammar details.
    rejectedVariant(tiny, "\"formatVersion\": 1", "\"formatVersion\": 1,", "double comma in object");
    rejectedVariant(tiny, "\"trooperId\": 1,", "\"trooperId\": 1", "missing comma between fields");
    rejectedVariant(tiny, "\"troopers\": [", "\"troopers\": [}", "mismatched bracket");

    // Pathologically deep nesting must fail cleanly instead of exhausting the stack.
    ExpectRejected(std::string(20000, '[') + std::string(20000, ']'), "deeply nested arrays");
    ExpectRejected(std::string(20000, '{') + std::string(20000, '}'), "deeply nested objects");

    // A valid tiny document still parses after all the negative cases.
    StagedPlan okOut;
    CHECK(ps::DeserializePlan(tiny, okOut));
    CHECK(SamePlan(okOut, MakeTinyPlan("tiny")));
}

void TestPathTraversalSanitization() {
    TempDir tmp("traversal");
    const fs::path base = tmp.path / "plans";
    ps::Init(base.wstring());
    ps::OnMapLoaded("../escaped_map");

    StagedPlan plan = MakeTinyPlan("escape");
    plan.mapKey = "will_be_overridden";
    CHECK(ps::SavePlanToSlot("../escaped_slot", "../Display", plan));

    // A naive implementation would have written outside `plans/`.
    CHECK(!fs::exists(tmp.path / "escaped_map"));
    CHECK(!fs::exists(tmp.path / "escaped_slot.json"));

    const std::vector<fs::path> files = CollectRegularFiles(tmp.path);
    CHECK(files.size() == 1u);
    if (files.size() == 1u) {
        std::error_code ec;
        const fs::path rel = fs::relative(files[0], base, ec);
        CHECK(!ec);
        CHECK(!rel.is_absolute());
        size_t components = 0;
        for (const auto& part : rel) {
            const std::string name = part.string();
            CHECK(name != "." && name != "..");
            CHECK(name.find("..") == std::string::npos);
            CHECK(name.find('/') == std::string::npos);
            CHECK(name.find('\\') == std::string::npos);
            CHECK(name.find(':') == std::string::npos);
            ++components;
        }
        CHECK(components == 2u);
        CHECK(files[0].extension() == ".json");
    }

    auto listed = ps::ListSlotsForCurrentMap();
    CHECK(listed.size() == 1u);
    if (listed.size() == 1u) {
        CHECK(listed[0].slotId == "../escaped_slot");
        CHECK(listed[0].displayName == "../Display");
        CHECK(listed[0].trooperCount == 1u);
    }

    StagedPlan loaded;
    CHECK(ps::LoadPlanFromSlot("../escaped_slot", loaded));
    CHECK(loaded.slotId == "../escaped_slot");
    CHECK(loaded.displayName == "../Display");
    CHECK(loaded.mapKey == "../escaped_map");
    CHECK(loaded.troopers.size() == 1u && loaded.troopers[0].trooperId == 1u);

    // Windows separators, drive letters, glob characters and spaces are all encoded.
    const std::string weirdSlot = "C:\\evil\\..\\slot:name*? \"x\" <y>|z";
    CHECK(ps::SavePlanToSlot(weirdSlot, "Weird Slot", plan));
    CHECK(CollectRegularFiles(base).size() == 2u);
    StagedPlan weirdLoaded;
    CHECK(ps::LoadPlanFromSlot(weirdSlot, weirdLoaded));
    CHECK(weirdLoaded.slotId == weirdSlot);
    CHECK(weirdLoaded.mapKey == "../escaped_map");

    const std::string weirdMap = "../../Another:Map/With\\Illegal<>?*|Chars";
    ps::OnMapLoaded(weirdMap);
    CHECK(ps::SavePlanToSlot("slot name with spaces", "Spaces", plan));
    std::error_code ec;
    CHECK(fs::is_directory(base, ec));
    // Every file in the whole temp tree still lives under the plans root.
    const fs::path normalizedBase = fs::weakly_canonical(base, ec);
    CHECK(!ec);
    size_t totalFiles = 0;
    for (const auto& file : CollectRegularFiles(tmp.path)) {
        ++totalFiles;
        const fs::path canonicalFile = fs::weakly_canonical(file, ec);
        CHECK(!ec);
        const fs::path rel = canonicalFile.lexically_relative(normalizedBase);
        CHECK(!rel.empty());
        CHECK(rel.begin() != rel.end() && *rel.begin() != "..");
        CHECK(canonicalFile.filename().string().find("..") == std::string::npos);
    }
    CHECK(totalFiles == 3u);
    StagedPlan weirdMapLoaded;
    CHECK(ps::LoadPlanFromSlot("slot name with spaces", weirdMapLoaded));
    CHECK(weirdMapLoaded.mapKey == weirdMap);
    auto weirdMapList = ps::ListSlotsForCurrentMap();
    CHECK(weirdMapList.size() == 1u);
    if (weirdMapList.size() == 1u) CHECK(weirdMapList[0].slotId == "slot name with spaces");

    // Windows reserved device names are stored as ordinary files inside the map directory.
    ps::OnMapLoaded("reserved_names");
    CHECK(ps::SavePlanToSlot("CON", "Reserved", plan));
    StagedPlan reservedLoaded;
    CHECK(ps::LoadPlanFromSlot("CON", reservedLoaded));
    CHECK(reservedLoaded.slotId == "CON");
    auto reservedList = ps::ListSlotsForCurrentMap();
    CHECK(reservedList.size() == 1u);
    if (reservedList.size() == 1u) CHECK(reservedList[0].slotId == "CON");

    // Traversal attempts can never delete anything outside their map directory either.
    CHECK(ps::DeleteSlot("..") == false);
    CHECK(ps::DeleteSlot(".") == false);
    CHECK(fs::is_directory(base, ec));

    ps::OnMapLoaded("../escaped_map");
    CHECK(ps::DeleteSlot("../escaped_slot"));
    CHECK(!fs::exists(tmp.path / "escaped_slot.json"));
    StagedPlan afterDelete;
    CHECK(!ps::LoadPlanFromSlot("../escaped_slot", afterDelete));
    CHECK(ps::ListSlotsForCurrentMap().size() == 1u);

    // Empty identifiers are rejected and never touch the filesystem.
    CHECK(!ps::SavePlanToSlot("", "Empty", plan));
    CHECK(!ps::LoadPlanFromSlot("", afterDelete));
    CHECK(!ps::DeleteSlot(""));
    ps::OnMapLoaded("");
    CHECK(ps::ListSlotsForCurrentMap().empty());
    CHECK(!ps::SavePlanToSlot("slot", "No map", plan));
    CHECK(!ps::LoadPlanFromSlot("slot", afterDelete));
}

struct SavedSpec {
    std::string slotId;
    std::string displayName;
    StagedPlan saved;
};

void TestFileStorageLifecycle() {
    TempDir tmp("storage");
    const fs::path base = tmp.path / "plans";
    ps::Init(base.wstring());
    ps::OnMapLoaded("map_one");
    CHECK(ps::ListSlotsForCurrentMap().empty());

    std::vector<SavedSpec> specs;
    auto addSpec = [&](const std::string& slotId, const std::string& displayName, StagedPlan plan) {
        plan.formatVersion = 1;
        plan.slotId = slotId;
        plan.displayName = displayName;
        plan.mapKey = "map_one";
        const bool savedOk = ps::SavePlanToSlot(slotId, displayName, plan);
        ++g_checks;
        if (!savedOk) ReportFailure(__FILE__, __LINE__, "SavePlanToSlot failed for " + slotId);
        specs.push_back(SavedSpec{slotId, displayName, plan});
    };

    StagedPlan rich = BuildRichPlan();
    rich.slotId = "ignored_by_save";
    rich.displayName = "ignored_by_save";
    rich.mapKey = "ignored_map";
    rich.savedAtIso = "2026-01-01T00:00:00Z";

    // Deliberately save out of order.
    addSpec("quick_3", "槽位三（空方案）", [&]() {
        StagedPlan p = MakeBasePlan("quick3");
        p.savedAtIso = "2026-01-03T03:03:03Z";
        return p;
    }());

    addSpec("zeta", "最终方案 Zeta", [&]() {
        StagedPlan p = rich;
        p.savedAtIso = "2026-03-04T05:06:07Z";
        return p;
    }());
    addSpec("quick_1", "槽位一", rich);

    addSpec("alpha", "Alpha 方案", [&]() {
        StagedPlan p = MakeTinyPlan("alpha");
        p.savedAtIso = "2026-02-01T01:02:03Z";
        return p;
    }());

    addSpec("quick_5", "槽位五", [&]() {
        StagedPlan p = rich;
        p.troopers.resize(1u);
        p.multiActions.clear();
        p.syncRules.resize(1u);
        p.squads.clear();
        p.savedAtIso = "2026-01-05T05:05:05Z";
        return p;
    }());

    addSpec("quick_2", "Slot 2", [&]() {
        StagedPlan p = rich;
        p.troopers.resize(1u);
        p.multiActions.clear();
        p.syncRules.clear();
        p.squads.clear();
        p.savedAtIso = "2026-01-02T01:02:03Z";
        return p;
    }());

    addSpec("bravo", "Bravo 方案", [&]() {
        StagedPlan p = MakeTinyPlan("bravo");
        p.savedAtIso = "2026-02-02T02:02:02Z";
        p.troopers[0].waypoints.push_back(Vec3{4.0f, 5.0f, 6.0f});
        return p;
    }());

    addSpec("quick_4", "槽位四", [&]() {
        StagedPlan p = rich;
        p.multiActions.resize(1u);
        p.syncRules.resize(2u);
        p.squads.resize(3u);
        p.savedAtIso = "2026-01-04T04:04:04Z";
        return p;
    }());

    // Layout: <base>/<mapKey>/<slotId>.json and exact serialized content.
    CHECK(fs::is_directory(base / "map_one"));
    CHECK(fs::is_regular_file(base / "map_one" / "quick_1.json"));
    CHECK(fs::is_regular_file(base / "map_one" / "zeta.json"));
    const std::string quick1Disk = ReadText(base / "map_one" / "quick_1.json");
    CHECK(!quick1Disk.empty());
    const SavedSpec* quick1Spec = nullptr;
    for (const auto& spec : specs) {
        if (spec.slotId == "quick_1") quick1Spec = &spec;
    }
    CHECK(quick1Spec != nullptr);
    if (quick1Spec != nullptr) CHECK(quick1Disk == ps::SerializePlan(quick1Spec->saved));

    // Quick slots first in numeric order, then named slots alphabetically.
    const std::vector<std::string> expectedOrder = {"quick_1", "quick_2", "quick_3", "quick_4",
                                                    "quick_5", "alpha", "bravo", "zeta"};
    auto listed = ps::ListSlotsForCurrentMap();
    CHECK(listed.size() == expectedOrder.size());
    if (listed.size() == expectedOrder.size()) {
        for (size_t i = 0; i < expectedOrder.size(); ++i) {
            CHECK(listed[i].slotId == expectedOrder[i]);
            const SavedSpec* spec = nullptr;
            for (const auto& candidate : specs) {
                if (candidate.slotId == expectedOrder[i]) spec = &candidate;
            }
            CHECK(spec != nullptr);
            if (spec != nullptr) {
                CHECK(listed[i].displayName == spec->displayName);
                CHECK(listed[i].savedAtIso == spec->saved.savedAtIso);
                CHECK(listed[i].trooperCount == spec->saved.troopers.size());
                size_t expectedActionCount = spec->saved.multiActions.size();
                if (expectedActionCount == 0) {
                    for (const auto& tp : spec->saved.troopers) {
                        for (const auto& a : tp.nativeActions) {
                            if (a.type > 0 && a.type != 4 && a.type != 5 && a.type != 6 &&
                                a.type != 19 && a.type != 50 && a.type != 51 && (a.flags & 0x1u) == 0) {
                                ++expectedActionCount;
                            }
                        }
                    }
                }
                CHECK(listed[i].multiActionCount == expectedActionCount);
                CHECK(listed[i].syncRuleCount == spec->saved.syncRules.size());
                CHECK(listed[i].squadCount == spec->saved.squads.size());
            }
        }
    }

    // Full fidelity load of every slot.
    for (const auto& spec : specs) {
        StagedPlan loaded;
        CHECK(ps::LoadPlanFromSlot(spec.slotId, loaded));
        CHECK(SamePlan(spec.saved, loaded));
        CHECK(loaded.slotId == spec.slotId);
        CHECK(loaded.displayName == spec.displayName);
        CHECK(loaded.mapKey == "map_one");
    }

    // Unrelated, corrupt, wrong-version and non-file entries are skipped/ignored.
    CHECK(WriteText(base / "map_one" / "broken.json", "{ this is not valid json"));
    CHECK(WriteText(base / "map_one" / "truncated.json", quick1Disk.substr(0, quick1Disk.size() / 2)));
    CHECK(WriteText(base / "map_one" / "empty.json", ""));
    CHECK(WriteText(base / "map_one" / "notes.txt", "not a plan"));
    std::string wrongVersion = quick1Disk;
    CHECK(ReplaceFirst(wrongVersion, "\"formatVersion\": 1", "\"formatVersion\": 77"));
    CHECK(WriteText(base / "map_one" / "wrong_version.json", wrongVersion));
    std::error_code ec;
    CHECK(fs::create_directory(base / "map_one" / "folder.json", ec));

    listed = ps::ListSlotsForCurrentMap();
    CHECK(listed.size() == expectedOrder.size());
    StagedPlan untouched;
    untouched.slotId = "sentinel";
    CHECK(!ps::LoadPlanFromSlot("broken", untouched));
    CHECK(!ps::LoadPlanFromSlot("truncated", untouched));
    CHECK(!ps::LoadPlanFromSlot("wrong_version", untouched));
    CHECK(!ps::LoadPlanFromSlot("folder", untouched));
    CHECK(!ps::LoadPlanFromSlot("notes", untouched));
    CHECK(untouched.slotId == "sentinel");

    // Overwriting an existing slot replaces its content and does not duplicate it.
    StagedPlan updated = MakeBasePlan("updated");
    updated.savedAtIso = "2026-04-05T06:07:08Z";
    updated.troopers.push_back(StagedTrooperPlan{});
    updated.troopers[0].trooperId = 999;
    updated.troopers[0].trooperName = "更新后的方案";
    CHECK(ps::SavePlanToSlot("quick_2", "Slot 2 Updated", updated));
    updated.slotId = "quick_2";
    updated.displayName = "Slot 2 Updated";
    updated.mapKey = "map_one";
    for (auto& spec : specs) {
        if (spec.slotId == "quick_2") {
            spec.displayName = updated.displayName;
            spec.saved = updated;
        }
    }
    listed = ps::ListSlotsForCurrentMap();
    CHECK(listed.size() == expectedOrder.size());
    if (listed.size() == expectedOrder.size()) {
        CHECK(listed[1].slotId == "quick_2");
        CHECK(listed[1].displayName == "Slot 2 Updated");
        CHECK(listed[1].savedAtIso == "2026-04-05T06:07:08Z");
        CHECK(listed[1].trooperCount == 1u);
    }
    StagedPlan reloadedUpdated;
    CHECK(ps::LoadPlanFromSlot("quick_2", reloadedUpdated));
    CHECK(SamePlan(reloadedUpdated, updated));

    // Delete semantics.
    CHECK(ps::DeleteSlot("quick_3"));
    CHECK(!fs::exists(base / "map_one" / "quick_3.json"));
    StagedPlan deletedOut;
    CHECK(!ps::LoadPlanFromSlot("quick_3", deletedOut));
    CHECK(!ps::DeleteSlot("quick_3"));
    CHECK(!ps::DeleteSlot("does_not_exist"));
    CHECK(!ps::DeleteSlot("folder")); // A directory named folder.json is not a slot file.
    CHECK(fs::is_directory(base / "map_one" / "folder.json"));
    listed = ps::ListSlotsForCurrentMap();
    CHECK(listed.size() == 7u);
    if (listed.size() >= 4u) {
        CHECK(listed[0].slotId == "quick_1");
        CHECK(listed[1].slotId == "quick_2");
        CHECK(listed[2].slotId == "quick_4");
        CHECK(listed[3].slotId == "quick_5");
    }

    // Plans are isolated per map key.
    ps::OnMapLoaded("map_two");
    CHECK(ps::ListSlotsForCurrentMap().empty());
    StagedPlan mapTwoLoaded;
    CHECK(!ps::LoadPlanFromSlot("quick_1", mapTwoLoaded));
    StagedPlan mapTwoPlan = MakeBasePlan("map_two");
    mapTwoPlan.savedAtIso = "2026-05-06T07:08:09Z";
    CHECK(ps::SavePlanToSlot("quick_1", "Map Two Slot", mapTwoPlan));
    auto mapTwoList = ps::ListSlotsForCurrentMap();
    CHECK(mapTwoList.size() == 1u);
    if (mapTwoList.size() == 1u) CHECK(mapTwoList[0].displayName == "Map Two Slot");
    CHECK(ps::LoadPlanFromSlot("quick_1", mapTwoLoaded));
    CHECK(mapTwoLoaded.mapKey == "map_two");
    CHECK(mapTwoLoaded.displayName == "Map Two Slot");
    ps::OnMapLoaded("map_one");
    listed = ps::ListSlotsForCurrentMap();
    CHECK(listed.size() == 7u);
    StagedPlan mapOneQuick1;
    CHECK(ps::LoadPlanFromSlot("quick_1", mapOneQuick1));
    if (quick1Spec != nullptr) CHECK(SamePlan(mapOneQuick1, quick1Spec->saved));

    // Empty savedAtIso is filled with the current UTC time on save.
    StagedPlan autoStamp = MakeBasePlan("auto_stamp");
    autoStamp.savedAtIso.clear();
    const long long beforeSave = static_cast<long long>(std::time(nullptr));
    CHECK(ps::SavePlanToSlot("auto_stamp", "Auto Stamp", autoStamp));
    const long long afterSave = static_cast<long long>(std::time(nullptr));
    StagedPlan autoStampLoaded;
    CHECK(ps::LoadPlanFromSlot("auto_stamp", autoStampLoaded));
    CHECK(!autoStampLoaded.savedAtIso.empty());
    long long stampSeconds = 0;
    CHECK(ParseIsoUtcSeconds(autoStampLoaded.savedAtIso, stampSeconds));
    CHECK(stampSeconds >= beforeSave - 1 && stampSeconds <= afterSave + 1);
    auto withAuto = ps::ListSlotsForCurrentMap();
    bool sawAuto = false;
    for (const auto& summary : withAuto) {
        if (summary.slotId == "auto_stamp") {
            sawAuto = true;
            CHECK(summary.savedAtIso == autoStampLoaded.savedAtIso);
            CHECK(summary.displayName == "Auto Stamp");
        }
    }
    CHECK(sawAuto);
    CHECK(ps::DeleteSlot("auto_stamp"));

    // Re-initialization clears map/slot state but persisted data remains on disk.
    ps::SetActiveQuickSlot(3);
    ps::Init(base.wstring());
    CHECK(ps::GetActiveQuickSlot() == 0);
    CHECK(ps::ListSlotsForCurrentMap().empty());
    ps::OnMapLoaded("map_one");
    listed = ps::ListSlotsForCurrentMap();
    CHECK(listed.size() == 7u);
    StagedPlan afterReinit;
    CHECK(ps::LoadPlanFromSlot("alpha", afterReinit));
    CHECK(afterReinit.slotId == "alpha");

    // Clearing the base directory disables all storage operations safely.
    ps::Init(L"");
    CHECK(ps::ListSlotsForCurrentMap().empty());
    CHECK(!ps::SavePlanToSlot("quick_1", "No base", mapTwoPlan));
    CHECK(!ps::LoadPlanFromSlot("quick_1", afterReinit));
    CHECK(!ps::DeleteSlot("quick_1"));
    ps::Init(base.wstring());
    ps::OnMapLoaded("map_one");
    CHECK(ps::ListSlotsForCurrentMap().size() == 7u);
}

void TestCaptureLocalOnly() {
    TempDir tmp("capture");
    const fs::path base = tmp.path / "plans";
    ps::Init(base.wstring());
    ps::OnMapLoaded("coop_map");

    TrooperSnapshot local1 = MakeLocalTrooper(101, "本地队员·甲 \"Lead\" 😀");
    local1.pathPoints = {Vec3{0.5f, 0.25f, 1.5f}, Vec3{2.0f, -1.0f, 0.0f}, Vec3{3.5f, 4.5f, 5.5f}};
    local1.actions = {MakeFullActionA(), MakeFullActionB()};
    local1.equipmentNames = {"Flashbang", "Medkit"};

    TrooperSnapshot local2 = MakeLocalTrooper(102, "本地队员·乙");
    local2.pathPoints = {Vec3{-2.5f, 6.0f, 0.0f}, Vec3{0.0f, 0.0f, 0.0f}};
    local2.actions = {MakeFullActionB()};

    TrooperSnapshot remote1 = MakeRemoteTrooper(201, "远程玩家·丙");
    remote1.pathPoints = {Vec3{90.0f, 91.0f, 92.0f}, Vec3{93.0f, 94.0f, 95.0f}};
    remote1.actions = {MakeFullActionA()};

    TrooperSnapshot remote2 = MakeRemoteTrooper(202, "远程玩家·丁");
    remote2.controllable = false;
    remote2.pathPoints = {Vec3{70.0f, 71.0f, 72.0f}};

    const std::vector<TrooperSnapshot> snapshots = {local1, remote1, local2, remote2};

    WaypointActionQueue q101a;
    q101a.trooperId = 101;
    q101a.wpIndex = 1;
    q101a.anchorPos = local1.pathPoints[1];
    q101a.activeIndex = 0;
    q101a.completed = false;
    q101a.items = {MakeQueuedActionA(), MakeQueuedActionB()};

    WaypointActionQueue q101b;
    q101b.trooperId = 101;
    q101b.wpIndex = 3;
    q101b.anchorPos = Vec3{4.0f, 5.0f, 6.0f};
    q101b.activeIndex = 0;
    q101b.completed = true;

    WaypointActionQueue q102;
    q102.trooperId = 102;
    q102.wpIndex = 0;
    q102.anchorPos = local2.pathPoints[0];
    q102.activeIndex = 1;
    q102.completed = false;
    q102.items = {MakeQueuedActionB()};

    WaypointActionQueue qRemote1;
    qRemote1.trooperId = 201;
    qRemote1.wpIndex = 0;
    qRemote1.items = {MakeQueuedActionA()};

    WaypointActionQueue qRemote2;
    qRemote2.trooperId = 202;
    qRemote2.wpIndex = -1;
    qRemote2.completed = true;

    WaypointActionQueue qUnknown;
    qUnknown.trooperId = 999;
    qUnknown.wpIndex = 0;
    qUnknown.items = {MakeQueuedActionA()};

    const std::vector<WaypointActionQueue> queues = {q101a, qRemote1, q102, q101b, qRemote2, qUnknown};

    auto makeParticipant = [](uint32_t trooperId, int32_t wpIndex, const Vec3& anchor, bool trigger, bool arrived) {
        SyncParticipant p;
        p.trooperId = trooperId;
        p.wpIndex = wpIndex;
        p.anchorPos = anchor;
        p.isTriggerOnly = trigger;
        p.arrived = arrived;
        return p;
    };

    SyncPointRule rLocalBarrier;
    rLocalBarrier.syncId = 1;
    rLocalBarrier.label = "本地屏障 A";
    rLocalBarrier.mode = SyncPointMode::AllReachBarrier;
    rLocalBarrier.delayMs = 500;
    rLocalBarrier.satisfiedAtMs = -1;
    rLocalBarrier.released = false;
    rLocalBarrier.participants = {makeParticipant(101, 1, Vec3{1.0f, 2.0f, 3.0f}, false, true),
                                  makeParticipant(102, 2, Vec3{-4.0f, -5.0f, -6.0f}, false, false)};

    SyncPointRule rLocalWait;
    rLocalWait.syncId = 2;
    rLocalWait.label = "本地等待";
    rLocalWait.mode = SyncPointMode::WaitForTarget;
    rLocalWait.delayMs = 0;
    rLocalWait.satisfiedAtMs = 1234;
    rLocalWait.released = true;
    rLocalWait.participants = {makeParticipant(102, 0, Vec3{7.0f, 8.0f, 9.0f}, false, true),
                               makeParticipant(101, 3, Vec3{10.0f, 11.0f, 12.0f}, true, false)};

    SyncPointRule rLocalSingle;
    rLocalSingle.syncId = 6;
    rLocalSingle.label = "本地单人规则";
    rLocalSingle.mode = SyncPointMode::AllReachBarrier;
    rLocalSingle.participants = {makeParticipant(101, 2, Vec3{0.0f, 0.0f, 0.0f}, false, false)};

    SyncPointRule rRemoteOnly;
    rRemoteOnly.syncId = 3;
    rRemoteOnly.label = "远程同步";
    rRemoteOnly.mode = SyncPointMode::AllReachBarrier;
    rRemoteOnly.participants = {makeParticipant(201, 0, Vec3{1.0f, 1.0f, 1.0f}, false, false),
                                makeParticipant(202, 0, Vec3{2.0f, 2.0f, 2.0f}, false, false)};

    SyncPointRule rMixedWait;
    rMixedWait.syncId = 4;
    rMixedWait.label = "混合等待";
    rMixedWait.mode = SyncPointMode::WaitForTarget;
    rMixedWait.participants = {makeParticipant(101, 0, Vec3{3.0f, 3.0f, 3.0f}, false, false),
                               makeParticipant(201, 1, Vec3{4.0f, 4.0f, 4.0f}, true, false)};

    SyncPointRule rMixedBarrier;
    rMixedBarrier.syncId = 5;
    rMixedBarrier.label = "混合屏障";
    rMixedBarrier.mode = SyncPointMode::AllReachBarrier;
    rMixedBarrier.participants = {makeParticipant(102, 1, Vec3{5.0f, 5.0f, 5.0f}, false, false),
                                  makeParticipant(202, 1, Vec3{6.0f, 6.0f, 6.0f}, false, false)};

    const std::vector<SyncPointRule> rules = {rLocalBarrier, rRemoteOnly, rMixedWait, rLocalWait,
                                              rMixedBarrier, rLocalSingle};

    SquadGroup sLocal;
    sLocal.squadId = 10;
    sLocal.name = "本地小队 \"Alpha\" 😀";
    sLocal.memberIds = {101u, 102u};
    sLocal.formation = FormationType::Wedge;
    sLocal.spacing = 1.5f;
    sLocal.active = true;
    SquadSplitSegment localSplit;
    localSplit.splitWpIndex = 1;
    localSplit.mergeWpIndex = -1;
    localSplit.autoSyncAtMerge = false;
    localSplit.mergeSyncId = 0;
    sLocal.splits = {localSplit};
    SingleOpAssignment localOp;
    localOp.leaderWpIndex = 2;
    localOp.targetEntityId = 0x1234u;
    localOp.actionType = 9;
    localOp.mode = SingleOpAssignMode::Manual;
    localOp.assignedTrooperId = 102;
    sLocal.singleOps = {localOp};

    SquadGroup sRemote;
    sRemote.squadId = 11;
    sRemote.name = "远程小队";
    sRemote.memberIds = {201u, 202u};
    sRemote.formation = FormationType::Line;

    SquadGroup sMixedA;
    sMixedA.squadId = 12;
    sMixedA.name = "混合小队 A";
    sMixedA.memberIds = {101u, 201u};

    SquadGroup sMixedB;
    sMixedB.squadId = 14;
    sMixedB.name = "混合小队 B";
    sMixedB.memberIds = {201u, 101u, 202u};

    SquadGroup sLocalSingle;
    sLocalSingle.squadId = 13;
    sLocalSingle.name = "本地单人小队";
    sLocalSingle.memberIds = {102u};
    sLocalSingle.formation = FormationType::Staggered;
    sLocalSingle.spacing = 0.75f;
    sLocalSingle.active = false;

    SquadGroup sUnknownMember;
    sUnknownMember.squadId = 15;
    sUnknownMember.name = "未知成员小队";
    sUnknownMember.memberIds = {101u, 999u};

    const std::vector<SquadGroup> squads = {sLocal, sRemote, sMixedA, sLocalSingle, sMixedB, sUnknownMember};

    const long long beforeCapture = static_cast<long long>(std::time(nullptr));
    const bool captured = ps::CaptureAndSaveCurrentPlan("quick_1", "联机快速槽 1", snapshots, queues, rules, squads);
    const long long afterCapture = static_cast<long long>(std::time(nullptr));
    CHECK(captured);
    CHECK(fs::is_regular_file(base / "coop_map" / "quick_1.json"));

    StagedPlan saved;
    CHECK(ps::LoadPlanFromSlot("quick_1", saved));
    CHECK(saved.formatVersion == 1);
    CHECK(saved.slotId == "quick_1");
    CHECK(saved.displayName == "联机快速槽 1");
    CHECK(saved.mapKey == "coop_map");
    long long capturedSeconds = 0;
    CHECK(ParseIsoUtcSeconds(saved.savedAtIso, capturedSeconds));
    CHECK(capturedSeconds >= beforeCapture - 1 && capturedSeconds <= afterCapture + 1);

    // Only localControlled troopers survive, with their waypoints and native actions.
    CHECK(saved.troopers.size() == 2u);
    if (saved.troopers.size() == 2u) {
        CHECK(saved.troopers[0].trooperId == 101u);
        CHECK(saved.troopers[0].trooperName == local1.name);
        CHECK(SameList(saved.troopers[0].waypoints, local1.pathPoints, SameVec3));
        CHECK(SameList(saved.troopers[0].nativeActions, local1.actions, SameRawAction));
        CHECK(saved.troopers[1].trooperId == 102u);
        CHECK(saved.troopers[1].trooperName == local2.name);
        CHECK(SameList(saved.troopers[1].waypoints, local2.pathPoints, SameVec3));
        CHECK(SameList(saved.troopers[1].nativeActions, local2.actions, SameRawAction));
    }

    const std::vector<WaypointActionQueue> expectedQueues = {q101a, q102, q101b};
    CHECK(SameList(saved.multiActions, expectedQueues, SameQueue));
    const std::vector<SyncPointRule> expectedRules = {rLocalBarrier, rLocalWait, rLocalSingle};
    CHECK(SameList(saved.syncRules, expectedRules, SameSyncRule));
    const std::vector<SquadGroup> expectedSquads = {sLocal, sLocalSingle};
    CHECK(SameList(saved.squads, expectedSquads, SameSquad));

    // Self-contained plan invariant: every reference points at a saved local trooper.
    for (const auto& queue : saved.multiActions) {
        bool found = false;
        for (const auto& tp : saved.troopers) found = found || tp.trooperId == queue.trooperId;
        CHECK(found);
    }
    for (const auto& rule : saved.syncRules) {
        for (const auto& p : rule.participants) {
            bool found = false;
            for (const auto& tp : saved.troopers) found = found || tp.trooperId == p.trooperId;
            CHECK(found);
        }
    }
    for (const auto& squad : saved.squads) {
        for (const uint32_t id : squad.memberIds) {
            bool found = false;
            for (const auto& tp : saved.troopers) found = found || tp.trooperId == id;
            CHECK(found);
        }
    }

    auto listed = ps::ListSlotsForCurrentMap();
    CHECK(listed.size() == 1u);
    if (listed.size() == 1u) {
        CHECK(listed[0].slotId == "quick_1");
        CHECK(listed[0].displayName == "联机快速槽 1");
        CHECK(listed[0].savedAtIso == saved.savedAtIso);
        CHECK(listed[0].trooperCount == 2u);
        CHECK(listed[0].multiActionCount == 3u);
        CHECK(listed[0].syncRuleCount == 3u);
        CHECK(listed[0].squadCount == 2u);
    }

    // A capture with only remote troopers saves an empty, self-consistent plan.
    const bool remoteCaptured =
        ps::CaptureAndSaveCurrentPlan("remote_only", "Remote Only", {remote1, remote2}, queues, rules, squads);
    CHECK(remoteCaptured);
    StagedPlan remoteSaved;
    CHECK(ps::LoadPlanFromSlot("remote_only", remoteSaved));
    CHECK(remoteSaved.troopers.empty());
    CHECK(remoteSaved.multiActions.empty());
    CHECK(remoteSaved.syncRules.empty());
    CHECK(remoteSaved.squads.empty());
    CHECK(remoteSaved.mapKey == "coop_map");
    CHECK(ps::ListSlotsForCurrentMap().size() == 2u);

    // Capture requires a base directory and a current map key.
    ps::Init(L"");
    CHECK(!ps::CaptureAndSaveCurrentPlan("quick_1", "No base", snapshots, queues, rules, squads));
    ps::Init(base.wstring());
    ps::OnMapLoaded("");
    CHECK(!ps::CaptureAndSaveCurrentPlan("quick_1", "No map", snapshots, queues, rules, squads));
}

void TestSingleTrooperRecallFiltering() {
    TempDir tmp("recall");
    const fs::path base = tmp.path / "plans";
    ps::Init(base.wstring());
    ps::OnMapLoaded("recall_map");

    StagedPlan plan = BuildRichPlan();
    // Rich plan has troopers 101 and 205; give 205 a queue and keep both troopers' full data.
    plan.savedAtIso = "2026-06-07T08:09:10Z";

    StagedTrooperPlan trooper205 = plan.troopers[1];
    trooper205.waypoints = {Vec3{20.0f, 21.0f, 22.0f}, Vec3{23.0f, 24.0f, 25.0f}};
    trooper205.nativeActions = {MakeFullActionA()};
    plan.troopers[1] = trooper205;

    // Replace rules/squads with a precise reference matrix.
    plan.syncRules.clear();
    plan.squads.clear();
    auto participant = [](uint32_t id, int32_t wp) {
        SyncParticipant p;
        p.trooperId = id;
        p.wpIndex = wp;
        p.anchorPos = Vec3{static_cast<float>(id), static_cast<float>(wp), 0.5f};
        p.isTriggerOnly = false;
        p.arrived = false;
        return p;
    };
    auto rule = [&](uint32_t syncId, const std::string& label, std::vector<SyncParticipant> parts) {
        SyncPointRule r;
        r.syncId = syncId;
        r.label = label;
        r.mode = SyncPointMode::AllReachBarrier;
        r.delayMs = static_cast<int32_t>(syncId) * 100;
        r.satisfiedAtMs = -1;
        r.released = false;
        r.participants = std::move(parts);
        return r;
    };
    const SyncPointRule ruleBoth = rule(1, "101 与 205 屏障",
                                        {participant(101, 0), participant(205, 1)});
    const SyncPointRule rule101 = rule(2, "仅 101", {participant(101, 0)});
    const SyncPointRule rule205 = rule(3, "仅 205", {participant(205, 1)});
    const SyncPointRule ruleStale = rule(4, "101 与不存在的 999",
                                         {participant(101, 0), participant(999, 2)});
    plan.syncRules = {ruleBoth, rule101, rule205, ruleStale};

    auto squad = [](uint32_t id, const std::string& name, std::vector<uint32_t> members) {
        SquadGroup s;
        s.squadId = id;
        s.name = name;
        s.memberIds = std::move(members);
        s.formation = FormationType::Column;
        s.spacing = 1.25f;
        s.active = true;
        return s;
    };
    const SquadGroup squadBoth = squad(11, "101+205 小队", {101u, 205u});
    const SquadGroup squad101 = squad(12, "仅 101 小队", {101u});
    const SquadGroup squad205 = squad(13, "仅 205 小队", {205u});
    const SquadGroup squadStale = squad(14, "101+不存在的小队", {101u, 999u});
    plan.squads = {squadBoth, squad101, squad205, squadStale};

    // Add a stale queue referencing a trooper that is not part of the plan.
    WaypointActionQueue qStale;
    qStale.trooperId = 999;
    qStale.wpIndex = 0;
    qStale.items = {MakeQueuedActionA()};
    plan.multiActions.push_back(qStale);

    StagedPlan expectedSaved = plan;
    expectedSaved.slotId = "named_recall";
    expectedSaved.displayName = "单人召回测试";
    expectedSaved.mapKey = "recall_map";
    CHECK(ps::SavePlanToSlot("named_recall", "单人召回测试", plan));

    StagedPlan full;
    CHECK(ps::LoadPlanFromSlot("named_recall", full));
    CHECK(SamePlan(full, expectedSaved));
    CHECK(full.troopers.size() == 2u);
    CHECK(full.multiActions.size() == 3u); // q101, q205, qStale
    CHECK(full.syncRules.size() == 4u);
    CHECK(full.squads.size() == 4u);

    // filterOnlyTrooperId == 0 returns the whole saved plan.
    StagedPlan unfiltered;
    CHECK(ps::LoadAndPreparePlan("named_recall", 0u, unfiltered));
    CHECK(SamePlan(unfiltered, expectedSaved));

    // Recall only trooper 101.
    StagedPlan only101;
    CHECK(ps::LoadAndPreparePlan("named_recall", 101u, only101));
    CHECK(only101.formatVersion == expectedSaved.formatVersion);
    CHECK(only101.slotId == expectedSaved.slotId);
    CHECK(only101.displayName == expectedSaved.displayName);
    CHECK(only101.mapKey == expectedSaved.mapKey);
    CHECK(only101.savedAtIso == expectedSaved.savedAtIso);
    CHECK(only101.troopers.size() == 1u);
    if (only101.troopers.size() == 1u) CHECK(SameTrooperPlan(only101.troopers[0], plan.troopers[0]));
    const std::vector<WaypointActionQueue> queues101 = {plan.multiActions[0]};
    CHECK(SameList(only101.multiActions, queues101, SameQueue));
    const std::vector<SyncPointRule> rules101 = {rule101};
    CHECK(SameList(only101.syncRules, rules101, SameSyncRule));
    const std::vector<SquadGroup> squads101 = {squad101};
    CHECK(SameList(only101.squads, squads101, SameSquad));

    // Recall only trooper 205.
    StagedPlan only205;
    CHECK(ps::LoadAndPreparePlan("named_recall", 205u, only205));
    CHECK(only205.troopers.size() == 1u);
    if (only205.troopers.size() == 1u) CHECK(SameTrooperPlan(only205.troopers[0], trooper205));
    const std::vector<WaypointActionQueue> queues205 = {plan.multiActions[1]};
    CHECK(SameList(only205.multiActions, queues205, SameQueue));
    const std::vector<SyncPointRule> rules205 = {rule205};
    CHECK(SameList(only205.syncRules, rules205, SameSyncRule));
    const std::vector<SquadGroup> squads205 = {squad205};
    CHECK(SameList(only205.squads, squads205, SameSquad));

    // Filtering to an ID without a trooper yields an empty but consistent plan.
    StagedPlan only999;
    CHECK(ps::LoadAndPreparePlan("named_recall", 999u, only999));
    CHECK(only999.troopers.empty());
    CHECK(only999.multiActions.empty());
    CHECK(only999.syncRules.empty());
    CHECK(only999.squads.empty());
    CHECK(only999.slotId == expectedSaved.slotId);
    CHECK(only999.savedAtIso == expectedSaved.savedAtIso);

    // Consistency invariants for both filtered plans.
    for (const StagedPlan* filtered : {&only101, &only205}) {
        for (const auto& queue : filtered->multiActions) {
            bool found = false;
            for (const auto& tp : filtered->troopers) found = found || tp.trooperId == queue.trooperId;
            CHECK(found);
        }
        for (const auto& syncRule : filtered->syncRules) {
            for (const auto& p : syncRule.participants) {
                bool found = false;
                for (const auto& tp : filtered->troopers) found = found || tp.trooperId == p.trooperId;
                CHECK(found);
            }
        }
        for (const auto& sq : filtered->squads) {
            for (const uint32_t id : sq.memberIds) {
                bool found = false;
                for (const auto& tp : filtered->troopers) found = found || tp.trooperId == id;
                CHECK(found);
            }
        }
    }

    // Filtering must never mutate the stored plan.
    StagedPlan stillFull;
    CHECK(ps::LoadPlanFromSlot("named_recall", stillFull));
    CHECK(SamePlan(stillFull, expectedSaved));

    // Missing slot fails and leaves the output untouched.
    StagedPlan sentinel;
    sentinel.formatVersion = 42;
    sentinel.slotId = "sentinel";
    sentinel.displayName = "keep";
    StagedPlan failedOut = sentinel;
    CHECK(!ps::LoadAndPreparePlan("missing_slot", 101u, failedOut));
    CHECK(SamePlan(failedOut, sentinel));
    CHECK(!ps::LoadAndPreparePlan("missing_slot", 0u, failedOut));
    CHECK(SamePlan(failedOut, sentinel));
}

void TestActiveQuickSlot() {
    ps::Init(L"");
    CHECK(ps::GetActiveQuickSlot() == 0);
    for (int i = 0; i <= 4; ++i) {
        ps::SetActiveQuickSlot(i);
        CHECK(ps::GetActiveQuickSlot() == i);
    }
    ps::SetActiveQuickSlot(-1);
    CHECK(ps::GetActiveQuickSlot() == 0);
    ps::SetActiveQuickSlot(5);
    CHECK(ps::GetActiveQuickSlot() == 4);
    ps::SetActiveQuickSlot(999999);
    CHECK(ps::GetActiveQuickSlot() == 4);
    ps::SetActiveQuickSlot(-999999);
    CHECK(ps::GetActiveQuickSlot() == 0);
    ps::SetActiveQuickSlot(std::numeric_limits<int>::max());
    CHECK(ps::GetActiveQuickSlot() == 4);
    ps::SetActiveQuickSlot(std::numeric_limits<int>::min());
    CHECK(ps::GetActiveQuickSlot() == 0);
    ps::SetActiveQuickSlot(3);
    CHECK(ps::GetActiveQuickSlot() == 3);
    ps::Init(L"");
    CHECK(ps::GetActiveQuickSlot() == 0);
}

void RunTest(const char* name, void (*fn)()) {
    g_currentTest = name;
    const int failuresBefore = g_failures;
    try {
        fn();
    } catch (const std::exception& e) {
        ReportFailure(__FILE__, __LINE__, std::string("uncaught exception: ") + e.what());
    } catch (...) {
        ReportFailure(__FILE__, __LINE__, "uncaught unknown exception");
    }
    std::cout << (g_failures == failuresBefore ? "[PASS] " : "[FAIL] ") << name << "\n";
}

} // namespace

int main() {
    RunTest("serialize_deserialize_roundtrip", TestSerializeRoundTrip);
    RunTest("unicode_escapes_and_bom", TestUnicodeEscapesAndBom);
    RunTest("corrupted_input_rejected", TestCorruptedInputRejected);
    RunTest("path_traversal_sanitization", TestPathTraversalSanitization);
    RunTest("file_storage_lifecycle", TestFileStorageLifecycle);
    RunTest("capture_local_only_coop", TestCaptureLocalOnly);
    RunTest("single_trooper_recall_filtering", TestSingleTrooperRecallFiltering);
    RunTest("active_quick_slot_clamping", TestActiveQuickSlot);

    std::cout << "Checks: " << g_checks << ", failures: " << g_failures << "\n";
    if (g_failures == 0) {
        std::cout << "ALL PLAN STAGING TESTS PASSED\n";
        return 0;
    }
    std::cerr << "PLAN STAGING TESTS FAILED\n";
    return 1;
}
