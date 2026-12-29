#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace tps::e2e {

enum class CmdKind {
    Invalid,
    Ping,
    State,
    Move,
    Click,
    Drag,
    Wheel,
    Key,
    Chord,
    ModClick,
    WaitFrames,
    Shot,
    Quit,
};

enum class MouseBtn { Left, Right, Middle };

struct ParsedCommand {
    CmdKind kind = CmdKind::Invalid;
    double x1 = 0.0;
    double y1 = 0.0;
    double x2 = 0.0;
    double y2 = 0.0;
    MouseBtn button = MouseBtn::Left;
    int steps = 12;
    int notches = 0;
    int vk = 0;
    int modVk = 0;
    int frames = 1;
    std::string filename = "shot.bmp";
};

// Empty/whitespace-only lines succeed with CmdKind::Invalid; malformed commands return false.
bool ParseCommandLine(const std::string& line, ParsedCommand& out, std::string& err);

struct ClientPoint {
    int x = 0;
    int y = 0;
};

ClientPoint NormalizedToClient(double nx, double ny, int clientW, int clientH);

struct VirtualInputState {
    bool keys[256] = {};
    int cursorX = 0;
    int cursorY = 0;

    void Reset();
    void SetKey(int vk, bool down);
    bool IsKeyDown(int vk) const;
    uint32_t BuildMouseWParam() const;
};

uint32_t BuildKeyLParam(uint32_t scanCode, bool isKeyUp, bool isExtended);
bool IsExtendedVirtualKey(int vk);

size_t BmpRowStride24(int width);

bool EncodeBmp24BottomUp(int width, int height, const uint8_t* bgrPixels, size_t byteCount,
                         std::vector<uint8_t>& outFileBytes, double* outMeanLuma = nullptr);

} // namespace tps::e2e
