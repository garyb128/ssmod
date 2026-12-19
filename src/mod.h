#pragma once
#define WIN32_LEAN_AND_MEAN
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <initializer_list>

// ---- configuration (ssmod.ini next to the game exe) -------------------------
struct Config {
    int width, height, refresh; // 0 = use the desktop mode
    bool windowed, vsync, widescreen;
    int fpsLimit;  // 0 = unlimited
    bool highFps;  // fractional ticks above 60 fps; off = stock 60 fps cap
    bool uiAspect; // keep 2D at 4:3 proportions in widescreen
    float uiScale;
    bool stats;    // log fps and tick rate
    unsigned fakeButtons; // debug: pulse these pad bits every 4 s
    bool padLog;   // log gamepad state changes
    bool uiStats;  // log 2D batch statistics per call site
    bool pad, invertY, rumble;
    float deadzone, lookX, lookY; // look speeds in mouse counts per second at full deflection
};
extern Config g_cfg;

void Log(const char *fmt, ...);

// ---- patch helpers -----------------------------------------------------------
// All of them refuse (and log) when the bytes at addr are not what this build of the exe has.
bool Check(uintptr_t addr, std::initializer_list<uint8_t> expect);
void Patch(uintptr_t addr, const void *data, size_t n);
template <class T> void Set(uintptr_t addr, T v) { Patch(addr, &v, sizeof v); }
bool PatchBytes(uintptr_t addr, std::initializer_list<uint8_t> expect, std::initializer_list<uint8_t> repl);
// Repoint an existing "call rel32" at addr (which must currently call oldTarget) to fn.
bool RetargetCall(uintptr_t addr, uintptr_t oldTarget, void *fn);
// Overwrite the function entry at addr with a jump to fn.
bool JumpTo(uintptr_t addr, std::initializer_list<uint8_t> expect, void *fn);
// As JumpTo, but returns a trampoline that runs the len displaced bytes (must be whole,
// position-independent instructions) and continues in the original function.
void *Hook(uintptr_t addr, std::initializer_list<uint8_t> expect, void *fn);

template <class T> T &Mem(uintptr_t addr) { return *(T *)addr; }

// ---- modules -----------------------------------------------------------------
void DisplayInit();
void DisplayFrame();
void TimingInit();
void InputInit();
void UiInit();
