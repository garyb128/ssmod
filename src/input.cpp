// Input fixes for high frame rates. (Gamepads are left to Steam Input.)
//
// The game builds a console-style pad state from keyboard and mouse once per rendered frame
// (builder 0x540830, after the DirectInput poll 0x53fba0).
#include "mod.h"

struct GamePad {
    float deadzone;
    int connected;
    uint32_t prev, cur, pressed, released;
    float axis[7];
    int rumble;
    uint32_t suppress;
};
static_assert(sizeof(GamePad) == 0x3c, "pad layout");

static void __cdecl hPoll() {
    ((void(__cdecl *)())0x53fba0)();
    DisplayFrame();
}

// Above 60 fps most frames carry zero ticks and tick-gated game logic skips them, so a
// "pressed" edge that lasts one rendered frame is usually missed. Report edges only on frames
// that carry a tick, measured against the state at the previous such frame; buttons tapped
// entirely between two tick frames are latched so they still register.
static void __cdecl hBuildPad(GamePad *pad, int idx) {
    ((void(__cdecl *)(GamePad *, int))0x540830)(pad, idx);
    if (idx != 0 || !g_cfg.highFps || Mem<int>(0x95ba5c) /* capturing a key to rebind */) return;

    static uint32_t prev, seen;
    seen |= pad->cur;
    if (Mem<int>(0x8bb374) == 0) { // no tick this frame
        pad->pressed = pad->released = 0;
        return;
    }
    pad->pressed = seen & ~prev;
    pad->released = prev & ~pad->cur;
    pad->prev = prev;
    prev = pad->cur;
    seen = 0;
}

void InputInit() {
    RetargetCall(0x53f8f2, 0x53fba0, hPoll);
    RetargetCall(0x53f8b2, 0x540830, hBuildPad);
}
