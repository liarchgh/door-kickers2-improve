#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <GL/gl.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <exception>
#include <limits>
#include <mutex>
#include <string>
#include <vector>

#include "dk2ml.hpp"
#include "e2e_protocol.h"

#ifndef GL_BGR_EXT
#define GL_BGR_EXT 0x80E0
#endif

DK2ML_PLUGIN_MANIFEST(DK2ML_API_VERSION,
                      "TPS E2E Test Harness",
                      "1.0.0",
                      "TacticalOps",
                      "https://github.com/liarchgh/door-kickers2-improve",
                      116);

namespace {

namespace e2e = tps::e2e;

// ---------------------------------------------------------------------------
// Runtime state
// ---------------------------------------------------------------------------

const DK2ML_API* g_api = nullptr;
std::wstring g_configDir;
std::atomic<bool> g_shuttingDown{false};
bool g_shutdownDone = false;
uint64_t g_frameCount = 0;
bool g_quitRequested = false;
bool g_loggedNoConfigDir = false;
std::string g_lastReadySignature;

// Virtual input is shared between the frame state machine and process-local hooks.
std::mutex g_virtMutex;
e2e::VirtualInputState g_virt;

std::atomic<HWND> g_gameHwnd{nullptr};

// Cloaking state is only touched on the game main thread.
bool g_cloakApplied = false;
bool g_exStyleSaved = false;
LONG_PTR g_origExStyle = 0;
bool g_usingDwmCloak = false;
std::string g_cloakMode = "none";
bool g_origRectSaved = false;
RECT g_origWindowRect{};
HMODULE g_dwmModule = nullptr;
using FnDwmSetWindowAttribute = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
FnDwmSetWindowAttribute g_dwmSetAttribute = nullptr;
thread_local bool g_inHarnessWindowOp = false;

struct HarnessWindowOpGuard {
    HarnessWindowOpGuard() { g_inHarnessWindowOp = true; }
    ~HarnessWindowOpGuard() { g_inHarnessWindowOp = false; }
    HarnessWindowOpGuard(const HarnessWindowOpGuard&) = delete;
    HarnessWindowOpGuard& operator=(const HarnessWindowOpGuard&) = delete;
};

// Optional engine telemetry.
dk2ml::Global<void*> g_pGameClient{"g_pGameClient", dk2ml::Optional};
dk2ml::Global<void*> g_pGameServer{"g_pGameServer", dk2ml::Optional};
dk2ml::Field<int32_t> g_fieldGameState{"GameClient", "m_state", dk2ml::Optional};
dk2ml::Field<uint32_t> g_fieldGameFlags{"GameClient", "m_flags", dk2ml::Optional};
dk2ml::Field<int32_t> g_fieldGameTime{"GameCommon", "m_gameTime", dk2ml::Optional};
dk2ml::Field<float> g_fieldGameSpeed{"GameServer", "m_gameSpeed", dk2ml::Optional};

// GPU framebuffer capture request, shared with HookedSwapBuffers.
struct ShotRequest {
    bool pending = false;
    bool done = false;
    bool ok = false;
    int width = 0;
    int height = 0;
    double meanLuma = 0.0;
    size_t bytes = 0;
    std::string filename;
    std::string error;
};
std::mutex g_shotMutex;
ShotRequest g_shotReq;

// ---------------------------------------------------------------------------
// Small Win32 / text helpers
// ---------------------------------------------------------------------------

std::wstring WideFromAscii(const std::string& text)
{
    std::wstring wide;
    wide.reserve(text.size());
    for (const char c : text) {
        wide.push_back(static_cast<wchar_t>(static_cast<unsigned char>(c)));
    }
    return wide;
}

bool WriteAllBytes(HANDLE file, const void* data, size_t size)
{
    const uint8_t* cursor = static_cast<const uint8_t*>(data);
    size_t remaining = size;
    while (remaining > 0) {
        const DWORD chunk = static_cast<DWORD>(std::min<size_t>(remaining, 1u << 20));
        DWORD written = 0;
        if (!WriteFile(file, cursor, chunk, &written, nullptr) || written == 0) return false;
        cursor += written;
        remaining -= static_cast<size_t>(written);
    }
    return true;
}

bool WriteBytesAtomic(const std::wstring& finalPath, const void* data, size_t size)
{
    const std::wstring tempPath = finalPath + L".tmp";
    HANDLE file = CreateFileW(tempPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                              nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    bool ok = WriteAllBytes(file, data, size);
    if (ok) {
        FlushFileBuffers(file);
    }
    CloseHandle(file);
    if (!ok) {
        DeleteFileW(tempPath.c_str());
        return false;
    }
    if (!MoveFileExW(tempPath.c_str(), finalPath.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tempPath.c_str());
        return false;
    }
    return true;
}

bool WriteTextAtomic(const std::wstring& finalPath, const std::string& text)
{
    return WriteBytesAtomic(finalPath, text.data(), text.size());
}

bool ReadTextFile(const std::wstring& path, std::string& out)
{
    out.clear();
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    char buffer[4096];
    constexpr size_t kMaxCommandBytes = 1024u * 1024u;
    bool ok = true;
    for (;;) {
        DWORD got = 0;
        if (!ReadFile(file, buffer, static_cast<DWORD>(sizeof(buffer)), &got, nullptr)) {
            ok = false;
            break;
        }
        if (got == 0) break;
        if (out.size() + static_cast<size_t>(got) > kMaxCommandBytes) {
            ok = false;
            break;
        }
        out.append(buffer, static_cast<size_t>(got));
    }
    CloseHandle(file);
    return ok;
}

void VirtReset()
{
    std::lock_guard<std::mutex> lock(g_virtMutex);
    g_virt.Reset();
}

void VirtSetKey(int vk, bool down)
{
    std::lock_guard<std::mutex> lock(g_virtMutex);
    g_virt.SetKey(vk, down);
}

bool VirtIsKeyDown(int vk)
{
    std::lock_guard<std::mutex> lock(g_virtMutex);
    return g_virt.IsKeyDown(vk);
}

uint32_t VirtMouseWParam()
{
    std::lock_guard<std::mutex> lock(g_virtMutex);
    return g_virt.BuildMouseWParam();
}

void VirtSetCursor(int x, int y)
{
    std::lock_guard<std::mutex> lock(g_virtMutex);
    g_virt.cursorX = x;
    g_virt.cursorY = y;
}

e2e::ClientPoint VirtCursor()
{
    std::lock_guard<std::mutex> lock(g_virtMutex);
    e2e::ClientPoint point;
    point.x = g_virt.cursorX;
    point.y = g_virt.cursorY;
    return point;
}

// ---------------------------------------------------------------------------
// Win32 hooks (installed through process-local IAT patching only)
// ---------------------------------------------------------------------------

using FnGetForegroundWindow = HWND(WINAPI*)();
using FnGetCursorPos = BOOL(WINAPI*)(LPPOINT);
using FnGetAsyncKeyState = SHORT(WINAPI*)(int);
using FnSetForegroundWindow = BOOL(WINAPI*)(HWND);
using FnSetFocus = HWND(WINAPI*)(HWND);
using FnSetCursorPos = BOOL(WINAPI*)(int, int);
using FnClipCursor = BOOL(WINAPI*)(const RECT*);
using FnShowWindow = BOOL(WINAPI*)(HWND, int);
using FnSetWindowPos = BOOL(WINAPI*)(HWND, HWND, int, int, int, int, UINT);
using FnSwapBuffers = BOOL(WINAPI*)(HDC);

std::atomic<void*> g_origGetForegroundWindow{nullptr};
std::atomic<void*> g_origGetCursorPos{nullptr};
std::atomic<void*> g_origGetAsyncKeyState{nullptr};
std::atomic<void*> g_origSetForegroundWindow{nullptr};
std::atomic<void*> g_origSetFocus{nullptr};
std::atomic<void*> g_origSetCursorPos{nullptr};
std::atomic<void*> g_origClipCursor{nullptr};
std::atomic<void*> g_origShowWindow{nullptr};
std::atomic<void*> g_origSetWindowPos{nullptr};
std::atomic<void*> g_origSwapBuffers{nullptr};

template <typename Fn> Fn LoadOriginal(const std::atomic<void*>& slot)
{
    return reinterpret_cast<Fn>(slot.load(std::memory_order_acquire));
}

HWND WINAPI HookedGetForegroundWindow()
{
    const HWND game = g_gameHwnd.load(std::memory_order_acquire);
    if (game != nullptr) return game;
    const FnGetForegroundWindow original = LoadOriginal<FnGetForegroundWindow>(g_origGetForegroundWindow);
    return original != nullptr ? original() : ::GetForegroundWindow();
}

BOOL WINAPI HookedGetCursorPos(LPPOINT point)
{
    const HWND game = g_gameHwnd.load(std::memory_order_acquire);
    if (game != nullptr) {
        if (point == nullptr) return FALSE;
        int cursorX = 0;
        int cursorY = 0;
        {
            std::lock_guard<std::mutex> lock(g_virtMutex);
            cursorX = g_virt.cursorX;
            cursorY = g_virt.cursorY;
        }
        POINT position{cursorX, cursorY};
        ClientToScreen(game, &position);
        *point = position;
        return TRUE;
    }
    const FnGetCursorPos original = LoadOriginal<FnGetCursorPos>(g_origGetCursorPos);
    return original != nullptr ? original(point) : ::GetCursorPos(point);
}

SHORT WINAPI HookedGetAsyncKeyState(int vk)
{
    return VirtIsKeyDown(vk) ? static_cast<SHORT>(0x8000) : static_cast<SHORT>(0);
}

BOOL WINAPI HookedSetForegroundWindow(HWND)
{
    return TRUE;
}

HWND WINAPI HookedSetFocus(HWND window)
{
    const HWND game = g_gameHwnd.load(std::memory_order_acquire);
    return game != nullptr ? game : window;
}

BOOL WINAPI HookedSetCursorPos(int, int)
{
    return TRUE;
}

BOOL WINAPI HookedClipCursor(const RECT*)
{
    return TRUE;
}

BOOL WINAPI HookedShowWindow(HWND window, int command)
{
    if (window != nullptr && window == g_gameHwnd.load(std::memory_order_acquire)) {
        switch (command) {
        case SW_SHOW:
        case SW_SHOWNORMAL:
        case SW_RESTORE:
        case SW_SHOWDEFAULT:
            command = SW_SHOWNOACTIVATE;
            break;
        default:
            break;
        }
    }
    const FnShowWindow original = LoadOriginal<FnShowWindow>(g_origShowWindow);
    return original != nullptr ? original(window, command) : ::ShowWindow(window, command);
}

BOOL WINAPI HookedSetWindowPos(HWND window, HWND insertAfter, int x, int y, int cx, int cy, UINT flags)
{
    if (!g_inHarnessWindowOp && window != nullptr && window == g_gameHwnd.load(std::memory_order_acquire)) {
        flags |= SWP_NOACTIVATE;
        if (insertAfter == HWND_TOP || insertAfter == HWND_TOPMOST) {
            insertAfter = HWND_BOTTOM;
        }
    }
    const FnSetWindowPos original = LoadOriginal<FnSetWindowPos>(g_origSetWindowPos);
    return original != nullptr ? original(window, insertAfter, x, y, cx, cy, flags)
                               : ::SetWindowPos(window, insertAfter, x, y, cx, cy, flags);
}

// Captures the current back buffer as a bottom-up 24-bit BMP while a shot is pending.
void CapturePendingFrame(HDC hdc)
{
    if (hdc == nullptr || wglGetCurrentContext() == nullptr) return;
    const HWND game = g_gameHwnd.load(std::memory_order_acquire);
    const HWND dcHwnd = WindowFromDC(hdc);
    if (game != nullptr && dcHwnd != nullptr && dcHwnd != game) return;

    std::lock_guard<std::mutex> lock(g_shotMutex);
    if (!g_shotReq.pending) return;

    const auto fail = [&](const std::string& message) {
        g_shotReq.pending = false;
        g_shotReq.done = true;
        g_shotReq.ok = false;
        g_shotReq.error = message;
    };

    try {
        int readX = 0;
        int readY = 0;
        int widthPx = 0;
        int heightPx = 0;
        RECT clientRect{};
        if (game != nullptr && GetClientRect(game, &clientRect)) {
            widthPx = static_cast<int>(clientRect.right - clientRect.left);
            heightPx = static_cast<int>(clientRect.bottom - clientRect.top);
        }
        if (widthPx <= 0 || heightPx <= 0) {
            GLint viewport[4] = {0, 0, 0, 0};
            glGetIntegerv(GL_VIEWPORT, viewport);
            readX = viewport[0] >= 0 ? static_cast<int>(viewport[0]) : 0;
            readY = viewport[1] >= 0 ? static_cast<int>(viewport[1]) : 0;
            widthPx = viewport[2] > 0 ? static_cast<int>(viewport[2]) : 0;
            heightPx = viewport[3] > 0 ? static_cast<int>(viewport[3]) : 0;
        }
        if (widthPx <= 0 || heightPx <= 0 || widthPx > 16384 || heightPx > 16384) {
            fail("invalid framebuffer viewport");
            return;
        }
        const size_t stride = e2e::BmpRowStride24(widthPx);
        const size_t rows = static_cast<size_t>(heightPx);
        if (stride == 0 || rows > std::numeric_limits<size_t>::max() / stride) {
            fail("framebuffer size overflow");
            return;
        }
        std::vector<uint8_t> rawPixels(stride * rows, 0u);

        while (glGetError() != GL_NO_ERROR) {}
        GLint previousPackAlign = 4;
        GLint previousPackRowLen = 0;
        GLint previousPackSkipRows = 0;
        GLint previousPackSkipPixels = 0;
        glGetIntegerv(GL_PACK_ALIGNMENT, &previousPackAlign);
        glGetIntegerv(GL_PACK_ROW_LENGTH, &previousPackRowLen);
        glGetIntegerv(GL_PACK_SKIP_ROWS, &previousPackSkipRows);
        glGetIntegerv(GL_PACK_SKIP_PIXELS, &previousPackSkipPixels);
        GLint previousRead = 0;
        glGetIntegerv(GL_READ_BUFFER, &previousRead);
        const bool switchReadBuffer =
            previousRead == GL_FRONT || previousRead == GL_FRONT_LEFT || previousRead == GL_FRONT_RIGHT ||
            previousRead == GL_BACK_LEFT || previousRead == GL_BACK_RIGHT;
        if (switchReadBuffer) {
            glReadBuffer(GL_BACK);
        }
        glPixelStorei(GL_PACK_ALIGNMENT, 4);
        glPixelStorei(GL_PACK_ROW_LENGTH, 0);
        glPixelStorei(GL_PACK_SKIP_ROWS, 0);
        glPixelStorei(GL_PACK_SKIP_PIXELS, 0);
        glReadPixels(readX, readY, widthPx, heightPx, GL_BGR_EXT, GL_UNSIGNED_BYTE, rawPixels.data());
        const GLenum readErr = glGetError();
        glPixelStorei(GL_PACK_ALIGNMENT, previousPackAlign);
        glPixelStorei(GL_PACK_ROW_LENGTH, previousPackRowLen);
        glPixelStorei(GL_PACK_SKIP_ROWS, previousPackSkipRows);
        glPixelStorei(GL_PACK_SKIP_PIXELS, previousPackSkipPixels);
        if (switchReadBuffer) {
            glReadBuffer(previousRead);
        }
        if (readErr != GL_NO_ERROR) {
            char errBuf[64];
            std::snprintf(errBuf, sizeof(errBuf), "glReadPixels error 0x%x", static_cast<unsigned int>(readErr));
            fail(errBuf);
            return;
        }

        std::vector<uint8_t> bmpBytes;
        double meanLuma = 0.0;
        if (!e2e::EncodeBmp24BottomUp(widthPx, heightPx, rawPixels.data(), rawPixels.size(), bmpBytes, &meanLuma)) {
            fail("BMP encode failed");
            return;
        }
        if (g_configDir.empty()) {
            fail("config directory unavailable");
            return;
        }
        const std::wstring path = g_configDir + WideFromAscii(g_shotReq.filename);
        const bool writeOk = WriteBytesAtomic(path, bmpBytes.data(), bmpBytes.size());
        g_shotReq.pending = false;
        g_shotReq.done = true;
        g_shotReq.ok = writeOk;
        g_shotReq.width = widthPx;
        g_shotReq.height = heightPx;
        g_shotReq.meanLuma = meanLuma;
        g_shotReq.bytes = bmpBytes.size();
        g_shotReq.error = writeOk ? std::string() : std::string("failed to write screenshot file");
    } catch (const std::exception& ex) {
        fail(std::string("capture exception: ") + ex.what());
    } catch (...) {
        fail("capture exception");
    }
}

BOOL WINAPI HookedSwapBuffers(HDC hdc)
{
    CapturePendingFrame(hdc);
    const FnSwapBuffers original = LoadOriginal<FnSwapBuffers>(g_origSwapBuffers);
    return original != nullptr ? original(hdc) : ::SwapBuffers(hdc);
}

// ---------------------------------------------------------------------------
// Process-local IAT patcher (PE64 IMAGE_DIRECTORY_ENTRY_IMPORT walker)
// ---------------------------------------------------------------------------

struct IatPatchRecord {
    void** slot;
    void* original;
};

std::mutex g_patchMutex;
std::vector<IatPatchRecord> g_patchRecords;
bool g_exePatchTried = false;
int g_exePatchCount = 0;
bool g_dk2mlPatchTried = false;
int g_dk2mlPatchCount = 0;
bool g_tpsPatchTried = false;
int g_tpsPatchCount = 0;
bool g_tpsWasLoaded = false;
bool g_swapBuffersPatched = false;

bool EqualsIgnoreCaseAscii(const char* leftText, const char* rightText)
{
    if (leftText == nullptr || rightText == nullptr) return false;
    while (*leftText != '\0' && *rightText != '\0') {
        char a = *leftText++;
        char b = *rightText++;
        if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
        if (a != b) return false;
    }
    return *leftText == '\0' && *rightText == '\0';
}

// Patches every IAT slot in module that resolves functionName from importDllName.
int PatchImport(HMODULE module, const char* importDllName, const char* functionName, void* replacement,
                std::atomic<void*>& originalSlot)
{
    if (module == nullptr) return 0;
    std::lock_guard<std::mutex> lock(g_patchMutex);
    uint8_t* base = reinterpret_cast<uint8_t*>(module);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0) return 0;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + static_cast<size_t>(dos->e_lfanew));
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return 0;
    if (nt->OptionalHeader.NumberOfRvaAndSizes <= IMAGE_DIRECTORY_ENTRY_IMPORT) return 0;
    const size_t imageSize = static_cast<size_t>(nt->OptionalHeader.SizeOfImage);
    const IMAGE_DATA_DIRECTORY importDir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (importDir.VirtualAddress == 0 || importDir.Size < sizeof(IMAGE_IMPORT_DESCRIPTOR)) return 0;
    if (static_cast<size_t>(importDir.VirtualAddress) >= imageSize ||
        static_cast<size_t>(importDir.Size) > imageSize - static_cast<size_t>(importDir.VirtualAddress)) {
        return 0;
    }

