#include "features/squad_formation.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <string>
#include <unordered_map>
#include <vector>

using namespace tps;
namespace sf = tps::squad_formation;

namespace {

int g_checks = 0;
int g_failures = 0;

void ReportFailure(const char* file, int line, const std::string& message) {
    ++g_failures;
    std::cerr << file << ":" << line << ": " << message << "\n";
}

#define CHECK(cond)                                                         \
    do {                                                                    \
        ++g_checks;                                                         \
        if (!(cond)) ReportFailure(__FILE__, __LINE__, "CHECK(" #cond ")"); \
    } while (false)

#define REQUIRE(cond)                                                           \
    do {                                                                        \
        ++g_checks;                                                             \
        if (!(cond)) {                                                          \
            ReportFailure(__FILE__, __LINE__, "REQUIRE(" #cond ")");            \
            return;                                                             \
        }                                                                       \
    } while (false)

#define CHECK_EQ(actual, expected)                                                          \
    do {                                                                                    \
        ++g_checks;                                                                         \
        const auto& actualValue = (actual);                                                 \
        const auto& expectedValue = (expected);                                             \
        if (!(actualValue == expectedValue)) {                                              \
            ReportFailure(__FILE__, __LINE__, "CHECK_EQ(" #actual ", " #expected ")");      \
        }                                                                                   \
    } while (false)

void CheckNear(const char* file, int line, const char* expression, float actual, float expected,
               float epsilon) {
    ++g_checks;
    if (!(std::fabs(actual - expected) <= epsilon)) {
        ReportFailure(file, line,
                      std::string(expression) + " expected " + std::to_string(expected) + " got " +
                          std::to_string(actual));
    }
}

#define CHECK_NEAR(actual, expected, epsilon) \
    CheckNear(__FILE__, __LINE__, #actual, (actual), (expected), (epsilon))

void CheckVec2(const char* file, int line, const char* expression, const Vec2& actual, float ex,
               float ey, float epsilon = 1e-4f) {
    ++g_checks;
    if (std::fabs(actual.x - ex) > epsilon || std::fabs(actual.y - ey) > epsilon) {
        ReportFailure(file, line,
                      std::string(expression) + " expected (" + std::to_string(ex) + ", " +
                          std::to_string(ey) + ") got (" + std::to_string(actual.x) + ", " +
                          std::to_string(actual.y) + ")");
    }
}

#define CHECK_VEC2(actual, ex, ey) CheckVec2(__FILE__, __LINE__, #actual, (actual), (ex), (ey))

void CheckPoint(const char* file, int line, const char* expression, const Vec3& actual, float ex,
                float ey, float ez, float epsilon = 1e-3f) {
    ++g_checks;
    if (std::fabs(actual.x - ex) > epsilon || std::fabs(actual.y - ey) > epsilon ||
        std::fabs(actual.z - ez) > epsilon) {
        ReportFailure(file, line,
                      std::string(expression) + " expected (" + std::to_string(ex) + ", " +
                          std::to_string(ey) + ", " + std::to_string(ez) + ") got (" +
                          std::to_string(actual.x) + ", " + std::to_string(actual.y) + ", " +
                          std::to_string(actual.z) + ")");
    }
}

#define CHECK_POINT(actual, ex, ey, ez) \
    CheckPoint(__FILE__, __LINE__, #actual, (actual), (ex), (ey), (ez))

TrooperSnapshot MakeTrooper(uint32_t id, float x, float y, float z, float health,
                            std::vector<std::string> equipment = {}) {
    TrooperSnapshot trooper;
    trooper.entityId = id;
    trooper.origin = Vec3{x, y, z};
    trooper.health = health;
    trooper.equipmentNames = std::move(equipment);
    return trooper;
}

float DistanceXZ(const Vec3& a, const Vec3& b) {
    return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.z - b.z) * (a.z - b.z));
}

float PathLengthXZ(const std::vector<Vec3>& points) {
    float length = 0.0f;
    for (size_t i = 1; i < points.size(); ++i) length += DistanceXZ(points[i - 1], points[i]);
    return length;
}

struct SmoothnessStats {
    float minDot = 1.0f;
    int foldbacks = 0;
    int zeroGroundSegments = 0;
    float minSpacing = 0.0f;
    float maxSpacing = 0.0f;
};

SmoothnessStats AnalyzeSmoothness(const std::vector<Vec3>& points) {
    SmoothnessStats stats;
    stats.minSpacing = std::numeric_limits<float>::max();
    bool hasPrevious = false;
    float previousX = 0.0f;
    float previousZ = 0.0f;
    for (size_t i = 1; i < points.size(); ++i) {
        const float dx = points[i].x - points[i - 1].x;
        const float dz = points[i].z - points[i - 1].z;
        const float spacing = std::sqrt(dx * dx + dz * dz);
        if (!(spacing > 1e-6f)) {
            ++stats.zeroGroundSegments;
            continue;
        }
        stats.minSpacing = std::min(stats.minSpacing, spacing);
        stats.maxSpacing = std::max(stats.maxSpacing, spacing);
        const float directionX = dx / spacing;
        const float directionZ = dz / spacing;
        if (hasPrevious) {
            const float dot = directionX * previousX + directionZ * previousZ;
            stats.minDot = std::min(stats.minDot, dot);
            if (dot <= -0.25f) ++stats.foldbacks;
        }
        previousX = directionX;
        previousZ = directionZ;
        hasPrevious = true;
    }
    if (!hasPrevious) stats.minSpacing = 0.0f;
    return stats;
}

float MinForwardDot(const std::vector<Vec3>& points, float forwardX, float forwardZ) {
    float minimum = 1.0f;
    for (size_t i = 1; i < points.size(); ++i) {
        const float dx = points[i].x - points[i - 1].x;
        const float dz = points[i].z - points[i - 1].z;
        const float spacing = std::sqrt(dx * dx + dz * dz);
        if (!(spacing > 1e-6f)) continue;
        minimum = std::min(minimum, (dx * forwardX + dz * forwardZ) / spacing);
    }
    return minimum;
}

bool ContainsPoint(const std::vector<Vec3>& points, const Vec3& expected, float epsilon = 1e-4f) {
    for (const Vec3& point : points) {
        if (std::fabs(point.x - expected.x) <= epsilon &&
            std::fabs(point.y - expected.y) <= epsilon &&
            std::fabs(point.z - expected.z) <= epsilon) {
            return true;
        }
    }
    return false;
}

int IndexOfPoint(const std::vector<Vec3>& points, const Vec3& expected, float epsilon = 1e-4f) {
    for (size_t i = 0; i < points.size(); ++i) {
        const Vec3& point = points[i];
        if (std::fabs(point.x - expected.x) <= epsilon &&
            std::fabs(point.y - expected.y) <= epsilon &&
            std::fabs(point.z - expected.z) <= epsilon) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

bool SamePoints(const std::vector<Vec3>& a, const std::vector<Vec3>& b, float epsilon = 0.0f) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::fabs(a[i].x - b[i].x) > epsilon || std::fabs(a[i].y - b[i].y) > epsilon ||
            std::fabs(a[i].z - b[i].z) > epsilon) {
            return false;
        }
    }
    return true;
}

std::vector<Vec3> MakeJitteredLPath(int count, float amplitude, float leg = 8.0f) {
    std::vector<Vec3> path;
    path.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(count - 1);
        const float jitter = ((i % 2) == 0 ? 1.0f : -1.0f) * amplitude +
                             0.25f * amplitude * std::sin(static_cast<float>(i) * 1.7f);
        if (t <= 0.5f) {
            const float u = t / 0.5f;
            const float weight = std::min(1.0f, std::sin(3.14159265f * u) * 2.0f);
            path.push_back(Vec3{leg * u, 0.0f, jitter * weight});
        } else {
            const float u = (t - 0.5f) / 0.5f;
            const float weight = std::min(1.0f, std::sin(3.14159265f * u) * 2.0f);
            path.push_back(Vec3{leg + jitter * weight, 0.0f, leg * u});
        }
    }
    path.front().z = 0.0f;
    path.back().x = leg;
    return path;
}

bool SameSquad(const SquadGroup& left, const SquadGroup& right) {
    if (left.squadId != right.squadId || left.name != right.name ||
        left.memberIds != right.memberIds || left.formation != right.formation ||
        left.spacing != right.spacing || left.active != right.active ||
        left.splits.size() != right.splits.size() || left.singleOps.size() != right.singleOps.size()) {
        return false;
    }
    for (size_t i = 0; i < left.splits.size(); ++i) {
        const auto& a = left.splits[i];
        const auto& b = right.splits[i];
        if (a.splitWpIndex != b.splitWpIndex || a.mergeWpIndex != b.mergeWpIndex ||
            a.autoSyncAtMerge != b.autoSyncAtMerge || a.mergeSyncId != b.mergeSyncId) {
            return false;
        }
    }
    for (size_t i = 0; i < left.singleOps.size(); ++i) {
        const auto& a = left.singleOps[i];
        const auto& b = right.singleOps[i];
        if (a.leaderWpIndex != b.leaderWpIndex || a.targetEntityId != b.targetEntityId ||
            a.actionType != b.actionType || a.mode != b.mode ||
            a.assignedTrooperId != b.assignedTrooperId) {
            return false;
        }
    }
    return true;
}

bool IsPrintableAscii(const std::string& text) {
    for (unsigned char ch : text) {
        if (ch < 0x20 || ch > 0x7E) return false;
    }
    return true;
}

uint32_t TestFnv1a(const std::string& text) {
    uint32_t hash = 2166136261u;
    for (unsigned char byte : text) {
        hash ^= byte;
        hash *= 16777619u;
    }
    return hash;
}

std::string TestHex8(uint32_t value) {
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string text(8, '0');
    for (int i = 7; i >= 0; --i) {
        text[static_cast<size_t>(i)] = kDigits[value & 0xFu];
        value >>= 4;
    }
    return text;
}

std::string MakeFrame(const std::string& body) {
    return body + "|" + TestHex8(TestFnv1a(body));
}

void TestSquadManagement() {
    sf::Reset();
    CHECK_EQ(sf::GetActiveSquadId(), 0u);
    CHECK(sf::GetAllSquads().empty());
    CHECK(sf::FindSquad(1) == nullptr);
    CHECK(sf::FindSquadByMember(1) == nullptr);
    CHECK(!sf::ToggleMemberInActiveSquad(0));

    const uint32_t alpha = sf::CreateSquad("Alpha", {1, 2, 3, 2, 0});
    CHECK_EQ(alpha, 1u);
    CHECK_EQ(sf::GetActiveSquadId(), alpha);
    const SquadGroup* squad = sf::FindSquad(alpha);
    REQUIRE(squad != nullptr);
    CHECK_EQ(squad->name, std::string("Alpha"));
    CHECK(squad->memberIds == std::vector<uint32_t>({1, 2, 3}));
    CHECK(squad->formation == FormationType::Column);
    CHECK_NEAR(squad->spacing, 1.25f, 1e-6f);
    CHECK(squad->active);
    CHECK(squad->splits.empty());
    CHECK(squad->singleOps.empty());
    CHECK(sf::FindSquadByMember(2) == squad);
    CHECK(sf::FindSquadByMember(99) == nullptr);
    CHECK(sf::FindSquad(42) == nullptr);

    // Creating another squad moves shared members out of older squads.
    const uint32_t bravo = sf::CreateSquad("Bravo", {3, 4, 4}, FormationType::DoubleColumn, 2.0f);
    CHECK_EQ(bravo, 2u);
    CHECK_EQ(sf::GetActiveSquadId(), bravo);
    squad = sf::FindSquad(alpha);
    REQUIRE(squad != nullptr);
    CHECK(squad->memberIds == std::vector<uint32_t>({1, 2}));
    squad = sf::FindSquad(bravo);
    REQUIRE(squad != nullptr);
    CHECK(squad->memberIds == std::vector<uint32_t>({3, 4}));
    CHECK(squad->formation == FormationType::DoubleColumn);
    CHECK_NEAR(squad->spacing, 2.0f, 1e-6f);
    CHECK_EQ(sf::FindSquadByMember(3)->squadId, bravo);

    const uint32_t charlie = sf::CreateSquad("Charlie", {}, FormationType::Line, 0.01f);
    CHECK_EQ(charlie, 3u);
    squad = sf::FindSquad(charlie);
    REQUIRE(squad != nullptr);
    CHECK(squad->memberIds.empty());
    CHECK_NEAR(squad->spacing, 0.5f, 1e-6f);

    const uint32_t delta = sf::CreateSquad("Delta", {5}, static_cast<FormationType>(99), 20.0f);
    CHECK_EQ(delta, 4u);
    squad = sf::FindSquad(delta);
    REQUIRE(squad != nullptr);
    CHECK(squad->formation == FormationType::Column);
    CHECK_NEAR(squad->spacing, 4.0f, 1e-6f);

    CHECK(sf::SetActiveSquad(alpha));
    CHECK_EQ(sf::GetActiveSquadId(), alpha);
    CHECK(!sf::SetActiveSquad(999));
    CHECK(!sf::SetActiveSquad(0));
    CHECK_EQ(sf::GetActiveSquadId(), alpha);

    CHECK(sf::SetSquadFormation(alpha, FormationType::Wedge, 2.5f));
    squad = sf::FindSquad(alpha);
    REQUIRE(squad != nullptr);
    CHECK(squad->formation == FormationType::Wedge);
    CHECK_NEAR(squad->spacing, 2.5f, 1e-6f);

    CHECK(sf::SetSquadFormation(alpha, FormationType::Staggered, 0.01f));
    squad = sf::FindSquad(alpha);
    REQUIRE(squad != nullptr);
    CHECK(squad->formation == FormationType::Staggered);
    CHECK_NEAR(squad->spacing, 0.5f, 1e-6f);

    CHECK(sf::SetSquadFormation(alpha, FormationType::Staggered,
                                std::numeric_limits<float>::quiet_NaN()));
    squad = sf::FindSquad(alpha);
    REQUIRE(squad != nullptr);
    CHECK_NEAR(squad->spacing, 1.25f, 1e-6f);

    CHECK(!sf::SetSquadFormation(alpha, static_cast<FormationType>(42), 3.0f));
    CHECK(!sf::SetSquadFormation(999, FormationType::Wedge, 3.0f));
    squad = sf::FindSquad(alpha);
    REQUIRE(squad != nullptr);
    CHECK(squad->formation == FormationType::Staggered);
    CHECK_NEAR(squad->spacing, 1.25f, 1e-6f);

    std::vector<SquadGroup> copy = sf::GetAllSquads();
    REQUIRE(copy.size() == 4);
    copy[0].name = "Mutated";
    copy[0].memberIds.push_back(777);
    CHECK_EQ(sf::FindSquad(alpha)->name, std::string("Alpha"));
    CHECK(sf::FindSquad(alpha)->memberIds == std::vector<uint32_t>({1, 2}));

    CHECK(!sf::DeleteSquad(999));
    CHECK(sf::DeleteSquad(charlie));
    CHECK(sf::FindSquad(charlie) == nullptr);
    CHECK_EQ(sf::GetActiveSquadId(), alpha);

    CHECK(sf::DeleteSquad(alpha));
    CHECK(sf::FindSquad(alpha) == nullptr);
    CHECK_EQ(sf::GetActiveSquadId(), 0u);
    CHECK(sf::FindSquadByMember(1) == nullptr);
    CHECK(!sf::DeleteSquad(alpha));
    CHECK_EQ(sf::GetAllSquads().size(), 2u);

    // Ctrl+Click on a fresh state auto-creates Squad #1 named "Team 1".
    sf::Reset();
    CHECK(sf::ToggleMemberInActiveSquad(101));
    CHECK_EQ(sf::GetActiveSquadId(), 1u);
    squad = sf::FindSquad(1);
    REQUIRE(squad != nullptr);
    CHECK_EQ(squad->name, std::string("Team 1"));
    CHECK(squad->memberIds == std::vector<uint32_t>({101}));
    CHECK(squad->formation == FormationType::Column);
    CHECK_NEAR(squad->spacing, 1.25f, 1e-6f);

    CHECK(sf::ToggleMemberInActiveSquad(102));
    CHECK(sf::FindSquad(1)->memberIds == std::vector<uint32_t>({101, 102}));
    CHECK(sf::ToggleMemberInActiveSquad(101));
    CHECK(sf::FindSquad(1)->memberIds == std::vector<uint32_t>({102}));
    CHECK(sf::FindSquadByMember(101) == nullptr);
    CHECK(sf::FindSquad(1)->memberIds.size() == 1);

    CHECK(sf::ToggleMemberInActiveSquad(102));
    CHECK(sf::FindSquad(1) != nullptr);
    CHECK(sf::FindSquad(1)->memberIds.empty());
    CHECK(sf::FindSquadByMember(102) == nullptr);
    CHECK(sf::ToggleMemberInActiveSquad(103));
    CHECK(sf::FindSquad(1)->memberIds == std::vector<uint32_t>({103}));
    CHECK_EQ(sf::GetActiveSquadId(), 1u);

    // Toggling a trooper already in another squad moves them into the active squad.
    const uint32_t other = sf::CreateSquad("Bravo", {201, 202});
    CHECK_EQ(other, 2u);
    CHECK(sf::SetActiveSquad(1));
    CHECK(sf::ToggleMemberInActiveSquad(201));
    CHECK(sf::FindSquad(1)->memberIds == std::vector<uint32_t>({103, 201}));
    CHECK(sf::FindSquad(2) != nullptr);
    CHECK(sf::FindSquad(2)->memberIds == std::vector<uint32_t>({202}));
    CHECK_EQ(sf::FindSquadByMember(201)->squadId, 1u);
    CHECK(sf::ToggleMemberInActiveSquad(201));
    CHECK(sf::FindSquadByMember(201) == nullptr);

    // Replacing state restores squads and continues IDs after the highest restored ID.
    const std::vector<SquadGroup> snapshot = sf::GetAllSquads();
    sf::Reset();
    sf::ReplaceAllSquads(snapshot);
    CHECK_EQ(sf::GetAllSquads().size(), 2u);
    CHECK(sf::FindSquad(2) != nullptr);
    CHECK_EQ(sf::GetActiveSquadId(), 1u);
    const uint32_t freshId = sf::CreateSquad("Fresh", {900});
    CHECK_EQ(freshId, 3u);

    SquadGroup first;
    first.squadId = 10;
    first.name = "Manual One";
    first.memberIds = {7, 8, 7, 0};
    first.formation = FormationType::Wedge;
    first.spacing = 1.75f;
    first.active = false;
    first.splits.push_back(SquadSplitSegment{1, 4, false, 77});
    first.singleOps.push_back(SingleOpAssignment{2, 500, 35, SingleOpAssignMode::Manual, 8});
    SquadGroup second;
    second.squadId = 20;
    second.name = "Manual Two";
    second.memberIds = {8, 9};
    second.formation = FormationType::Line;
    second.spacing = 2.25f;
    sf::ReplaceAllSquads({first, second});
    CHECK_EQ(sf::GetAllSquads().size(), 2u);
    CHECK_EQ(sf::GetActiveSquadId(), 10u);
    squad = sf::FindSquad(10);
    REQUIRE(squad != nullptr);
    CHECK(squad->memberIds == std::vector<uint32_t>({7, 8}));
    CHECK(!squad->active);
    CHECK_NEAR(squad->spacing, 1.75f, 1e-6f);
    REQUIRE(squad->splits.size() == 1);
    CHECK_EQ(squad->splits[0].mergeSyncId, 77u);
    CHECK(!squad->splits[0].autoSyncAtMerge);
    REQUIRE(squad->singleOps.size() == 1);
    CHECK(squad->singleOps[0].mode == SingleOpAssignMode::Manual);
    CHECK_EQ(squad->singleOps[0].assignedTrooperId, 8u);
    squad = sf::FindSquad(20);
    REQUIRE(squad != nullptr);
    CHECK(squad->memberIds == std::vector<uint32_t>({9}));
    CHECK_EQ(sf::FindSquadByMember(8)->squadId, 10u);
    CHECK_EQ(sf::FindSquadByMember(9)->squadId, 20u);

    CHECK(sf::SetActiveSquad(20));
    const std::vector<SquadGroup> retained = sf::GetAllSquads();
    sf::ReplaceAllSquads(retained);
    CHECK_EQ(sf::GetActiveSquadId(), 20u);
    const uint32_t afterManual = sf::CreateSquad("After Manual", {901});
    CHECK_EQ(afterManual, 21u);
    CHECK_EQ(sf::GetActiveSquadId(), afterManual);

    sf::ReplaceAllSquads({});
    CHECK(sf::GetAllSquads().empty());
    CHECK_EQ(sf::GetActiveSquadId(), 0u);
}

void TestFormationLocalOffsets() {
    sf::Reset();
    const float spacing = 2.0f;
    const FormationType all[] = {FormationType::Column, FormationType::DoubleColumn,
                                 FormationType::Line, FormationType::Wedge,
                                 FormationType::Staggered};
    for (FormationType formation : all) {
        CHECK_VEC2(sf::ComputeFormationLocalOffset(formation, 0, 6, spacing), 0.0f, 0.0f);
        CHECK_VEC2(sf::ComputeFormationLocalOffset(formation, 0, 0, spacing), 0.0f, 0.0f);
    }

    CHECK_VEC2(sf::ComputeFormationLocalOffset(FormationType::Column, 1, 6, spacing), 0.0f, -2.0f);
    CHECK_VEC2(sf::ComputeFormationLocalOffset(FormationType::Column, 2, 6, spacing), 0.0f, -4.0f);
    CHECK_VEC2(sf::ComputeFormationLocalOffset(FormationType::Column, 3, 6, spacing), 0.0f, -6.0f);

    CHECK_VEC2(sf::ComputeFormationLocalOffset(FormationType::DoubleColumn, 1, 6, spacing), 1.0f, 0.0f);
    CHECK_VEC2(sf::ComputeFormationLocalOffset(FormationType::DoubleColumn, 2, 6, spacing), -1.0f, -2.0f);
    CHECK_VEC2(sf::ComputeFormationLocalOffset(FormationType::DoubleColumn, 3, 6, spacing), 1.0f, -2.0f);
    CHECK_VEC2(sf::ComputeFormationLocalOffset(FormationType::DoubleColumn, 4, 6, spacing), -1.0f, -4.0f);
    CHECK_VEC2(sf::ComputeFormationLocalOffset(FormationType::DoubleColumn, 5, 6, spacing), 1.0f, -4.0f);

    CHECK_VEC2(sf::ComputeFormationLocalOffset(FormationType::Line, 1, 6, spacing), 2.0f, 0.0f);
    CHECK_VEC2(sf::ComputeFormationLocalOffset(FormationType::Line, 2, 6, spacing), -2.0f, 0.0f);
    CHECK_VEC2(sf::ComputeFormationLocalOffset(FormationType::Line, 3, 6, spacing), 4.0f, 0.0f);
    CHECK_VEC2(sf::ComputeFormationLocalOffset(FormationType::Line, 4, 6, spacing), -4.0f, 0.0f);
    CHECK_VEC2(sf::ComputeFormationLocalOffset(FormationType::Line, 5, 6, spacing), 6.0f, 0.0f);

    CHECK_VEC2(sf::ComputeFormationLocalOffset(FormationType::Wedge, 1, 6, spacing), 1.5f, -1.7f);
    CHECK_VEC2(sf::ComputeFormationLocalOffset(FormationType::Wedge, 2, 6, spacing), -1.5f, -1.7f);
    CHECK_VEC2(sf::ComputeFormationLocalOffset(FormationType::Wedge, 3, 6, spacing), 3.0f, -3.4f);
    CHECK_VEC2(sf::ComputeFormationLocalOffset(FormationType::Wedge, 4, 6, spacing), -3.0f, -3.4f);
    CHECK_VEC2(sf::ComputeFormationLocalOffset(FormationType::Wedge, 5, 6, spacing), 4.5f, -5.1f);

    CHECK_VEC2(sf::ComputeFormationLocalOffset(FormationType::Staggered, 1, 6, spacing), 0.9f, -1.6f);
    CHECK_VEC2(sf::ComputeFormationLocalOffset(FormationType::Staggered, 2, 6, spacing), -0.9f, -3.2f);
    CHECK_VEC2(sf::ComputeFormationLocalOffset(FormationType::Staggered, 3, 6, spacing), 0.9f, -4.8f);
    CHECK_VEC2(sf::ComputeFormationLocalOffset(FormationType::Staggered, 4, 6, spacing), -0.9f, -6.4f);
    CHECK_VEC2(sf::ComputeFormationLocalOffset(FormationType::Staggered, 5, 6, spacing), 0.9f, -8.0f);

    // Spacing is clamped to [0.5, 4.0]; NaN falls back to the default spacing.
    CHECK_VEC2(sf::ComputeFormationLocalOffset(FormationType::Column, 1, 2, 0.1f), 0.0f, -0.5f);
    CHECK_VEC2(sf::ComputeFormationLocalOffset(FormationType::Column, 1, 2, -3.0f), 0.0f, -0.5f);
    CHECK_VEC2(sf::ComputeFormationLocalOffset(FormationType::Column, 1, 2, 99.0f), 0.0f, -4.0f);
    CHECK_VEC2(sf::ComputeFormationLocalOffset(FormationType::Line, 3, 4, 99.0f), 8.0f, 0.0f);
    CHECK_VEC2(sf::ComputeFormationLocalOffset(FormationType::Column, 1, 2,
                                                std::numeric_limits<float>::quiet_NaN()),
               0.0f, -1.25f);
    CHECK_VEC2(sf::ComputeFormationLocalOffset(FormationType::Staggered, 1, 2, 0.5f), 0.225f,
               -0.4f);
    CHECK_VEC2(sf::ComputeFormationLocalOffset(static_cast<FormationType>(77), 2, 5, 1.0f), 0.0f,
               -2.0f);
    CHECK_VEC2(sf::ComputeFormationLocalOffset(FormationType::Line, 2, 3, 1.25f), -1.25f, 0.0f);
    CHECK_VEC2(sf::ComputeFormationLocalOffset(FormationType::Line, 2, 9, 1.25f), -1.25f, 0.0f);
}

void TestFormationPathGeometry() {
    sf::Reset();
    SquadGroup squad;
    squad.squadId = 1;
    squad.memberIds = {10, 20, 30};
    squad.formation = FormationType::Column;
    squad.spacing = 1.25f;
    // DK2 ground plane is (X, Z) with Y as elevation.
    std::vector<Vec3> leaderPath = {{10.0f, 5.0f, 20.0f}, {10.0f, 6.0f, 21.0f}, {10.0f, 7.0f, 22.0f}};
    std::vector<sf::MemberGeneratedPath> paths = sf::GenerateFormationPaths(squad, leaderPath);
    REQUIRE(paths.size() == 3);
    CHECK_EQ(paths[0].trooperId, 10u);
    CHECK_EQ(paths[1].trooperId, 20u);
    CHECK_EQ(paths[2].trooperId, 30u);
    REQUIRE(paths[0].points.size() == 3);
    for (size_t i = 0; i < leaderPath.size(); ++i) {
        CHECK_POINT(paths[0].points[i], leaderPath[i].x, leaderPath[i].y, leaderPath[i].z);
    }
    // V2 Column follows the leader's arc: slot 1 walks to arc 0.75m, rear slot stays at the start point.
    REQUIRE(paths[1].points.size() == 4);
    for (size_t i = 0; i < paths[1].points.size(); ++i) {
        const float t = static_cast<float>(i) / 3.0f;
        CHECK_POINT(paths[1].points[i], 10.0f, 5.0f + 0.75f * t, 20.0f + 0.75f * t);
    }
    REQUIRE(paths[2].points.size() == 1);
    CHECK_POINT(paths[2].points[0], 10.0f, 5.0f, 20.0f);

    // Wedge travelling east (+X): right in XZ is (0, -1), so lateral offset shifts z down and rear offset shifts x back.
    squad.formation = FormationType::Wedge;
    squad.spacing = 1.0f;
    squad.memberIds = {1, 2};
    leaderPath = {{0.0f, 3.0f, 0.0f}, {2.0f, 4.0f, 0.0f}};
    paths = sf::GenerateFormationPaths(squad, leaderPath);
    REQUIRE(paths.size() == 2);
    REQUIRE(paths[1].points.size() == 7);
    for (size_t i = 0; i < paths[1].points.size(); ++i) {
        const float t = static_cast<float>(i) / 6.0f;
        CHECK_POINT(paths[1].points[i], -0.85f + 2.0f * t, 3.0f + t, -0.75f);
    }

    // Turning path in XZ: the smoothed tangent rounds the corner and the right-side member arcs smoothly outside.
    squad.formation = FormationType::Line;
    squad.spacing = 1.25f;
    squad.memberIds = {1, 2};
    leaderPath = {{0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 1.0f}};
    paths = sf::GenerateFormationPaths(squad, leaderPath);
    REQUIRE(paths.size() == 2);
    const float expectedLineCorner[][3] = {
        {0.000000f, 0.0f, -1.250000f}, {0.286290f, 0.0f, -1.200606f},
        {0.572580f, 0.0f, -1.151212f}, {0.858870f, 0.0f, -1.101818f},
        {1.145160f, 0.0f, -1.052423f}, {1.422307f, 0.0f, -0.875938f},
        {1.699453f, 0.0f, -0.699453f}, {1.875938f, 0.0f, -0.422306f},
        {2.052423f, 0.0f, -0.145160f}, {2.101818f, 0.0f, 0.141130f},
        {2.151212f, 0.0f, 0.427420f},  {2.200606f, 0.0f, 0.713710f},
        {2.250000f, 0.0f, 1.000000f},
    };
    REQUIRE(paths[1].points.size() == sizeof(expectedLineCorner) / sizeof(expectedLineCorner[0]));
    for (size_t i = 0; i < paths[1].points.size(); ++i) {
        CHECK_POINT(paths[1].points[i], expectedLineCorner[i][0], expectedLineCorner[i][1],
                    expectedLineCorner[i][2]);
    }
    const SmoothnessStats lineCornerStats = AnalyzeSmoothness(paths[1].points);
    CHECK(lineCornerStats.foldbacks == 0);
    CHECK(lineCornerStats.minDot > 0.8f);
    CHECK(lineCornerStats.zeroGroundSegments == 0);

    // A single waypoint is degenerate: tangent falls back to (0, 1) in XZ, right to (1, 0).
    squad.formation = FormationType::Column;
    squad.spacing = 1.0f;
    squad.memberIds = {7, 8};
    leaderPath = {{5.0f, 3.0f, 5.0f}};
    paths = sf::GenerateFormationPaths(squad, leaderPath);
    REQUIRE(paths.size() == 2);
    REQUIRE(paths[0].points.size() == 1);
    REQUIRE(paths[1].points.size() == 1);
    CHECK_POINT(paths[0].points[0], 5.0f, 3.0f, 5.0f);
    CHECK_POINT(paths[1].points[0], 5.0f, 3.0f, 4.0f);

    squad.memberIds = {7, 8, 9};
    const std::vector<Vec3> emptyLeaderPath;
    paths = sf::GenerateFormationPaths(squad, emptyLeaderPath);
    REQUIRE(paths.size() == 3);
    CHECK_EQ(paths[0].trooperId, 7u);
    CHECK_EQ(paths[1].trooperId, 8u);
    CHECK_EQ(paths[2].trooperId, 9u);
    CHECK(paths[0].points.empty());
    CHECK(paths[1].points.empty());
    CHECK(paths[2].points.empty());

    squad.memberIds.clear();
    CHECK(sf::GenerateFormationPaths(squad, leaderPath).empty());

    // The leader path is passed through untouched and never queried; blocked followers fall back to the start point.
    squad.memberIds = {7, 8};
    squad.formation = FormationType::Column;
    squad.spacing = 1.0f;
    leaderPath = {{5.0f, 5.0f, 3.0f}, {5.0f, 7.0f, 4.0f}};
    int leaderQueries = 0;
    const auto rejectAll = [&leaderQueries](const Vec2& point) {
        if (std::fabs(point.x - 5.0f) < 1e-5f && std::fabs(point.y - 5.0f) < 1e-5f) ++leaderQueries;
        return false;
    };
    paths = sf::GenerateFormationPaths(squad, leaderPath, rejectAll);
    REQUIRE(paths.size() == 2);
    REQUIRE(paths[0].points.size() == 2);
    CHECK_POINT(paths[0].points[0], 5.0f, 5.0f, 3.0f);
    CHECK_POINT(paths[0].points[1], 5.0f, 7.0f, 4.0f);
    CHECK_EQ(leaderQueries, 0);
    REQUIRE(paths[1].points.size() == 1);
    CHECK_POINT(paths[1].points[0], 5.0f, 5.0f, 3.0f);
}

void TestObstacleAvoidance() {
    sf::Reset();
    SquadGroup squad;
    squad.squadId = 1;
    squad.memberIds = {1, 2};
    squad.formation = FormationType::Line;
    squad.spacing = 2.0f;
    // Slot 1 sits at local (+2, 0); the degenerate tangent gives the world candidate (2, 9, 0).
    const std::vector<Vec3> leaderPath = {{0.0f, 9.0f, 0.0f}};
    const auto checkSingle = [](const std::vector<sf::MemberGeneratedPath>& paths, float x, float z) {
        CHECK(paths.size() == 2);
        if (paths.size() != 2) return;
        CHECK(paths[1].points.size() == 1);
        if (!paths[1].points.empty()) CHECK_POINT(paths[1].points[0], x, 9.0f, z);
    };

    {
        int closestCalls = 0;
        int clearCalls = 0;
        const auto isClear = [&clearCalls](const Vec2& point) {
            ++clearCalls;
            return point.x < 1.5f || point.x > 2.5f;
        };
        const auto closest = [&closestCalls](const Vec2&, Vec2&) {
            ++closestCalls;
            return false;
        };
        const auto paths = sf::GenerateFormationPaths(squad, leaderPath, isClear, closest);
        // V2 tries 0.75 first (x = 1.5 is still rejected at this open boundary), then 0.5 -> x = 1.0.
        checkSingle(paths, 1.0f, 0.0f);
        CHECK(clearCalls > 0);
        CHECK_EQ(closestCalls, 0);
    }
    {
        int closestCalls = 0;
        const auto isClear = [](const Vec2& point) {
            return !(point.x >= 0.6f && point.x <= 2.5f);
        };
        const auto closest = [&closestCalls](const Vec2&, Vec2&) {
            ++closestCalls;
            return true;
        };
        const auto paths = sf::GenerateFormationPaths(squad, leaderPath, isClear, closest);
        checkSingle(paths, 0.5f, 0.0f);
        CHECK_EQ(closestCalls, 0);
    }
    {
        int clearCalls = 0;
        const auto isClear = [&clearCalls](const Vec2& point) {
            ++clearCalls;
            return point.x <= 0.3f;
        };
        const auto paths = sf::GenerateFormationPaths(squad, leaderPath, isClear);
        checkSingle(paths, 0.0f, 0.0f);
        CHECK(clearCalls > 0);
    }
    {
        int closestCalls = 0;
        const auto isClear = [](const Vec2& point) { return point.x <= 0.3f; };
        const auto closest = [&closestCalls](const Vec2&, Vec2& snapped) {
            ++closestCalls;
            snapped = Vec2{0.25f, 0.1f};
            return true;
        };
        const auto paths = sf::GenerateFormationPaths(squad, leaderPath, isClear, closest);
        // Scale 0.0 is reached first when the leader itself is clear, so closest-clear is not needed here.
        checkSingle(paths, 0.0f, 0.0f);
        CHECK_EQ(closestCalls, 0);
    }
    {
        int closestCalls = 0;
        const auto isClear = [](const Vec2& point) { return point.x <= 0.1f; };
        const auto closest = [&closestCalls](const Vec2&, Vec2& snapped) {
            ++closestCalls;
            snapped = Vec2{0.2f, 0.0f};
            return true;
        };
        const auto paths = sf::GenerateFormationPaths(squad, leaderPath, isClear, closest);
        // The snapped point (0.2) is itself rejected by isClear; the leader remains the last resort.
        checkSingle(paths, 0.0f, 0.0f);
        CHECK_EQ(closestCalls, 0);
    }
    {
        int closestCalls = 0;
        const auto isClear = [](const Vec2& point) { return point.x <= 0.1f; };
        const auto closest = [&closestCalls](const Vec2&, Vec2&) {
            ++closestCalls;
            return false;
        };
        const auto paths = sf::GenerateFormationPaths(squad, leaderPath, isClear, closest);
        checkSingle(paths, 0.0f, 0.0f);
        CHECK_EQ(closestCalls, 0);
    }
    {
        int clearCalls = 0;
        int closestCalls = 0;
        const auto isClear = [&clearCalls](const Vec2&) {
            ++clearCalls;
            return true;
        };
        const auto closest = [&closestCalls](const Vec2&, Vec2& snapped) {
            ++closestCalls;
            snapped = Vec2{0.0f, 0.0f};
            return true;
        };
        const auto paths = sf::GenerateFormationPaths(squad, leaderPath, isClear, closest);
        checkSingle(paths, 2.0f, 0.0f);
        CHECK(clearCalls > 0);
        CHECK_EQ(closestCalls, 0);
    }
    {
        int closestCalls = 0;
        const auto closest = [&closestCalls](const Vec2&, Vec2& snapped) {
            ++closestCalls;
            snapped = Vec2{9.0f, 9.0f};
            return true;
        };
        const auto paths = sf::GenerateFormationPaths(squad, leaderPath, nullptr, closest);
        checkSingle(paths, 2.0f, 0.0f);
        CHECK_EQ(closestCalls, 0);
    }
}

void TestSplitAndMergeSegments() {
    sf::Reset();
    CHECK(!sf::MarkSplitPoint(999, 1));
    const uint32_t squadId = sf::CreateSquad("Split Team", {1, 2, 3}, FormationType::Column, 2.0f);
    CHECK(!sf::MarkSplitPoint(squadId, -1));
    CHECK(sf::MarkSplitPoint(squadId, 1));
    const SquadGroup* squad = sf::FindSquad(squadId);
    REQUIRE(squad != nullptr);
    REQUIRE(squad->splits.size() == 1);
    CHECK_EQ(squad->splits[0].splitWpIndex, 1);
    CHECK_EQ(squad->splits[0].mergeWpIndex, -1);
    CHECK(squad->splits[0].autoSyncAtMerge);
    CHECK_EQ(squad->splits[0].mergeSyncId, 0u);

    CHECK(!sf::MarkSplitPoint(squadId, 2));
    squad = sf::FindSquad(squadId);
    REQUIRE(squad != nullptr);
    CHECK_EQ(squad->splits.size(), 1u);

    CHECK(!sf::MarkMergePoint(squadId, 1, false));
    CHECK(!sf::MarkMergePoint(squadId, 0, false));
    CHECK(!sf::MarkMergePoint(squadId, -2, false));
    CHECK(!sf::MarkMergePoint(999, 5, false));
    squad = sf::FindSquad(squadId);
    REQUIRE(squad != nullptr);
    CHECK_EQ(squad->splits[0].mergeWpIndex, -1);
    CHECK(squad->splits[0].autoSyncAtMerge);

    CHECK(sf::MarkMergePoint(squadId, 3, false, 314u));
    squad = sf::FindSquad(squadId);
    REQUIRE(squad != nullptr);
    REQUIRE(squad->splits.size() == 1);
    CHECK_EQ(squad->splits[0].mergeWpIndex, 3);
    CHECK(!squad->splits[0].autoSyncAtMerge);
    CHECK_EQ(squad->splits[0].mergeSyncId, 314u);
    CHECK(!sf::MarkMergePoint(squadId, 4, true));
    squad = sf::FindSquad(squadId);
    REQUIRE(squad != nullptr);
    CHECK_EQ(squad->splits[0].mergeSyncId, 314u);

    CHECK(sf::MarkSplitPoint(squadId, 5));
    CHECK(!sf::MarkSplitPoint(squadId, 6));
    CHECK(sf::MarkMergePoint(squadId, 9));
    squad = sf::FindSquad(squadId);
    REQUIRE(squad != nullptr);
    REQUIRE(squad->splits.size() == 2);
    CHECK_EQ(squad->splits[1].splitWpIndex, 5);
    CHECK_EQ(squad->splits[1].mergeWpIndex, 9);
    CHECK(squad->splits[1].autoSyncAtMerge);
    CHECK_EQ(squad->splits[1].mergeSyncId, 0u);
    CHECK(!sf::MarkSplitPoint(999, 0));
    CHECK(!sf::MarkMergePoint(999, 3));

    // Closed split (1, 3): only index 2 is strictly inside and follows the leader.
    const uint32_t genId = sf::CreateSquad("Split Gen", {10, 20, 30}, FormationType::Column, 2.0f);
    CHECK(sf::MarkSplitPoint(genId, 1));
    CHECK(sf::MarkMergePoint(genId, 3, false));
    squad = sf::FindSquad(genId);
    REQUIRE(squad != nullptr);
    const std::vector<Vec3> leaderPath = {
        {0.0f, 1.0f, 0.0f}, {0.0f, 2.0f, 1.0f}, {0.0f, 3.0f, 2.0f},
        {0.0f, 4.0f, 3.0f}, {0.0f, 5.0f, 4.0f}, {0.0f, 6.0f, 5.0f},
    };
    const auto paths = sf::GenerateFormationPaths(*squad, leaderPath);
    REQUIRE(paths.size() == 3);
    CHECK_EQ(paths[0].trooperId, 10u);
    CHECK_EQ(paths[1].trooperId, 20u);
    CHECK_EQ(paths[2].trooperId, 30u);
    // V2 refines each non-split gap; the split interior stays verbatim at the original leader waypoint.
    REQUIRE(paths[1].points.size() == 12);
    CHECK_POINT(paths[1].points.front(), 0.0f, 1.0f, -2.0f);
    CHECK_POINT(paths[1].points.back(), 0.0f, 6.0f, 3.0f);
    CHECK(ContainsPoint(paths[1].points, Vec3{0.0f, 2.0f, -1.0f}));
    CHECK(ContainsPoint(paths[1].points, Vec3{0.0f, 3.0f, 2.0f}));
    CHECK(ContainsPoint(paths[1].points, Vec3{0.0f, 4.0f, 1.0f}));
    REQUIRE(paths[2].points.size() == 12);
    CHECK_POINT(paths[2].points.front(), 0.0f, 1.0f, -4.0f);
    CHECK_POINT(paths[2].points.back(), 0.0f, 6.0f, 1.0f);
    CHECK(ContainsPoint(paths[2].points, Vec3{0.0f, 2.0f, -3.0f}));
    CHECK(ContainsPoint(paths[2].points, Vec3{0.0f, 3.0f, 2.0f}));
    CHECK(!ContainsPoint(paths[2].points, Vec3{0.0f, 3.0f, -2.0f}));
    CHECK(ContainsPoint(paths[2].points, Vec3{0.0f, 4.0f, -1.0f}));

    // Open split at index 1: index 1 keeps its formation slot, later indices follow the leader.
    const uint32_t openId = sf::CreateSquad("Open Split", {40, 50}, FormationType::Column, 1.0f);
    CHECK(sf::MarkSplitPoint(openId, 1));
    squad = sf::FindSquad(openId);
    REQUIRE(squad != nullptr);
    const std::vector<Vec3> openLeader = {
        {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 2.0f}, {0.0f, 0.0f, 3.0f},
    };
    const auto openPaths = sf::GenerateFormationPaths(*squad, openLeader);
    REQUIRE(openPaths.size() == 2);
    REQUIRE(openPaths[1].points.size() == 6);
    CHECK_POINT(openPaths[1].points[0], 0.0f, 0.0f, -1.0f);
    CHECK(ContainsPoint(openPaths[1].points, Vec3{0.0f, 0.0f, 0.0f}));
    CHECK_POINT(openPaths[1].points[4], 0.0f, 0.0f, 2.0f);
    CHECK_POINT(openPaths[1].points[5], 0.0f, 0.0f, 3.0f);
}

void TestSplitPathPreservation() {
    sf::Reset();
    const uint32_t genId = sf::CreateSquad("Preserve Split", {10, 20, 30}, FormationType::Column, 2.0f);
    CHECK(sf::MarkSplitPoint(genId, 1));
    CHECK(sf::MarkMergePoint(genId, 4, true, 501u));
    const SquadGroup* squad = sf::FindSquad(genId);
    REQUIRE(squad != nullptr);
    REQUIRE(squad->splits.size() == 1);
    CHECK_EQ(squad->splits[0].mergeSyncId, 501u);
    CHECK(squad->splits[0].autoSyncAtMerge);

    std::vector<Vec3> leaderPath;
    for (int i = 0; i < 8; ++i) {
        leaderPath.push_back(Vec3{10.0f, static_cast<float>(i) + 1.0f, static_cast<float>(i)});
    }
    std::vector<Vec3> existing20;
    for (int i = 0; i < 8; ++i) {
        existing20.push_back(
            Vec3{100.0f + static_cast<float>(i), 200.0f + static_cast<float>(i) * 0.5f,
                 300.0f + static_cast<float>(i)});
    }
    std::unordered_map<uint32_t, std::vector<Vec3>> existing;
    existing[20] = existing20;
    auto paths = sf::GenerateFormationPaths(*squad, leaderPath, nullptr, nullptr, &existing);
    REQUIRE(paths.size() == 3);
    CHECK_EQ(paths[0].trooperId, 10u);
    CHECK_EQ(paths[1].trooperId, 20u);
    CHECK_EQ(paths[2].trooperId, 30u);
    REQUIRE(paths[0].points.size() == leaderPath.size());
    for (size_t i = 0; i < leaderPath.size(); ++i) {
        CHECK_POINT(paths[0].points[i], leaderPath[i].x, leaderPath[i].y, leaderPath[i].z);
    }
    // V2 refines the non-split gaps but preserves the strictly-inside branch waypoints verbatim.
    REQUIRE(paths[1].points.size() == 16);
    CHECK_POINT(paths[1].points.front(), 10.0f, 1.0f, -2.0f);
    CHECK_POINT(paths[1].points.back(), 10.0f, 8.0f, 5.0f);
    CHECK(ContainsPoint(paths[1].points, Vec3{10.0f, 2.0f, -1.0f}));
    CHECK(ContainsPoint(paths[1].points, Vec3{10.0f, 5.0f, 2.0f}));
    const int existingFirst = IndexOfPoint(paths[1].points, existing20[2]);
    const int existingSecond = IndexOfPoint(paths[1].points, existing20[3]);
    CHECK(existingFirst >= 0);
    CHECK(existingSecond > existingFirst);
    CHECK(!ContainsPoint(paths[1].points, existing20[0]));
    CHECK(!ContainsPoint(paths[1].points, existing20[4]));
    CHECK(!ContainsPoint(paths[1].points, Vec3{10.0f, 3.0f, 0.0f}));

    REQUIRE(paths[2].points.size() == 16);
    CHECK_POINT(paths[2].points.front(), 10.0f, 1.0f, -3.0f - 1.0f);
    CHECK_POINT(paths[2].points.back(), 10.0f, 8.0f, 3.0f);
    CHECK(ContainsPoint(paths[2].points, Vec3{10.0f, 2.0f, -3.0f}));
    CHECK(ContainsPoint(paths[2].points, Vec3{10.0f, 5.0f, 0.0f}));
    // No independent path: only the branch interior falls back to the raw leader waypoints.
    CHECK(ContainsPoint(paths[2].points, leaderPath[2]));
    CHECK(ContainsPoint(paths[2].points, leaderPath[3]));
    CHECK(!ContainsPoint(paths[2].points, Vec3{10.0f, 3.0f, -2.0f}));

    // An existing path shorter than the leader path falls back per missing index.
    existing.clear();
    existing[20] = {existing20[0], existing20[1], existing20[2]};
    paths = sf::GenerateFormationPaths(*squad, leaderPath, nullptr, nullptr, &existing);
    REQUIRE(paths.size() == 3);
    REQUIRE(paths[1].points.size() == 16);
    CHECK_POINT(paths[1].points[0], 10.0f, 1.0f, -2.0f);
    CHECK(ContainsPoint(paths[1].points, Vec3{10.0f, 2.0f, -1.0f}));
    const int keptExisting = IndexOfPoint(paths[1].points, existing20[2]);
    CHECK(keptExisting >= 0);
    CHECK(!ContainsPoint(paths[1].points, existing20[3]));
    // Index 3 is missing from the short existing path, so the raw leader waypoint is kept there.
    const int fallbackIndex = IndexOfPoint(paths[1].points, leaderPath[3]);
    CHECK(fallbackIndex > keptExisting);

    // Open split: every index after splitWpIndex is preserved; the split anchor is not.
    sf::Reset();
    const uint32_t openId = sf::CreateSquad("Open Preserve", {40, 50}, FormationType::Column, 1.0f);
    CHECK(sf::MarkSplitPoint(openId, 2));
    const SquadGroup* openSquad = sf::FindSquad(openId);
    REQUIRE(openSquad != nullptr);
    const std::vector<Vec3> openLeader = {
        {0.0f, 1.0f, 0.0f}, {0.0f, 2.0f, 1.0f}, {0.0f, 3.0f, 2.0f},
        {0.0f, 4.0f, 3.0f}, {0.0f, 5.0f, 4.0f},
    };
    std::vector<Vec3> existing50;
    for (int i = 0; i < 5; ++i) {
        existing50.push_back(
            Vec3{50.0f + static_cast<float>(i), 60.0f + static_cast<float>(i),
                 70.0f + static_cast<float>(i)});
    }
    existing.clear();
    existing[50] = existing50;
    auto openPaths = sf::GenerateFormationPaths(*openSquad, openLeader, nullptr, nullptr, &existing);
    REQUIRE(openPaths.size() == 2);
    REQUIRE(openPaths[1].points.size() == 9);
    CHECK_POINT(openPaths[1].points.front(), 0.0f, 1.0f, -1.0f);
    CHECK(ContainsPoint(openPaths[1].points, Vec3{0.0f, 3.0f, 1.0f}));
    CHECK(!ContainsPoint(openPaths[1].points, existing50[2]));
    const int openFirst = IndexOfPoint(openPaths[1].points, existing50[3]);
    const int openSecond = IndexOfPoint(openPaths[1].points, existing50[4]);
    CHECK_EQ(openFirst, 7);
    CHECK_EQ(openSecond, 8);

    // Multiple closed splits preserve only indices strictly inside each segment.
    sf::Reset();
    const uint32_t multiId = sf::CreateSquad("Multi Preserve", {60, 70}, FormationType::Column, 2.0f);
    CHECK(sf::MarkSplitPoint(multiId, 1));
    CHECK(sf::MarkMergePoint(multiId, 3, true, 11u));
    CHECK(sf::MarkSplitPoint(multiId, 5));
    CHECK(sf::MarkMergePoint(multiId, 7, false, 12u));
    const SquadGroup* multiSquad = sf::FindSquad(multiId);
    REQUIRE(multiSquad != nullptr);
    REQUIRE(multiSquad->splits.size() == 2);
    CHECK_EQ(multiSquad->splits[0].mergeSyncId, 11u);
    CHECK_EQ(multiSquad->splits[1].mergeSyncId, 12u);
    std::vector<Vec3> multiLeader;
    std::vector<Vec3> existing70;
    for (int i = 0; i < 9; ++i) {
        const float f = static_cast<float>(i);
        multiLeader.push_back(Vec3{0.0f, f + 1.0f, f});
        existing70.push_back(Vec3{200.0f + f, 300.0f + f, 400.0f + f});
    }
    existing.clear();
    existing[70] = existing70;
    auto multiPaths = sf::GenerateFormationPaths(*multiSquad, multiLeader, nullptr, nullptr, &existing);
    REQUIRE(multiPaths.size() == 2);
    REQUIRE(multiPaths[1].points.size() == 17);
    CHECK_POINT(multiPaths[1].points.front(), 0.0f, 1.0f, -2.0f);
    CHECK_POINT(multiPaths[1].points.back(), 0.0f, 9.0f, 6.0f);
    CHECK(ContainsPoint(multiPaths[1].points, Vec3{0.0f, 2.0f, -1.0f}));
    CHECK(ContainsPoint(multiPaths[1].points, Vec3{0.0f, 4.0f, 1.0f}));
    CHECK(ContainsPoint(multiPaths[1].points, Vec3{0.0f, 6.0f, 3.0f}));
    CHECK(ContainsPoint(multiPaths[1].points, Vec3{0.0f, 8.0f, 5.0f}));
    const int multiFirst = IndexOfPoint(multiPaths[1].points, existing70[2]);
    const int multiSecond = IndexOfPoint(multiPaths[1].points, existing70[6]);
    CHECK(multiFirst > 0);
    CHECK(multiSecond > multiFirst);
    CHECK(!ContainsPoint(multiPaths[1].points, existing70[1]));
    CHECK(!ContainsPoint(multiPaths[1].points, existing70[3]));
    CHECK(!ContainsPoint(multiPaths[1].points, existing70[5]));
    CHECK(!ContainsPoint(multiPaths[1].points, existing70[7]));

    // With existing paths supplied, obstacle resolution still runs outside splits and at anchors only.
    SquadGroup obstacleSquad;
    obstacleSquad.squadId = 1;
    obstacleSquad.memberIds = {1, 2};
    obstacleSquad.formation = FormationType::Column;
    obstacleSquad.spacing = 2.0f;
    obstacleSquad.splits.push_back(SquadSplitSegment{1, 4, true, 77u});
    const std::vector<Vec3> obstacleLeader = {
        {10.0f, 1.0f, 0.0f}, {10.0f, 2.0f, 1.0f}, {10.0f, 3.0f, 2.0f},
        {10.0f, 4.0f, 3.0f}, {10.0f, 5.0f, 4.0f}, {10.0f, 6.0f, 5.0f},
    };
    std::vector<Vec3> existing2;
    for (int i = 0; i < 6; ++i) {
        const float f = static_cast<float>(i);
        existing2.push_back(Vec3{500.0f + f, 600.0f + f, 700.0f + f});
    }
    existing.clear();
    existing[2] = existing2;
    int clearCalls = 0;
    const auto isClear = [&clearCalls](const Vec2&) {
        ++clearCalls;
        return true;
    };
    auto obstaclePaths =
        sf::GenerateFormationPaths(obstacleSquad, obstacleLeader, isClear, nullptr, &existing);
    REQUIRE(obstaclePaths.size() == 2);
    REQUIRE(obstaclePaths[1].points.size() == 10);
    CHECK_POINT(obstaclePaths[1].points.front(), 10.0f, 1.0f, -2.0f);
    CHECK_POINT(obstaclePaths[1].points.back(), 10.0f, 6.0f, 3.0f);
    CHECK(ContainsPoint(obstaclePaths[1].points, Vec3{10.0f, 2.0f, -1.0f}));
    CHECK(ContainsPoint(obstaclePaths[1].points, Vec3{10.0f, 5.0f, 2.0f}));
    const int obstacleFirst = IndexOfPoint(obstaclePaths[1].points, existing2[2]);
    const int obstacleSecond = IndexOfPoint(obstaclePaths[1].points, existing2[3]);
    CHECK(obstacleFirst > 0);
    CHECK_EQ(obstacleSecond, obstacleFirst + 1);
    CHECK(!ContainsPoint(obstaclePaths[1].points, existing2[1]));
    CHECK(!ContainsPoint(obstaclePaths[1].points, existing2[4]));
    CHECK(!ContainsPoint(obstaclePaths[1].points, Vec3{10.0f, 3.0f, 0.0f}));
    CHECK(clearCalls > 0);
}

void TestJitteredLSmoothness() {
    sf::Reset();
    const int pointCount = 84;
    const std::vector<Vec3> jittered = MakeJitteredLPath(pointCount, 0.05f);
    const std::vector<Vec3> clean = MakeJitteredLPath(pointCount, 0.0f);
    const std::vector<Vec3> cleanJitterCheck = MakeJitteredLPath(pointCount, 0.05f);
    CHECK(SamePoints(jittered, cleanJitterCheck));
    const float rawLength = PathLengthXZ(jittered);
    CHECK(rawLength > 17.0f);
    const FormationType formations[] = {FormationType::DoubleColumn, FormationType::Wedge,
                                        FormationType::Line, FormationType::Column};
    for (FormationType formation : formations) {
        SquadGroup squad;
        squad.memberIds = {1, 2, 3, 4, 5, 6, 7};
        squad.formation = formation;
        squad.spacing = 1.25f;
        const auto paths = sf::GenerateFormationPaths(squad, jittered);
        const auto smoothBaseline = sf::GenerateFormationPaths(squad, clean);
        REQUIRE(paths.size() == 7);
        REQUIRE(smoothBaseline.size() == 7);
        // Slot 0 is always the untouched input, jitter included.
        CHECK(SamePoints(paths[0].points, jittered));
        float totalNoisy = 0.0f;
        float totalBaseline = 0.0f;
        for (size_t slot = 1; slot < paths.size(); ++slot) {
            const std::vector<Vec3>& points = paths[slot].points;
            REQUIRE(points.size() >= 2);
            const SmoothnessStats stats = AnalyzeSmoothness(points);
            CHECK_EQ(stats.foldbacks, 0);
            CHECK(stats.minDot > -0.25f);
            CHECK_EQ(stats.zeroGroundSegments, 0);
            CHECK(points.size() < jittered.size());
            CHECK(stats.minSpacing >= 0.12f);
            CHECK(stats.maxSpacing <= 0.36f);
            const float noisyLength = PathLengthXZ(points);
            const float baselineLength = PathLengthXZ(smoothBaseline[slot].points);
            CHECK(noisyLength <= baselineLength + 0.9f);
            if (formation == FormationType::Column) {
                CHECK(noisyLength < rawLength * 0.9f);
            }
            totalNoisy += noisyLength;
            totalBaseline += baselineLength;
        }
        CHECK(totalNoisy <= totalBaseline + 3.0f);
    }
}

void TestOriginBlendForwardEntry() {
    sf::Reset();
    const std::vector<Vec3> leader = {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 3.0f}, {0.0f, 0.0f, 6.0f},
                                      {0.0f, 0.0f, 9.0f}, {0.0f, 0.0f, 12.0f}};
    const std::unordered_map<uint32_t, Vec3> origins = {
        {2, Vec3{0.9f, 0.0f, -1.6f}},
        {3, Vec3{-1.1f, 0.0f, -2.2f}},
        {4, Vec3{-0.3f, 0.0f, -3.1f}},
    };
    const FormationType formations[] = {FormationType::Column, FormationType::DoubleColumn,
                                        FormationType::Line, FormationType::Wedge,
                                        FormationType::Staggered};
    for (FormationType formation : formations) {
        SquadGroup squad;
        squad.memberIds = {1, 2, 3, 4};
        squad.formation = formation;
        squad.spacing = 1.25f;
        const auto paths = sf::GenerateFormationPaths(squad, leader, nullptr, nullptr, nullptr, &origins);
        REQUIRE(paths.size() == 4);
        for (size_t slot = 1; slot < paths.size(); ++slot) {
            const uint32_t id = static_cast<uint32_t>(slot + 1);
            const Vec3& origin = origins.at(id);
            const std::vector<Vec3>& points = paths[slot].points;
            REQUIRE(points.size() >= 2);
            // The follower starts exactly at its own origin, not at a precomputed rear formation slot.
            CHECK_POINT(points.front(), origin.x, origin.y, origin.z);
            const SmoothnessStats stats = AnalyzeSmoothness(points);
            CHECK_EQ(stats.foldbacks, 0);
            CHECK(stats.minDot > 0.0f);
            CHECK_EQ(stats.zeroGroundSegments, 0);
            // The leader heads straight +Z: every blended/forward segment must make forward progress.
            CHECK(MinForwardDot(points, 0.0f, 1.0f) > 0.25f);
            if (formation == FormationType::Column) {
                const float trail = static_cast<float>(slot) * 1.25f;
                CHECK_POINT(points.back(), 0.0f, 0.0f, 12.0f - trail);
            }
        }
    }

    // Short Column path: never extrapolate behind the leader or walk backwards to chase a rear slot.
    SquadGroup column;
    column.memberIds = {1, 2, 3};
    column.formation = FormationType::Column;
    column.spacing = 1.25f;
    const std::vector<Vec3> shortLeader = {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.6f}};
    const Vec3 farOrigin{0.0f, 0.0f, -2.0f};
    const Vec3 alreadyClose{-0.0f, 0.0f, 0.3f};
    const std::unordered_map<uint32_t, Vec3> shortOrigins = {{2, farOrigin}, {3, alreadyClose}};
    const auto shortPaths =
        sf::GenerateFormationPaths(column, shortLeader, nullptr, nullptr, nullptr, &shortOrigins);
    REQUIRE(shortPaths.size() == 3);
    const std::vector<Vec3>& approaching = shortPaths[1].points;
    REQUIRE(approaching.size() >= 3);
    CHECK_POINT(approaching.front(), farOrigin.x, farOrigin.y, farOrigin.z);
    float previousDistance = DistanceXZ(approaching.front(), shortLeader.back());
    CHECK(previousDistance > 1.25f);
    for (size_t i = 1; i < approaching.size(); ++i) {
        const float distance = DistanceXZ(approaching[i], shortLeader.back());
        CHECK(distance <= previousDistance + 1e-3f);
        CHECK(distance >= 1.25f - 1e-3f);
        previousDistance = distance;
    }
    CHECK_NEAR(previousDistance, 1.25f, 1e-3f);
    CHECK_NEAR(approaching.back().z, 0.6f - 1.25f, 1e-3f);
    CHECK(MinForwardDot(approaching, 0.0f, 1.0f) > 0.99f);
    // Already inside the requested gap: stay put instead of retreating.
    REQUIRE(shortPaths[2].points.size() == 1);
    CHECK_POINT(shortPaths[2].points[0], alreadyClose.x, alreadyClose.y, alreadyClose.z);
}

