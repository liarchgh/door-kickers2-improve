#include "core/config.h"

#include <windows.h>
#include <cstdio>
#include <string>
#include <vector>

namespace {

using namespace tps;

int g_checks = 0;
int g_failures = 0;

void Check(bool condition, const std::string& what) {
    ++g_checks;
    if (!condition) {
        ++g_failures;
        std::fprintf(stderr, "[FAIL] %s\n", what.c_str());
    }
}

struct TestEnv {
    std::wstring root;
    std::vector<std::wstring> dirs;

    bool Init() {
        wchar_t base[MAX_PATH] = {};
        DWORD len = GetTempPathW(MAX_PATH, base);
        if (len == 0 || len >= MAX_PATH) return false;
        root.assign(base, len);
        if (root.back() != L'\\') root.push_back(L'\\');
        root += L"tps_test_config_" + std::to_wstring(GetCurrentProcessId()) + L"_" +
                std::to_wstring(GetTickCount());
        if (!CreateDirectoryW(root.c_str(), nullptr)) {
            if (GetLastError() != ERROR_ALREADY_EXISTS) {
                root.clear();
                return false;
            }
        }
        root.push_back(L'\\');
        return true;
    }

    bool MakeDir(const wchar_t* name, std::wstring& dir) {
        dir = root + name;
        if (!CreateDirectoryW(dir.c_str(), nullptr)) return false;
        dir.push_back(L'\\');
        dirs.push_back(dir);
        return true;
    }

    ~TestEnv() {
        for (auto it = dirs.rbegin(); it != dirs.rend(); ++it) {
            DeleteFileW((*it + L"settings.ini").c_str());
            RemoveDirectoryW(it->c_str());
        }
        if (!root.empty()) {
            std::wstring dir = root;
            if (!dir.empty() && dir.back() == L'\\') dir.pop_back();
            RemoveDirectoryW(dir.c_str());
        }
    }
};

bool WriteRawFile(const std::wstring& path, const std::string& text) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const BOOL ok = WriteFile(h, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
    CloseHandle(h);
    return ok != FALSE && static_cast<size_t>(written) == text.size();
}

bool ReadRawFile(const std::wstring& path, std::string& out) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    out.clear();
    char buf[4096];
    DWORD got = 0;
    while (ReadFile(h, buf, sizeof(buf), &got, nullptr) && got > 0) {
        out.append(buf, got);
    }
    CloseHandle(h);
    return true;
}

void TestDefaults() {
    const ModConfig fresh{};
    Check(fresh.vkSquadSplitMerge == 0x47, "ModConfig{} defaults vkSquadSplitMerge to 0x47 (Ctrl+G)");
    Check(fresh.vkSquadSplitMerge == 71, "default virtual-key code is decimal 71");

    config::ResetDefaults();
    auto& cfg = config::Get();
    Check(cfg.vkSquadSplitMerge == 0x47, "ResetDefaults() yields 0x47 from a clean state");
    cfg.vkSquadSplitMerge = 0x4D;
    config::ResetDefaults();
    Check(config::Get().vkSquadSplitMerge == 0x47, "ResetDefaults() restores 0x47 after mutation");
}

void TestLegacyDefaultMigration(TestEnv& env) {
    std::wstring dir;
    if (!env.MakeDir(L"legacy_default", dir)) {
        Check(false, "create legacy_default temp dir");
        return;
    }
    const std::wstring path = dir + L"settings.ini";
    Check(WriteRawFile(path, "[Hotkeys]\r\nSquadSplitMerge=77\r\n"), "write legacy default INI fixture");

    config::ResetDefaults();
    Check(config::Load(dir), "Load() succeeds for legacy INI without SchemaVersion");
    Check(config::Get().vkSquadSplitMerge == 0x47, "legacy SquadSplitMerge=77 (M) migrates to 0x47 (G)");
    Check(GetPrivateProfileIntW(L"Hotkeys", L"SquadSplitMerge", -1, path.c_str()) == 0x47,
          "migration persists SquadSplitMerge=71 to settings.ini");
    Check(GetPrivateProfileIntW(L"Hotkeys", L"SchemaVersion", 0, path.c_str()) == 2,
          "migration persists SchemaVersion=2 to settings.ini");

    // Flush the profile cache and confirm the values are physically on disk.
    WritePrivateProfileStringW(nullptr, nullptr, nullptr, path.c_str());
    std::string raw;
    Check(ReadRawFile(path, raw), "read migrated settings.ini from disk");
    Check(raw.find("SquadSplitMerge=71") != std::string::npos, "settings.ini on disk contains SquadSplitMerge=71");
    Check(raw.find("SchemaVersion=2") != std::string::npos, "settings.ini on disk contains SchemaVersion=2");

    // A second load sees SchemaVersion=2 and keeps 0x47 untouched.
    config::ResetDefaults();
    Check(config::Load(dir), "second Load() succeeds after migration");
    Check(config::Get().vkSquadSplitMerge == 0x47, "second Load() keeps migrated 0x47");
    Check(GetPrivateProfileIntW(L"Hotkeys", L"SchemaVersion", 0, path.c_str()) == 2,
          "second Load() keeps SchemaVersion=2");
}

