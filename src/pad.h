#pragma once
#include <cstdint>

struct PadState {
    float lx, ly, rx, ry; // -1..1, SDL convention: +y is down
    float lt, rt;         // 0..1
    uint32_t buttons;     // bit n = SDL_GamepadButton n
};

// Fills st from the first connected gamepad. Returns false (st zeroed) when none is connected, and once when the one in use goes.
bool PadPoll(PadState &st, float deadzone);
void PadRumble(float low, float high, unsigned ms);
// Button labelling of the connected pad: 0 = Xbox style, 1 = PlayStation, 2 = Nintendo.
int PadFamily();