void TestNarrowDoorCorridorTuck() {
    sf::Reset();
    const float wallX0 = 8.7f;
    const float wallX1 = 9.3f;
    const float gapHalf = 0.43f;
    const float wallZ = 50.0f;
    const auto inWall = [=](const Vec2& point) {
        return point.x >= wallX0 && point.x <= wallX1 && std::fabs(point.y) >= gapHalf &&
               std::fabs(point.y) <= wallZ;
    };
    const auto isClear = [&inWall](const Vec2& point) { return !inWall(point); };
    const auto closestClear = [=](const Vec2& point, Vec2& out) {
        if (!inWall(point)) {
            out = point;
            return true;
        }
        out = Vec2{std::clamp(point.x, wallX0 + 0.02f, wallX1 - 0.02f),
                   (point.y >= 0.0f ? 1.0f : -1.0f) * (gapHalf - 0.02f)};
        return true;
    };
    const auto hitsRect = [](const Vec2& a, const Vec2& b, float x0, float x1, float z0, float z1) {
        float t0 = 0.0f;
        float t1 = 1.0f;
        const float dx = b.x - a.x;
        const float dz = b.y - a.y;
        const auto clip = [&t0, &t1](float p, float q) {
            if (std::fabs(p) < 1e-9f) return q >= 0.0f;
            const float ratio = q / p;
            if (p < 0.0f) {
                if (ratio > t1) return false;
                if (ratio > t0) t0 = ratio;
            } else {
                if (ratio < t0) return false;
                if (ratio < t1) t1 = ratio;
            }
            return true;
        };
        if (!clip(-dx, a.x - x0) || !clip(dx, x1 - a.x) || !clip(-dz, a.y - z0) ||
            !clip(dz, z1 - a.y)) {
            return false;
        }
        return t0 <= t1;
    };
    const auto lineHits = [=](const Vec2& a, const Vec2& b) {
        return hitsRect(a, b, wallX0, wallX1, gapHalf, wallZ) ||
               hitsRect(a, b, wallX0, wallX1, -wallZ, -gapHalf);
    };
    std::vector<Vec3> leader;
    for (int i = 0; i <= 100; ++i) {
        leader.push_back(Vec3{20.0f * static_cast<float>(i) / 100.0f, 1.5f, 0.0f});
    }

    const FormationType formations[] = {FormationType::Column, FormationType::DoubleColumn,
                                        FormationType::Line, FormationType::Wedge,
                                        FormationType::Staggered};
    for (FormationType formation : formations) {
        SquadGroup squad;
        squad.memberIds = {1, 2, 3, 4, 5, 6, 7};
        squad.formation = formation;
        squad.spacing = 1.25f;
        const auto paths = sf::GenerateFormationPaths(squad, leader, isClear, closestClear, nullptr,
                                                      nullptr, lineHits);
        REQUIRE(paths.size() == 7);
        CHECK(SamePoints(paths[0].points, leader));
        for (size_t slot = 1; slot < paths.size(); ++slot) {
            const std::vector<Vec3>& points = paths[slot].points;
            REQUIRE(points.size() >= 2);
            const SmoothnessStats stats = AnalyzeSmoothness(points);
            CHECK_EQ(stats.foldbacks, 0);
            CHECK(stats.minDot > -0.25f);
            CHECK_EQ(stats.zeroGroundSegments, 0);
            for (const Vec3& point : points) {
                CHECK(isClear(Vec2{point.x, point.z}));
            }
            for (size_t i = 1; i < points.size(); ++i) {
                CHECK(!lineHits(Vec2{points[i - 1].x, points[i - 1].z},
                                Vec2{points[i].x, points[i].z}));
            }
        }
        if (formation == FormationType::Column) continue;

        // The first follower is wide outside the door, tucks smoothly before it, then fans back out.
        const std::vector<Vec3>& follower = paths[1].points;
        const auto widthNear = [&follower](float x) {
            float best = std::numeric_limits<float>::max();
            float width = 0.0f;
            for (const Vec3& point : follower) {
                const float delta = std::fabs(point.x - x);
                if (delta < best) {
                    best = delta;
                    width = std::fabs(point.z);
                }
            }
            return width;
        };
        const float fullWidth = widthNear(3.0f);
        const float midTuck = widthNear(7.4f);
        const float tuckedWidth = widthNear(8.4f);
        const float midExpand = widthNear(10.5f);
        const float recoveredWidth = widthNear(12.0f);
        CHECK(fullWidth > 0.1f);
        CHECK(midTuck > tuckedWidth + 0.005f);
        CHECK(midTuck < fullWidth - 0.005f);
        CHECK(tuckedWidth < fullWidth * 0.88f);
        CHECK(tuckedWidth > 0.0f);
        CHECK(midExpand > tuckedWidth + 0.005f);
        CHECK(midExpand < fullWidth - 0.005f);
        CHECK(recoveredWidth > fullWidth * 0.95f);
        CHECK(recoveredWidth < fullWidth * 1.05f);
    }
}

