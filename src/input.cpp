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
    g_have = g_cfg.pad && Focused() && PadPoll(g_st, g_cfg.deadzone);
    if (!g_have) return;

    // Right stick as mouse movement, with a squared response for fine aiming.
    static float carryX, carryY;
    float m = sqrtf(g_st.rx * g_st.rx + g_st.ry * g_st.ry);
    Mem<int>(0x95b648) += Counts(g_st.rx * m * g_cfg.lookX * dt, carryX);
    Mem<int>(0x95b64c) += Counts(g_st.ry * m * g_cfg.lookY * dt * (g_cfg.invertY ? -1 : 1), carryY);
}

// The game applies its own per-axis deadzone d and rescales, v -> (|v| - d) / (1 - d).
// Pre-compensate so the value the game ends up with is exactly v.
static float ThroughDeadzone(float v, float d) {
    return v == 0 ? 0 : copysignf(d + fabsf(v) * (1 - d), v);
}

static void __cdecl hBuildPad(GamePad *pad, int idx) {
    ((void(__cdecl *)(GamePad *, int))0x540830)(pad, idx);
    if (idx != 0) return;

    static int lastRumble;
    if (g_cfg.rumble && (pad->rumble || lastRumble)) PadRumble(pad->rumble / 127.0f, pad->rumble / 127.0f, 100);
    lastRumble = pad->rumble;
    if (!g_have) return;

    uint32_t bits = 0;
    for (auto &b : kButtons)
        if (g_st.buttons & (1u << b.sdl)) bits |= b.mask;
    if (g_st.lt > 0.5f) bits |= JOY_L2;
    if (g_st.rt > 0.5f) bits |= JOY_R2;
    pad->cur |= bits;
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
}
