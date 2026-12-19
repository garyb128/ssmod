// Frame timing: precise timer, configurable frame limit, fractional ticks above 60 fps.
//
// The engine counts time in 1/60 s ticks. timeTickStart (0x61c1d0) runs once per frame, waits in
// TimerUpdate until the limiter interval has passed, then publishes how many ticks elapsed as an
// int and a float. Stock, it waits at least 1/61 s and reports at least one tick per frame.
#include "mod.h"
#include <mmsystem.h>

struct Timer {
    double freq, start, now, delta;
    // further fields are only used by the original implementation
};

static LARGE_INTEGER g_qpcFreq, g_qpcOrigin;

// Seconds since the mod loaded. Integer subtraction first: the game's own timer divided the
// raw counter (seconds since boot) in single-precision x87 and lost resolution with uptime.
static double Clock() {
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (double)(c.QuadPart - g_qpcOrigin.QuadPart) / (double)g_qpcFreq.QuadPart;
}

static void(__cdecl *oTimerInit)(Timer *);
static void __cdecl hTimerInit(Timer *t) {
    oTimerInit(t);
    t->start = Clock();
}

// Replaces 0x4243e0: wait until minDelta seconds have passed since the previous update.
static void __cdecl hTimerUpdate(Timer *t, float minDelta) {
    double prev = t->now, now;
    for (;;) {
        now = Clock() - t->start;
        double remaining = minDelta - (now - prev);
        if (remaining <= 0) break;
        if (remaining > 0.002) Sleep(1);
        else YieldProcessor();
    }
    t->now = now;
    t->delta = now - prev;
}

static void FractionalTicks();

// [Debug] Stats=1: every 5 s log frames, int ticks and float ticks per second (both should be 60).
static void Stats() {
    static double t0 = Clock();
    static int frames, ticks;
    static float fticks;
    frames++;
    ticks += Mem<int>(0x8bb374);
    fticks += Mem<float>(0x8bb37c);
    double t = Clock();
    if (t - t0 < 5) return;
    Log("stats: %.1f fps, %.1f ticks/s, %.1f float ticks/s", frames / (t - t0), ticks / (t - t0), fticks / (t - t0));
    t0 = t;
    frames = ticks = 0;
    fticks = 0;
}

// Wraps the per-frame call to timeTickStart. In high-fps mode it publishes the true fractional
// tick count as the float ticks; the int ticks keep coming from the engine's accumulator and
// so dither 0/1.
static void __cdecl hTickStart() {
    bool singleStep = Mem<int>(0x9ebddc) == -1; // engine forces exactly one tick
    ((void(__cdecl *)())0x61c1d0)();
    if (g_cfg.highFps && !singleStep && !Mem<int>(0x90a31c)) // leave cutscene fast-forward alone
        FractionalTicks();
    if (g_cfg.stats) Stats();
}

static void FractionalTicks() {
    int n = Mem<int>(0x8bb374); // real ticks this frame, already clamped by the engine
    float f = (float)(Mem<double>(0xa0cb98) * 60.0);
    if (n >= 5) f = (float)n; // engine clamped a long frame: stay consistent with it
    else if (f > 5) f = 5;
    Mem<float>(0x8bb37c) = f;
    if (Mem<int>(0x9ebddc) == 0) Mem<float>(0x8bb380) = f; // game ticks stay 0 while paused
}

// Stock, "int ticks == 0" only happens when paused, so a lot of game code starts with that test
// and then uses the float tick as its time step. In high-fps mode such code runs on one frame
// in four and would see a quarter of a tick. TICK_DT runs `target` with the float tick set to
// the whole int tick count, i.e. exactly what it saw at 60 fps.
static float g_dtSaved[8];
static uintptr_t g_dtRet[8];
static int g_dtDepth;
static void __cdecl DtEnter(uintptr_t ret) {
    int i = g_dtDepth++ & 7, n = Mem<int>(0x8bb378);
    g_dtRet[i] = ret, g_dtSaved[i] = Mem<float>(0x8bb380);
    if (n > 0) Mem<float>(0x8bb380) = (float)n;
}
static uintptr_t __cdecl DtLeave() {
    int i = --g_dtDepth & 7;
    Mem<float>(0x8bb380) = g_dtSaved[i];
    return g_dtRet[i];
}
#define TICK_DT(name, target)                                   \
    static __declspec(naked) void name() {                      \
        __asm { pushad }                                        \
        __asm { pushfd }                                        \
        __asm { push dword ptr [esp + 36] }                     \
        __asm { call DtEnter }                                  \
        __asm { add esp, 4 }                                    \
        __asm { popfd }                                         \
        __asm { popad }                                         \
        __asm { add esp, 4 }                                    \
        __asm { mov eax, target }                               \
        __asm { call eax }                                      \
        __asm { sub esp, 4 }                                    \
        __asm { pushad }                                        \
        __asm { pushfd }                                        \
        __asm { call DtLeave }                                  \
        __asm { mov [esp + 36], eax }                           \
        __asm { popfd }                                         \
        __asm { popad }                                         \
        __asm { ret }                                           \
    }