void TestClosestClearFallback() {
    sf::Reset();
    std::vector<Vec3> leader;
    for (int i = 0; i <= 30; ++i) {
        leader.push_back(Vec3{0.0f, 0.0f, 6.0f * static_cast<float>(i) / 30.0f});
    }
    SquadGroup squad;
    squad.memberIds = {1, 2};
    squad.formation = FormationType::Line;
    squad.spacing = 2.0f;
    const float cutZ = 3.0f;
    // Full clearance accepts only the full and 0.75 offsets, plus a narrow island for the snapped point.
    const auto isClear = [cutZ](const Vec2& point) {
        if (point.y < cutZ) {
            return point.x <= 0.01f || point.x >= 1.999f || std::fabs(point.x - 1.8f) < 0.002f;
        }
        return point.x <= 1.501f;
    };
    int closestCalls = 0;
    const auto closest = [&closestCalls, cutZ](const Vec2& requested, Vec2& out) {
        ++closestCalls;
        if (requested.y < cutZ) {
            out = Vec2{1.8f, requested.y};
            return true;
        }
        return false;
    };
    const auto paths = sf::GenerateFormationPaths(squad, leader, isClear, closest);
    REQUIRE(paths.size() == 2);
    REQUIRE(paths[1].points.size() > 3);
    CHECK(closestCalls > 0);
    for (const Vec3& point : paths[1].points) {
        CHECK(isClear(Vec2{point.x, point.z}));
    }
    CHECK_NEAR(paths[1].points.front().x, 2.0f, 1e-3f);
    CHECK_NEAR(paths[1].points.back().x, 1.5f, 1e-3f);
    bool usedSnappedPoint = false;
    for (const Vec3& point : paths[1].points) {
        if (std::fabs(point.x - 1.8f) < 1e-3f) usedSnappedPoint = true;
    }
    CHECK(usedSnappedPoint);
    const SmoothnessStats stats = AnalyzeSmoothness(paths[1].points);
    CHECK_EQ(stats.foldbacks, 0);
    CHECK(stats.minDot > 0.5f);
}

