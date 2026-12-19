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
    static bool f8;
    bool d8 = (GetAsyncKeyState(VK_F8) & 0x8000) != 0;
    UiDumpFrame(d8 && !f8);
    f8 = d8;
    // F10: switch the gameplay frame-feedback blur (0x4d3060 via 0x4d40d0) off and on.
    static bool f10, blurOff;
    bool d10 = (GetAsyncKeyState(VK_F10) & 0x8000) != 0;
    if (d10 && !f10 && Check(0x4d40fc, {(uint8_t)(blurOff ? 0xeb : 0x7e), 0x17})) {
        blurOff = !blurOff;
        Set<uint8_t>(0x4d40fc, blurOff ? 0xeb : 0x7e);
        Log("F10: feedback blur %s, view blur strength %d", blurOff ? "off" : "on", Mem<int>(0x9403c8 + 0x10));
    }
    f10 = d10;
    static bool f9;
    bool down = (GetAsyncKeyState(VK_F9) & 0x8000) != 0;
    if (down && !f9) TimingToggle60();
    f9 = down;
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

// Cutscene skip. Two systems:
//  - Cinematics (level-opening scenes, "View Cutscenes"): a level load with flag 0x20000000
//    in [0xa2beb8] and a cutscene index in [0xa2beec] (0x2d = the front-end loop). A 5 s
//    title card counts down in float [0x9674b4], then the player object at 0xa24860 runs
//    ([0x9674b0] points to it); writing 2 to its end state (+0x20) is what the game's own
//    skip does, and the normal fade/transition follows.
//  - Script cutscenes inside a level: [0xa0a704] = owning script, skip state machine on
//    [0xa0aaf0] (1 running, 2 fading out, 3 fast-forwarding, 4 fading in).
// The game only allows either skip for scenes the profile has already seen (patched in
// SkipCutscenes, display.cpp); the writes here also cover the mouse buttons and the title card.
static void CutsceneSkip(const GamePad *pad) {
    int cine = (Mem<unsigned>(0xa2beb8) & 0x20000000) && Mem<int>(0xa2beec) != 0x2d;
    int vm = Mem<int>(0xa0a704), state = Mem<int>(0xa0aaf0);
    static int lastCine = -1, lastVm = -1;
    if (cine != lastCine || vm != lastVm)
        Log("cutscene: cinematic %d (index %d) script %d", lastCine = cine, Mem<int>(0xa2beec), lastVm = vm);

    const uint32_t kSkipKeys = 0x80 | 0x200 | 0x400 | 0x800; // Space, Tab, mouse buttons
    if (!(pad->pressed & kSkipKeys)) return;
    if (cine) {
        Log("cutscene: skip key, card %.2f playing %d end %d", Mem<float>(0x9674b4), Mem<int>(0x9674b0) != 0, Mem<int>(0xa24880));
        if (Mem<float>(0x9674b4) > 0.02f) Mem<float>(0x9674b4) = 0.02f; // stays positive: the crossing starts playback
        else if (Mem<int>(0x9674b0) && Mem<int>(0xa24880) == 0) Mem<int>(0xa24880) = 2;
    } else if (vm) {
        Log("cutscene: skip key, script state %d flags %X", state, Mem<int>(0xa0a708));
        if (state == 1 && !(Mem<int>(0xa0a708) & 1)) Mem<int>(0xa0aaf0) = 2;
    }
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