    int patchedCount = 0;
    const size_t maxDescriptors = static_cast<size_t>(importDir.Size) / sizeof(IMAGE_IMPORT_DESCRIPTOR);
    const auto* descriptors =
        reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + static_cast<size_t>(importDir.VirtualAddress));
    for (size_t descIdx = 0; descIdx < maxDescriptors; ++descIdx) {
        const IMAGE_IMPORT_DESCRIPTOR& descriptor = descriptors[descIdx];
        if (descriptor.Name == 0 || descriptor.FirstThunk == 0) break;
        if (descriptor.OriginalFirstThunk == 0) continue; // In loaded images, FirstThunk holds resolved VAs, not RVAs.
        if (static_cast<size_t>(descriptor.Name) >= imageSize ||
            static_cast<size_t>(descriptor.OriginalFirstThunk) >= imageSize ||
            static_cast<size_t>(descriptor.FirstThunk) >= imageSize) {
            continue;
        }
        const char* importedDll = reinterpret_cast<const char*>(base + static_cast<size_t>(descriptor.Name));
        if (!EqualsIgnoreCaseAscii(importedDll, importDllName)) continue;

        const size_t maxNameThunks =
            (imageSize - static_cast<size_t>(descriptor.OriginalFirstThunk)) / sizeof(IMAGE_THUNK_DATA64);
        const size_t maxIatThunks =
            (imageSize - static_cast<size_t>(descriptor.FirstThunk)) / sizeof(IMAGE_THUNK_DATA64);
        const size_t maxThunks = std::min(maxNameThunks, maxIatThunks);
        const auto* nameThunks =
            reinterpret_cast<const IMAGE_THUNK_DATA64*>(base + static_cast<size_t>(descriptor.OriginalFirstThunk));
        auto* iatThunks =
            reinterpret_cast<IMAGE_THUNK_DATA64*>(base + static_cast<size_t>(descriptor.FirstThunk));
        for (size_t index = 0; index < maxThunks; ++index) {
            const IMAGE_THUNK_DATA64 nameThunk = nameThunks[index];
            if (nameThunk.u1.AddressOfData == 0) break;
            if (IMAGE_SNAP_BY_ORDINAL64(nameThunk.u1.Ordinal)) continue;
            const uint64_t nameRva = nameThunk.u1.AddressOfData;
            if (nameRva >= imageSize || sizeof(IMAGE_IMPORT_BY_NAME) > imageSize - static_cast<size_t>(nameRva)) {
                continue;
            }
            const auto* importByName =
                reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + static_cast<size_t>(nameRva));
            if (std::strcmp(reinterpret_cast<const char*>(importByName->Name), functionName) != 0) continue;

            void** slot = reinterpret_cast<void**>(&iatThunks[index].u1.Function);
            void* current = *slot;
            if (current == replacement) {
                ++patchedCount;
                continue;
            }
            if (current != nullptr) {
                void* expected = nullptr;
                originalSlot.compare_exchange_strong(expected, current, std::memory_order_release);
            }
            DWORD oldProtect = 0;
            if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &oldProtect)) continue;
            InterlockedExchangePointer(reinterpret_cast<void* volatile*>(slot), replacement);
            DWORD restoredProtect = 0;
            VirtualProtect(slot, sizeof(void*), oldProtect, &restoredProtect);
            g_patchRecords.push_back(IatPatchRecord{slot, current});
            ++patchedCount;
        }
    }
    return patchedCount;
}