void TestLegacyCustomPreserved(TestEnv& env) {
    std::wstring dir;
    if (!env.MakeDir(L"legacy_custom", dir)) {
        Check(false, "create legacy_custom temp dir");
        return;
    }
    const std::wstring path = dir + L"settings.ini";
    Check(WriteRawFile(path, "[Hotkeys]\r\nSquadSplitMerge=81\r\n"), "write legacy custom INI fixture");

    config::ResetDefaults();
    Check(config::Load(dir), "Load() succeeds for legacy custom binding");
    Check(config::Get().vkSquadSplitMerge == 0x51, "legacy non-M binding 81 (0x51) is preserved");
    Check(config::Get().vkSquadSplitMerge == 81, "preserved custom binding stays decimal 81");
    Check(GetPrivateProfileIntW(L"Hotkeys", L"SquadSplitMerge", -1, path.c_str()) == 81,
          "legacy custom binding remains unchanged in settings.ini");
}

void TestMigratedBindingPreserved(TestEnv& env) {
    std::wstring dir;
    if (!env.MakeDir(L"already_migrated", dir)) {
        Check(false, "create already_migrated temp dir");
        return;
    }
    const std::wstring path = dir + L"settings.ini";
    Check(WriteRawFile(path, "[Hotkeys]\r\nSchemaVersion=2\r\nSquadSplitMerge=77\r\n"),
          "write already-migrated INI fixture");

    config::ResetDefaults();
    Check(config::Load(dir), "Load() succeeds for SchemaVersion=2 INI");
    Check(config::Get().vkSquadSplitMerge == 0x4D, "post-v1.2.5 explicit rebind to 77 (0x4D) is respected");
    Check(GetPrivateProfileIntW(L"Hotkeys", L"SquadSplitMerge", -1, path.c_str()) == 77,
          "explicit rebind to 77 is not rewritten in settings.ini");
}

void TestSaveRoundTrip(TestEnv& env) {
    std::wstring dir;
    if (!env.MakeDir(L"save_roundtrip", dir)) {
        Check(false, "create save_roundtrip temp dir");
        return;
    }
    const std::wstring path = dir + L"settings.ini";

    config::ResetDefaults();
    config::Get().vkSquadSplitMerge = 0x48;
    Check(config::Save(dir), "Save() succeeds");
    Check(GetPrivateProfileIntW(L"Hotkeys", L"SchemaVersion", 0, path.c_str()) == 2,
          "Save() writes SchemaVersion=2 under [Hotkeys]");
    Check(GetPrivateProfileIntW(L"Hotkeys", L"SquadSplitMerge", 0, path.c_str()) == 0x48,
          "Save() writes modified vkSquadSplitMerge=0x48 ('H')");

    config::ResetDefaults();
    Check(config::Get().vkSquadSplitMerge == 0x47, "ResetDefaults() after Save() restores 0x47");
    Check(config::Load(dir), "Load() reads saved settings.ini");
    Check(config::Get().vkSquadSplitMerge == 0x48, "Load() round-trips modified binding 0x48 ('H')");

    // Saving an intentional post-migration Ctrl+M rebind must survive the next load.
    config::Get().vkSquadSplitMerge = 0x4D;
    Check(config::Save(dir), "Save() succeeds for explicit Ctrl+M rebind");
    config::ResetDefaults();
    Check(config::Load(dir), "Load() reads saved explicit Ctrl+M rebind");
    Check(config::Get().vkSquadSplitMerge == 0x4D, "saved SchemaVersion=2 protects explicit rebind to 0x4D");
}

void TestMissingConfigGraceful(TestEnv& env) {
    config::ResetDefaults();
    Check(!config::Load(L""), "Load() with an empty configDir path returns false");
    Check(config::Get().vkSquadSplitMerge == 0x47, "empty configDir leaves default 0x47 untouched");

    std::wstring emptyDir;
    if (!env.MakeDir(L"empty_dir", emptyDir)) {
        Check(false, "create empty_dir temp dir");
        return;
    }
    config::ResetDefaults();
    Check(config::Load(emptyDir), "Load() from an existing empty directory succeeds");
    Check(config::Get().vkSquadSplitMerge == 0x47, "existing empty directory yields default 0x47");
    Check(GetFileAttributesW((emptyDir + L"settings.ini").c_str()) == INVALID_FILE_ATTRIBUTES,
          "loading an empty directory does not create settings.ini");

    const std::wstring missingDir = env.root + L"nonexistent_dir\\";
    config::ResetDefaults();
    Check(config::Load(missingDir), "Load() from a nonexistent directory succeeds with defaults");
    Check(config::Get().vkSquadSplitMerge == 0x47, "nonexistent directory yields default 0x47");
    Check(GetFileAttributesW(missingDir.c_str()) == INVALID_FILE_ATTRIBUTES,
          "loading a nonexistent directory does not create it");
}

} // namespace

int main() {
    TestEnv env;
    if (!env.Init()) {
        std::fprintf(stderr, "[FAIL] unable to create a unique temporary directory\n");
        return 1;
    }

    TestDefaults();
    TestLegacyDefaultMigration(env);
    TestLegacyCustomPreserved(env);
    TestMigratedBindingPreserved(env);
    TestSaveRoundTrip(env);
    TestMissingConfigGraceful(env);

    std::printf("[test_config] %d checks executed, %d failed\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
