#include "e2e_protocol.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

namespace {

using namespace tps::e2e;

int g_checks = 0;
int g_failures = 0;

void Check(bool condition, const std::string& what)
{
    ++g_checks;
    if (!condition) {
        ++g_failures;
        std::fprintf(stderr, "[FAIL] %s\n", what.c_str());
    }
}

void CheckNear(double actual, double expected, double epsilon, const std::string& what)
{
    const bool ok = std::isfinite(actual) && std::fabs(actual - expected) <= epsilon;
    ++g_checks;
    if (!ok) {
        ++g_failures;
        std::fprintf(stderr, "[FAIL] %s (actual=%.12f expected=%.12f)\n", what.c_str(), actual, expected);
    }
}

bool Rejected(const std::string& line, const std::string& expectedFragment = {})
{
    ParsedCommand cmd;
    std::string err;
    const bool parsed = ParseCommandLine(line, cmd, err);
    const bool hasFragment = expectedFragment.empty() || err.find(expectedFragment) != std::string::npos;
    return !parsed && cmd.kind == CmdKind::Invalid && !err.empty() && hasFragment;
}

void TestTrivialCommands()
{
    ParsedCommand cmd;
    std::string err = "stale";

    Check(ParseCommandLine("ping", cmd, err), "parse ping");
    Check(cmd.kind == CmdKind::Ping && err.empty(), "ping kind and cleared error");

    Check(ParseCommandLine("  PiNg \t\r\n", cmd, err), "parse ping case-insensitive with surrounding whitespace");
    Check(cmd.kind == CmdKind::Ping, "ping kind after trimming");

    Check(ParseCommandLine("STATE\n", cmd, err), "parse state case-insensitive");
    Check(cmd.kind == CmdKind::State, "state kind");

    Check(ParseCommandLine("\tquit\r\n", cmd, err), "parse quit with tabs");
    Check(cmd.kind == CmdKind::Quit && err.empty(), "quit kind");

    err = "stale";
    Check(ParseCommandLine("  \t\r\n ", cmd, err), "empty line is ignored without error");
    Check(cmd.kind == CmdKind::Invalid && err.empty(), "empty line yields Invalid kind");

    err = "old error";
    Check(ParseCommandLine("ping", cmd, err) && err.empty(), "success clears previous error");
    Check(Rejected("ping extra", "takes no arguments"), "ping rejects extra tokens");
    Check(Rejected("state 1"), "state rejects extra tokens");
    Check(Rejected("quit now"), "quit rejects extra tokens");
    Check(Rejected("teleport 0.5 0.5", "unknown command"), "unknown verb rejected with clear error");
    Check(Rejected("move_click 0.5 0.5"), "unknown glued verb rejected");
}

void TestMoveClickWheel()
{
    ParsedCommand cmd;
    std::string err;

    Check(ParseCommandLine("move 0.25 0.75", cmd, err), "parse move");
    Check(cmd.kind == CmdKind::Move && cmd.x1 == 0.25 && cmd.y1 == 0.75, "move coordinates");
    Check(ParseCommandLine("MOVE -2 5", cmd, err) && cmd.x1 == 0.0 && cmd.y1 == 1.0, "move clamps out-of-range coords");
    Check(ParseCommandLine("move 1e-1 .5", cmd, err) && std::fabs(cmd.x1 - 0.1) < 1e-12 && cmd.y1 == 0.5,
          "move accepts exponent and leading-dot decimals");
    Check(Rejected("move 0.5", "usage: move"), "move missing coordinate rejected");
    Check(Rejected("move nan 0.5", "invalid number"), "move rejects NaN");
    Check(Rejected("move 0.5 inf", "invalid number"), "move rejects infinity");
    Check(Rejected("move 0.5 -inf", "invalid number"), "move rejects negative infinity");
    Check(Rejected("move abc 0.5", "invalid number"), "move rejects non-numeric token");
    Check(Rejected("move 0.5 0.5 0.5", "usage: move"), "move rejects extra coordinate");

    Check(ParseCommandLine("click 0.1 0.2", cmd, err), "parse click default button");
    Check(cmd.kind == CmdKind::Click && cmd.button == MouseBtn::Left && cmd.x1 == 0.1 && cmd.y1 == 0.2,
          "click defaults to left");
    Check(ParseCommandLine("click 1.5 -0.2 RIGHT", cmd, err), "parse click right uppercase clamped");
    Check(cmd.kind == CmdKind::Click && cmd.button == MouseBtn::Right && cmd.x1 == 1.0 && cmd.y1 == 0.0,
          "click right button + clamp");
    Check(ParseCommandLine("click 0.5 0.5 middle", cmd, err) && cmd.button == MouseBtn::Middle,
          "click middle button");
    Check(Rejected("click 0.5 0.5 double", "invalid button"), "click rejects unknown button");
    Check(Rejected("click 0.5", "usage: click"), "click missing coordinate rejected");
    Check(Rejected("click 0.5 0.5 left extra", "usage: click"), "click extra token rejected");
    Check(Rejected("click nope 0.5", "invalid number"), "click rejects non-numeric coordinate");

    Check(ParseCommandLine("wheel 0.4 0.6 3", cmd, err), "parse wheel positive");
    Check(cmd.kind == CmdKind::Wheel && cmd.x1 == 0.4 && cmd.y1 == 0.6 && cmd.notches == 3, "wheel positive fields");
    Check(ParseCommandLine("wheel 0.5 0.5 -7", cmd, err) && cmd.notches == -7, "wheel negative notches");
    Check(ParseCommandLine("wheel 0.5 0.5 +12", cmd, err) && cmd.notches == 12, "wheel explicit plus sign");
    Check(ParseCommandLine("wheel 0.5 0.5 0", cmd, err) && cmd.notches == 0, "wheel zero notches");
    Check(ParseCommandLine("wheel 0.5 0.5 99999", cmd, err) && cmd.notches == 100, "wheel clamps high notches to 100");
    Check(ParseCommandLine("wheel 0.5 0.5 -99999", cmd, err) && cmd.notches == -100,
          "wheel clamps low notches to -100");
    Check(Rejected("wheel 0.5 0.5 1.5", "invalid integer"), "wheel rejects fractional notches");
    Check(Rejected("wheel 0.5 0.5 many", "invalid integer"), "wheel rejects non-numeric notches");
    Check(Rejected("wheel 0.5 0.5", "usage: wheel"), "wheel missing notches rejected");
}

void TestDrag()
{
    ParsedCommand cmd;
    std::string err;

    Check(ParseCommandLine("drag 0.1 0.2 0.8 0.9", cmd, err), "parse drag defaults");
    Check(cmd.kind == CmdKind::Drag && cmd.x1 == 0.1 && cmd.y1 == 0.2 && cmd.x2 == 0.8 && cmd.y2 == 0.9,
          "drag endpoints");
    Check(cmd.steps == 12 && cmd.button == MouseBtn::Left, "drag defaults steps=12 left");

    Check(ParseCommandLine("drag 0 0 1 1 30", cmd, err) && cmd.steps == 30 && cmd.button == MouseBtn::Left,
          "drag explicit steps only");
    Check(ParseCommandLine("drag 0 0 1 1 24 right", cmd, err) && cmd.steps == 24 && cmd.button == MouseBtn::Right,
          "drag explicit steps + right");
    Check(ParseCommandLine("drag 0 0 1 1 right", cmd, err) && cmd.steps == 12 && cmd.button == MouseBtn::Right,
          "drag button only keeps default steps");
    Check(ParseCommandLine("drag 0 0 1 1 0", cmd, err) && cmd.steps == 1, "drag clamps steps 0 to 1");
    Check(ParseCommandLine("drag 0 0 1 1 -7", cmd, err) && cmd.steps == 1, "drag clamps negative steps to 1");
    Check(ParseCommandLine("drag 0 0 1 1 500", cmd, err) && cmd.steps == 120, "drag clamps high steps to 120");
    Check(ParseCommandLine("drag 0 0 1 1 500 RIGHT", cmd, err) && cmd.steps == 120 && cmd.button == MouseBtn::Right,
          "drag clamps high steps with uppercase right");

    Check(Rejected("drag 0.1 0.2 0.3", "usage: drag"), "drag missing endpoint rejected");
    Check(Rejected("drag 0.1 nan 0.3 0.4", "invalid number"), "drag rejects non-finite endpoint");
    Check(Rejected("drag 0 0 1 1 middle"), "drag rejects middle button");
    Check(Rejected("drag 0 0 1 1 30 middle"), "drag rejects steps + middle button");
    Check(Rejected("drag 0 0 1 1 abc", "invalid optional argument"), "drag rejects non-numeric steps");
    Check(Rejected("drag 0 0 1 1 right 30", "invalid optional argument"), "drag rejects steps after button");
    Check(Rejected("drag 0 0 1 1 30 right extra", "usage: drag"), "drag rejects extra trailing token");
}

void TestKeysAndChords()
{
    ParsedCommand cmd;
    std::string err;

    Check(ParseCommandLine("key 65", cmd, err), "parse decimal key");
    Check(cmd.kind == CmdKind::Key && cmd.vk == 65, "key decimal 65");
    Check(ParseCommandLine("key 0x41", cmd, err) && cmd.vk == 65, "key hex 0x41");
    Check(ParseCommandLine("KEY 0X1b", cmd, err) && cmd.vk == 27, "key uppercase 0X hex");
    Check(ParseCommandLine("key 1", cmd, err) && cmd.vk == 1, "key minimum VK 1");
    Check(ParseCommandLine("key 254", cmd, err) && cmd.vk == 254, "key maximum VK 254");
    Check(ParseCommandLine("key 0xFE", cmd, err) && cmd.vk == 254, "key max hex FE");
    Check(Rejected("key 0"), "key rejects VK 0");
    Check(Rejected("key 255"), "key rejects VK 255");
    Check(Rejected("key 0xFF"), "key rejects hex VK 255");
    Check(Rejected("key 0x100"), "key rejects hex VK 256");
    Check(Rejected("key -1"), "key rejects negative VK");
    Check(Rejected("key 0x"), "key rejects bare hex prefix");
    Check(Rejected("key abc"), "key rejects non-numeric VK");
    Check(Rejected("key 3.5"), "key rejects fractional VK");
    Check(Rejected("key", "usage: key"), "key rejects missing VK");
    Check(Rejected("key 65 66", "usage: key"), "key rejects extra VK");
    Check(Rejected("key 999999999999999999999"), "key rejects overflowing VK");

    Check(ParseCommandLine("chord 0x11 0x47", cmd, err), "parse chord hex");
    Check(cmd.kind == CmdKind::Chord && cmd.modVk == 0x11 && cmd.vk == 0x47, "chord hex fields");
    Check(ParseCommandLine("chord 18 90", cmd, err) && cmd.modVk == 18 && cmd.vk == 90, "chord decimal fields");
    Check(ParseCommandLine("CHORD 0xA2 0x5A", cmd, err) && cmd.modVk == 0xA2 && cmd.vk == 0x5A, "chord uppercase");
    Check(Rejected("chord 0 0x41"), "chord rejects out-of-range mod_vk");
    Check(Rejected("chord 0x11 255"), "chord rejects out-of-range key_vk");
    Check(Rejected("chord 0x11"), "chord rejects missing key_vk");
    Check(Rejected("chord 0x11 0x41 extra"), "chord rejects extra token");
    Check(Rejected("chord zz 0x41"), "chord rejects invalid mod_vk");

    Check(ParseCommandLine("mod_click 0x12 0.3 0.4", cmd, err), "parse mod_click default");
    Check(cmd.kind == CmdKind::ModClick && cmd.modVk == 0x12 && cmd.x1 == 0.3 && cmd.y1 == 0.4 &&
              cmd.button == MouseBtn::Left,
          "mod_click fields");
    Check(ParseCommandLine("mod_click 0xA2 1.2 -0.1 right", cmd, err), "parse mod_click right clamped");
    Check(cmd.modVk == 0xA2 && cmd.x1 == 1.0 && cmd.y1 == 0.0 && cmd.button == MouseBtn::Right,
          "mod_click right clamped fields");
    Check(Rejected("mod_click 0x11 0.5 0.5 middle", "invalid button"), "mod_click rejects middle button");
    Check(Rejected("mod_click 0 0.5 0.5"), "mod_click rejects VK 0");
    Check(Rejected("mod_click 0x11 0.5", "usage: mod_click"), "mod_click rejects missing coord");
    Check(Rejected("mod_click 0x11 0.5 nan"), "mod_click rejects non-finite coord");
    Check(Rejected("mod_click 0x11 0.5 0.5 left extra", "usage: mod_click"), "mod_click rejects extra token");
}

void TestWaitAndShot()
{
    ParsedCommand cmd;
    std::string err;

    Check(ParseCommandLine("wait_frames 5", cmd, err), "parse wait_frames");
    Check(cmd.kind == CmdKind::WaitFrames && cmd.frames == 5, "wait_frames count");
    Check(ParseCommandLine("WAIT_FRAMES 0", cmd, err) && cmd.frames == 1, "wait_frames clamps 0 to 1");
    Check(ParseCommandLine("wait_frames -9", cmd, err) && cmd.frames == 1, "wait_frames clamps negative to 1");
    Check(ParseCommandLine("wait_frames 9999", cmd, err) && cmd.frames == 600, "wait_frames clamps high to 600");
    Check(ParseCommandLine("wait_frames 600", cmd, err) && cmd.frames == 600, "wait_frames accepts 600");
    Check(Rejected("wait_frames 1.5", "invalid integer"), "wait_frames rejects fractional count");
    Check(Rejected("wait_frames abc", "invalid integer"), "wait_frames rejects non-numeric count");
    Check(Rejected("wait_frames"), "wait_frames rejects missing count");

    Check(ParseCommandLine("shot frame_01.bmp", cmd, err), "parse shot");
    Check(cmd.kind == CmdKind::Shot && cmd.filename == "frame_01.bmp", "shot filename");
    Check(ParseCommandLine("SHOT My-shot_2.BMP", cmd, err) && cmd.filename == "My-shot_2.BMP",
          "shot preserves allowed basename characters and case");
    Check(ParseCommandLine("move 0.5 0.5", cmd, err) && cmd.filename == "shot.bmp", "non-shot default filename");

    Check(Rejected("shot", "missing filename"), "shot rejects missing filename");
    Check(Rejected("shot ../evil.bmp", "unsafe filename"), "shot rejects ../evil.bmp");
    Check(Rejected("shot a/b.bmp", "unsafe filename"), "shot rejects forward slash path");
    Check(Rejected("shot C:\\x.bmp", "unsafe filename"), "shot rejects drive-letter backslash path");
    Check(Rejected("shot ..\\evil.bmp", "unsafe filename"), "shot rejects backslash traversal");
    Check(Rejected("shot a..b.bmp", "unsafe filename"), "shot rejects embedded double dot");
    Check(Rejected("shot C:x.bmp", "unsafe filename"), "shot rejects colon");
    Check(Rejected("shot bad name.bmp", "unexpected extra"), "shot rejects whitespace and extra tokens");
    Check(Rejected("shot bad!.bmp", "unsafe filename"), "shot rejects disallowed punctuation");
    Check(Rejected("shot .", "unsafe filename"), "shot rejects single dot");
    Check(Rejected("shot trailing.", "unsafe filename"), "shot rejects trailing dot");
    Check(Rejected("shot CON.bmp", "unsafe filename"), "shot rejects reserved device basename");
    Check(Rejected("shot ready.json", "unsafe filename"), "shot rejects non-.bmp control filename");
    Check(Rejected("shot frame.png", "unsafe filename"), "shot rejects non-.bmp image extension");
    Check(Rejected("shot .bmp", "unsafe filename"), "shot rejects empty basename before .bmp");
    Check(Rejected("shot " + std::string(130, 'a') + ".bmp", "unsafe filename"), "shot rejects overlong basename");
    Check(Rejected("shot a.bmp b.bmp", "unexpected extra"), "shot rejects extra filename");

    ParsedCommand failed;
    std::string failedErr;
    Check(!ParseCommandLine("shot ../evil.bmp", failed, failedErr), "failed shot parse returns false");
    Check(failed.filename == "shot.bmp" && failed.kind == CmdKind::Invalid,
          "failed shot parse leaves default filename and Invalid kind");
}

void TestNormalizedToClient()
{
    ClientPoint p = NormalizedToClient(0.0, 0.0, 1280, 720);
    Check(p.x == 0 && p.y == 0, "normalized origin maps to (0,0)");
    p = NormalizedToClient(1.0, 1.0, 1280, 720);
    Check(p.x == 1279 && p.y == 719, "normalized max maps to width-1/height-1");
    p = NormalizedToClient(0.5, 0.5, 1280, 720);
    Check(p.x == 640 && p.y == 360, "normalized half uses llround away from zero on .5");
    p = NormalizedToClient(0.25, 0.75, 1920, 1080);
    Check(p.x == 480 && p.y == 809, "normalized quarter/three-quarter rounding");
    p = NormalizedToClient(0.333, 0.667, 2, 2);
    Check(p.x == 0 && p.y == 1, "two-pixel dimension rounds to 0 or 1");

    p = NormalizedToClient(-0.25, 1.25, 800, 600);
    Check(p.x == 0 && p.y == 599, "normalized clamps below 0 and above 1");
    p = NormalizedToClient(2.0, -3.0, 800, 600);
    Check(p.x == 799 && p.y == 0, "normalized clamps large out-of-range values");
    p = NormalizedToClient(0.5, 0.5, 1, 1);
    Check(p.x == 0 && p.y == 0, "one-pixel client maps to zero");
    p = NormalizedToClient(0.5, 0.5, 2, 3);
    Check(p.x == 1 && p.y == 1, "two/three-pixel dimensions use w-1/h-1");
    p = NormalizedToClient(0.5, 0.5, 0, 0);
    Check(p.x == 0 && p.y == 0, "zero client size maps to zero");
    p = NormalizedToClient(0.99, 0.01, -50, -10);
    Check(p.x == 0 && p.y == 0, "negative client size maps to zero");

    const double nanValue = std::nan("");
    const double infValue = std::numeric_limits<double>::infinity();
    p = NormalizedToClient(nanValue, infValue, 10, 10);
    Check(p.x == 0 && p.y == 9, "non-finite inputs clamp safely");
    p = NormalizedToClient(-infValue, nanValue, 10, 10);
    Check(p.x == 0 && p.y == 0, "negative infinity and NaN clamp to zero");
}

void TestVirtualInputState()
{
    VirtualInputState st;
    Check(st.BuildMouseWParam() == 0, "fresh virtual input has no mouse buttons");
    Check(st.cursorX == 0 && st.cursorY == 0, "fresh virtual cursor at origin");
    Check(!st.IsKeyDown(0x41) && !st.IsKeyDown(-1) && !st.IsKeyDown(256), "unknown keys are up");

    st.cursorX = 123;
    st.cursorY = 456;
    st.SetKey(0x41, true);
    st.SetKey(0x11, true);
    Check(st.IsKeyDown(0x41) && st.IsKeyDown(0x11), "SetKey marks keys down");
    st.Reset();
    Check(!st.IsKeyDown(0x41) && !st.IsKeyDown(0x11) && !st.IsKeyDown(0xA2) && !st.IsKeyDown(0xA3),
          "Reset releases regular and modifier keys");
    Check(st.cursorX == 0 && st.cursorY == 0 && st.BuildMouseWParam() == 0, "Reset clears cursor and mouse state");

    st.SetKey(-1, true);
    st.SetKey(256, true);
    st.SetKey(999, true);
    Check(!st.IsKeyDown(-1) && !st.IsKeyDown(256) && !st.IsKeyDown(255), "SetKey ignores out-of-range indices");

    // Left Ctrl.
    st.SetKey(0xA2, true);
    Check(st.IsKeyDown(0xA2) && st.IsKeyDown(0x11) && !st.IsKeyDown(0xA3), "left Ctrl implies generic Ctrl only");
    Check(st.BuildMouseWParam() == 0x0008u, "left Ctrl sets MK_CONTROL");
    // Right Ctrl, added to left Ctrl.
    st.SetKey(0xA3, true);
    Check(st.IsKeyDown(0xA2) && st.IsKeyDown(0xA3) && st.IsKeyDown(0x11), "both Ctrls down");
    st.SetKey(0xA2, false);
    Check(!st.IsKeyDown(0xA2) && st.IsKeyDown(0xA3) && st.IsKeyDown(0x11), "releasing left Ctrl keeps right Ctrl active");
    Check(st.BuildMouseWParam() == 0x0008u, "right Ctrl still sets MK_CONTROL");
    st.SetKey(0xA3, false);
    Check(!st.IsKeyDown(0xA3) && !st.IsKeyDown(0x11) && st.BuildMouseWParam() == 0, "releasing both Ctrls clears state");
    // Right Ctrl alone.
    st.SetKey(0xA3, true);
    Check(st.IsKeyDown(0xA3) && st.IsKeyDown(0x11) && !st.IsKeyDown(0xA2), "right Ctrl alone implies generic Ctrl");
    Check(st.BuildMouseWParam() == 0x0008u, "right Ctrl alone sets MK_CONTROL");
    st.SetKey(0xA3, false);
    // Generic Ctrl drives both physical sides.
    st.SetKey(0x11, true);
    Check(st.IsKeyDown(0x11) && st.IsKeyDown(0xA2) && st.IsKeyDown(0xA3), "generic Ctrl normalizes to both sides");
    Check(st.BuildMouseWParam() == 0x0008u, "generic Ctrl sets MK_CONTROL");
    st.SetKey(0x11, false);
    Check(!st.IsKeyDown(0x11) && !st.IsKeyDown(0xA2) && !st.IsKeyDown(0xA3) && st.BuildMouseWParam() == 0,
          "releasing generic Ctrl clears both sides");

    // Shift.
    st.SetKey(0xA0, true);
    Check(st.IsKeyDown(0xA0) && st.IsKeyDown(0x10) && !st.IsKeyDown(0xA1), "left Shift implies generic Shift only");
    Check(st.BuildMouseWParam() == 0x0004u, "left Shift sets MK_SHIFT");
    st.SetKey(0xA0, false);
    st.SetKey(0xA1, true);
    Check(st.IsKeyDown(0xA1) && st.IsKeyDown(0x10) && !st.IsKeyDown(0xA0), "right Shift implies generic Shift only");
    Check(st.BuildMouseWParam() == 0x0004u, "right Shift sets MK_SHIFT");
    st.SetKey(0xA1, false);
    // Direct generic flag check for right-side symmetry (without relying on SetKey expansion).
    st.keys[0x11] = true;
    Check(st.IsKeyDown(0xA2) && st.IsKeyDown(0xA3), "generic Ctrl query is symmetrical across L/R");
    st.keys[0x11] = false;
    st.keys[0x10] = true;
    Check(st.IsKeyDown(0xA0) && st.IsKeyDown(0xA1), "generic Shift query is symmetrical across L/R");
    st.keys[0x10] = false;
    st.keys[0x12] = true;
    Check(st.IsKeyDown(0xA4) && st.IsKeyDown(0xA5), "generic Alt query is symmetrical across L/R");
    st.keys[0x12] = false;
    Check(BmpRowStride24(0) == 0 && BmpRowStride24(-4) == 0, "BmpRowStride24 returns 0 for non-positive width");
    st.SetKey(0x10, true);
    Check(st.IsKeyDown(0x10) && st.IsKeyDown(0xA0) && st.IsKeyDown(0xA1), "generic Shift normalizes to both sides");
    Check(st.BuildMouseWParam() == 0x0004u, "generic Shift sets MK_SHIFT and not MK_MBUTTON");
    st.SetKey(0x10, false);
    Check(!st.IsKeyDown(0x10) && !st.IsKeyDown(0xA0) && !st.IsKeyDown(0xA1) && st.BuildMouseWParam() == 0,
          "releasing generic Shift clears both sides");

    // Alt/Menu.
    st.SetKey(0xA4, true);
    Check(st.IsKeyDown(0xA4) && st.IsKeyDown(0x12) && !st.IsKeyDown(0xA5), "left Alt implies generic Menu only");
    Check(st.BuildMouseWParam() == 0, "Alt contributes no mouse wParam bit");
    st.SetKey(0xA4, false);
    st.SetKey(0xA5, true);
    Check(st.IsKeyDown(0xA5) && st.IsKeyDown(0x12) && !st.IsKeyDown(0xA4), "right Alt implies generic Menu only");
    st.SetKey(0xA5, false);
    st.SetKey(0x12, true);
    Check(st.IsKeyDown(0x12) && st.IsKeyDown(0xA4) && st.IsKeyDown(0xA5), "generic Menu normalizes to both sides");
    st.SetKey(0x12, false);
    Check(!st.IsKeyDown(0x12) && !st.IsKeyDown(0xA4) && !st.IsKeyDown(0xA5), "releasing generic Menu clears both sides");

    // Mouse buttons and combined modifiers map to MK_* bits.
    st.Reset();
    st.SetKey(0x10, true);
    Check(st.BuildMouseWParam() == 0x0004u, "MK_SHIFT alone does not set MK_MBUTTON");
    st.Reset();
    st.SetKey(0x11, true);
    Check(st.BuildMouseWParam() == 0x0008u, "MK_CONTROL alone does not set MK_SHIFT");
    st.Reset();
    st.SetKey(0x01, true);
    Check(st.BuildMouseWParam() == 0x0001u, "left mouse button sets MK_LBUTTON");
    st.SetKey(0x02, true);
    Check(st.BuildMouseWParam() == 0x0003u, "right button adds MK_RBUTTON");
    st.SetKey(0x04, true);
    Check(st.BuildMouseWParam() == 0x0013u, "middle button adds MK_MBUTTON");
    Check(st.IsKeyDown(0x04) && !st.IsKeyDown(0x10), "middle button does not alias Shift");
    st.SetKey(0xA0, true);
    st.SetKey(0xA2, true);
    Check(st.BuildMouseWParam() == 0x001Fu, "all mouse buttons + Shift + Ctrl set every MK_* bit");
    st.Reset();
    Check(st.BuildMouseWParam() == 0, "Reset clears combined mouse and modifier state");
}

void TestKeyLParamAndExtendedKeys()
{
    Check(BuildKeyLParam(0x1E, false, false) == 0x001E0001u, "BuildKeyLParam key-down scan code");
    Check(BuildKeyLParam(0x1E, true, false) == 0xC01E0001u, "BuildKeyLParam key-up sets bits 30 and 31");
    Check(BuildKeyLParam(0x1C, false, true) == 0x011C0001u, "BuildKeyLParam extended sets bit 24");
    Check(BuildKeyLParam(0x1C, true, true) == 0xC11C0001u, "BuildKeyLParam extended key-up sets bits 24/30/31");
    Check(BuildKeyLParam(0x123, false, false) == 0x00230001u, "BuildKeyLParam masks scan code to 8 bits");
    Check(BuildKeyLParam(0, false, false) == 0x00000001u, "BuildKeyLParam zero scan code keeps repeat count");

    Check(IsExtendedVirtualKey(0xA5), "VK_RMENU is extended");
    Check(IsExtendedVirtualKey(0xA3), "VK_RCONTROL is extended");
    Check(IsExtendedVirtualKey(0x2D), "VK_INSERT is extended");
    Check(IsExtendedVirtualKey(0x2E), "VK_DELETE is extended");
    Check(IsExtendedVirtualKey(0x24), "VK_HOME is extended");
    Check(IsExtendedVirtualKey(0x23), "VK_END is extended");
    Check(IsExtendedVirtualKey(0x21), "VK_PRIOR is extended");
    Check(IsExtendedVirtualKey(0x22), "VK_NEXT is extended");
    for (int vk = 0x25; vk <= 0x28; ++vk) {
        Check(IsExtendedVirtualKey(vk), "arrow virtual key is extended: " + std::to_string(vk));
    }
    Check(IsExtendedVirtualKey(0x6F), "VK_DIVIDE is extended");

    Check(!IsExtendedVirtualKey(0x41), "letter A is not extended");
    Check(!IsExtendedVirtualKey(0x20), "space is not extended");
    Check(!IsExtendedVirtualKey(0x0D), "enter is not extended");
    Check(!IsExtendedVirtualKey(0x10), "generic Shift is not extended");
    Check(!IsExtendedVirtualKey(0x11), "generic Ctrl is not extended");
    Check(!IsExtendedVirtualKey(0x12), "generic Alt is not extended");
    Check(!IsExtendedVirtualKey(0xA0), "left Shift is not extended");
    Check(!IsExtendedVirtualKey(0xA2), "left Ctrl is not extended");
    Check(!IsExtendedVirtualKey(0xA4), "left Alt is not extended");
    Check(!IsExtendedVirtualKey(0x6E), "VK_DECIMAL is not in the extended list");
    Check(!IsExtendedVirtualKey(0x70), "F1 is not extended");
    Check(!IsExtendedVirtualKey(-1), "negative virtual key is not extended");
}

void TestBmpStride()
{
    Check(BmpRowStride24(1) == 4, "BMP stride width 1 padded to 4");
    Check(BmpRowStride24(2) == 8, "BMP stride width 2 padded to 8");
    Check(BmpRowStride24(3) == 12, "BMP stride width 3 padded to 12");
    Check(BmpRowStride24(4) == 12, "BMP stride width 4 already aligned to 12");
    Check(BmpRowStride24(5) == 16, "BMP stride width 5 padded to 16");
    Check(BmpRowStride24(6) == 20, "BMP stride width 6 padded to 20");
    Check(BmpRowStride24(7) == 24, "BMP stride width 7 padded to 24");
    Check(BmpRowStride24(1279) == 3840, "BMP stride width 1279 padded to 3840");
    Check(BmpRowStride24(1280) == 3840, "BMP stride width 1280 is 3840");
    Check(BmpRowStride24(1281) == 3844, "BMP stride width 1281 padded to 3844");
    Check(BmpRowStride24(1920) == 5760, "BMP stride width 1920 is 5760");
    for (int width = 1; width <= 130; ++width) {
        const size_t stride = BmpRowStride24(width);
        if (stride < static_cast<size_t>(width) * 3u || (stride % 4u) != 0 || stride - static_cast<size_t>(width) * 3u > 3u) {
            Check(false, "BMP stride invariant for width " + std::to_string(width));
            return;
        }
    }
    Check(true, "BMP stride is 4-byte aligned with 0..3 padding for widths 1..130");
}

uint16_t ReadU16(const std::vector<uint8_t>& bytes, size_t offset)
{
    return static_cast<uint16_t>(bytes[offset] | (static_cast<uint16_t>(bytes[offset + 1]) << 8));
}

uint32_t ReadU32(const std::vector<uint8_t>& bytes, size_t offset)
{
    return static_cast<uint32_t>(bytes[offset]) | (static_cast<uint32_t>(bytes[offset + 1]) << 8) |
           (static_cast<uint32_t>(bytes[offset + 2]) << 16) | (static_cast<uint32_t>(bytes[offset + 3]) << 24);
}

void TestBmpEncodeHeaderAndPixels()
{
    const int width = 3;
    const int height = 2;
    const size_t stride = BmpRowStride24(width);
    Check(stride == 12, "3px row stride is 12");

    std::vector<uint8_t> raw(stride * static_cast<size_t>(height), 0xFFu);
    uint8_t* row0 = raw.data();
    uint8_t* row1 = raw.data() + stride;
    for (int i = 0; i < 9; ++i) {
        row0[i] = static_cast<uint8_t>(1 + i);   // bottom row: BGR (1,2,3) (4,5,6) (7,8,9)
        row1[i] = static_cast<uint8_t>(10 + i);  // top row: BGR (10,11,12) ... (16,17,18)
    }

    std::vector<uint8_t> bmp;
    double meanLuma = -1.0;
    Check(EncodeBmp24BottomUp(width, height, raw.data(), raw.size(), bmp, &meanLuma), "encode 3x2 BMP");
    Check(bmp.size() == 54u + 24u, "3x2 BMP total size is 78 bytes");
    if (bmp.size() == 78u) {
        Check(bmp[0] == 'B' && bmp[1] == 'M', "BMP magic is BM");
        Check(ReadU32(bmp, 2) == 78u, "bfSize includes headers and padded pixels");
        Check(ReadU16(bmp, 6) == 0 && ReadU16(bmp, 8) == 0, "bfReserved1/2 are zero");
        Check(ReadU32(bmp, 10) == 54u, "bfOffBits is 54");
        Check(ReadU32(bmp, 14) == 40u, "biSize is 40");
        Check(ReadU32(bmp, 18) == 3u, "biWidth is 3");
        Check(ReadU32(bmp, 22) == 2u, "biHeight is positive 2 for bottom-up BMP");
        Check(ReadU16(bmp, 26) == 1u, "biPlanes is 1");
        Check(ReadU16(bmp, 28) == 24u, "biBitCount is 24");
        Check(ReadU32(bmp, 30) == 0u, "biCompression is BI_RGB");
        Check(ReadU32(bmp, 34) == 24u, "biSizeImage is padded pixel bytes");
        Check(ReadU32(bmp, 38) == 0u && ReadU32(bmp, 42) == 0u, "BMP pixel resolution fields are zero");
        Check(ReadU32(bmp, 46) == 0u && ReadU32(bmp, 50) == 0u, "BMP palette fields are zero");

        const uint8_t* pixels = bmp.data() + 54;
        bool rowsOk = true;
        for (int i = 0; i < 9; ++i) rowsOk = rowsOk && pixels[i] == static_cast<uint8_t>(1 + i);
        rowsOk = rowsOk && pixels[12] == 10 && pixels[13] == 11 && pixels[14] == 12 && pixels[20] == 18;
        Check(rowsOk, "BMP stores bottom row first and keeps BGR byte order");
        Check(pixels[9] == 0 && pixels[10] == 0 && pixels[11] == 0, "first row padding zeroed");
        Check(pixels[21] == 0 && pixels[22] == 0 && pixels[23] == 0, "second row padding zeroed");
    }
    CheckNear(meanLuma, 9.685, 1e-9, "3x2 mean luma uses (0.114B+0.587G+0.299R) over real pixels only");

    // Pure blue, green and red average to 85 because the luma weights sum to one.
    std::vector<uint8_t> rgbRaw(12, 0u);
    rgbRaw[0] = 255;
    rgbRaw[4] = 255;
    rgbRaw[8] = 255;
    rgbRaw[9] = 0xAAu;
    rgbRaw[10] = 0xAAu;
    rgbRaw[11] = 0xAAu;
    std::vector<uint8_t> rgbBmp;
    double rgbLuma = 0.0;
    Check(EncodeBmp24BottomUp(3, 1, rgbRaw.data(), rgbRaw.size(), rgbBmp, &rgbLuma), "encode 3x1 primaries BMP");
    Check(rgbBmp.size() == 54u + 12u, "3x1 BMP size is 66");
    if (rgbBmp.size() == 66u) {
        const uint8_t expected[12] = {255, 0, 0, 0, 255, 0, 0, 0, 255, 0, 0, 0};
        Check(std::memcmp(rgbBmp.data() + 54, expected, sizeof(expected)) == 0,
              "BGR primaries copied in order with zero padding");
        Check(ReadU32(rgbBmp, 34) == 12u && ReadU32(rgbBmp, 2) == 66u, "3x1 header sizes use stride padding");
    }
    CheckNear(rgbLuma, 85.0, 1e-9, "mean luma of pure blue/green/red pixels is exactly 85");
    std::vector<uint8_t> rgbBmpNoLuma;
    Check(EncodeBmp24BottomUp(3, 1, rgbRaw.data(), rgbRaw.size(), rgbBmpNoLuma, nullptr),
          "encode succeeds with null outMeanLuma");
    Check(rgbBmpNoLuma == rgbBmp, "null outMeanLuma yields identical bytes");

    // 1-pixel-wide rows exercise the one-byte padding on every row.
    std::vector<uint8_t> thinRaw(12, 0);
    thinRaw[4] = 255;
    thinRaw[5] = 255;
    thinRaw[6] = 255;   // middle row white (offset 4..6)
    thinRaw[10] = 255;  // top row red: B=0,G=0,R=255 at offset 8..10
    std::vector<uint8_t> thinBmp;
    double thinLuma = 0.0;
    Check(EncodeBmp24BottomUp(1, 3, thinRaw.data(), thinRaw.size(), thinBmp, &thinLuma), "encode 1x3 BMP");
    Check(thinBmp.size() == 54u + 12u, "1x3 BMP size is 66");
    if (thinBmp.size() == 66u) {
        const uint8_t expected[12] = {0, 0, 0, 0, 255, 255, 255, 0, 0, 0, 255, 0};
        Check(std::memcmp(thinBmp.data() + 54, expected, sizeof(expected)) == 0,
              "1px rows copy BGR and zero the single padding byte");
        Check(ReadU32(thinBmp, 22) == 3u && ReadU32(thinBmp, 18) == 1u, "1x3 BMP dimensions");
    }
    CheckNear(thinLuma, (0.0 + 255.0 + 0.299 * 255.0) / 3.0, 1e-9, "1x3 mean luma ignores padding bytes");
}

void TestBmpValidation()
{
    std::vector<uint8_t> pixels(32, 0);
    std::vector<uint8_t> bmp;
    double luma = 123.0;

    Check(!EncodeBmp24BottomUp(0, 1, pixels.data(), pixels.size(), bmp, &luma), "zero width rejected");
    Check(!EncodeBmp24BottomUp(-1, 1, pixels.data(), pixels.size(), bmp, &luma), "negative width rejected");
    Check(!EncodeBmp24BottomUp(1, 0, pixels.data(), pixels.size(), bmp, &luma), "zero height rejected");
    Check(!EncodeBmp24BottomUp(1, -2, pixels.data(), pixels.size(), bmp, &luma), "negative height rejected");
    Check(!EncodeBmp24BottomUp(1, 1, nullptr, pixels.size(), bmp, &luma), "null pixel pointer rejected");
    Check(!EncodeBmp24BottomUp(1, 1, pixels.data(), 3, bmp, &luma), "underrun for width 1 rejected");
    Check(!EncodeBmp24BottomUp(3, 2, pixels.data(), 23, bmp, &luma), "underrun for 3x2 rejected");
    Check(!EncodeBmp24BottomUp(5, 2, pixels.data(), 31, bmp, &luma), "underrun for 5x2 rejected");
    Check(luma == 123.0, "failed encodes leave outMeanLuma untouched");

    Check(EncodeBmp24BottomUp(1, 1, pixels.data(), 4, bmp, &luma), "exact minimum byteCount accepted");
    Check(bmp.size() == 58u && ReadU32(bmp, 2) == 58u && ReadU32(bmp, 34) == 4u, "1x1 BMP sizes include 1 padding byte");
    Check(luma == 0.0, "black 1x1 pixel has zero mean luma");
    Check(EncodeBmp24BottomUp(5, 2, pixels.data(), 32, bmp, &luma), "exact byteCount for width 5 x2 accepted");
    Check(bmp.size() == 54u + 32u && ReadU32(bmp, 2) == 86u && ReadU32(bmp, 34) == 32u, "5x2 BMP uses stride 16");
    Check(ReadU32(bmp, 18) == 5u && ReadU32(bmp, 22) == 2u, "5x2 BMP dimensions");
}

} // namespace

int main()
{
    TestTrivialCommands();
    TestMoveClickWheel();
    TestDrag();
    TestKeysAndChords();
    TestWaitAndShot();
    TestNormalizedToClient();
    TestVirtualInputState();
    TestKeyLParamAndExtendedKeys();
    TestBmpStride();
    TestBmpEncodeHeaderAndPixels();
    TestBmpValidation();

    std::printf("[test_e2e_protocol] %d checks executed, %d failed\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
