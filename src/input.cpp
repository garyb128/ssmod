// Gamepad -> the game's virtual console pad.
//
// The game builds a per-frame pad state from keyboard and mouse (builder 0x540830) after polling
// DirectInput (0x53fba0). Buttons and the left stick are merged into that pad state; the right
// stick is fed in as mouse movement because several consumers read the mouse directly.
#include "mod.h"
#include "pad.h"
#include <SDL3/SDL_gamepad.h>
#include <cmath>

struct GamePad {
    float deadzone;
    int connected;
    uint32_t prev, cur, pressed, released;
    float axis[7]; // [1] move X (+right), [2] move Y (+forward), [3] look X, [4] look Y
    int rumble;    // 0..127, accumulated by the game each frame
    uint32_t suppress;
};
static_assert(sizeof(GamePad) == 0x3c, "pad layout");

// Game button masks (names as in secondsight.cfg).
enum : uint32_t {
    JOY_LEFT1 = 0x1, JOY_RIGHT1 = 0x2, JOY_UP1 = 0x4, JOY_DOWN1 = 0x8,       // d-pad
    JOY_LEFT2 = 0x10, JOY_RIGHT2 = 0x20, JOY_UP2 = 0x40, JOY_DOWN2 = 0x80,   // face buttons
    JOY_BACK = 0x100, JOY_START = 0x200, JOY_L2 = 0x400, JOY_R2 = 0x800,
    JOY_PRESS1 = 0x1000, JOY_PRESS2 = 0x2000, JOY_R1 = 0x4000, JOY_L1 = 0x8000,
    JOY_CURSOR_UP = 0x80000, JOY_CURSOR_DOWN = 0x100000, JOY_CURSOR_LEFT = 0x200000, JOY_CURSOR_RIGHT = 0x400000,
};

static const struct { int sdl; uint32_t mask; } kButtons[] = {
    // Menus accept on DOWN2 alone (as Space does). Do not add the Enter bit 0x40000: the menu
    // treats it as a mouse click and then selects nothing.
    {SDL_GAMEPAD_BUTTON_SOUTH, JOY_DOWN2},
    {SDL_GAMEPAD_BUTTON_EAST, JOY_RIGHT2},
    {SDL_GAMEPAD_BUTTON_WEST, JOY_LEFT2},
    {SDL_GAMEPAD_BUTTON_NORTH, JOY_UP2},
    {SDL_GAMEPAD_BUTTON_BACK, JOY_BACK},
    {SDL_GAMEPAD_BUTTON_START, JOY_START},
    {SDL_GAMEPAD_BUTTON_LEFT_STICK, JOY_PRESS1},
    {SDL_GAMEPAD_BUTTON_RIGHT_STICK, JOY_PRESS2},
    {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, JOY_L1},
    {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, JOY_R1},
    // Menus navigate with the cursor bits, gameplay uses the d-pad bits.
    {SDL_GAMEPAD_BUTTON_DPAD_UP, JOY_UP1 | JOY_CURSOR_UP},
    {SDL_GAMEPAD_BUTTON_DPAD_DOWN, JOY_DOWN1 | JOY_CURSOR_DOWN},
    {SDL_GAMEPAD_BUTTON_DPAD_LEFT, JOY_LEFT1 | JOY_CURSOR_LEFT},
    {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, JOY_RIGHT1 | JOY_CURSOR_RIGHT},
};

static PadState g_st;
static bool g_have;
static bool g_padActive; // the gamepad, not keyboard/mouse, gave the most recent input

// On-screen prompts: the game asks for the key name bound to a button mask (0x53fde0) and
// shows it in quotes. While the gamepad is the active device, name the pad button instead.
static const struct { uint32_t mask; const char *name; } kPromptNames[] = {
    {JOY_DOWN2, "'A'"}, {JOY_RIGHT2, "'B'"}, {JOY_LEFT2, "'X'"}, {JOY_UP2, "'Y'"},
    {JOY_L1, "'LB'"}, {JOY_R1, "'RB'"}, {JOY_L2, "'LT'"}, {JOY_R2, "'RT'"},
    {JOY_PRESS1, "'Left Stick'"}, {JOY_PRESS2, "'Right Stick'"}, {JOY_START, "'Start'"}, {JOY_BACK, "'Back'"},
    {JOY_UP1, "'D-Pad Up'"}, {JOY_DOWN1, "'D-Pad Down'"}, {JOY_LEFT1, "'D-Pad Left'"}, {JOY_RIGHT1, "'D-Pad Right'"},
};
static const char *(__cdecl *oPromptName)(uint32_t);
static const char *__cdecl hPromptName(uint32_t mask) {
    if (g_padActive)
        for (auto &p : kPromptNames)
            if (mask & p.mask) return p.name;
    return oPromptName(mask);
}

static bool Focused() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

static float FrameSeconds() {
    static LARGE_INTEGER freq, last;
    LARGE_INTEGER now;
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&now);
    float dt = last.QuadPart ? (float)(now.QuadPart - last.QuadPart) / (float)freq.QuadPart : 0;
    last = now;
    return dt < 0.1f ? dt : 0.1f;
}