void EnsurePatched()
{
    if (!g_exePatchTried) {
        HMODULE exe = GetModuleHandleW(nullptr);
        if (exe != nullptr) {
            int count = 0;
            count += PatchImport(exe, "USER32.dll", "GetForegroundWindow",
                                 reinterpret_cast<void*>(&HookedGetForegroundWindow), g_origGetForegroundWindow);
            count += PatchImport(exe, "USER32.dll", "GetCursorPos", reinterpret_cast<void*>(&HookedGetCursorPos),
                                 g_origGetCursorPos);
            count += PatchImport(exe, "USER32.dll", "GetAsyncKeyState",
                                 reinterpret_cast<void*>(&HookedGetAsyncKeyState), g_origGetAsyncKeyState);
            count += PatchImport(exe, "USER32.dll", "SetForegroundWindow",
                                 reinterpret_cast<void*>(&HookedSetForegroundWindow), g_origSetForegroundWindow);
            count += PatchImport(exe, "USER32.dll", "SetFocus", reinterpret_cast<void*>(&HookedSetFocus),
                                 g_origSetFocus);
            count += PatchImport(exe, "USER32.dll", "SetCursorPos", reinterpret_cast<void*>(&HookedSetCursorPos),
                                 g_origSetCursorPos);
            count += PatchImport(exe, "USER32.dll", "ClipCursor", reinterpret_cast<void*>(&HookedClipCursor),
                                 g_origClipCursor);
            count += PatchImport(exe, "USER32.dll", "ShowWindow", reinterpret_cast<void*>(&HookedShowWindow),
                                 g_origShowWindow);
            count += PatchImport(exe, "USER32.dll", "SetWindowPos", reinterpret_cast<void*>(&HookedSetWindowPos),
                                 g_origSetWindowPos);
            const int swapCount = PatchImport(exe, "GDI32.dll", "SwapBuffers",
                                              reinterpret_cast<void*>(&HookedSwapBuffers), g_origSwapBuffers);
            count += swapCount;
            g_swapBuffersPatched = swapCount > 0;
            g_exePatchCount = count;
            g_exePatchTried = true;
        }
    }
    if (!g_dk2mlPatchTried) {
        HMODULE loader = GetModuleHandleW(L"dk2ml.dll");
        if (loader != nullptr) {
            int count = 0;
            count += PatchImport(loader, "USER32.dll", "GetForegroundWindow",
                                 reinterpret_cast<void*>(&HookedGetForegroundWindow), g_origGetForegroundWindow);
            count += PatchImport(loader, "USER32.dll", "GetAsyncKeyState",
                                 reinterpret_cast<void*>(&HookedGetAsyncKeyState), g_origGetAsyncKeyState);
            g_dk2mlPatchCount = count;
            g_dk2mlPatchTried = true;
        }
    }
    if (!g_tpsPatchTried) {
        HMODULE tps = GetModuleHandleW(L"tactical_planning_suite.dll");
        if (tps != nullptr) {
            g_tpsWasLoaded = true;
            int count = 0;
            count += PatchImport(tps, "USER32.dll", "GetAsyncKeyState",
                                 reinterpret_cast<void*>(&HookedGetAsyncKeyState), g_origGetAsyncKeyState);
            count += PatchImport(tps, "USER32.dll", "GetForegroundWindow",
                                 reinterpret_cast<void*>(&HookedGetForegroundWindow), g_origGetForegroundWindow);
            count += PatchImport(tps, "USER32.dll", "GetCursorPos", reinterpret_cast<void*>(&HookedGetCursorPos),
                                 g_origGetCursorPos);
            g_tpsPatchCount = count;
            g_tpsPatchTried = true;
        }
    }
}

void RestoreAllPatches()
{
    std::lock_guard<std::mutex> lock(g_patchMutex);
    for (auto it = g_patchRecords.rbegin(); it != g_patchRecords.rend(); ++it) {
        if (it->slot == nullptr) continue;
        DWORD oldProtect = 0;
        if (!VirtualProtect(it->slot, sizeof(void*), PAGE_READWRITE, &oldProtect)) continue;
        *it->slot = it->original;
        DWORD restoredProtect = 0;
        VirtualProtect(it->slot, sizeof(void*), oldProtect, &restoredProtect);
    }
    g_patchRecords.clear();
    g_origGetForegroundWindow.store(nullptr, std::memory_order_release);
    g_origGetCursorPos.store(nullptr, std::memory_order_release);
    g_origGetAsyncKeyState.store(nullptr, std::memory_order_release);
    g_origSetForegroundWindow.store(nullptr, std::memory_order_release);
    g_origSetFocus.store(nullptr, std::memory_order_release);
    g_origSetCursorPos.store(nullptr, std::memory_order_release);
    g_origClipCursor.store(nullptr, std::memory_order_release);
    g_origShowWindow.store(nullptr, std::memory_order_release);
    g_origSetWindowPos.store(nullptr, std::memory_order_release);
    g_origSwapBuffers.store(nullptr, std::memory_order_release);
}

// ---------------------------------------------------------------------------
// Window discovery and cloaking
// ---------------------------------------------------------------------------

bool ContainsNoCase(const std::wstring& text, const wchar_t* needle)
{
    const size_t needleLength = std::wcslen(needle);
    if (needleLength == 0) return true;
    if (text.size() < needleLength) return false;
    for (size_t i = 0; i + needleLength <= text.size(); ++i) {
        size_t j = 0;
        for (; j < needleLength; ++j) {
            if (std::towlower(text[i + j]) != std::towlower(needle[j])) break;
        }
        if (j == needleLength) return true;
    }
    return false;
}

struct WindowSearch {
    HWND titled = nullptr;
    LONG64 titledArea = -1;
    HWND largest = nullptr;
    LONG64 largestArea = -1;
};

BOOL CALLBACK EnumWindowsProc(HWND window, LPARAM context)
{
    auto* search = reinterpret_cast<WindowSearch*>(context);
    if (search == nullptr || window == nullptr) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    if (pid != GetCurrentProcessId()) return TRUE;
    if (!IsWindowVisible(window)) return TRUE;
    RECT rect{};
    if (!GetWindowRect(window, &rect)) return TRUE;
    const LONG64 width = static_cast<LONG64>(rect.right) - static_cast<LONG64>(rect.left);
    const LONG64 height = static_cast<LONG64>(rect.bottom) - static_cast<LONG64>(rect.top);
    if (width <= 0 || height <= 0) return TRUE;
    const LONG64 area = width * height;

    bool titleMatch = false;
    const int titleLength = GetWindowTextLengthW(window);
    if (titleLength > 0) {
        std::wstring title(static_cast<size_t>(titleLength) + 1u, L'\0');
        const int copied = GetWindowTextW(window, title.data(), titleLength + 1);
        if (copied > 0) {
            title.resize(static_cast<size_t>(copied));
            titleMatch = ContainsNoCase(title, L"Door Kickers 2");
        }
    }
    if (titleMatch && area > search->titledArea) {
        search->titled = window;
        search->titledArea = area;
    }
    if (area > search->largestArea) {
        search->largest = window;
        search->largestArea = area;
    }
    return TRUE;
}

HWND DiscoverGameWindow()
{
    WindowSearch search;
    EnumWindows(EnumWindowsProc, reinterpret_cast<LPARAM>(&search));
    return search.titled != nullptr ? search.titled : search.largest;
}

