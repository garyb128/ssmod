// SDL3 gamepad reader: first connected gamepad, hot-plug aware.
#define SDL_MAIN_HANDLED
#include "pad.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <cmath>

void Log(const char *fmt, ...);

static SDL_Gamepad *g_pad;
static bool g_init, g_failed;

static void OpenFirst() {
    int n = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&n);
    for (int i = 0; ids && i < n && !g_pad; i++) g_pad = SDL_OpenGamepad(ids[i]);
    SDL_free(ids);
    if (!g_pad) return;
    char *map = SDL_GetGamepadMapping(g_pad);
    Log("gamepad: %s (type %s, %04x:%04x, steam handle %llu)", SDL_GetGamepadName(g_pad),
        SDL_GetGamepadStringForType(SDL_GetGamepadType(g_pad)), SDL_GetGamepadVendor(g_pad), SDL_GetGamepadProduct(g_pad),
        (unsigned long long)SDL_GetGamepadSteamHandle(g_pad));
    Log("gamepad mapping: %s", map ? map : "(none)");
    SDL_free(map);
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
    bool removed = false;
    for (SDL_Event e; SDL_PollEvent(&e);) {
        if (e.type == SDL_EVENT_GAMEPAD_REMOVED && g_pad && e.gdevice.which == SDL_GetGamepadID(g_pad)) {
            SDL_CloseGamepad(g_pad);
            g_pad = nullptr;
            removed = true;
            Log("gamepad removed");
        }
    }
    if (!g_pad) OpenFirst();
    if (!g_pad || removed) return false; // the loss is reported once even if another pad takes over

    Stick(SDL_GAMEPAD_AXIS_LEFTX, SDL_GAMEPAD_AXIS_LEFTY, deadzone, st.lx, st.ly);
    Stick(SDL_GAMEPAD_AXIS_RIGHTX, SDL_GAMEPAD_AXIS_RIGHTY, deadzone, st.rx, st.ry);
    st.lt = SDL_GetGamepadAxis(g_pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) / 32767.0f;
    st.rt = SDL_GetGamepadAxis(g_pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) / 32767.0f;
    for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT; b++)
        if (SDL_GetGamepadButton(g_pad, (SDL_GamepadButton)b)) st.buttons |= 1u << b;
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
