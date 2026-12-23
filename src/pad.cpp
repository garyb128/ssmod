// SDL3 gamepad reader: every connected gamepad is open, the one last used is read.
#define SDL_MAIN_HANDLED
#include "pad.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <windows.h>
#include <xinput.h>
#include <cmath>
#include <cstdlib>

void Log(const char *fmt, ...);

static SDL_Gamepad *g_pad; // the one in use
static Uint64 g_used;      // when it last had a button or stick held
static bool g_init, g_failed;

// SDL internals: the XInput it loaded, and the call that makes it look for controllers again.
extern "C" DWORD(WINAPI *SDL_XInputGetCapabilities)(DWORD, DWORD, XINPUT_CAPABILITIES *);
extern "C" void WINDOWS_RAWINPUTEnabledChanged(void);

// SDL looks for controllers only when Windows announces a device. A wireless one switched on or off
// behind its receiver, or a virtual pad Steam hands out later, announces nothing, so the four XInput
// slots are watched here, one every 100 ms, and a change makes SDL look again.
static void WatchSlots() {
    static Uint64 next;
    static unsigned slot, known;
    if (!SDL_XInputGetCapabilities || SDL_GetTicks() < next) return;
    next = SDL_GetTicks() + 100;
    XINPUT_CAPABILITIES caps;
    unsigned bit = 1u << slot, on = SDL_XInputGetCapabilities(slot, XINPUT_FLAG_GAMEPAD, &caps) ? 0 : bit;
    slot = (slot + 1) % XUSER_MAX_COUNT;
    if ((known & bit) == on) return;
    known ^= bit;
    WINDOWS_RAWINPUTEnabledChanged();
}

static void OpenAll() {
    int n = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&n);
    for (int i = 0; ids && i < n; i++) {
        SDL_Gamepad *pad = SDL_GetGamepadFromID(ids[i]);
        if (!pad && (pad = SDL_OpenGamepad(ids[i])) != nullptr) {
            char *map = SDL_GetGamepadMapping(pad);
            Log("gamepad: %s (type %s, %04x:%04x, steam handle %llu)", SDL_GetGamepadName(pad),
                SDL_GetGamepadStringForType(SDL_GetGamepadType(pad)), SDL_GetGamepadVendor(pad), SDL_GetGamepadProduct(pad),
                (unsigned long long)SDL_GetGamepadSteamHandle(pad));
            Log("gamepad mapping: %s", map ? map : "(none)");
            SDL_free(map);
        }
        if (!g_pad) g_pad = pad;
    }
    SDL_free(ids);
}

// Radial deadzone, rescaled so output starts at 0 just outside it.
static void Stick(SDL_GamepadAxis ax, SDL_GamepadAxis ay, float dz, float &ox, float &oy) {
    float x = SDL_GetGamepadAxis(g_pad, ax) / 32767.0f, y = SDL_GetGamepadAxis(g_pad, ay) / 32767.0f;
    float m = sqrtf(x * x + y * y);
    if (m <= dz) { ox = oy = 0; return; }
    float s = fminf((m - dz) / (1 - dz), 1.0f) / m;
    ox = x * s;
    oy = y * s;
}

bool PadPoll(PadState &st, float deadzone) {
    st = {};
    if (g_failed) return false;
    if (!g_init) {
        SDL_SetMainReady();
        // No SDL window exists: read the pad regardless of SDL focus (the caller checks focus)
        // and skip the raw-input backend, which needs a window message pump.
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
        SDL_SetHint(SDL_HINT_JOYSTICK_RAWINPUT, "0");
        if (!SDL_Init(SDL_INIT_GAMEPAD)) {
            Log("SDL_Init failed: %s", SDL_GetError());
            g_failed = true;
            return false;
        }
        g_init = true;
        Log("SDL %d.%d.%d gamepad input ready", SDL_MAJOR_VERSION, SDL_MINOR_VERSION, SDL_MICRO_VERSION);
    }
    WatchSlots();
    bool removed = false, added = false;
    for (SDL_Event e; SDL_PollEvent(&e);) {
        SDL_Gamepad *pad = SDL_GetGamepadFromID(e.gdevice.which); // same place in every gamepad event
        if (e.type == SDL_EVENT_GAMEPAD_ADDED) added = true;
        else if (e.type == SDL_EVENT_GAMEPAD_REMOVED && pad) {
            Log("gamepad removed: %s%s", SDL_GetGamepadName(pad), pad == g_pad ? " (in use)" : "");
            if (pad == g_pad) g_pad = nullptr, removed = true;
            SDL_CloseGamepad(pad);
        } else if ((e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || (e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION && abs(e.gaxis.value) > 16000)) &&
                   pad && pad != g_pad && SDL_GetTicks() - g_used > 1000) {
            // One controller can show up as two pads (its own and an emulated one); the second of
            // rest keeps those from swapping on every press.
            Log("gamepad in use: %s", SDL_GetGamepadName(pad));
            g_pad = pad;
            g_used = SDL_GetTicks();
        }
    }
    if (added || !g_pad) OpenAll();
    if (!g_pad || removed) return false; // the loss is reported once even if another pad takes over

    Stick(SDL_GAMEPAD_AXIS_LEFTX, SDL_GAMEPAD_AXIS_LEFTY, deadzone, st.lx, st.ly);
    Stick(SDL_GAMEPAD_AXIS_RIGHTX, SDL_GAMEPAD_AXIS_RIGHTY, deadzone, st.rx, st.ry);
    st.lt = SDL_GetGamepadAxis(g_pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) / 32767.0f;
    st.rt = SDL_GetGamepadAxis(g_pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) / 32767.0f;
    for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT; b++)
        if (SDL_GetGamepadButton(g_pad, (SDL_GamepadButton)b)) st.buttons |= 1u << b;
    auto held = [](float v) { return fabsf(v) > 0.5f; }; // a drifting stick is not use
    if (st.buttons || held(st.lx) || held(st.ly) || held(st.rx) || held(st.ry) || held(st.lt) || held(st.rt)) g_used = SDL_GetTicks();
    return true;
}

void PadRumble(float low, float high, unsigned ms) {
    if (!g_pad) return;
    bool ok = SDL_RumbleGamepad(g_pad, (Uint16)(low * 65535), (Uint16)(high * 65535), ms);
    if (!low) return; // a stop does not show that the motor works
    static int logged = -1;
    if (logged != (int)ok) Log(ok ? "rumble: working" : "rumble: the controller refused it (%s)", SDL_GetError());
    logged = ok;
}

int PadFamily() {
    if (!g_pad) return 0;
    switch (SDL_GetGamepadType(g_pad)) {
    case SDL_GAMEPAD_TYPE_PS3: case SDL_GAMEPAD_TYPE_PS4: case SDL_GAMEPAD_TYPE_PS5: return 1;
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO: case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR: return 2;
    default: return 0;
    }
}