void CloakGameWindow(HWND window)
{
    if (window == nullptr || g_cloakApplied) return;
    HarnessWindowOpGuard opGuard;

    RECT originalRect{};
    if (GetWindowRect(window, &originalRect)) {
        g_origWindowRect = originalRect;
        g_origRectSaved = true;
    }
    const LONG_PTR originalStyle = GetWindowLongPtrW(window, GWL_EXSTYLE);
    g_origExStyle = originalStyle;
    g_exStyleSaved = true;
    SetWindowLongPtrW(window, GWL_EXSTYLE, originalStyle | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE);

    if (g_dwmModule == nullptr) {
        g_dwmModule = LoadLibraryW(L"dwmapi.dll");
    }
    if (g_dwmModule != nullptr && g_dwmSetAttribute == nullptr) {
        g_dwmSetAttribute =
            reinterpret_cast<FnDwmSetWindowAttribute>(reinterpret_cast<void*>(GetProcAddress(g_dwmModule, "DwmSetWindowAttribute")));
    }

    bool cloakedByDwm = false;
    if (g_dwmSetAttribute != nullptr) {
        BOOL cloakValue = TRUE;
        const HRESULT hr = g_dwmSetAttribute(window, 13 /* DWMWA_CLOAK */, &cloakValue, sizeof(cloakValue));
        if (hr == S_OK) {
            cloakedByDwm = true;
            g_cloakMode = "dwm_cloak";
            SetWindowPos(window, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE);
        }
    }
    if (!cloakedByDwm) {
        g_cloakMode = "offscreen";
        RECT wr{};
        int winW = 1280;
        if (GetWindowRect(window, &wr) && wr.right > wr.left) {
            winW = static_cast<int>(wr.right - wr.left);
        }
        const int virtX = GetSystemMetrics(SM_XVIRTUALSCREEN);
        const int virtY = GetSystemMetrics(SM_YVIRTUALSCREEN);
        const int virtH = GetSystemMetrics(SM_CYVIRTUALSCREEN);
        int offX = virtX - winW - 200;
        int offY = 0;
        if (offX < -30000) {
            offX = 0;
            offY = std::min(30000, std::max(-30000, virtY + virtH + 200));
        }
        SetWindowPos(window, HWND_BOTTOM, offX, offY, 0, 0, SWP_NOACTIVATE | SWP_NOSIZE);
    }
    g_usingDwmCloak = cloakedByDwm;
    g_cloakApplied = true;
}

void EnsureGameWindowCloaked()
{
    if (g_gameHwnd.load(std::memory_order_acquire) != nullptr) return;
    const HWND found = DiscoverGameWindow();
    if (found == nullptr) return;
    g_gameHwnd.store(found, std::memory_order_release);
    CloakGameWindow(found);
}

void UncloakGameWindow()
{
    const HWND game = g_gameHwnd.load(std::memory_order_acquire);
    if (game != nullptr && g_cloakApplied) {
        HarnessWindowOpGuard opGuard;
        if (IsWindow(game)) {
            if (g_usingDwmCloak && g_dwmSetAttribute != nullptr) {
                BOOL uncloakValue = FALSE;
                g_dwmSetAttribute(game, 13 /* DWMWA_CLOAK */, &uncloakValue, sizeof(uncloakValue));
            } else if (!g_usingDwmCloak && g_origRectSaved) {
                SetWindowPos(game, nullptr, g_origWindowRect.left, g_origWindowRect.top,
                             g_origWindowRect.right - g_origWindowRect.left,
                             g_origWindowRect.bottom - g_origWindowRect.top, SWP_NOACTIVATE | SWP_NOZORDER);
            }
            if (g_exStyleSaved) {
                SetWindowLongPtrW(game, GWL_EXSTYLE, g_origExStyle);
            }
        }
    }
    g_cloakApplied = false;
    g_usingDwmCloak = false;
    g_cloakMode = "none";
    g_exStyleSaved = false;
    g_origRectSaved = false;
    if (g_dwmModule != nullptr) {
        FreeLibrary(g_dwmModule);
        g_dwmModule = nullptr;
        g_dwmSetAttribute = nullptr;
    }
}

// ---------------------------------------------------------------------------
// JSON / file channel
// ---------------------------------------------------------------------------

std::string JsonEscape(const std::string& text)
{
    std::string escaped;
    escaped.reserve(text.size() + 8u);
    for (const char raw : text) {
        const unsigned char c = static_cast<unsigned char>(raw);
        switch (c) {
        case '"':
            escaped += "\\\"";
            break;
        case '\\':
            escaped += "\\\\";
            break;
        case '\b':
            escaped += "\\b";
            break;
        case '\f':
            escaped += "\\f";
            break;
        case '\n':
            escaped += "\\n";
            break;
        case '\r':
            escaped += "\\r";
            break;
        case '\t':
            escaped += "\\t";
            break;
        default:
            if (c < 0x20u) {
                char buffer[8];
                std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned int>(c));
                escaped += buffer;
            } else {
                escaped.push_back(static_cast<char>(c));
            }
            break;
        }
    }
    return escaped;
}

std::string JsonDouble(double value)
{
    if (!std::isfinite(value)) return "null";
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.10g", value);
    return std::string(buffer);
}

std::string HwndHex(HWND window)
{
    char buffer[40];
    std::snprintf(buffer, sizeof(buffer), "0x%llX",
                  static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(window)));
    return std::string(buffer);
}

struct TelemetrySnapshot {
    bool hasState = false;
    int32_t state = 0;
    bool hasFlags = false;
    uint32_t flags = 0;
    bool hasTime = false;
    int32_t gameTime = 0;
    bool hasSpeed = false;
    float gameSpeed = 0.0f;
    bool replaying = false;
    bool focused = false;
    int64_t apiState = -1;
};

TelemetrySnapshot ReadTelemetry()
{
    TelemetrySnapshot snapshot;
    if (g_pGameClient.Resolved()) {
        void* client = *g_pGameClient;
        if (client != nullptr) {
            if (g_fieldGameState.Resolved()) {
                snapshot.state = g_fieldGameState(client);
                snapshot.hasState = true;
            }
            if (g_fieldGameFlags.Resolved()) {
                snapshot.flags = g_fieldGameFlags(client);
                snapshot.hasFlags = true;
            }
        }
    }
    if (g_pGameServer.Resolved()) {
        void* server = *g_pGameServer;
        if (server != nullptr) {
            if (g_fieldGameTime.Resolved()) {
                snapshot.gameTime = g_fieldGameTime(server);
                snapshot.hasTime = true;
            }
            if (g_fieldGameSpeed.Resolved()) {
                snapshot.gameSpeed = g_fieldGameSpeed(server);
                snapshot.hasSpeed = true;
            }
        }
    }
    if (g_api != nullptr) {
        snapshot.replaying = dk2ml::IsReplaying(g_api);
        snapshot.focused = g_api->IsGameFocused() != 0;
        snapshot.apiState = g_api->GetGameState();
    }
    return snapshot;
}

void AppendTelemetryFields(std::string& json)
{
    const TelemetrySnapshot snapshot = ReadTelemetry();
    const e2e::ClientPoint cursor = VirtCursor();
    const HWND game = g_gameHwnd.load(std::memory_order_acquire);
    json += ",\"frameCount\":" + std::to_string(g_frameCount);
    json += ",\"pid\":" + std::to_string(GetCurrentProcessId());
    json += ",\"hwnd\":" + std::to_string(static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(game)));
    json += ",\"hwndHex\":\"" + HwndHex(game) + "\"";
    json += ",\"cloakMode\":\"" + JsonEscape(g_cloakMode) + "\"";
    json += ",\"state\":";
    json += snapshot.hasState ? std::to_string(snapshot.state) : std::string("null");
    json += ",\"gameState\":";
    json += snapshot.hasState ? std::to_string(snapshot.state) : std::string("null");
    json += ",\"flags\":";
    json += snapshot.hasFlags ? std::to_string(snapshot.flags) : std::string("null");
    json += ",\"gameFlags\":";
    json += snapshot.hasFlags ? std::to_string(snapshot.flags) : std::string("null");
    json += ",\"gameTime\":";
    json += snapshot.hasTime ? std::to_string(snapshot.gameTime) : std::string("null");
    json += ",\"gameSpeed\":";
    json += snapshot.hasSpeed ? JsonDouble(static_cast<double>(snapshot.gameSpeed)) : std::string("null");
    json += ",\"replaying\":";
    json += snapshot.replaying ? "true" : "false";
    json += ",\"focused\":";
    json += snapshot.focused ? "true" : "false";
    json += ",\"apiGameState\":" + std::to_string(snapshot.apiState);
    json += ",\"tpsLoaded\":";
    json += g_tpsWasLoaded ? "true" : "false";
    json += ",\"tpsPatched\":";
    json += (g_tpsPatchTried && g_tpsPatchCount > 0) ? "true" : "false";
    json += ",\"exePatched\":";
    json += (g_exePatchTried && g_exePatchCount > 0) ? "true" : "false";
    json += ",\"dk2mlPatched\":";
    json += (g_dk2mlPatchTried && g_dk2mlPatchCount > 0) ? "true" : "false";
    json += ",\"swapBuffersPatched\":";
    json += g_swapBuffersPatched ? "true" : "false";
    json += ",\"cursorX\":" + std::to_string(cursor.x);
    json += ",\"cursorY\":" + std::to_string(cursor.y);
}

bool ReadyConditionsMet()
{
    return g_gameHwnd.load(std::memory_order_acquire) != nullptr && g_cloakApplied && g_exePatchTried &&
           g_exePatchCount > 0 && g_dk2mlPatchTried && g_dk2mlPatchCount > 0;
}