void TestSingleOperatorRecognition() {
    sf::Reset();
    const int32_t recognized[] = {20, 21, 22, 23, 24, 26, 27, 28, 29, 30,
                                  31, 32, 33, 34, 35, 36, 37, 38, 39};
    int recognizedCount = 0;
    for (int32_t action = -10; action <= 100; ++action) {
        const bool expected =
            std::find(std::begin(recognized), std::end(recognized), action) != std::end(recognized);
        if (expected) ++recognizedCount;
        CHECK_EQ(sf::IsSingleOperatorAction(action), expected);
    }
    CHECK_EQ(recognizedCount, 19);
    CHECK(!sf::IsSingleOperatorAction(19));
    CHECK(!sf::IsSingleOperatorAction(25));
    CHECK(!sf::IsSingleOperatorAction(40));
}

void TestOperatorSelection() {
    sf::Reset();
    SquadGroup squad;
    squad.squadId = 1;
    squad.memberIds = {10, 20, 30, 40, 50};

    {
        std::vector<TrooperSnapshot> troopers;
        troopers.push_back(MakeTrooper(10, 10.0f, 0.0f, 0.0f, 100.0f));
        troopers.push_back(MakeTrooper(20, 2.0f, 0.0f, 0.0f, 100.0f));
        troopers.push_back(MakeTrooper(30, 0.1f, 0.0f, 0.0f, 0.0f));
        troopers.push_back(MakeTrooper(50, 0.2f, 0.0f, 0.0f, -5.0f));
        troopers.push_back(MakeTrooper(99, 0.0f, 0.0f, 0.0f, 100.0f));
        CHECK_EQ(sf::SelectBestOperatorForAction(squad, troopers, 21, Vec3{0.0f, 0.0f, 0.0f}), 20u);
    }
    {
        SquadGroup pair;
        pair.memberIds = {10, 20};
        const std::vector<TrooperSnapshot> troopers = {
            MakeTrooper(10, 0.0f, 0.0f, 0.0f, 30.0f),
            MakeTrooper(20, 0.0f, 0.0f, 0.0f, 80.0f),
        };
        CHECK_EQ(sf::SelectBestOperatorForAction(pair, troopers, 21, Vec3{0.0f, 0.0f, 0.0f}), 20u);
    }
    {
        SquadGroup pair;
        pair.memberIds = {50, 40};
        const std::vector<TrooperSnapshot> troopers = {
            MakeTrooper(50, 3.0f, 1.0f, 2.0f, 75.0f),
            MakeTrooper(40, 3.0f, 1.0f, 2.0f, 75.0f),
        };
        CHECK_EQ(sf::SelectBestOperatorForAction(pair, troopers, 21, Vec3{0.0f, 0.0f, 0.0f}), 50u);
    }
    {
        SquadGroup pair;
        pair.memberIds = {10, 20};
        const std::vector<TrooperSnapshot> troopers = {
            MakeTrooper(10, 0.0f, 0.0f, 5.0f, 100.0f),
            MakeTrooper(20, 0.0f, 0.0f, 0.0f, 100.0f),
        };
        CHECK_EQ(sf::SelectBestOperatorForAction(pair, troopers, 22, Vec3{0.0f, 0.0f, 5.0f}), 10u);
    }

    struct ToolCase {
        int32_t action;
        const char* equipment;
    };
    const ToolCase toolCases[] = {
        {23, "Flashbang"},          {23, "Frag Grenade"},      {23, "Smoke Grenade"},
        {24, "Explosives"},         {24, "Breaching Charge"},  {26, "Spy Camera"},
        {27, "Crowbar"},            {29, "Dynamic Hammer"},    {30, "Lockpick"},
        {31, "Lockpick Machine"},   {33, "Defuse Kit"},        {34, "Breacher Shotgun"},
        {35, "BOLT-CUTTERS"},       {37, "Tec Torch"},         {38, "C4"},
    };
    for (const ToolCase& toolCase : toolCases) {
        SquadGroup pair;
        pair.memberIds = {1, 2};
        const std::vector<TrooperSnapshot> troopers = {
            MakeTrooper(1, 0.5f, 0.0f, 0.0f, 100.0f),
            MakeTrooper(2, 6.0f, 0.0f, 0.0f, 100.0f, {toolCase.equipment}),
        };
        CHECK_EQ(sf::SelectBestOperatorForAction(pair, troopers, toolCase.action,
                                                 Vec3{0.0f, 0.0f, 0.0f}),
                 2u);
    }
    {
        SquadGroup pair;
        pair.memberIds = {1, 2};
        const std::vector<TrooperSnapshot> troopers = {
            MakeTrooper(1, 0.5f, 0.0f, 0.0f, 100.0f, {"Crowbar"}),
            MakeTrooper(2, 3.0f, 0.0f, 0.0f, 100.0f, {"Lockpick"}),
        };
        CHECK_EQ(sf::SelectBestOperatorForAction(pair, troopers, 35, Vec3{0.0f, 0.0f, 0.0f}), 1u);
    }
    {
        const std::vector<std::string> allTools = {"Bolt Cutter", "Crowbar", "Explosives",
                                                   "Dynamic Hammer", "Lockpick", "Spy Camera",
                                                   "Tec Torch", "Breacher Shotgun", "Flashbang"};
        const int32_t noToolActions[] = {20, 21, 22, 28, 32, 36, 39};
        for (int32_t action : noToolActions) {
            SquadGroup pair;
            pair.memberIds = {1, 2};
            const std::vector<TrooperSnapshot> troopers = {
                MakeTrooper(1, 0.5f, 0.0f, 0.0f, 100.0f),
                MakeTrooper(2, 8.0f, 0.0f, 0.0f, 100.0f, allTools),
            };
            CHECK_EQ(sf::SelectBestOperatorForAction(pair, troopers, action,
                                                     Vec3{0.0f, 0.0f, 0.0f}),
                     1u);
        }
    }
    {
        const std::vector<TrooperSnapshot> living = {MakeTrooper(1, 0.0f, 0.0f, 0.0f, 100.0f)};
        SquadGroup empty;
        CHECK_EQ(sf::SelectBestOperatorForAction(empty, living, 20, Vec3{}), 0u);
        SquadGroup pair;
        pair.memberIds = {1, 2};
        const std::vector<TrooperSnapshot> dead = {
            MakeTrooper(1, 0.0f, 0.0f, 0.0f, 0.0f),
            MakeTrooper(2, 0.0f, 0.0f, 0.0f, -1.0f),
        };
        CHECK_EQ(sf::SelectBestOperatorForAction(pair, dead, 20, Vec3{}), 0u);
        const std::vector<TrooperSnapshot> missing = {MakeTrooper(99, 0.0f, 0.0f, 0.0f, 100.0f)};
        CHECK_EQ(sf::SelectBestOperatorForAction(pair, missing, 20, Vec3{}), 0u);
    }
}

