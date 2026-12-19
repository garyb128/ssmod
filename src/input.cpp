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
static void TickEdges(GamePad *pad) {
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

// Cutscene skip. The game's own skip (state machine 0x61ec70 on [0xa0aaf0]: 1 = cutscene
// running, 2 = fading out, 3 = fast-forwarding the script, 4 = fading in) only reacts to its
// action/mouse buttons and only under conditions that do not always hold, so start the
// fade-out directly when a skip key goes down.
static void CutsceneSkip(const GamePad *pad) {
    int vm = Mem<int>(0xa0a704), state = Mem<int>(0xa0aaf0), flags = Mem<int>(0xa0a708);
    static int lastVm = -1, lastState = -1, lastFlags = -1;
    if (vm != lastVm || state != lastState || flags != lastFlags)
        Log("cutscene: script %d state %d flags %X player %d mode %d/%08X", lastVm = vm, lastState = state, lastFlags = flags,
            Mem<int>(0xa1d63c) != 0, Mem<int>(0xa246dc), Mem<unsigned>(0xa2beb8));
    const uint32_t kSkipKeys = 0x80 | 0x200 | 0x400 | 0x800; // Space, Tab, mouse buttons
    if (!vm || !(pad->pressed & kSkipKeys)) return;
    Log("cutscene: skip key %X in state %d flags %X", pad->pressed, state, flags);
    if (state == 1 && !(flags & 1)) Mem<int>(0xa0aaf0) = 2;
}


static void __cdecl hBuildPad(GamePad *pad, int idx) {
    ((void(__cdecl *)(GamePad *, int))0x540830)(pad, idx);
    if (idx != 0) return;
    if (g_cfg.highFps && !Mem<int>(0x95ba5c) /* not capturing a key to rebind */) TickEdges(pad);
    if (g_cfg.skipCutscenes) CutsceneSkip(pad);
}


void InputInit() {
    RetargetCall(0x53f8f2, 0x53fba0, hPoll);
    RetargetCall(0x53f8b2, 0x540830, hBuildPad);
}