std::string BuildReadyJson(const std::string& phase, bool ready)
{
    const HWND game = g_gameHwnd.load(std::memory_order_acquire);
    int clientWidth = 0;
    int clientHeight = 0;
    RECT clientRect{};
    if (game != nullptr && GetClientRect(game, &clientRect)) {
        clientWidth = static_cast<int>(clientRect.right - clientRect.left);
        clientHeight = static_cast<int>(clientRect.bottom - clientRect.top);
        if (clientWidth < 0) clientWidth = 0;
        if (clientHeight < 0) clientHeight = 0;
    }
    const bool exePatched = g_exePatchTried && g_exePatchCount > 0;
    const bool dk2mlPatched = g_dk2mlPatchTried && g_dk2mlPatchCount > 0;
    const bool tpsPatched = g_tpsPatchTried && g_tpsPatchCount > 0;
    const char* trueText = "true";
    const char* falseText = "false";
    std::string json;
    json.reserve(640);
    json += "{";
    json += "\"ready\":";
    json += ready ? trueText : falseText;
    json += ",\"ok\":";
    json += ready ? trueText : falseText;
    json += ",\"phase\":\"" + phase + "\"";
    json += ",\"harness\":\"tps_e2e_harness\",\"version\":\"1.0.0\",\"protocolVersion\":1";
    json += ",\"pid\":" + std::to_string(GetCurrentProcessId());
    json += ",\"frameCount\":" + std::to_string(g_frameCount);
    json += ",\"hwnd\":" + std::to_string(static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(game)));
    json += ",\"hwndHex\":\"" + HwndHex(game) + "\"";
    json += ",\"width\":" + std::to_string(clientWidth);
    json += ",\"height\":" + std::to_string(clientHeight);
    json += ",\"cloakMode\":\"" + JsonEscape(g_cloakMode) + "\"";
    json += ",\"cloaked\":";
    json += g_cloakApplied ? trueText : falseText;
    json += ",\"exePatched\":";
    json += exePatched ? trueText : falseText;
    json += ",\"exePatchCount\":" + std::to_string(g_exePatchCount);
    json += ",\"dk2mlLoaded\":";
    json += g_dk2mlPatchTried ? trueText : falseText;
    json += ",\"dk2mlPatched\":";
    json += dk2mlPatched ? trueText : falseText;
    json += ",\"dk2mlPatchCount\":" + std::to_string(g_dk2mlPatchCount);
    json += ",\"tpsLoaded\":";
    json += g_tpsWasLoaded ? trueText : falseText;
    json += ",\"tpsPatched\":";
    json += tpsPatched ? trueText : falseText;
    json += ",\"tpsPatchCount\":" + std::to_string(g_tpsPatchCount);
    json += ",\"swapBuffersPatched\":";
    json += g_swapBuffersPatched ? trueText : falseText;
    json += ",\"iatPatched\":{\"exe\":";
    json += exePatched ? trueText : falseText;
    json += ",\"dk2ml\":";
    json += dk2mlPatched ? trueText : falseText;
    json += ",\"tps\":";
    json += tpsPatched ? trueText : falseText;
    json += ",\"swapBuffers\":";
    json += g_swapBuffersPatched ? trueText : falseText;
    json += ",\"exeCount\":" + std::to_string(g_exePatchCount);
    json += ",\"dk2mlCount\":" + std::to_string(g_dk2mlPatchCount);
    json += ",\"tpsCount\":" + std::to_string(g_tpsPatchCount);
    json += "}";
    json += "}";
    return json;
}

bool WriteReadyFile(const std::string& phase, bool ready)
{
    if (g_configDir.empty()) return false;
    return WriteTextAtomic(g_configDir + L"ready.json", BuildReadyJson(phase, ready));
}

std::string ReadySignature(const std::string& phase, bool ready)
{
    std::string signature = phase;
    signature += ready ? "|ready" : "|notready";
    const HWND game = g_gameHwnd.load(std::memory_order_acquire);
    signature += "|hwnd=" + std::to_string(static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(game)));
    RECT clientRect{};
    if (game != nullptr && GetClientRect(game, &clientRect)) {
        signature += "|size=" + std::to_string(clientRect.right - clientRect.left) + "x" +
                     std::to_string(clientRect.bottom - clientRect.top);
    }
    signature += "|cloak=" + g_cloakMode + (g_cloakApplied ? "+applied" : "+none");
    signature += "|exe=" + std::to_string(g_exePatchCount) + (g_exePatchTried ? "+tried" : "+waiting");
    signature += "|dk2ml=" + std::to_string(g_dk2mlPatchCount) + (g_dk2mlPatchTried ? "+tried" : "+waiting");
    signature += "|tps=" + std::to_string(g_tpsPatchCount) + (g_tpsPatchTried ? "+tried" : "+waiting");
    signature += g_tpsWasLoaded ? "|tpsloaded" : "|tpsabsent";
    signature += g_swapBuffersPatched ? "|swap" : "|noswap";
    return signature;
}

void UpdateReadyIfNeeded(const char* phaseOverride)
{
    if (g_configDir.empty()) return;
    const bool ready = ReadyConditionsMet();
    std::string phase;
    if (phaseOverride != nullptr) {
        phase = phaseOverride;
    } else if (ready) {
        phase = "running";
    } else if (g_gameHwnd.load(std::memory_order_acquire) == nullptr) {
        phase = "waiting_window";
    } else if (!g_exePatchTried || !g_dk2mlPatchTried) {
        phase = "waiting_loader";
    } else {
        phase = "waiting_hooks";
    }
    const std::string signature = ReadySignature(phase, ready);
    if (signature == g_lastReadySignature) return;
    if (WriteReadyFile(phase, ready)) {
        g_lastReadySignature = signature;
    }
}

void DeleteFileNoThrow(const std::wstring& path)
{
    DeleteFileW(path.c_str());
}

void DeletePattern(const std::wstring& pattern)
{
    WIN32_FIND_DATAW data{};
    HANDLE find = FindFirstFileW(pattern.c_str(), &data);
    if (find == INVALID_HANDLE_VALUE) return;
    do {
        if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) continue;
        if ((data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) continue;
        DeleteFileNoThrow(g_configDir + data.cFileName);
    } while (FindNextFileW(find, &data));
    FindClose(find);
}

void CleanChannelDir()
{
    if (g_configDir.empty()) return;
    const wchar_t* const patterns[] = {L"cmd_*.txt", L"cmd_*.txt.tmp", L"ack_*.json", L"ack_*.json.tmp",
                                       L"ready.json.tmp"};
    for (const wchar_t* pattern : patterns) {
        DeletePattern(g_configDir + pattern);
    }
}

// ---------------------------------------------------------------------------
// Frame-by-frame command runner
// ---------------------------------------------------------------------------

enum Phase : int {
    PHASE_NONE = 0,
    PHASE_CLICK_HOLD,
    PHASE_DRAG_STEP,
    PHASE_DRAG_SETTLE,
    PHASE_WHEEL_NEXT,
    PHASE_KEY_HOLD,
    PHASE_CHORD_MOD,
    PHASE_CHORD_KEY,
    PHASE_CHORD_RELKEY,
    PHASE_CHORD_RELMOD,
    PHASE_TIMED_MOD,
    PHASE_TIMED_BUTTON,
    PHASE_TIMED_BUTTON_UP,
    PHASE_TIMED_MOD_UP,
    PHASE_WAIT_FRAMES,
    PHASE_SHOT_WAIT,
};

constexpr int kShotTimeoutFrames = 1200;

struct ActiveCommand {
    bool active = false;
    e2e::ParsedCommand cmd;
    std::wstring seqRaw;
    std::wstring cmdPath;
    uint64_t seqNum = 0;
    uint64_t startFrame = 0;
    int phase = PHASE_NONE;
    int wait = 0;
    int remaining = 0;
    int stepIndex = 0;
    int startX = 0;
    int startY = 0;
    int targetX = 0;
    int targetY = 0;
    int wheelSign = 0;
    std::string error;
    bool shotOk = false;
    int shotWidth = 0;
    int shotHeight = 0;
    double shotMeanLuma = 0.0;
    size_t shotBytes = 0;
    std::string shotFilename;
    std::string shotError;
};

ActiveCommand g_active;
std::vector<std::wstring> g_pendingDeletes;

const char* KindName(e2e::CmdKind kind)
{
    switch (kind) {
    case e2e::CmdKind::Ping:
        return "ping";
    case e2e::CmdKind::State:
        return "state";
    case e2e::CmdKind::Move:
        return "move";
    case e2e::CmdKind::Click:
        return "click";
    case e2e::CmdKind::Drag:
        return "drag";
    case e2e::CmdKind::Wheel:
        return "wheel";
    case e2e::CmdKind::Key:
        return "key";
    case e2e::CmdKind::Chord:
        return "chord";
    case e2e::CmdKind::ModClick:
        return "mod_click";
    case e2e::CmdKind::WaitFrames:
        return "wait_frames";
    case e2e::CmdKind::Shot:
        return "shot";
    case e2e::CmdKind::Quit:
        return "quit";
    default:
        return "invalid";
    }
}

const char* MouseButtonName(e2e::MouseBtn button)
{
    switch (button) {
    case e2e::MouseBtn::Right:
        return "right";
    case e2e::MouseBtn::Middle:
        return "middle";
    case e2e::MouseBtn::Left:
    default:
        return "left";
    }
}

int MouseButtonVk(e2e::MouseBtn button)
{
    switch (button) {
    case e2e::MouseBtn::Right:
        return 0x02; // VK_RBUTTON
    case e2e::MouseBtn::Middle:
        return 0x04; // VK_MBUTTON
    case e2e::MouseBtn::Left:
    default:
        return 0x01; // VK_LBUTTON
    }
}

UINT MouseDownMessage(e2e::MouseBtn button)
{
    switch (button) {
    case e2e::MouseBtn::Right:
        return WM_RBUTTONDOWN;
    case e2e::MouseBtn::Middle:
        return WM_MBUTTONDOWN;
    case e2e::MouseBtn::Left:
    default:
        return WM_LBUTTONDOWN;
    }
}

UINT MouseUpMessage(e2e::MouseBtn button)
{
    switch (button) {
    case e2e::MouseBtn::Right:
        return WM_RBUTTONUP;
    case e2e::MouseBtn::Middle:
        return WM_MBUTTONUP;
    case e2e::MouseBtn::Left:
    default:
        return WM_LBUTTONUP;
    }
}