void TestSingleOpAssignments() {
    sf::Reset();
    SingleOpAssignment assignment;
    assignment.leaderWpIndex = 2;
    assignment.targetEntityId = 500;
    assignment.actionType = 35;
    assignment.mode = SingleOpAssignMode::Manual;
    assignment.assignedTrooperId = 8;
    CHECK(!sf::SetSingleOpAssignment(999, assignment));

    const uint32_t squadId = sf::CreateSquad("Ops", {7, 8});
    CHECK(sf::SetSingleOpAssignment(squadId, assignment));
    const SquadGroup* squad = sf::FindSquad(squadId);
    REQUIRE(squad != nullptr);
    REQUIRE(squad->singleOps.size() == 1);
    CHECK_EQ(squad->singleOps[0].leaderWpIndex, 2);
    CHECK_EQ(squad->singleOps[0].targetEntityId, 500u);
    CHECK_EQ(squad->singleOps[0].actionType, 35);
    CHECK(squad->singleOps[0].mode == SingleOpAssignMode::Manual);
    CHECK_EQ(squad->singleOps[0].assignedTrooperId, 8u);

    SingleOpAssignment updated = assignment;
    updated.mode = SingleOpAssignMode::AutoBest;
    updated.assignedTrooperId = 7;
    CHECK(sf::SetSingleOpAssignment(squadId, updated));
    squad = sf::FindSquad(squadId);
    REQUIRE(squad != nullptr);
    REQUIRE(squad->singleOps.size() == 1);
    CHECK(squad->singleOps[0].mode == SingleOpAssignMode::AutoBest);
    CHECK_EQ(squad->singleOps[0].assignedTrooperId, 7u);

    SingleOpAssignment otherAction = assignment;
    otherAction.actionType = 23;
    otherAction.assignedTrooperId = 7;
    CHECK(sf::SetSingleOpAssignment(squadId, otherAction));
    SingleOpAssignment otherTarget = assignment;
    otherTarget.targetEntityId = 501;
    CHECK(sf::SetSingleOpAssignment(squadId, otherTarget));
    SingleOpAssignment otherWaypoint = assignment;
    otherWaypoint.leaderWpIndex = 5;
    CHECK(sf::SetSingleOpAssignment(squadId, otherWaypoint));
    squad = sf::FindSquad(squadId);
    REQUIRE(squad != nullptr);
    REQUIRE(squad->singleOps.size() == 4);
    CHECK_EQ(squad->singleOps[1].actionType, 23);
    CHECK_EQ(squad->singleOps[2].targetEntityId, 501u);
    CHECK_EQ(squad->singleOps[3].leaderWpIndex, 5);
}

