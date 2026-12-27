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
    REQUIRE(paths[1].points.size() == 3);
    REQUIRE(paths[2].points.size() == 3);
    for (size_t i = 0; i < leaderPath.size(); ++i) {
        CHECK_POINT(paths[0].points[i], leaderPath[i].x, leaderPath[i].y, leaderPath[i].z);
    }
    CHECK_POINT(paths[1].points[0], 10.0f, 5.0f, 18.75f);
    CHECK_POINT(paths[1].points[1], 10.0f, 6.0f, 19.75f);
    CHECK_POINT(paths[1].points[2], 10.0f, 7.0f, 20.75f);
    CHECK_POINT(paths[2].points[0], 10.0f, 5.0f, 17.5f);
    CHECK_POINT(paths[2].points[1], 10.0f, 6.0f, 18.5f);
    CHECK_POINT(paths[2].points[2], 10.0f, 7.0f, 19.5f);

    // Wedge travelling east (+X): right in XZ is (0, -1), so lateral offset shifts z down and rear offset shifts x back.
    squad.formation = FormationType::Wedge;
    squad.spacing = 1.0f;
    squad.memberIds = {1, 2};
    leaderPath = {{0.0f, 3.0f, 0.0f}, {2.0f, 4.0f, 0.0f}};
    paths = sf::GenerateFormationPaths(squad, leaderPath);
    REQUIRE(paths.size() == 2);
    REQUIRE(paths[1].points.size() == 2);
    CHECK_POINT(paths[1].points[0], -0.85f, 3.0f, -0.75f);
    CHECK_POINT(paths[1].points[1], 1.15f, 4.0f, -0.75f);

    // Turning path in XZ: central difference at the middle node, forward/backward at the ends.
    squad.formation = FormationType::Line;
    squad.spacing = 1.25f;
    squad.memberIds = {1, 2};
    leaderPath = {{0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 1.0f}};
    paths = sf::GenerateFormationPaths(squad, leaderPath);
    REQUIRE(paths.size() == 2);
    REQUIRE(paths[1].points.size() == 3);
    CHECK_POINT(paths[1].points[0], 0.0f, 0.0f, -1.25f);
    const float diagonal = 1.25f * std::sqrt(0.5f);
    CHECK_POINT(paths[1].points[1], 1.0f + diagonal, 0.0f, -diagonal);
    CHECK_POINT(paths[1].points[2], 2.25f, 0.0f, 1.0f);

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

    // The leader path is passed through untouched even when obstacle callbacks reject every point.
    squad.memberIds = {7, 8};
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
    REQUIRE(paths[1].points.size() == 2);
    CHECK_POINT(paths[1].points[0], 5.0f, 5.0f, 3.0f);
    CHECK_POINT(paths[1].points[1], 5.0f, 7.0f, 4.0f);
}