const char* MouseMessageName(UINT message)
{
    switch (message) {
    case WM_MOUSEMOVE:
        return "WM_MOUSEMOVE";
    case WM_LBUTTONDOWN:
        return "WM_LBUTTONDOWN";
    case WM_LBUTTONUP:
        return "WM_LBUTTONUP";
    case WM_RBUTTONDOWN:
        return "WM_RBUTTONDOWN";
    case WM_RBUTTONUP:
        return "WM_RBUTTONUP";
    case WM_MBUTTONDOWN:
        return "WM_MBUTTONDOWN";
    case WM_MBUTTONUP:
        return "WM_MBUTTONUP";
    case WM_MOUSEWHEEL:
        return "WM_MOUSEWHEEL";
    case WM_KEYDOWN:
        return "WM_KEYDOWN";
    case WM_KEYUP:
        return "WM_KEYUP";
    default:
        return "window message";
    }
}

bool IsAltModifierVk(int vk)
{
    return vk == 0x12 /* VK_MENU */ || vk == 0xA4 /* VK_LMENU */ || vk == 0xA5 /* VK_RMENU */;
}

HWND CurrentGameWindow()
{
    return g_gameHwnd.load(std::memory_order_acquire);
}

bool ComputeClientPoint(double nx, double ny, int& clientX, int& clientY)
{
    const HWND window = CurrentGameWindow();
    if (window == nullptr || !IsWindow(window)) return false;
    RECT rect{};
    if (!GetClientRect(window, &rect)) return false;
    const int clientWidth = static_cast<int>(rect.right - rect.left);
    const int clientHeight = static_cast<int>(rect.bottom - rect.top);
    const e2e::ClientPoint point = e2e::NormalizedToClient(nx, ny, clientWidth, clientHeight);
    clientX = point.x;
    clientY = point.y;
    return true;
}

bool PostToGame(UINT message, WPARAM wParam, LPARAM lParam)
{
    const HWND window = CurrentGameWindow();
    if (window == nullptr || !IsWindow(window)) {
        if (g_active.error.empty()) {
            g_active.error = std::string("game window unavailable for ") + MouseMessageName(message);
        }
        return false;
    }
    if (!PostMessageW(window, message, wParam, lParam)) {
        if (g_active.error.empty()) {
            g_active.error = std::string("PostMessageW failed for ") + MouseMessageName(message) + " (error " +
                             std::to_string(static_cast<unsigned long>(GetLastError())) + ")";
        }
        return false;
    }
    return true;
}

void MoveCursorTo(int clientX, int clientY)
{
    VirtSetCursor(clientX, clientY);
    const WPARAM wParam = static_cast<WPARAM>(VirtMouseWParam());
    const LPARAM lParam = static_cast<LPARAM>(MAKELPARAM(static_cast<WORD>(clientX), static_cast<WORD>(clientY)));
    PostToGame(WM_MOUSEMOVE, wParam, lParam);
}

void PressMouseButton(e2e::MouseBtn button, int clientX, int clientY)
{
    VirtSetKey(MouseButtonVk(button), true);
    const WPARAM wParam = static_cast<WPARAM>(VirtMouseWParam());
    const LPARAM lParam = static_cast<LPARAM>(MAKELPARAM(static_cast<WORD>(clientX), static_cast<WORD>(clientY)));
    PostToGame(MouseDownMessage(button), wParam, lParam);
}

void ReleaseMouseButton(e2e::MouseBtn button, int clientX, int clientY)
{
    VirtSetKey(MouseButtonVk(button), false);
    const WPARAM wParam = static_cast<WPARAM>(VirtMouseWParam());
    const LPARAM lParam = static_cast<LPARAM>(MAKELPARAM(static_cast<WORD>(clientX), static_cast<WORD>(clientY)));
    PostToGame(MouseUpMessage(button), wParam, lParam);
}

void PostKeyEvent(int vk, bool isKeyUp)
{
    const uint32_t scanCode = static_cast<uint32_t>(MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_VSC));
    const bool extended = e2e::IsExtendedVirtualKey(vk);
    const LPARAM lParam = static_cast<LPARAM>(e2e::BuildKeyLParam(scanCode, isKeyUp, extended));
    PostToGame(isKeyUp ? WM_KEYUP : WM_KEYDOWN, static_cast<WPARAM>(vk), lParam);
}

void PressKey(int vk, bool postMessage)
{
    VirtSetKey(vk, true);
    if (postMessage) PostKeyEvent(vk, false);
}

void ReleaseKey(int vk, bool postMessage)
{
    VirtSetKey(vk, false);
    if (postMessage) PostKeyEvent(vk, true);
}

void PostWheelNotch(int delta)
{
    const HWND window = CurrentGameWindow();
    if (window == nullptr || !IsWindow(window)) {
        if (g_active.error.empty()) g_active.error = "game window unavailable for WM_MOUSEWHEEL";
        return;
    }
    const e2e::ClientPoint cursor = VirtCursor();
    POINT screenPoint{cursor.x, cursor.y};
    if (!ClientToScreen(window, &screenPoint)) {
        if (g_active.error.empty()) g_active.error = "ClientToScreen failed for WM_MOUSEWHEEL";
        return;
    }
    const WPARAM wParam = static_cast<WPARAM>(MAKEWPARAM(static_cast<WORD>(VirtMouseWParam()),
                                                          static_cast<WORD>(static_cast<short>(delta))));
    const LPARAM lParam = static_cast<LPARAM>(MAKELPARAM(static_cast<WORD>(screenPoint.x), static_cast<WORD>(screenPoint.y)));
    PostToGame(WM_MOUSEWHEEL, wParam, lParam);
}

bool WriteAckText(const std::wstring& seqRaw, const std::string& json)
{
    if (g_configDir.empty()) return false;
    return WriteTextAtomic(g_configDir + L"ack_" + seqRaw + L".json", json);
}

bool IsPendingDelete(const std::wstring& path)
{
    for (const auto& pending : g_pendingDeletes) {
        if (pending == path) return true;
    }
    return false;
}

void DeleteConsumedCommand(const std::wstring& path)
{
    if (DeleteFileW(path.c_str())) return;
    if (GetLastError() == ERROR_FILE_NOT_FOUND) return;
    if (!IsPendingDelete(path)) g_pendingDeletes.push_back(path);
}

void RetryPendingDeletes()
{
    for (auto it = g_pendingDeletes.begin(); it != g_pendingDeletes.end();) {
        if (DeleteFileW(it->c_str()) || GetLastError() == ERROR_FILE_NOT_FOUND) {
            it = g_pendingDeletes.erase(it);
        } else {
            ++it;
        }
    }
}

std::string BuildAckJson(uint64_t seqNum, uint64_t startFrame, const char* kindName, bool ok,
                         const std::string& error, const std::string& extraFields)
{
    std::string json;
    json.reserve(1024u + extraFields.size());
    json += "{\"seq\":" + std::to_string(seqNum);
    json += ",\"ok\":";
    json += ok ? "true" : "false";
    json += ",\"kind\":\"" + std::string(kindName) + "\"";
    json += ",\"cmd\":\"" + std::string(kindName) + "\"";
    json += ",\"error\":\"" + JsonEscape(error) + "\"";
    json += ",\"frame\":" + std::to_string(g_frameCount);
    json += ",\"startFrame\":" + std::to_string(startFrame);
    json += ",\"elapsedFrames\":" + std::to_string(g_frameCount - startFrame);
    json += extraFields;
    AppendTelemetryFields(json);
    json += "}";
    return json;
}

std::string BuildExtraFields(const ActiveCommand& active)
{
    const e2e::ParsedCommand& cmd = active.cmd;
    std::string extra;
    switch (cmd.kind) {
    case e2e::CmdKind::Ping:
        extra += ",\"pong\":true";
        break;
    case e2e::CmdKind::Key:
        extra += ",\"vk\":" + std::to_string(cmd.vk);
        break;
    case e2e::CmdKind::Chord:
        extra += ",\"modVk\":" + std::to_string(cmd.modVk);
        extra += ",\"vk\":" + std::to_string(cmd.vk);
        break;
    case e2e::CmdKind::WaitFrames:
        extra += ",\"waitedFrames\":" + std::to_string(cmd.frames);
        break;
    case e2e::CmdKind::Drag:
        extra += ",\"steps\":" + std::to_string(cmd.steps);
        extra += ",\"button\":\"" + std::string(MouseButtonName(cmd.button)) + "\"";
        break;
    case e2e::CmdKind::Click:
        extra += ",\"button\":\"" + std::string(MouseButtonName(cmd.button)) + "\"";
        break;
    case e2e::CmdKind::ModClick:
        extra += ",\"modVk\":" + std::to_string(cmd.modVk);
        extra += ",\"button\":\"" + std::string(MouseButtonName(cmd.button)) + "\"";
        break;
    case e2e::CmdKind::Wheel:
        extra += ",\"notches\":" + std::to_string(cmd.notches);
        break;
    case e2e::CmdKind::Shot:
        extra += ",\"width\":" + std::to_string(active.shotWidth);
        extra += ",\"height\":" + std::to_string(active.shotHeight);
        extra += ",\"meanLuma\":" + JsonDouble(active.shotMeanLuma);
        extra += ",\"bytes\":" + std::to_string(active.shotBytes);
        extra += ",\"file\":\"" + JsonEscape(active.shotFilename) + "\"";
        break;
    case e2e::CmdKind::Quit:
        extra += ",\"quitting\":true";
        break;
    default:
        break;
    }
    if (cmd.kind == e2e::CmdKind::Move || cmd.kind == e2e::CmdKind::Click || cmd.kind == e2e::CmdKind::Drag ||
        cmd.kind == e2e::CmdKind::Wheel || cmd.kind == e2e::CmdKind::ModClick) {
        const e2e::ClientPoint cursor = VirtCursor();
        extra += ",\"clientX\":" + std::to_string(cursor.x);
        extra += ",\"clientY\":" + std::to_string(cursor.y);
    }
    return extra;
}