void TestNetBusCodecRoundTrip() {
    sf::Reset();
    const std::string emptyPayload = sf::EncodeAllSquads();
    CHECK(!emptyPayload.empty());
    CHECK(IsPrintableAscii(emptyPayload));
    CHECK_EQ(emptyPayload, MakeFrame("SQF1|0"));
    std::vector<SquadGroup> decoded;
    CHECK(sf::DecodeAllSquads(emptyPayload, decoded));
    CHECK(decoded.empty());

    sf::Reset();
    const uint32_t alpha = sf::CreateSquad("Alpha Team", {1, 2, 3}, FormationType::Wedge, 1.75f);
    CHECK_EQ(alpha, 1u);
    CHECK(sf::MarkSplitPoint(alpha, 1));
    CHECK(sf::MarkMergePoint(alpha, 4, false));
    CHECK(sf::MarkSplitPoint(alpha, 6));
    SingleOpAssignment op;
    op.leaderWpIndex = 2;
    op.targetEntityId = 777;
    op.actionType = 35;
    op.mode = SingleOpAssignMode::Manual;
    op.assignedTrooperId = 3;
    CHECK(sf::SetSingleOpAssignment(alpha, op));
    op.leaderWpIndex = 5;
    op.targetEntityId = 778;
    op.actionType = 23;
    op.mode = SingleOpAssignMode::AutoBest;
    op.assignedTrooperId = 0;
    CHECK(sf::SetSingleOpAssignment(alpha, op));

    const uint32_t bravo = sf::CreateSquad("Bravo Squad", {4, 5}, FormationType::DoubleColumn, 2.25f);
    CHECK_EQ(bravo, 2u);

    std::vector<SquadGroup> expected = sf::GetAllSquads();
    REQUIRE(expected.size() == 2);
    expected[0].splits[0].mergeSyncId = 4242;
    expected[0].active = false;
    std::string specialName = "Bravo | ";
    specialName += "\xE5\xB0\x8F\xE9\x98\x9F";
    specialName += "\n100%\t";
    specialName.push_back('\0');
    specialName += "END";
    expected[1].name = specialName;
    expected[1].active = true;
    sf::ReplaceAllSquads(expected);
    CHECK_EQ(sf::FindSquad(alpha)->splits[0].mergeSyncId, 4242u);

    const std::string payload = sf::EncodeAllSquads();
    CHECK(!payload.empty());
    CHECK(IsPrintableAscii(payload));
    CHECK(payload.size() < 1024);
    CHECK(payload.find('\n') == std::string::npos);

    std::vector<SquadGroup> restored;
    CHECK(sf::DecodeAllSquads(payload, restored));
    REQUIRE(restored.size() == 2);
    CHECK(SameSquad(restored[0], expected[0]));
    CHECK(SameSquad(restored[1], expected[1]));
    CHECK_EQ(restored[0].splits.size(), 2u);
    CHECK_EQ(restored[0].splits[0].mergeWpIndex, 4);
    CHECK(!restored[0].splits[0].autoSyncAtMerge);
    CHECK_EQ(restored[0].splits[0].mergeSyncId, 4242u);
    CHECK_EQ(restored[0].splits[1].mergeWpIndex, -1);
    CHECK_EQ(restored[0].singleOps.size(), 2u);
    CHECK_EQ(restored[1].name.size(), specialName.size());

    sf::Reset();
    sf::ReplaceAllSquads(restored);
    CHECK_EQ(sf::GetAllSquads().size(), 2u);
    CHECK_EQ(sf::GetActiveSquadId(), alpha);
    CHECK_EQ(sf::FindSquadByMember(3)->squadId, alpha);
    CHECK_EQ(sf::FindSquadByMember(5)->squadId, bravo);
    CHECK_EQ(sf::EncodeAllSquads(), payload);
}

