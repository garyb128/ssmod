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
    int windowed;               // 0 fullscreen, 1 window, 2 borderless window at the desktop size
    int antiAliasing, anisotropy; // multisample count and anisotropic filter level; 0 = stock
    int shadowSize;               // pixels across a character shadow; 0 = the game's own
    bool vsync, widescreen;
    float uiScale; // in-level HUD/text size relative to a 480-line screen; 0 = stock
    float fov;     // field of view multiplier, 1.0 = stock
    bool skipCutscenes; // cutscenes can be skipped on first viewing too
    bool removeLetterboxing; // no black bars during cutscenes and on the pause screen
    bool skipIntro; // no publisher/developer logo movies at startup
    float grabRange;   // how far behind a man John can grab him, in metres; up to 1.14 = stock
    bool grabCrouched; // he can do it while crouched too
    bool uiStats;  // log 2D batch statistics per call site
    bool pad, invertY, rumble, padLog; // gamepad on/off, inverted look, vibration, [Debug] PadLog
    bool pauseOnDisconnect;       // open the pause menu when the pad in use goes away
    int buttonIcons;                   // 0 names, 1 icons for the pad in use, 2 PlayStation icons always
    float deadzone, lookX, lookY, aimSpeed;      // stick deadzone 0..1; look speed in mouse counts per second
    bool radar, bossLines, johnLines, rainOnLens, murmurs, carryBodies; // [Restored]
    float musicDip;               // [Restored] how far music drops under speech; 1 = to half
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
bool PadActive(); // the gamepad gave the most recent input
void TimingInit();
void DisplayInit();
void DisplayFrame();
void InputInit();
void UiInit();
void RestoreInit();
void CarryInit();
void GrabInit();