TICK_DT(hNpcAi, 0x45bb70)        // per-NPC AI, dt = float tick / 60
TICK_DT(hEnemyManager, 0x45b880) // timers -= float tick / 60

// Player input shaping (look/turn rates, movement locks): tick-gated with float-tick rates.
// On tickless frames stock code returned without writing its two outputs, so movement went
// through unshaped and the second output was garbage; repeat the last shaped values instead.
static void __cdecl hInputShape(void *player, uint32_t *move, uint32_t *out) {
    static uint32_t cMove[2], cOut[2];
    auto orig = (void(__cdecl *)(void *, uint32_t *, uint32_t *))0x5bec50;
    float &fg = Mem<float>(0x8bb380);
    int n = Mem<int>(0x8bb378);
    if (n == 0 && fg != 0) { // tickless frame, not paused
        move[0] = cMove[0], move[1] = cMove[1], out[0] = cOut[0], out[1] = cOut[1];
        return;
    }
    float saved = fg;
    if (n > 0) fg = (float)n;
    orig(player, move, out);
    fg = saved;
    if (n > 0) cMove[0] = move[0], cMove[1] = move[1], cOut[0] = out[0], cOut[1] = out[1];
}

// F9: switch a 60 fps cap on and off while playing, to compare behaviour at 60 and at the
// configured rate.
void TimingToggle60() {
    static bool on;
    if (!Check(0x61c26a, {0xc7, 0x44, 0x24, 0x00})) return;
    on = !on;
    Set(0x61c26e, on ? 1.0f / 60 : g_cfg.fpsLimit > 0 ? 1.0f / g_cfg.fpsLimit : 0.0f);
    Log("F9: frame cap %s", on ? "60 fps" : "as configured");
}

void TimingInit() {
    QueryPerformanceFrequency(&g_qpcFreq);
    QueryPerformanceCounter(&g_qpcOrigin);
    timeBeginPeriod(1); // 1 ms Sleep granularity for the limiter

    oTimerInit = (decltype(oTimerInit))Hook(0x4242e0, {0x55, 0x8b, 0xec, 0x83, 0xe4, 0xf8}, hTimerInit);
    if (!oTimerInit) return; // keep the stock timer whole rather than half-replaced
    JumpTo(0x4243e0, {0x55, 0x8b, 0xec, 0x83, 0xe4, 0xf8, 0x83, 0xec, 0x28}, hTimerUpdate);

    RetargetCall(0x43e06a, 0x61c1d0, hTickStart);

    int cap = g_cfg.fpsLimit;
    if (!g_cfg.highFps && (cap <= 0 || cap > 60)) return; // stock: 1/61 s limiter, >= 1 tick per frame

    // Limiter interval: "mov dword [esp], 1/61" inside timeTickStart.
    if (Check(0x61c26a, {0xc7, 0x44, 0x24, 0x00, 0x8a, 0x4b, 0x86, 0x3c})) Set(0x61c26e, cap > 0 ? 1.0f / cap : 0.0f);
    if (!g_cfg.highFps) return;

    // "if (ticks == 0) ticks = 1": let short frames report zero int ticks.
    if (!PatchBytes(0x61c308, {0x85, 0xc0, 0x75, 0x0a, 0xb8, 0x01}, {0x85, 0xc0, 0xeb, 0x0a})) {
        g_cfg.highFps = false;
        return;
    }

    // The HUD uses "int ticks == 0" as "paused: don't draw" (and dims the view). Test the float
    // tick instead, which is zero only when really paused.
    for (uintptr_t a : {0x63d570, 0x63d773, 0x63d537, 0x6383b4, 0x5e2a49})
        PatchBytes(a, {0xa1, 0x78, 0xb3, 0x8b, 0x00}, {0xa1, 0x80, 0xb3, 0x8b, 0x00});
    PatchBytes(0x63b979, {0x8b, 0x3d, 0x78, 0xb3, 0x8b, 0x00}, {0x8b, 0x3d, 0x80, 0xb3, 0x8b, 0x00});

    // Default gameplay camera: only float-tick-scaled smoothing inside, so let it run every
    // frame (it was frozen on tickless frames while the player and animation moved: ghosting).
    PatchBytes(0x442590, {0xa1, 0x78, 0xb3, 0x8b, 0x00}, {0xa1, 0x80, 0xb3, 0x8b, 0x00});
    // RNG seed save/restore took "0 ticks" as paused and replayed the same random sequence.
    PatchBytes(0x545e70, {0xa1, 0x78, 0xb3, 0x8b, 0x00}, {0xa1, 0x80, 0xb3, 0x8b, 0x00});
    RetargetCall(0x5a0ba8, 0x5bec50, hInputShape);
    RetargetCall(0x45063d, 0x45bb70, hNpcAi);
    RetargetCall(0x545f20, 0x45b880, hEnemyManager);
}