void TestNetBusCodecRejectsMalformed() {
    sf::Reset();
    const uint32_t id = sf::CreateSquad("Codec", {1, 2}, FormationType::Column, 1.25f);
    CHECK_EQ(id, 1u);
    CHECK(sf::MarkSplitPoint(id, 0));
    CHECK(sf::MarkMergePoint(id, 2, false));
    SingleOpAssignment op;
    op.leaderWpIndex = 1;
    op.targetEntityId = 9;
    op.actionType = 30;
    op.mode = SingleOpAssignMode::Manual;
    op.assignedTrooperId = 2;
    CHECK(sf::SetSingleOpAssignment(id, op));
    const std::string payload = sf::EncodeAllSquads();

    std::vector<SquadGroup> sentinel(1);
    sentinel[0].squadId = 999;
    const auto rejects = [&sentinel](const std::string& bad) {
        std::vector<SquadGroup> target = sentinel;
        if (sf::DecodeAllSquads(bad, target)) return false;
        return target.size() == 1 && target[0].squadId == 999;
    };

    CHECK(rejects(""));
    CHECK(rejects("garbage"));
    CHECK(rejects("SQF1|0"));
    CHECK(rejects(payload.substr(0, payload.size() - 1)));
    CHECK(rejects(payload + "x"));
    CHECK(rejects(payload + "|extra"));
    CHECK(rejects(payload + "\n"));

    bool allPrefixesRejected = true;
    for (size_t cut = 0; cut < payload.size(); ++cut) {
        if (!rejects(payload.substr(0, cut))) allPrefixesRejected = false;
    }
    CHECK(allPrefixesRejected);

    for (size_t index : {size_t{0}, payload.size() / 2, payload.size() - 1}) {
        std::string mutated = payload;
        mutated[index] = static_cast<char>(mutated[index] ^ 0x01);
        CHECK(rejects(mutated));
    }

    const std::string validBody = "SQF1|1|S|1|54|0|3fa00000|1|1|5|0|0";
    std::vector<SquadGroup> parsed;
    CHECK(sf::DecodeAllSquads(MakeFrame(validBody), parsed));
    REQUIRE(parsed.size() == 1);
    CHECK_EQ(parsed[0].squadId, 1u);
    CHECK_EQ(parsed[0].name, std::string("T"));
    CHECK_EQ(parsed[0].memberIds.size(), 1u);
    CHECK_EQ(parsed[0].memberIds[0], 5u);
    parsed.clear();
    CHECK(sf::DecodeAllSquads(MakeFrame("SQF1|1|S|1|54|0|3fa00000|1|1|5|1|1,4,0,77|0"), parsed));
    REQUIRE(parsed.size() == 1);
    REQUIRE(parsed[0].splits.size() == 1);
    CHECK_EQ(parsed[0].splits[0].splitWpIndex, 1);
    CHECK_EQ(parsed[0].splits[0].mergeWpIndex, 4);
    CHECK(!parsed[0].splits[0].autoSyncAtMerge);
    CHECK_EQ(parsed[0].splits[0].mergeSyncId, 77u);
    CHECK(sf::DecodeAllSquads(MakeFrame("SQF1|1|S|1|54|0|3fa00000|1|1|5|0|1|2,500,35,1,8"),
                              parsed));
    REQUIRE(parsed.size() == 1);
    REQUIRE(parsed[0].singleOps.size() == 1);
    CHECK_EQ(parsed[0].singleOps[0].leaderWpIndex, 2);
    CHECK_EQ(parsed[0].singleOps[0].targetEntityId, 500u);
    CHECK_EQ(parsed[0].singleOps[0].actionType, 35);
    CHECK(parsed[0].singleOps[0].mode == SingleOpAssignMode::Manual);
    CHECK_EQ(parsed[0].singleOps[0].assignedTrooperId, 8u);

    CHECK(parsed.size() == 1);
    CHECK(rejects(MakeFrame(validBody) + "0"));
    CHECK(rejects(validBody + "|00000000"));
    CHECK(rejects(MakeFrame("BAD1|0")));
    CHECK(rejects(MakeFrame("SQF2|0")));
    CHECK(rejects(MakeFrame("SQF1")));
    CHECK(rejects(MakeFrame("SQF1|x")));
    CHECK(rejects(MakeFrame("SQF1|4294967296")));
    CHECK(rejects(MakeFrame("SQF1|2")));
    CHECK(rejects(MakeFrame("SQF1|0|")));
    CHECK(rejects(MakeFrame("SQF1|0|extra")));
    CHECK(rejects(MakeFrame("SQF1|1|X|1|54|0|3fa00000|1|1|5|0|0")));
    CHECK(rejects(MakeFrame("SQF1|1|S|1|54|5|3fa00000|1|1|5|0|0")));
    CHECK(rejects(MakeFrame("SQF1|1|S|1|54|-1|3fa00000|1|1|5|0|0")));
    CHECK(rejects(MakeFrame("SQF1|1|S|1|54|0|3fa0000|1|1|5|0|0")));
    CHECK(rejects(MakeFrame("SQF1|1|S|1|54|0|zzzzzzzz|1|1|5|0|0")));
    CHECK(rejects(MakeFrame("SQF1|1|S|1|54|0|7fc00000|1|1|5|0|0")));
    CHECK(rejects(MakeFrame("SQF1|1|S|1|54|0|7f800000|1|1|5|0|0")));
    CHECK(rejects(MakeFrame("SQF1|1|S|1|5|0|3fa00000|1|1|5|0|0")));
    CHECK(rejects(MakeFrame("SQF1|1|S|1|zz|0|3fa00000|1|1|5|0|0")));
    CHECK(rejects(MakeFrame("SQF1|1|S|1|54|0|3fa00000|2|1|5|0|0")));
    CHECK(rejects(MakeFrame("SQF1|1|S|1|54|0|3fa00000|1|-1|5|0|0")));
    CHECK(rejects(MakeFrame("SQF1|1|S|1|54|0|3fa00000|1|2|5|0|0")));
    CHECK(rejects(MakeFrame("SQF1|1|S|1|54|0|3fa00000|1|1|0|0|0")));
    CHECK(rejects(MakeFrame("SQF1|1|S|1|54|0|3fa00000|1|1|5|0")));
    CHECK(rejects(MakeFrame("SQF1|1|S|1|54|0|3fa00000|1|1|5|0|0|0")));
    CHECK(rejects(MakeFrame("SQF1|2|S|1|54|0|3fa00000|1|1|5|0|0|S|2|54|0|3fa00000|1|1|5|0|0")));
    CHECK(rejects(MakeFrame("SQF1|1|S|1|54|0|3fa00000|1|2|5|5|0|0")));
    CHECK(rejects(MakeFrame("SQF1|1|S|1|54|0|3fa00000|1|1|5|1|1,4,0|0")));
    CHECK(rejects(MakeFrame("SQF1|1|S|1|54|0|3fa00000|1|1|5|1|1,4,2,77|0")));
    CHECK(rejects(MakeFrame("SQF1|1|S|1|54|0|3fa00000|1|1|5|1|1,4,0,-1|0")));
    CHECK(rejects(MakeFrame("SQF1|1|S|1|54|0|3fa00000|1|1|5|0|1|2,500,35,2,8")));
    CHECK(rejects(MakeFrame("SQF1|1|S|1|54|0|3fa00000|1|1|5|0|1|2,500,35,1")));
    CHECK(rejects(MakeFrame("SQF1|1|S|1|54|0|3fa00000|1|1|5|0|1|2,-1,35,1,8")));
    CHECK(rejects(MakeFrame("SQF1|1|S|1|54|0|3fa00000|1|1|5|0|1|2,500,35,1,-8")));
    CHECK(rejects(MakeFrame("SQF1|1|S|1|54|0|3fa00000|1|1|5|0|2|2,500,35,1,8")));
}