void TestObstacleAvoidance() {
    sf::Reset();
    SquadGroup squad;
    squad.squadId = 1;
    squad.memberIds = {1, 2};
    squad.formation = FormationType::Line;
    squad.spacing = 2.0f;
    // Slot 1 sits at local (+2, 0); with the fallback tangent its world candidate is (2, 9, 0) in (x, y_up, z).
    const std::vector<Vec3> leaderPath = {{0.0f, 9.0f, 0.0f}};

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
        REQUIRE(paths.size() == 2);
        REQUIRE(paths[1].points.size() == 1);
        CHECK_POINT(paths[1].points[0], 1.0f, 9.0f, 0.0f);
        CHECK_EQ(clearCalls, 2);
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
        REQUIRE(paths.size() == 2);
        REQUIRE(paths[1].points.size() == 1);
        CHECK_POINT(paths[1].points[0], 0.5f, 9.0f, 0.0f);
        CHECK_EQ(closestCalls, 0);
    }
    {
        int clearCalls = 0;
        const auto isClear = [&clearCalls](const Vec2& point) {
            ++clearCalls;
            return point.x <= 0.3f;
        };
        const auto paths = sf::GenerateFormationPaths(squad, leaderPath, isClear);
        REQUIRE(paths.size() == 2);
        REQUIRE(paths[1].points.size() == 1);
        CHECK_POINT(paths[1].points[0], 0.0f, 9.0f, 0.0f);
        CHECK_EQ(clearCalls, 3);
    }
    {
        int closestCalls = 0;
        int clearCalls = 0;
        Vec2 requested{};
        const auto isClear = [&clearCalls](const Vec2& point) {
            ++clearCalls;
            return point.x <= 0.3f;
        };
        const auto closest = [&closestCalls, &requested](const Vec2& blocked, Vec2& snapped) {
            ++closestCalls;
            requested = blocked;
            snapped = Vec2{0.25f, 0.1f};
            return true;
        };
        const auto paths = sf::GenerateFormationPaths(squad, leaderPath, isClear, closest);
        REQUIRE(paths.size() == 2);
        REQUIRE(paths[1].points.size() == 1);
        CHECK_POINT(paths[1].points[0], 0.25f, 9.0f, 0.1f);
        CHECK_VEC2(requested, 2.0f, 0.0f);
        CHECK_EQ(closestCalls, 1);
        CHECK_EQ(clearCalls, 4);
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
        REQUIRE(paths.size() == 2);
        REQUIRE(paths[1].points.size() == 1);
        CHECK_POINT(paths[1].points[0], 0.0f, 9.0f, 0.0f);
        CHECK_EQ(closestCalls, 1);
    }
    {
        int closestCalls = 0;
        const auto isClear = [](const Vec2& point) { return point.x <= 0.1f; };
        const auto closest = [&closestCalls](const Vec2&, Vec2&) {
            ++closestCalls;
            return false;
        };
        const auto paths = sf::GenerateFormationPaths(squad, leaderPath, isClear, closest);
        REQUIRE(paths.size() == 2);
        REQUIRE(paths[1].points.size() == 1);
        CHECK_POINT(paths[1].points[0], 0.0f, 9.0f, 0.0f);
        CHECK_EQ(closestCalls, 1);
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
        REQUIRE(paths.size() == 2);
        REQUIRE(paths[1].points.size() == 1);
        CHECK_POINT(paths[1].points[0], 2.0f, 9.0f, 0.0f);
        CHECK_EQ(clearCalls, 1);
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
        REQUIRE(paths.size() == 2);
        REQUIRE(paths[1].points.size() == 1);
        CHECK_POINT(paths[1].points[0], 2.0f, 9.0f, 0.0f);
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
    REQUIRE(paths[1].points.size() == leaderPath.size());
    REQUIRE(paths[2].points.size() == leaderPath.size());
    CHECK_POINT(paths[1].points[0], 0.0f, 1.0f, -2.0f);
    CHECK_POINT(paths[1].points[1], 0.0f, 2.0f, -1.0f);
    CHECK_POINT(paths[1].points[2], 0.0f, 3.0f, 2.0f);
    CHECK_POINT(paths[1].points[3], 0.0f, 4.0f, 1.0f);
    CHECK_POINT(paths[1].points[4], 0.0f, 5.0f, 2.0f);
    CHECK_POINT(paths[1].points[5], 0.0f, 6.0f, 3.0f);
    CHECK_POINT(paths[2].points[0], 0.0f, 1.0f, -4.0f);
    CHECK_POINT(paths[2].points[1], 0.0f, 2.0f, -3.0f);
    CHECK_POINT(paths[2].points[2], 0.0f, 3.0f, 2.0f);
    CHECK_POINT(paths[2].points[3], 0.0f, 4.0f, -1.0f);
    CHECK_POINT(paths[2].points[4], 0.0f, 5.0f, 0.0f);
    CHECK_POINT(paths[2].points[5], 0.0f, 6.0f, 1.0f);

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
    REQUIRE(openPaths[1].points.size() == 4);
    CHECK_POINT(openPaths[1].points[0], 0.0f, 0.0f, -1.0f);
    CHECK_POINT(openPaths[1].points[1], 0.0f, 0.0f, 0.0f);
    CHECK_POINT(openPaths[1].points[2], 0.0f, 0.0f, 2.0f);
    CHECK_POINT(openPaths[1].points[3], 0.0f, 0.0f, 3.0f);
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
    for (const auto& path : paths) REQUIRE(path.points.size() == leaderPath.size());

    for (size_t i = 0; i < leaderPath.size(); ++i) {
        const float f = static_cast<float>(i);
        CHECK_POINT(paths[0].points[i], 10.0f, f + 1.0f, f);
        // Strictly inside closed split (1, 4): indices 2 and 3 keep member 20's own waypoints.
        if (i == 2 || i == 3) {
            CHECK_POINT(paths[1].points[i], existing20[i].x, existing20[i].y, existing20[i].z);
        } else {
            CHECK_POINT(paths[1].points[i], 10.0f, f + 1.0f, f - 2.0f);
        }
        // Member 30 has no existing path, so it keeps the old fallback of the leader's point.
        if (i == 2 || i == 3) {
            CHECK_POINT(paths[2].points[i], 10.0f, f + 1.0f, f);
        } else {
            CHECK_POINT(paths[2].points[i], 10.0f, f + 1.0f, f - 4.0f);
        }
    }

    // An existing path shorter than the leader path falls back per missing index.
    existing.clear();
    existing[20] = {existing20[0], existing20[1], existing20[2]};
    paths = sf::GenerateFormationPaths(*squad, leaderPath, nullptr, nullptr, &existing);
    REQUIRE(paths.size() == 3);
    REQUIRE(paths[1].points.size() == leaderPath.size());
    CHECK_POINT(paths[1].points[0], 10.0f, 1.0f, -2.0f);
    CHECK_POINT(paths[1].points[1], 10.0f, 2.0f, -1.0f);
    CHECK_POINT(paths[1].points[2], existing20[2].x, existing20[2].y, existing20[2].z);
    CHECK_POINT(paths[1].points[3], 10.0f, 4.0f, 3.0f);
    CHECK_POINT(paths[1].points[4], 10.0f, 5.0f, 2.0f);
    CHECK_POINT(paths[1].points[5], 10.0f, 6.0f, 3.0f);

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
    REQUIRE(openPaths[1].points.size() == openLeader.size());
    for (size_t i = 0; i < openLeader.size(); ++i) {
        if (i > 2) {
            CHECK_POINT(openPaths[1].points[i], existing50[i].x, existing50[i].y, existing50[i].z);
        } else {
            CHECK_POINT(openPaths[1].points[i], 0.0f, static_cast<float>(i) + 1.0f,
                        static_cast<float>(i) - 1.0f);
        }
    }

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
    REQUIRE(multiPaths[1].points.size() == multiLeader.size());
    for (size_t i = 0; i < multiLeader.size(); ++i) {
        const float f = static_cast<float>(i);
        if (i == 2 || i == 6) {
            CHECK_POINT(multiPaths[1].points[i], existing70[i].x, existing70[i].y, existing70[i].z);
        } else {
            CHECK_POINT(multiPaths[1].points[i], 0.0f, f + 1.0f, f - 2.0f);
        }
    }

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
    REQUIRE(obstaclePaths[1].points.size() == obstacleLeader.size());
    for (size_t i = 0; i < obstacleLeader.size(); ++i) {
        const float f = static_cast<float>(i);
        if (i == 2 || i == 3) {
            CHECK_POINT(obstaclePaths[1].points[i], existing2[i].x, existing2[i].y, existing2[i].z);
        } else {
            CHECK_POINT(obstaclePaths[1].points[i], 10.0f, f + 1.0f, f - 2.0f);
        }
    }
    CHECK_EQ(clearCalls, 4);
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