// Whole mouse counts for this frame; the fraction is carried so slow deflections still move.
static int Counts(float perFrame, float &carry) {
    float v = perFrame + carry;
    int n = (int)v;
    carry = v - n;
    return n;
}

static void __cdecl hPoll() {
    ((void(__cdecl *)())0x53fba0)();
    DisplayFrame();

    float dt = FrameSeconds();
    if (Mem<int>(0x95b648) || Mem<int>(0x95b64c)) g_padActive = false; // real mouse moved
    g_have = g_cfg.pad && Focused() && PadPoll(g_st, g_cfg.deadzone);
    if (g_cfg.padLog) { // [Debug] PadLog=1: what SDL reports, on every button change
        static uint32_t last = ~0u;
        if (g_st.buttons != last)
            Log("pad: buttons %06X lt %.2f rt %.2f left %.2f,%.2f right %.2f,%.2f%s", last = g_st.buttons, g_st.lt, g_st.rt,
                g_st.lx, g_st.ly, g_st.rx, g_st.ry, g_have ? "" : " (ignored: no pad or game not focused)");
    }
    if (!g_have) return;

    // Right stick as mouse movement, with a squared response for fine aiming.
    static float carryX, carryY;
    float m = sqrtf(g_st.rx * g_st.rx + g_st.ry * g_st.ry);
    Mem<int>(0x95b648) += Counts(g_st.rx * m * g_cfg.lookX * dt, carryX);
    Mem<int>(0x95b64c) += Counts(g_st.ry * m * g_cfg.lookY * dt * (g_cfg.invertY ? -1 : 1), carryY);
}

static void MergeGamepad(GamePad *pad);

// The game applies its own per-axis deadzone d and rescales, v -> (|v| - d) / (1 - d).
// Pre-compensate so the value the game ends up with is exactly v.
static float ThroughDeadzone(float v, float d) {
    return v == 0 ? 0 : copysignf(d + fabsf(v) * (1 - d), v);
}

// Above 60 fps most frames carry zero ticks and tick-gated game logic skips them, so a
// "pressed" edge that lasts one rendered frame is usually missed. Report edges only on frames
// that carry a tick, measured against the state at the previous such frame; buttons tapped
// entirely between two tick frames are latched so they still register.
static void TickAlignedEdges(GamePad *pad) {
    static uint32_t prev, seen;
    seen |= pad->cur;
    if (Mem<int>(0x8bb374) == 0) { // real ticks this frame
        pad->pressed = pad->released = 0;
        return;
    }
    pad->pressed = seen & ~prev;
    pad->released = prev & ~pad->cur;
    pad->prev = prev;
    prev = pad->cur;
    seen = 0;
}

static void __cdecl hBuildPad(GamePad *pad, int idx) {
    ((void(__cdecl *)(GamePad *, int))0x540830)(pad, idx);
    if (idx != 0) return;
    MergeGamepad(pad);
    if (g_cfg.highFps && !Mem<int>(0x95ba5c)) TickAlignedEdges(pad);
    if (g_cfg.padLog) {
        static uint32_t last;
        if (pad->cur != last || pad->pressed)
            Log("game pad: cur %08X pressed %08X released %08X suppress %08X ticks %d", last = pad->cur, pad->pressed,
                pad->released, pad->suppress, Mem<int>(0x8bb374));
    }
}

static void MergeGamepad(GamePad *pad) {

    static int lastRumble;
    if (g_cfg.rumble && (pad->rumble || lastRumble)) PadRumble(pad->rumble / 127.0f, pad->rumble / 127.0f, 100);
    lastRumble = pad->rumble;
    if (pad->cur) g_padActive = false; // keyboard or mouse button
    if (!g_have && !g_cfg.fakeButtons) return;

    uint32_t bits = 0;
    for (auto &b : kButtons)
        if (g_st.buttons & (1u << b.sdl)) bits |= b.mask;
    if (g_st.lt > 0.5f) bits |= JOY_L2;
    if (g_st.rt > 0.5f) bits |= JOY_R2;
    if (g_cfg.fakeButtons && GetTickCount() % 4000 < 300) bits |= g_cfg.fakeButtons; // [Debug] test aid
    pad->cur |= bits;
    if (bits || g_st.lx || g_st.ly || g_st.rx || g_st.ry) g_padActive = true;
    if (!Mem<int>(0x95ba5c)) { // not capturing a key for rebinding
        pad->pressed = pad->cur & ~pad->prev;
        pad->released = pad->prev & ~pad->cur;
    }

    // Left stick, unless the keyboard is already pushing that axis harder.
    float x = ThroughDeadzone(g_st.lx, pad->deadzone), y = ThroughDeadzone(-g_st.ly, pad->deadzone);
    if (fabsf(x) > fabsf(pad->axis[1])) pad->axis[1] = x;
    if (fabsf(y) > fabsf(pad->axis[2])) pad->axis[2] = y;
}

void InputInit() {
    RetargetCall(0x53f8f2, 0x53fba0, hPoll);
    RetargetCall(0x53f8b2, 0x540830, hBuildPad);
    oPromptName = (decltype(oPromptName))Hook(0x53fde0, {0x8b, 0x44, 0x24, 0x04, 0x33, 0xc9}, hPromptName);
    if (!oPromptName) oPromptName = (decltype(oPromptName))0x53fde0;
}