void FinishActive(bool ok, const std::string& error)
{
    if (!g_active.active) return;
    ActiveCommand finished = g_active;
    g_active = ActiveCommand{};
    bool finalOk = ok && finished.error.empty();
    std::string finalError = !error.empty() ? error : finished.error;
    if (!finalOk && finalError.empty()) finalError = "command failed";
    const std::string json =
        BuildAckJson(finished.seqNum, finished.startFrame, KindName(finished.cmd.kind), finalOk, finalError,
                     BuildExtraFields(finished));
    const bool wrote = WriteAckText(finished.seqRaw, json);
    if (!wrote && g_api != nullptr) {
        g_api->Log("TPS E2E: failed to write ack for seq %llu", static_cast<unsigned long long>(finished.seqNum));
    }
    DeleteConsumedCommand(finished.cmdPath);
}

void BeginActive()
{
    const e2e::ParsedCommand& cmd = g_active.cmd;
    switch (cmd.kind) {
    case e2e::CmdKind::Ping:
    case e2e::CmdKind::State:
        FinishActive(true, "");
        return;
    case e2e::CmdKind::Quit: {
        FinishActive(true, "");
        g_quitRequested = true;
        VirtReset();
        const HWND window = CurrentGameWindow();
        if (window != nullptr) PostMessageW(window, WM_CLOSE, 0, 0);
        return;
    }
    case e2e::CmdKind::Move: {
        int clientX = 0;
        int clientY = 0;
        if (!ComputeClientPoint(cmd.x1, cmd.y1, clientX, clientY)) {
            FinishActive(false, "game window unavailable");
            return;
        }
        g_active.targetX = clientX;
        g_active.targetY = clientY;
        MoveCursorTo(clientX, clientY);
        FinishActive(true, "");
        return;
    }
    case e2e::CmdKind::Click: {
        int clientX = 0;
        int clientY = 0;
        if (!ComputeClientPoint(cmd.x1, cmd.y1, clientX, clientY)) {
            FinishActive(false, "game window unavailable");
            return;
        }
        g_active.targetX = clientX;
        g_active.targetY = clientY;
        MoveCursorTo(clientX, clientY);
        PressMouseButton(cmd.button, clientX, clientY);
        g_active.wait = 2;
        g_active.phase = PHASE_CLICK_HOLD;
        return;
    }
    case e2e::CmdKind::Drag: {
        int startX = 0;
        int startY = 0;
        int endX = 0;
        int endY = 0;
        if (!ComputeClientPoint(cmd.x1, cmd.y1, startX, startY) ||
            !ComputeClientPoint(cmd.x2, cmd.y2, endX, endY)) {
            FinishActive(false, "game window unavailable");
            return;
        }
        g_active.startX = startX;
        g_active.startY = startY;
        g_active.targetX = endX;
        g_active.targetY = endY;
        g_active.stepIndex = 0;
        MoveCursorTo(startX, startY);
        PressMouseButton(cmd.button, startX, startY);
        g_active.phase = PHASE_DRAG_STEP;
        return;
    }
    case e2e::CmdKind::Wheel: {
        int clientX = 0;
        int clientY = 0;
        if (!ComputeClientPoint(cmd.x1, cmd.y1, clientX, clientY)) {
            FinishActive(false, "game window unavailable");
            return;
        }
        g_active.targetX = clientX;
        g_active.targetY = clientY;
        MoveCursorTo(clientX, clientY);
        if (cmd.notches == 0) {
            FinishActive(true, "");
            return;
        }
        g_active.wheelSign = cmd.notches > 0 ? 1 : -1;
        g_active.remaining = (cmd.notches > 0 ? cmd.notches : -cmd.notches) - 1;
        PostWheelNotch(g_active.wheelSign * WHEEL_DELTA);
        g_active.wait = 1;
        g_active.phase = PHASE_WHEEL_NEXT;
        return;
    }
    case e2e::CmdKind::Key:
        PressKey(cmd.vk, true);
        g_active.wait = 2;
        g_active.phase = PHASE_KEY_HOLD;
        return;
    case e2e::CmdKind::Chord:
        PressKey(cmd.modVk, !IsAltModifierVk(cmd.modVk));
        g_active.wait = 2;
        g_active.phase = PHASE_CHORD_MOD;
        return;
    case e2e::CmdKind::ModClick: {
        int clientX = 0;
        int clientY = 0;
        if (!ComputeClientPoint(cmd.x1, cmd.y1, clientX, clientY)) {
            FinishActive(false, "game window unavailable");
            return;
        }
        g_active.targetX = clientX;
        g_active.targetY = clientY;
        PressKey(cmd.modVk, !IsAltModifierVk(cmd.modVk));
        g_active.wait = 2;
        g_active.phase = PHASE_TIMED_MOD;
        return;
    }
    case e2e::CmdKind::WaitFrames:
        g_active.remaining = cmd.frames;
        g_active.phase = PHASE_WAIT_FRAMES;
        return;
    case e2e::CmdKind::Shot: {
        g_active.shotFilename = cmd.filename;
        if (!g_swapBuffersPatched) {
            FinishActive(false, "SwapBuffers IAT hook is not installed");
            return;
        }
        {
            std::lock_guard<std::mutex> lock(g_shotMutex);
            g_shotReq = ShotRequest{};
            g_shotReq.filename = cmd.filename;
            g_shotReq.pending = true;
        }
        g_active.remaining = 0;
        g_active.phase = PHASE_SHOT_WAIT;
        return;
    }
    default:
        FinishActive(false, "invalid command");
        return;
    }
}

void TickActive()
{
    const e2e::ParsedCommand& cmd = g_active.cmd;
    switch (cmd.kind) {
    case e2e::CmdKind::Click:
        if (--g_active.wait > 0) return;
        ReleaseMouseButton(cmd.button, g_active.targetX, g_active.targetY);
        FinishActive(true, "");
        return;
    case e2e::CmdKind::Drag:
        if (g_active.phase == PHASE_DRAG_STEP) {
            ++g_active.stepIndex;
            const double progress =
                static_cast<double>(g_active.stepIndex) / static_cast<double>(cmd.steps);
            const int clientX = static_cast<int>(
                std::llround(static_cast<double>(g_active.startX) +
                             (static_cast<double>(g_active.targetX) - static_cast<double>(g_active.startX)) * progress));
            const int clientY = static_cast<int>(
                std::llround(static_cast<double>(g_active.startY) +
                             (static_cast<double>(g_active.targetY) - static_cast<double>(g_active.startY)) * progress));
            MoveCursorTo(clientX, clientY);
            if (g_active.stepIndex >= cmd.steps) {
                g_active.wait = 1;
                g_active.phase = PHASE_DRAG_SETTLE;
            }
            return;
        }
        if (g_active.phase == PHASE_DRAG_SETTLE) {
            if (--g_active.wait > 0) return;
            ReleaseMouseButton(cmd.button, g_active.targetX, g_active.targetY);
            FinishActive(true, "");
            return;
        }
        return;
    case e2e::CmdKind::Wheel:
        if (g_active.phase != PHASE_WHEEL_NEXT) return;
        if (--g_active.wait > 0) return;
        if (g_active.remaining > 0) {
            PostWheelNotch(g_active.wheelSign * WHEEL_DELTA);
            --g_active.remaining;
            g_active.wait = 1;
            return;
        }
        FinishActive(true, "");
        return;
    case e2e::CmdKind::Key:
        if (--g_active.wait > 0) return;
        ReleaseKey(cmd.vk, true);
        FinishActive(true, "");
        return;
    case e2e::CmdKind::Chord:
        switch (g_active.phase) {
        case PHASE_CHORD_MOD:
            if (--g_active.wait > 0) return;
            PressKey(cmd.vk, true);
            g_active.wait = 2;
            g_active.phase = PHASE_CHORD_KEY;
            return;
        case PHASE_CHORD_KEY:
            if (--g_active.wait > 0) return;
            ReleaseKey(cmd.vk, true);
            g_active.wait = 1;
            g_active.phase = PHASE_CHORD_RELKEY;
            return;
        case PHASE_CHORD_RELKEY:
            if (--g_active.wait > 0) return;
            ReleaseKey(cmd.modVk, !IsAltModifierVk(cmd.modVk));
            g_active.wait = 1;
            g_active.phase = PHASE_CHORD_RELMOD;
            return;
        case PHASE_CHORD_RELMOD:
            if (--g_active.wait > 0) return;
            FinishActive(true, "");
            return;
        default:
            return;
        }
    case e2e::CmdKind::ModClick:
        switch (g_active.phase) {
        case PHASE_TIMED_MOD:
            if (--g_active.wait > 0) return;
            MoveCursorTo(g_active.targetX, g_active.targetY);
            PressMouseButton(cmd.button, g_active.targetX, g_active.targetY);
            g_active.wait = 2;
            g_active.phase = PHASE_TIMED_BUTTON;
            return;
        case PHASE_TIMED_BUTTON:
            if (--g_active.wait > 0) return;
            ReleaseMouseButton(cmd.button, g_active.targetX, g_active.targetY);
            g_active.wait = 1;
            g_active.phase = PHASE_TIMED_BUTTON_UP;
            return;
        case PHASE_TIMED_BUTTON_UP:
            if (--g_active.wait > 0) return;
            ReleaseKey(cmd.modVk, !IsAltModifierVk(cmd.modVk));
            g_active.wait = 1;
            g_active.phase = PHASE_TIMED_MOD_UP;
            return;
        case PHASE_TIMED_MOD_UP:
            if (--g_active.wait > 0) return;
            FinishActive(true, "");
            return;
        default:
            return;
        }
    case e2e::CmdKind::WaitFrames:
        if (g_active.remaining > 0) --g_active.remaining;
        if (g_active.remaining <= 0) FinishActive(true, "");
        return;
    case e2e::CmdKind::Shot: {
        ++g_active.remaining;
        bool done = false;
        bool timedOut = false;
        bool shotOk = false;
        int widthPx = 0;
        int heightPx = 0;
        double meanLuma = 0.0;
        size_t bytes = 0;
        std::string shotError;
        {
            std::lock_guard<std::mutex> lock(g_shotMutex);
            done = g_shotReq.done;
            if (done) {
                shotOk = g_shotReq.ok;
                widthPx = g_shotReq.width;
                heightPx = g_shotReq.height;
                meanLuma = g_shotReq.meanLuma;
                bytes = g_shotReq.bytes;
                shotError = g_shotReq.error;
            } else if (g_active.remaining > kShotTimeoutFrames) {
                g_shotReq.pending = false;
                g_shotReq.done = true;
                g_shotReq.ok = false;
                g_shotReq.error = "timeout";
                done = true;
                timedOut = true;
                shotOk = false;
                shotError = "timeout";
            }
        }
        if (!done) return;
        if (timedOut) {
            FinishActive(false, "timed out waiting for SwapBuffers capture");
            return;
        }
        g_active.shotOk = shotOk;
        g_active.shotWidth = widthPx;
        g_active.shotHeight = heightPx;
        g_active.shotMeanLuma = meanLuma;
        g_active.shotBytes = bytes;
        g_active.shotError = shotError;
        FinishActive(shotOk, shotOk ? std::string() : (shotError.empty() ? std::string("screenshot failed") : shotError));
        return;
    }
    default:
        return;
    }
}

