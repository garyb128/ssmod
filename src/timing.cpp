// Steady 60 Hz game clock.
//
// The engine runs one 1/60 s tick per frame. timeTickStart (0x61c1d0) waits in TimerUpdate until
// 1/61 s has passed, then turns the measured frame time into whole ticks. The stock timer divides
// the CPU counter (seconds since the PC was started) in single-precision x87, so its step grows
// with uptime: 2 ms after 4.5 hours, 3.9 ms after 9. The wait then ends late (17.6 ms, 56.9 fps),
// and about every 16th frame runs two ticks to catch up, a double camera step 3.5 times a second.
#include "mod.h"
#include <windows.h>
#include <mmsystem.h>
#include <cmath>

struct Timer { double freq, start, now, delta; }; // further fields are the original's own

static LARGE_INTEGER g_freq, g_origin;
static double Clock() { // seconds since the mod loaded
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (double)(c.QuadPart - g_origin.QuadPart) / (double)g_freq.QuadPart;
}

static void(__cdecl *oTimerInit)(Timer *);
static void __cdecl hTimerInit(Timer *t) {
    oTimerInit(t);
    t->start = Clock();
}

// Replaces 0x4243e0. A minimum of 0 (loading screen, movies, fast-forward) is a plain
// measurement. With the frame limit, time moves in whole ticks on a fixed schedule: a frame that
// is a little late does not shift the next one, and only a full tick of delay adds a tick.
static void __cdecl hTimerUpdate(Timer *t, float minDelta) {
    const double tick = 1.0 / 60;
    double prev = t->now, now = Clock() - t->start;
    if (minDelta > 0) {
        while (now - prev < tick) {
            if (now - prev < tick - 0.002) Sleep(1);
            else YieldProcessor();
            now = Clock() - t->start;
        }
        t->delta = floor((now - prev) / tick) * tick; // exact, so the game's float sum stays whole
        t->now = prev + t->delta;
        return;
    }
    t->now = now;
    t->delta = now - prev;
}

void TimingInit() {
    QueryPerformanceFrequency(&g_freq);
    QueryPerformanceCounter(&g_origin);
    if (!Check(0x4243e0, {0x55, 0x8b, 0xec, 0x83, 0xe4, 0xf8, 0x83, 0xec, 0x28})) return; // both or neither
    oTimerInit = (decltype(oTimerInit))Hook(0x4242e0, {0x55, 0x8b, 0xec, 0x83, 0xe4, 0xf8}, hTimerInit);
    if (!oTimerInit) return;
    timeBeginPeriod(1); // 1 ms Sleep
    JumpTo(0x4243e0, {0x55, 0x8b, 0xec, 0x83, 0xe4, 0xf8, 0x83, 0xec, 0x28}, hTimerUpdate);
}