void RunTest(const char* name, void (*test)()) {
    const int failuresBefore = g_failures;
    test();
    std::cout << "[" << (g_failures == failuresBefore ? "PASS" : "FAIL") << "] " << name << "\n";
}

} // namespace

int main() {
    RunTest("squad management and Ctrl+Click toggling", TestSquadManagement);
    RunTest("formation local offsets", TestFormationLocalOffsets);
    RunTest("formation path geometry", TestFormationPathGeometry);
    RunTest("obstacle avoidance and closest-clear fallback", TestObstacleAvoidance);
    RunTest("split and merge segments", TestSplitAndMergeSegments);
    RunTest("split path preservation for existing member paths", TestSplitPathPreservation);
    RunTest("V2 jittered L-route smoothness and convergence", TestJitteredLSmoothness);
    RunTest("V2 origin blend forward entry without U-turn", TestOriginBlendForwardEntry);
    RunTest("V2 narrow doorway corridor tuck and recovery", TestNarrowDoorCorridorTuck);
    RunTest("V2 secondary closest-clear snapping fallback", TestClosestClearFallback);
    RunTest("single-operator action recognition", TestSingleOperatorRecognition);
    RunTest("single-operator selection scoring", TestOperatorSelection);
    RunTest("single-operator assignment records", TestSingleOpAssignments);
    RunTest("NetBus codec round-trip", TestNetBusCodecRoundTrip);
    RunTest("NetBus codec malformed payload rejection", TestNetBusCodecRejectsMalformed);

    if (g_failures == 0) {
        std::cout << "[test_squad_formation] ALL PASSED (" << g_checks << " checks)\n";
        return 0;
    }
    std::cerr << "[test_squad_formation] " << g_failures << " failure(s) out of " << g_checks
              << " checks\n";
    return 1;
}