bool ParseCmdFileName(const std::wstring& name, std::wstring& seqOut, uint64_t& seqNum)
{
    if (name.size() < 9) return false;
    const auto lower = [](wchar_t c) -> wchar_t {
        return (c >= L'A' && c <= L'Z') ? static_cast<wchar_t>(c - L'A' + L'a') : c;
    };
    const size_t suffix = name.size() - 4;
    if (lower(name[0]) != L'c' || lower(name[1]) != L'm' || lower(name[2]) != L'd' || name[3] != L'_') return false;
    if (name[suffix] != L'.' || lower(name[suffix + 1]) != L't' || lower(name[suffix + 2]) != L'x' ||
        lower(name[suffix + 3]) != L't') {
        return false;
    }
    const size_t digitCount = suffix - 4;
    if (digitCount == 0) return false;
    uint64_t value = 0;
    for (size_t i = 0; i < digitCount; ++i) {
        const wchar_t c = name[4 + i];
        if (c < L'0' || c > L'9') return false;
        const uint64_t digit = static_cast<uint64_t>(c - L'0');
        if (value > (std::numeric_limits<uint64_t>::max() - digit) / 10u) return false;
        value = value * 10u + digit;
    }
    seqOut = name.substr(4, digitCount);
    seqNum = value;
    return true;
}

struct PendingCommandFile {
    bool found = false;
    std::wstring seqRaw;
    std::wstring fullPath;
    uint64_t seqNum = 0;
};

bool FindNextPendingCommand(PendingCommandFile& out)
{
    out = PendingCommandFile{};
    if (g_configDir.empty()) return false;
    WIN32_FIND_DATAW data{};
    HANDLE find = FindFirstFileW((g_configDir + L"cmd_*.txt").c_str(), &data);
    if (find == INVALID_HANDLE_VALUE) return false;
    do {
        if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) continue;
        const std::wstring name(data.cFileName);
        std::wstring seq;
        uint64_t number = 0;
        if (!ParseCmdFileName(name, seq, number)) continue;
        const std::wstring full = g_configDir + name;
        if (IsPendingDelete(full)) continue;
        if (!out.found || number < out.seqNum) {
            out.found = true;
            out.seqRaw = seq;
            out.fullPath = full;
            out.seqNum = number;
        }
    } while (FindNextFileW(find, &data));
    FindClose(find);
    return out.found;
}

void AckInvalidCommand(const PendingCommandFile& file, const std::string& error)
{
    const std::string json = BuildAckJson(file.seqNum, g_frameCount, "invalid", false, error, "");
    if (!WriteAckText(file.seqRaw, json) && g_api != nullptr) {
        g_api->Log("TPS E2E: failed to write invalid-command ack for seq %llu",
                   static_cast<unsigned long long>(file.seqNum));
    }
    DeleteConsumedCommand(file.fullPath);
}

void PollNextCommand()
{
    PendingCommandFile file;
    if (!FindNextPendingCommand(file)) return;
    std::string text;
    if (!ReadTextFile(file.fullPath, text)) return;
    e2e::ParsedCommand parsed;
    std::string parseError;
    if (!e2e::ParseCommandLine(text, parsed, parseError)) {
        AckInvalidCommand(file, parseError);
        return;
    }
    if (parsed.kind == e2e::CmdKind::Invalid) {
        AckInvalidCommand(file, "empty command");
        return;
    }
    g_active = ActiveCommand{};
    g_active.active = true;
    g_active.cmd = parsed;
    g_active.seqRaw = file.seqRaw;
    g_active.seqNum = file.seqNum;
    g_active.cmdPath = file.fullPath;
    g_active.startFrame = g_frameCount;
    BeginActive();
}

void ProcessChannel()
{
    if (g_configDir.empty()) return;
    RetryPendingDeletes();
    if (g_active.active) {
        TickActive();
    } else {
        PollNextCommand();
    }
}

// ---------------------------------------------------------------------------
// Loader event and lifecycle
// ---------------------------------------------------------------------------

void OnFrame(const DK2ML_Event*, void*)
{
    if (g_api == nullptr || g_shuttingDown.load(std::memory_order_acquire)) return;
    ++g_frameCount;
    EnsurePatched();
    EnsureGameWindowCloaked();
    UpdateReadyIfNeeded(nullptr);
    if (g_quitRequested) return;
    ProcessChannel();
}

void ResetSessionState()
{
    g_shuttingDown.store(false, std::memory_order_release);
    g_shutdownDone = false;
    g_quitRequested = false;
    g_loggedNoConfigDir = false;
    g_frameCount = 0;
    g_lastReadySignature.clear();

    {
        std::lock_guard<std::mutex> lock(g_virtMutex);
        g_virt.Reset();
    }
    {
        std::lock_guard<std::mutex> lock(g_shotMutex);
        g_shotReq = ShotRequest{};
    }
    {
        std::lock_guard<std::mutex> lock(g_patchMutex);
        g_patchRecords.clear();
    }
    g_origGetForegroundWindow.store(nullptr, std::memory_order_release);
    g_origGetCursorPos.store(nullptr, std::memory_order_release);
    g_origGetAsyncKeyState.store(nullptr, std::memory_order_release);
    g_origSetForegroundWindow.store(nullptr, std::memory_order_release);
    g_origSetFocus.store(nullptr, std::memory_order_release);
    g_origSetCursorPos.store(nullptr, std::memory_order_release);
    g_origClipCursor.store(nullptr, std::memory_order_release);
    g_origShowWindow.store(nullptr, std::memory_order_release);
    g_origSetWindowPos.store(nullptr, std::memory_order_release);
    g_origSwapBuffers.store(nullptr, std::memory_order_release);
    g_exePatchTried = false;
    g_exePatchCount = 0;
    g_swapBuffersPatched = false;
    g_dk2mlPatchTried = false;
    g_dk2mlPatchCount = 0;
    g_tpsPatchTried = false;
    g_tpsPatchCount = 0;
    g_tpsWasLoaded = false;

    g_gameHwnd.store(nullptr, std::memory_order_release);
    g_cloakApplied = false;
    g_exStyleSaved = false;
    g_origExStyle = 0;
    g_usingDwmCloak = false;
    g_cloakMode = "none";
    g_origRectSaved = false;
    g_origWindowRect = RECT{};
    g_dwmModule = nullptr;
    g_dwmSetAttribute = nullptr;
    g_active = ActiveCommand{};
    g_pendingDeletes.clear();
}

void ShutdownHarness()
{
    if (g_shutdownDone) return;
    g_shutdownDone = true;
    g_shuttingDown.store(true, std::memory_order_release);
    RestoreAllPatches();
    VirtReset();
    {
        std::lock_guard<std::mutex> lock(g_shotMutex);
        g_shotReq.pending = false;
        g_shotReq.done = true;
        g_shotReq.ok = false;
        g_shotReq.error = "shutdown";
    }
    g_active = ActiveCommand{};
    g_pendingDeletes.clear();
    UncloakGameWindow();
    g_gameHwnd.store(nullptr, std::memory_order_release);
    if (!g_configDir.empty()) {
        WriteReadyFile("shutdown", false);
    }
    g_lastReadySignature.clear();
    if (g_api != nullptr) {
        g_api->Log("TPS E2E Test Harness shutdown: virtual keys released, window uncloaked, IAT entries restored");
        g_api = nullptr;
    }
}

} // namespace

DK2ML_EXPORT int DK2ML_PluginInit(const DK2ML_API* api, const DK2ML_PluginInfo*)
{
    if (api == nullptr) return 1;
    g_api = api;
    g_configDir.clear();
    ResetSessionState();

    if (!dk2ml::ResolveAll(api)) {
        api->Log("TPS E2E Test Harness: optional telemetry resolution aborted");
        g_api = nullptr;
        return 1;
    }

    const wchar_t* directory = api->GetConfigDir();
    if (directory != nullptr && directory[0] != L'\0') {
        g_configDir.assign(directory);
        if (!g_configDir.empty() && g_configDir.back() != L'\\' && g_configDir.back() != L'/') {
            g_configDir.push_back(L'\\');
        }
    }
    if (g_configDir.empty()) {
        api->Log("TPS E2E Test Harness: GetConfigDir unavailable; file channel disabled");
        g_loggedNoConfigDir = true;
    } else {
        CleanChannelDir();
        g_lastReadySignature.clear();
        UpdateReadyIfNeeded("init");
    }

    EnsurePatched();
    EnsureGameWindowCloaked();
    UpdateReadyIfNeeded(nullptr);

    if (!dk2ml::On(api, DK2ML_EVENT_FRAME, OnFrame)) {
        api->Log("TPS E2E Test Harness: failed to subscribe to DK2ML_EVENT_FRAME");
        UncloakGameWindow();
        RestoreAllPatches();
        g_gameHwnd.store(nullptr, std::memory_order_release);
        g_api = nullptr;
        return 2;
    }

    api->Log("TPS E2E Test Harness v1.0.0 initialized (exePatches=%d dk2mlPatches=%d tpsPatches=%d cloak=%s)",
             g_exePatchCount, g_dk2mlPatchCount, g_tpsPatchCount, g_cloakMode.c_str());
    return 0;
}

DK2ML_EXPORT void DK2ML_PluginShutdown()
{
    ShutdownHarness();
}
