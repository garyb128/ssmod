// Input: gamepad support and cutscene skip.
//
// The game still runs on its console pad layer: `Pad pads[4]` at 0x959910, filled once per
// frame by the builder 0x540830 after the DirectInput poll 0x53fba0. The PC port fills pad 0
// from keyboard and mouse and leaves the rest empty. The gamepad is merged into pad 0 in the
// console button layout, so gameplay code sees it as the pad it was written for.
//
// Three places were rewritten for mouse and keys in the PC port and need more than that:
//  - Look/aim reads mouse deltas (axes 3 and 4 are per-frame deltas, and some code calls the
//    mouse getters directly), so the right stick is added to the mouse state as counts.
//  - Menus run in mouse-cursor mode (per-screen flag at screen+0x10, set by 0x4b2230). In that
//    mode the menu input gather 0x4b50c0 skips the four directions, and accept means "click
//    the item under the cursor". With the flag clear the console navigation path runs
//    (directions from CURSOR bits or the left stick, accept on the selected item). The flag
//    is held clear while the gamepad is the device in use.
//  - Menu accept/back are the Enter and Esc bits (table 0x921b28), added for A and B at the
//    one call where the menu reads the pad.
#include "mod.h"
#include "pad.h"
#include <d3d9.h>
#include <SDL3/SDL_gamepad.h>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <intrin.h>

extern "C" IMAGE_DOS_HEADER __ImageBase;

struct GamePad {
    float deadzone;
    int connected;
    uint32_t prev, cur, pressed, released;
    float axis[7]; // [1] move X (+right), [2] move Y (+forward), [3] look X, [4] look Y
    int rumble;    // 0..127, set by the game each frame
    uint32_t suppress;
};
static_assert(sizeof(GamePad) == 0x3c, "pad layout");

// Game button masks (names as in secondsight.cfg).
enum : uint32_t {
    JOY_LEFT1 = 0x1, JOY_RIGHT1 = 0x2, JOY_UP1 = 0x4, JOY_DOWN1 = 0x8,     // d-pad
    JOY_LEFT2 = 0x10, JOY_RIGHT2 = 0x20, JOY_UP2 = 0x40, JOY_DOWN2 = 0x80, // face buttons
    JOY_BACK = 0x100, JOY_START = 0x200, JOY_L2 = 0x400, JOY_R2 = 0x800,
    JOY_PRESS1 = 0x1000, JOY_PRESS2 = 0x2000, JOY_R1 = 0x4000, JOY_L1 = 0x8000,
    KEY_ESCAPE = 0x20000, KEY_ENTER = 0x40000, // also the menu back / accept bits
    JOY_CURSOR_UP = 0x80000, JOY_CURSOR_DOWN = 0x100000, JOY_CURSOR_LEFT = 0x200000, JOY_CURSOR_RIGHT = 0x400000,
};

static const struct { int sdl; uint32_t mask; } kButtons[] = {
    {SDL_GAMEPAD_BUTTON_SOUTH, JOY_DOWN2},
    {SDL_GAMEPAD_BUTTON_EAST, JOY_RIGHT2},
    {SDL_GAMEPAD_BUTTON_WEST, JOY_LEFT2},
    {SDL_GAMEPAD_BUTTON_NORTH, JOY_UP2},
    {SDL_GAMEPAD_BUTTON_BACK, JOY_BACK},
    {SDL_GAMEPAD_BUTTON_START, JOY_START},
    {SDL_GAMEPAD_BUTTON_LEFT_STICK, JOY_PRESS1},
    {SDL_GAMEPAD_BUTTON_RIGHT_STICK, JOY_PRESS2},
    {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, JOY_L1},
    {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, JOY_R1},
    // The PC port's menus and map screens read the CURSOR bits (arrow keys) where the console
    // versions read the d-pad, so the d-pad sends both, as the arrow keys' own bits are
    // harmless in play.
    {SDL_GAMEPAD_BUTTON_DPAD_UP, JOY_UP1 | JOY_CURSOR_UP},
    {SDL_GAMEPAD_BUTTON_DPAD_DOWN, JOY_DOWN1 | JOY_CURSOR_DOWN},
    {SDL_GAMEPAD_BUTTON_DPAD_LEFT, JOY_LEFT1 | JOY_CURSOR_LEFT},
    {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, JOY_RIGHT1 | JOY_CURSOR_RIGHT},
};

static PadState g_st;
static bool g_have;       // a gamepad is connected and the game has focus
static uint32_t g_bits;   // game button bits the gamepad holds this frame
static bool g_padActive;  // the gamepad, not keyboard or mouse, gave the most recent input
static uint32_t g_stickPressed; // left stick as d-pad presses, with auto-repeat

bool PadActive() { return g_padActive; }
static bool Capturing() { return Mem<int>(0x95ba5c) != 0; } // controls menu is waiting for a key

// ---- on-screen prompts -------------------------------------------------------
// The game asks for the name of the key bound to a button mask (0x53fde0) and gets "'KEY'".
// While the gamepad is in use, name the pad button that carries that mask instead.
static const struct { uint32_t mask; const char *name[3]; } kPromptNames[] = { // Xbox, PlayStation, Nintendo
    {JOY_DOWN2, {"'A'", "'Cross'", "'B'"}},
    {JOY_RIGHT2, {"'B'", "'Circle'", "'A'"}},
    {JOY_LEFT2, {"'X'", "'Square'", "'Y'"}},
    {JOY_UP2, {"'Y'", "'Triangle'", "'X'"}},
    {JOY_L1, {"'LB'", "'L1'", "'L'"}},
    {JOY_R1, {"'RB'", "'R1'", "'R'"}},
    {JOY_L2, {"'LT'", "'L2'", "'ZL'"}},
    {JOY_R2, {"'RT'", "'R2'", "'ZR'"}},
    {JOY_PRESS1, {"'Left Stick'", "'L3'", "'Left Stick'"}},
    {JOY_PRESS2, {"'Right Stick'", "'R3'", "'Right Stick'"}},
    {JOY_START, {"'Start'", "'Options'", "'+'"}},
    {JOY_BACK, {"'Back'", "'Share'", "'-'"}},
    {JOY_UP1, {"'D-Pad Up'", "'D-Pad Up'", "'D-Pad Up'"}},
    {JOY_DOWN1, {"'D-Pad Down'", "'D-Pad Down'", "'D-Pad Down'"}},
    {JOY_LEFT1, {"'D-Pad Left'", "'D-Pad Left'", "'D-Pad Left'"}},
    {JOY_RIGHT1, {"'D-Pad Right'", "'D-Pad Right'", "'D-Pad Right'"}},
};
// The console versions' inline icon codes (0x0B, digit). The text renderer 0x611f70 still draws
// them from textures/misc/stdbutton1..5 (PlayStation art: circle, cross, triangle, square,
// select), which the PC data still ships; the PC port only swaps the codes for key names
// (0x610260) before the text is drawn.
static const struct { uint32_t mask; const char *icon; } kPromptIcons[] = {
    {JOY_RIGHT2, "\x0b" "1"}, {JOY_DOWN2, "\x0b" "2"}, {JOY_UP2, "\x0b" "3"}, {JOY_LEFT2, "\x0b" "4"}, {JOY_BACK, "\x0b" "5"},
};

// Other pads get icons from a CC0 icon pack, built into the DLL (icons.bin: Xbox then Nintendo,
// 16 icons each in kPackOrder order, 64x64 BGRA; see tools/make_icons.py). They ride on the
// same inline icon path with codes 0x0B, '1'..'@':
//  - the renderer takes the code as an icon when isdigit passes (call 0x6121a3) and the index
//    is below 9 (0x6121ba; the width pass 0x6109ed has the same limit), so both are widened to 16;
//  - it loads the texture handle from the table 0xa0d4a0 (0x6121cc), binds it (0x612218), draws
//    at once and binds the font texture again (0x612299). The handle stays one of the game's
//    32x32 button textures, for its size, and the D3D texture inside that texture table entry
//    ([0x872278][0] + handle * 32) is swapped for the pack icon between the two binds.
//
// Some text goes through the code expansion 0x610260 twice. It turns '1'..'4' into the key
// names for circle, cross, triangle and square and drops '5'..'@'. So the first four icons
// keep the game's numbering, which makes a second pass ask for the same button again, and
// hExpand carries the other codes through the pass as 0x01.
static const uint32_t kPackOrder[16] = {JOY_RIGHT2, JOY_DOWN2, JOY_UP2, JOY_LEFT2, JOY_L1, JOY_R1, JOY_L2, JOY_R2,
                                        JOY_PRESS1, JOY_PRESS2, JOY_START, JOY_BACK, JOY_UP1, JOY_DOWN1, JOY_LEFT1, JOY_RIGHT1};
static char *(__cdecl *oExpand)(const char *);
static char *__cdecl hExpand(const char *text) {
    static char in[2048];
    size_t n = 0;
    for (; *text && n < sizeof in - 1; text++) {
        // 'D' and 'E' become "movement keys" and "the mouse"; with the pad, name the sticks.
        if (g_padActive && text[0] == 0x0b && (text[1] == 'D' || text[1] == 'E')) {
            n += snprintf(in + n, sizeof in - n, "the %s stick", text[1] == 'D' ? "left" : "right");
            if (n > sizeof in - 1) n = sizeof in - 1;
            text++;
        } else
            in[n++] = text[0] == 0x0b && text[1] >= '5' && text[1] <= '@' ? 1 : text[0];
    }
    in[n] = 0;
    char *out = oExpand(in);
    for (char *c = out; *c; c++)
        if (*c == 1) *c = 0x0b;
    return out;
}

// Tutorial lines take the same two phrases through "%n" from 0x53fea0(1..4): 1 and 2 are
// "movement keys", 3 and 4 "the mouse".
static const char *(__cdecl *oStickPhrase)(int);
static const char *__cdecl hStickPhrase(int n) {
    if (g_padActive && n >= 1 && n <= 4) return n <= 2 ? "the left stick" : "the right stick";
    return oStickPhrase(n);
}

static bool UsePackIcons() { return g_cfg.buttonIcons == 1 && PadFamily() != 1; }

static IDirect3DTexture9 *PackTexture(unsigned idx) {
    static IDirect3DDevice9 *dev;
    static IDirect3DTexture9 *tex[2][16];
    static const uint8_t *data;
    if (!data) {
        HMODULE mod = (HMODULE)&__ImageBase;
        HRSRC res = FindResourceA(mod, MAKEINTRESOURCEA(1), (LPCSTR)RT_RCDATA);
        if (res) data = (const uint8_t *)LockResource(LoadResource(mod, res));
    }
    auto cur = Mem<IDirect3DDevice9 *>(0x8dd0f4);
    if (!data || !cur || idx >= 16) return nullptr;
    if (cur != dev) { dev = cur; memset(tex, 0, sizeof tex); } // old ones went with their device
    int fam = PadFamily() == 2;
    auto &t = tex[fam][idx];
    if (!t) {
        const int n = 64;
        D3DLOCKED_RECT lr;
        if (FAILED(dev->CreateTexture(n, n, 0, D3DUSAGE_AUTOGENMIPMAP, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &t, nullptr)))
            return t = nullptr;
        if (SUCCEEDED(t->LockRect(0, &lr, nullptr, 0))) {
            const uint8_t *src = data + (fam * 16 + idx) * n * n * 4;
            for (int y = 0; y < n; y++) memcpy((uint8_t *)lr.pBits + y * lr.Pitch, src + y * n * 4, n * 4);
            t->UnlockRect(0);
        }
    }
    return t;
}

static int __cdecl hIsIconCode(int c) { return c >= '0' && c <= '@'; }

static unsigned g_iconIdx;
static int __cdecl IconHandle(unsigned idx) {
    g_iconIdx = idx;
    return Mem<int>(0xa0d4a0 + 4 * (idx < (UsePackIcons() ? 5u : 9u) ? idx : 0));
}
static const uintptr_t kIconHandleResume = 0x6121d3;
__declspec(naked) static void hIconHandle() { // replaces: mov esi, [eax*4 + 0xa0d4a0]
    __asm {
        push ecx
        push edx
        push eax
        call IconHandle
        add esp, 4
        pop edx
        pop ecx
        mov esi, eax
        jmp kIconHandleResume
    }
}

static void **g_iconSlot;
static void *g_iconSaved;
static void __cdecl hIconBind(int handle) {
    IDirect3DTexture9 *t = UsePackIcons() ? PackTexture(g_iconIdx) : nullptr;
    if (t) {
        g_iconSlot = (void **)(Mem<uintptr_t>(Mem<uintptr_t>(0x872278)) + handle * 32);
        g_iconSaved = *g_iconSlot;
        *g_iconSlot = t;
    }
    ((void(__cdecl *)(int))0x40fc20)(handle);
}
static void __cdecl hIconUnbind(int fontHandle) {
    if (g_iconSlot) { *g_iconSlot = g_iconSaved; g_iconSlot = nullptr; }
    ((void(__cdecl *)(int))0x40fc20)(fontHandle);
}
static bool g_packIcons; // the hooks above are in

static const char *(__cdecl *oPromptName)(uint32_t);
static const char *__cdecl hPromptName(uint32_t mask) {
    auto ret = (uintptr_t)_ReturnAddress();
    bool keysMenu = ret >= 0x4a7000 && ret < 0x4a8200; // the controls menu lists keys
    if (g_cfg.padLog) {
        static uint32_t lastMask = ~0u;
        static int lastDev = -1;
        if (mask != lastMask || (int)g_padActive != lastDev)
            Log("prompt: mask %08X asked from %08X, device %s", lastMask = mask, (unsigned)ret,
                (lastDev = g_padActive) ? "gamepad" : "keyboard/mouse");
    }
    if (g_padActive && !keysMenu) {
        if (g_packIcons && UsePackIcons())
            for (int i = 0; i < 16; i++)
                if (mask & kPackOrder[i]) {
                    static char code[16][3];
                    code[i][0] = 0x0b, code[i][1] = (char)('1' + i);
                    return code[i];
                }
        if (g_cfg.buttonIcons == 2 || (g_cfg.buttonIcons == 1 && PadFamily() == 1))
            for (auto &p : kPromptIcons)
                if (mask & p.mask) return p.icon;
        for (auto &p : kPromptNames)
            if (mask & p.mask) return p.name[PadFamily()];
    }
    return oPromptName(mask);
}

// ---- menus -------------------------------------------------------------------
// Four menu screens at 0xa56e00, 0xe4 bytes each; current one in [0xa57190]. Per screen:
// +0x0c root menu, +0x10 mouse cursor enabled, +0x18/+0x1c cursor position.
// Menu: +0x40 flags (0x40000 = never uses the cursor), +0x174 first item, +0x194 selected item.
static const uintptr_t kScreens = 0xa56e00;
static const int kScreenSize = 0xe4;
static const float kOffscreen = -4096.0f;
static bool g_wantCursor[4]; // the game asked for the cursor on this screen
static bool g_hidden[4];
static float g_savedX[4], g_savedY[4];

// Replaces 0x4b2230 "enable the cursor on the current screen".
static void __cdecl hEnableCursor() {
    int i = Mem<int>(0xa57190);
    if (i < 0 || i > 3) return;
    g_wantCursor[i] = true;
    Mem<int>(kScreens + i * kScreenSize + 0x10) = g_padActive ? 0 : 1;
}

// 0x4b9490 clears all four screens.
static void(__cdecl *oMenuReset)();
static void __cdecl hMenuReset() {
    memset(g_wantCursor, 0, sizeof g_wantCursor);
    memset(g_hidden, 0, sizeof g_hidden);
    oMenuReset();
}

// Some PC menus have nothing the console navigation can land on: every button carries item
// flag 4 (+0x20), which both the navigation and the accept in 0x4ba310 skip (the level select
// carousel is three such buttons). Those stay in cursor mode on the gamepad: the game's own
// cursor code already moves the pointer with the left stick, and A is the click.
static bool NeedsPointer(int i) {
    static int frames[4];
    uintptr_t root = Mem<uintptr_t>(kScreens + i * kScreenSize + 0x0c);
    uintptr_t top = root ? ((uintptr_t(__cdecl *)(uintptr_t))0x4b81d0)(root) : 0; // innermost open menu
    bool need = top && !(Mem<uint32_t>(top + 0x40) & 0x40000);
    int n = 0;
    for (uintptr_t it = need ? Mem<uintptr_t>(top + 0x174) : 0; it && n < 512; n++) {
        int type = Mem<int>(it);
        if ((type == 4 || type == 7 || type == 8) && !(Mem<uint8_t>(it + 0x20) & 4)) need = false;
        it = Mem<uintptr_t>(it + 0x0c) ? Mem<uintptr_t>(it + 0x0c) : Mem<uintptr_t>(it + 0x04);
    }
    frames[i] = need && n ? frames[i] + 1 : 0;
    return frames[i] > 20; // menus pass through this state while they open
}

static void MenuFrame() {
    for (int i = 0; i < 4; i++) {
        if (!g_wantCursor[i]) continue;
        uintptr_t s = kScreens + i * kScreenSize;
        bool hide = g_padActive && !NeedsPointer(i);
        if (g_cfg.padLog && (Mem<int>(s + 0x10) != 0) == hide) Log("menu screen %d: pointer %s", i, hide ? "off" : "on");
        Mem<int>(s + 0x10) = hide ? 0 : 1;
        float &x = Mem<float>(s + 0x18), &y = Mem<float>(s + 0x1c);
        if (hide) { // park the pointer sprite off screen; nothing reads it with the flag clear
            if (x != kOffscreen) g_savedX[i] = x, g_savedY[i] = y;
            x = y = kOffscreen;
            // The same position in menu units, which the game works out only with the flag set.
            // Accept on a slider (0x4a75a0) reads it, and would jump to where the mouse was.
            Mem<float>(s + 0x20) = Mem<float>(s + 0x24) = kOffscreen;
            g_hidden[i] = true;
        } else if (g_hidden[i]) {
            x = g_savedX[i], y = g_savedY[i];
            g_hidden[i] = false;
        }
    }
    if (!g_padActive) return;

    if (g_cfg.padLog) { // every menu screen, each time the pad's buttons change
        static uint32_t last;
        if (g_bits != last && (last = g_bits))
            for (int i = 0; i < 4; i++) {
                uintptr_t s = kScreens + i * kScreenSize, root = Mem<uintptr_t>(s + 0x0c);
                if (!root) continue;
                uintptr_t top = ((uintptr_t(__cdecl *)(uintptr_t))0x4b81d0)(root);
                Log("menus: screen %d%s flags %X cursor %d want %d root %08X top %08X", i, i == Mem<int>(0xa57190) ? " (current)" : "",
                    Mem<unsigned>(s), Mem<int>(s + 0x10), (int)g_wantCursor[i], (unsigned)root, (unsigned)top);
                if (top)
                    Log("  top: flags %08X type %08X players %X screen %d first %08X selected %08X pressed %08X held %08X", Mem<unsigned>(top + 0x40),
                        Mem<unsigned>(top + 0x1c), Mem<unsigned>(top + 0x3c), Mem<int>(top + 0x38), Mem<unsigned>(top + 0x174),
                        Mem<unsigned>(top + 0x194), Mem<unsigned>(top + 0xc0), Mem<unsigned>(top + 0xc4));
            }
    }

    // Cursor mode leaves nothing selected unless the pointer is over an item, and the console
    // navigation needs a selection to move from: select the first item, as the game does
    // when it opens a menu without the cursor (0x4b8340).
    int i = Mem<int>(0xa57190);
    if (i < 0 || i > 3 || !g_wantCursor[i] || Mem<uintptr_t>(0xa571a4)) return; // [0xa571a4]: a menu is being built
    if (Mem<int>(kScreens + i * kScreenSize + 0x10)) return;                      // pointer menu
    uintptr_t root = Mem<uintptr_t>(kScreens + i * kScreenSize + 0x0c);
    if (!root) return;
    uintptr_t top = ((uintptr_t(__cdecl *)(uintptr_t))0x4b81d0)(root); // innermost open menu
    if (!top || (Mem<uint32_t>(top + 0x40) & 0x40000) || Mem<uintptr_t>(top + 0x194)) return;
    // Items are walked the way 0x4b7e90 looks one up: along the row (+0x0c), then on from the
    // row's last item (+0x04). Item flag 4 (+0x20) = cannot be selected; 0x4b7e90 only tries
    // the rows below such an item, never the rest of its row, so pick the item here.
    int n = 0;
    for (uintptr_t it = Mem<uintptr_t>(top + 0x174); it && n < 512 && !Mem<uintptr_t>(top + 0x194); n++) {
        if (!(Mem<uint8_t>(it + 0x20) & 4)) ((void(__cdecl *)(uintptr_t, uintptr_t))0x4b7e90)(top, it);
        it = Mem<uintptr_t>(it + 0x0c) ? Mem<uintptr_t>(it + 0x0c) : Mem<uintptr_t>(it + 0x04);
    }
    if (g_cfg.padLog) {
        static uintptr_t last;
        if (last != top) {
            Log("menu %08X: nothing was selected, now %08X after %d items", (unsigned)(last = top), Mem<unsigned>(top + 0x194), n);
            n = 0;
            for (uintptr_t it = Mem<uintptr_t>(top + 0x174); it && n < 40; n++) {
                Log("  item %08X type %d flags %08X right %08X down %08X", (unsigned)it, Mem<int>(it), Mem<unsigned>(it + 0x20),
                    Mem<unsigned>(it + 0x0c), Mem<unsigned>(it + 0x04));
                it = Mem<uintptr_t>(it + 0x0c) ? Mem<uintptr_t>(it + 0x0c) : Mem<uintptr_t>(it + 0x04);
            }
        }
    }
}

// The menu's read of the held buttons (call at 0x4b513f in 0x4b50c0).
static uint32_t __cdecl hMenuHeld(int player) {
    uint32_t r = ((uint32_t(__cdecl *)(int))0x53ef00)(player);
    if (player == 0 && g_padActive) {
        if (r & g_bits & JOY_DOWN2) r |= KEY_ENTER;
        if (r & g_bits & JOY_RIGHT2) r |= KEY_ESCAPE;
    }
    return r;
}

// A menu that handled "back" swallows the Esc press for the rest of the frame (call at
// 0x4ba7cc); swallow the pad button that stood in for it too.
static void __cdecl hMenuConsumeBack(int player, uint32_t mask) {
    if (player == 0 && g_padActive && (g_bits & JOY_RIGHT2)) mask |= JOY_RIGHT2;
    ((void(__cdecl *)(int, uint32_t))0x53efa0)(player, mask);
}

// In-world screens with their own pointer (0x5d10b0) take the left mouse button as the click
// (call at 0x5d10cc). The right stick already moves that pointer as mouse movement.
static uint32_t __cdecl hPointerClick() {
    uint32_t r = ((uint32_t(__cdecl *)())0x53fd00)();
    if (!r && g_padActive && !Capturing() && (g_bits & (JOY_DOWN2 | JOY_R2))) r = KEY_ENTER;
    return r;
}

// The PDA runs the same pointer (0x5836b0 -> 0x5d13a0). 0x5d10b0 runs for every screen in the
// level each frame, but reads the pad's axis 3 (call at 0x5d1121) only for the one in use
// ([0x970a68]). While that happens the left stick moves the pointer too (GamepadFrame).
static DWORD g_pointerScreen; // when a screen in use last moved its pointer
static float __cdecl hPointerAxis(int player, int axis) {
    g_pointerScreen = GetTickCount();
    return ((float(__cdecl *)(int, int))0x53f100)(player, axis);
}

// Front-end list screens (level select and the like: 0x4afbd0, 0x4b0820, 0x4b0da0) are not
// menus: they read the pad's pressed bits through 0x4a1540 and move on d-pad up/down only.
// Replaces 0x4a1540 to add the left stick as d-pad presses, with auto-repeat.
static uint32_t __cdecl hScreenPressed(int player) {
    int i = Mem<int>(0xa57190);
    if (Mem<uint8_t>(kScreens + i * kScreenSize) & 1) return 0; // as the original
    uint32_t r = ((uint32_t(__cdecl *)(int))0x53ef40)(player);
    if (player == 0 && g_padActive) r |= g_stickPressed;
    if (g_cfg.padLog && r) Log("screen input: player %d pressed %08X, asked from %08X", player, r, (unsigned)(uintptr_t)_ReturnAddress());
    return r;
}

// The PDA's pages (0x5836b0) go back on Esc read straight from the pad's pressed bits (call at
// 0x58378a), not through the menu system.
static uint32_t __cdecl hPdaPressed(int player) {
    uint32_t r = ((uint32_t(__cdecl *)(int))0x53ef40)(player);
    if (g_padActive && (r & JOY_RIGHT2)) r |= KEY_ESCAPE;
    return r;
}

// Streamed speech (cutscene sound tracks, stream index >= 4, 0x60bf40) takes its level from the
// Sound volume setting (0x60dea0(0)), so cutscene dialogue ignores the Speech slider and sits
// at the level of the effects. It follows Speech volume instead (0x60dea0(1)).
static float __cdecl hStreamVolume(int) { return ((float(__cdecl *)(int))0x60dea0)(1); }

// Positioned sounds fade linearly with distance from the listener, 1 - distance / range
// (0x60e850), speech included, so a voice a few metres away is already well below the other
// sounds. For speech samples (flag 0x4000, tested just before in both callers) the fade is
// 1 - (distance / range)^2: full level close by, silent at the same range.
static bool g_speechSample;
static float __cdecl hSampleVolume(int speech) {
    g_speechSample = speech != 0;
    return ((float(__cdecl *)(int))0x60dea0)(speech);
}
static float __cdecl hFalloff(int source, int positioned, float *pos, float *a, float *b, float range) {
    float f = ((float(__cdecl *)(int, int, float *, float *, float *, float))0x60e850)(source, positioned, pos, a, b, range);
    return g_speechSample ? 1 - (1 - f) * (1 - f) : f;
}

// Slider step this frame: 0x10 left, 0x20 right, 0 none. The game's own source is those two bits
// of the pane [0xa5be34]+0x18, made by 0x4a0730. The PDA never calls it, and the front end calls
// it twice per frame (0x4a83bf and 0x4a83c6), so the second call wipes the step of a short press.
// The menu's own left and right (+0xc0, bits 0x40000 and 0x80000: on the press, then repeating)
// have neither problem, but are only gathered while the pointer is off, as it is for the pad.
static uint32_t SliderStep(uintptr_t menu) {
    if (Mem<int>(kScreens + Mem<int>(menu + 0x38) * kScreenSize + 0x10)) return Mem<uint32_t>(Mem<uintptr_t>(0xa5be34) + 0x18) & 0x30;
    return Mem<uint32_t>(menu + 0xc0) >> 14 & 0x30;
}

// Sound options menu (descriptors 0x87c760 and 0x87c830; update slots hold 0x4a9840 and
// 0x4ab7c0, the same code): the update runs 0x4a54e0(menu), which changes the selected row on
// the step bits 0x10 (left) / 0x20 (right) in pane [0xa5be34] + 0x18. Those bits come from
// 0x4a0730, which only the front end calls, so in the PDA nothing but a mouse click changes a
// row. Both get SliderStep instead.
static void __cdecl hSoundMenu(uintptr_t menu) {
    if (!((int(__cdecl *)(uintptr_t))0x4b6180)(menu) || Mem<int>(0x91c8b0)) return; // as the original
    uint32_t &bits = Mem<uint32_t>(Mem<uintptr_t>(0xa5be34) + 0x18), own = bits & 0x30;
    bits = (bits & ~0x30u) | SliderStep(menu);
    ((void(__cdecl *)(uintptr_t))0x4a54e0)(menu);
    bits = (bits & ~0x30u) | own;
}

// Two front-end pages have a slider the game only moves with the mouse: Brightness (row 0x1e of
// the video page, update 0x4a9d20) and mouse sensitivity (row 0x28 of the controls page, update
// 0x4aa120). The volume page steps its sliders on left and right; these two now do the same.
// Returns the new level, 1..16 as with the mouse, or 0 when nothing changed.
static int StepSlider(uintptr_t menu, int row, int level) {
    uintptr_t item = Mem<uintptr_t>(menu + 0x194);
    if (!item || Mem<int>(item + 0x14) != row) return 0;
    if (!((int(__cdecl *)(uintptr_t))0x4b6180)(menu) || Mem<int>(0x91c8b0)) return 0; // as the page updates do
    uint32_t step = SliderStep(menu);
    if (!step) return 0;
    int now = step & 0x10 ? level - 1 : level + 1;
    now = now < 1 ? 1 : now > 16 ? 16 : now;
    if (now == level) return 0;
    if (Mem<int>(0xa5772c)) ((void(__cdecl *)(int))0x425500)(Mem<int>(Mem<uintptr_t>(0xa57738) + 8)); // the volume sliders' click
    return now;
}
static void __cdecl hVideoMenu(uintptr_t menu) {
    ((void(__cdecl *)(uintptr_t))0x4a9d20)(menu);
    if (int level = StepSlider(menu, 0x1e, Mem<int>(0x8724d8))) {
        Mem<int>(0x8724d8) = level;
        ((void(__cdecl *)(int))0x417220)(level); // gamma ramp, for a fullscreen device
    }
}
static void __cdecl hControlsMenu(uintptr_t menu) {
    ((void(__cdecl *)(uintptr_t))0x4aa120)(menu);
    if (int level = StepSlider(menu, 0x28, 17 - Mem<int>(0x87c5d0))) { // stored the other way round
        Mem<int>(0x87c5d0) = 17 - level;
        Mem<int>(0xa5bd28) = 1; // options changed
    }
}

// ---- lock-on target switch ---------------------------------------------------
// While locked on, 0x5c5f30 reads the mouse movement (calls at 0x5c64a1, 0x5c64b3/0x5c64ba) and,
// when it is faster than the config value tp_change, switches to the target in that
// direction. Only the direction is used, so a push of the right stick stands in as one large
// movement, once per push.
static bool g_flick;
static bool g_lockedOn; // 0x5c5f30 ran since the last frame
static float __cdecl hFlickX() {
    float v = ((float(__cdecl *)())0x53fd20)();
    g_lockedOn = true;
    return g_flick ? g_st.rx * 1e4f : v;
}
static float __cdecl hFlickY() {
    float v = ((float(__cdecl *)())0x53fd60)();
    if (!g_flick) return v;
    g_flick = false; // one switch per push, however often the game asks
    return g_st.ry * 1e4f * (Mem<int>(0x91c890) ? -1 : 1); // the caller negates unless [0x91c890]
}

// ---- scrolling on the PDA ------------------------------------------------------
// PDA pages with a scroll bar (0x581c60) scroll by the mouse wheel (0x53fda0, call at
// 0x581e8b) or at a fixed +-0.5 while d-pad up/down is held. The right stick is added as an
// analogue wheel, up to 8 times the d-pad's speed, and stops moving the pointer up and down
// while such a page is open.
static DWORD g_scrollPage; // when a scrolling page last asked for the wheel
static float __cdecl hScrollWheel() {
    g_scrollPage = GetTickCount();
    float v = ((float(__cdecl *)())0x53fda0)();
    return g_padActive ? v - g_st.ry * fabsf(g_st.ry) * 4 : v;
}

// ---- name entry --------------------------------------------------------------
// 0x4c2470 runs the profile name box: Esc (pressed bits, call at 0x4c247e) cancels, then one
// typed character from the WM_CHAR queue (call at 0x4c24c0): 13 accepts, 8 deletes, anything
// else is appended. State at [0xa56d00]: +0x18 length, +0x34 text.
// On the gamepad: d-pad up/down changes the last letter, A or right adds one, X or left
// deletes, Start accepts, B cancels.
static uint32_t __cdecl hNameCancel(int player) {
    uint32_t r = ((uint32_t(__cdecl *)(int))0x4a1540)(player);
    if (g_padActive && (r & JOY_RIGHT2)) r |= KEY_ESCAPE;
    return r;
}
static char __cdecl hNameChar() {
    char c = ((char(__cdecl *)())0x416340)();
    static DWORD lastCall;
    DWORD now = GetTickCount();
    bool opening = now - lastCall > 200; // the A press that opened the box is not a letter
    lastCall = now;
    if (c || !g_padActive || opening) return c;
    uint32_t pressed = ((uint32_t(__cdecl *)(int))0x53ef40)(0);
    if (pressed & JOY_START) return '\r';
    if (pressed & (JOY_DOWN2 | JOY_RIGHT1)) return 'A';
    if (pressed & (JOY_LEFT2 | JOY_LEFT1)) return '\b';

    // Up/down with auto-repeat.
    static int lastStep;
    static DWORD next;
    int step = (g_bits & JOY_UP1) || g_st.ly < -0.5f ? 1 : (g_bits & JOY_DOWN1) || g_st.ly > 0.5f ? -1 : 0;
    if (step != lastStep) lastStep = step, next = now + 400;
    else if (step && (int)(now - next) >= 0) next = now + 80;
    else return 0;
    if (!step) return 0;

    uintptr_t box = Mem<uintptr_t>(0xa56d00);
    int len = Mem<int>(box + 0x18);
    char *text = Mem<char *>(box + 0x34);
    if (len <= 0) return 'A';
    static const char kSet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 ";
    const int n = sizeof kSet - 1;
    const char *at = (const char *)memchr(kSet, toupper((unsigned char)text[len - 1]), n);
    text[len - 1] = kSet[((at ? at - kSet : 0) + step + n) % n];
    return 0;
}

// ---- [Debug] PadLog: which game code reads the pad ---------------------------
// Logs each distinct caller of the held (0x53ef00) and pressed (0x53ef40) accessors once
// after every press of the bottom face button.
static uintptr_t g_readers[256];
static int g_readerCount;
static void NoteReader(uintptr_t ret, const char *what, int player) {
    if (ret < 0x400000 || ret >= 0x900000) return; // the mod's own calls
    for (int i = 0; i < g_readerCount; i++)
        if (g_readers[i] == ret) return;
    if (g_readerCount == 256) return;
    g_readers[g_readerCount++] = ret;
    Log("reader: %s of player %d from %08X", what, player, (unsigned)ret);
}
static uint32_t(__cdecl *oHeld)(int);
static uint32_t __cdecl hTraceHeld(int player) {
    NoteReader((uintptr_t)_ReturnAddress(), "held", player);
    return oHeld(player);
}
static uint32_t(__cdecl *oPressed)(int);
static uint32_t __cdecl hTracePressed(int player) {
    NoteReader((uintptr_t)_ReturnAddress(), "pressed", player);
    return oPressed(player);
}

// ---- per-frame ---------------------------------------------------------------
static bool Focused() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

static float FrameSeconds() {
    static LARGE_INTEGER freq, last;
    LARGE_INTEGER now;
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&now);
    float dt = last.QuadPart ? (float)(now.QuadPart - last.QuadPart) / (float)freq.QuadPart : 0;
    last = now;
    return dt < 0.1f ? dt : 0.1f;
}

// Whole mouse counts for this frame; the fraction is carried so slow deflections still move.
static int Counts(float perFrame, float &carry) {
    float v = perFrame + carry;
    int n = (int)v;
    carry = v - n;
    return n;
}

static void GamepadFrame() {
    float dt = FrameSeconds();

    // Keyboard and mouse as DirectInput just reported them: key[256] at 0x95aec0 (the poll
    // files mouse wheel and buttons at 0xf0..0xf4). Mouse movement (0x95b648) does not count:
    // Steam Input sends it from a pad's trackpad or gyro, which flipped prompts to key names.
    bool kbm = false;
    for (int k = 0; k < 256 && !kbm; k += 4) kbm = Mem<uint32_t>(0x95aec0 + k) != 0;

    g_have = g_cfg.pad && Focused() && PadPoll(g_st, g_cfg.deadzone);
    g_bits = 0;
    if (g_have) {
        for (auto &b : kButtons)
            if (g_st.buttons & (1u << b.sdl)) g_bits |= b.mask;
        if (g_st.lt > 0.3f) g_bits |= JOY_L2;
        if (g_st.rt > 0.3f) g_bits |= JOY_R2;
    }
    bool padInput = g_bits || fabsf(g_st.lx) > 0.3f || fabsf(g_st.ly) > 0.3f || fabsf(g_st.rx) > 0.3f || fabsf(g_st.ry) > 0.3f;
    bool was = g_padActive;
    static bool everKbm; // until a key is pressed, a connected pad is taken as the device in use
    everKbm |= kbm;
    if (!g_have || kbm) g_padActive = false;
    else if (padInput || !everKbm) g_padActive = true;

    // The step check 0x545510 still opens the pause menu for a pad reported missing in the mask
    // [0x959e0c], which nothing on PC sets. It waits for a cutscene to end; so does the report,
    // unless a pad is there again or the player carries on with the keyboard.
    static bool lost;
    if (g_cfg.pauseOnDisconnect && was && !g_have && Focused()) lost = true, Log("gamepad lost: pausing");
    if (lost) {
        uint32_t bit = 1u << (Mem<int>(0x970200) & 31), &missing = Mem<uint32_t>(0x959e0c);
        lost = !g_have && !kbm && !Mem<int>(0x96536c) /* pause menu open */;
        missing = lost ? missing | bit : missing & ~bit;
    }

    if (g_cfg.padLog) {
        static uint32_t last = ~0u;
        if (g_st.buttons != last)
            Log("pad: sdl buttons %06X -> game bits %08X, lt %.2f rt %.2f, left %.2f,%.2f right %.2f,%.2f%s", last = g_st.buttons,
                g_bits, g_st.lt, g_st.rt, g_st.lx, g_st.ly, g_st.rx, g_st.ry, g_have ? "" : " (no pad, or game not focused)");
        if (was != g_padActive) Log("input device: %s", g_padActive ? "gamepad" : kbm ? "keyboard/mouse" : "none (pad lost)");
    }

    static uint32_t lastBits;
    if (g_bits & ~lastBits & JOY_DOWN2) g_readerCount = 0;
    lastBits = g_bits;

    MenuFrame();
    if (!g_have || Capturing()) return;

    // Left stick as d-pad presses for hScreenPressed.
    static uint32_t lastDir;
    static DWORD nextRepeat;
    uint32_t dir = g_st.ly < -0.5f ? JOY_UP1 : g_st.ly > 0.5f ? JOY_DOWN1 : g_st.lx < -0.5f ? JOY_LEFT1 : g_st.lx > 0.5f ? JOY_RIGHT1 : 0;
    DWORD now = GetTickCount();
    g_stickPressed = 0;
    if (dir != lastDir) g_stickPressed = lastDir = dir, nextRepeat = now + 400;
    else if (dir && (int)(now - nextRepeat) >= 0) g_stickPressed = dir, nextRepeat = now + 120;

    static bool flickArmed;
    float push = sqrtf(g_st.rx * g_st.rx + g_st.ry * g_st.ry);
    g_flick = push > 0.9f && flickArmed;
    if (g_flick) flickArmed = false;
    else if (push < 0.5f) flickArmed = true;

    // Right stick as mouse movement, with a squared response for fine aiming.
    static float carryX, carryY;
    // Locked on to a target, the game turns the same mouse movement into far more aim than
    // camera movement, so it is slowed. First person is not: slowed, it was far too slow.
    float m = push * (g_lockedOn ? g_cfg.aimSpeed : 1);
    g_lockedOn = false;
    bool scrolling = GetTickCount() - g_scrollPage < 100; // the right stick scrolls the page instead
    Mem<int>(0x95b648) += Counts(g_st.rx * m * g_cfg.lookX * dt, carryX);
    if (!scrolling) Mem<int>(0x95b64c) += Counts(g_st.ry * m * g_cfg.lookY * dt * (g_cfg.invertY ? -1 : 1), carryY);

    if (GetTickCount() - g_pointerScreen < 100) { // PDA or computer screen: left stick as well
        static float leftCarryX, leftCarryY;
        float leftPush = sqrtf(g_st.lx * g_st.lx + g_st.ly * g_st.ly);
        Mem<int>(0x95b648) += Counts(g_st.lx * leftPush * g_cfg.lookX * dt, leftCarryX);
        Mem<int>(0x95b64c) += Counts(g_st.ly * leftPush * g_cfg.lookX * dt, leftCarryY);
    }
}

static void __cdecl hPoll() {
    ((void(__cdecl *)())0x53fba0)();
    DisplayFrame();
    GamepadFrame();
}

// The game applies its own per-axis deadzone d and rescales, v -> (|v| - d) / (1 - d).
// Pre-compensate so the value the game ends up with is exactly v.
static float ThroughDeadzone(float v, float d) {
    return v == 0 ? 0 : copysignf(d + fabsf(v) * (1 - d), v);
}

// Each of the player's shots leaves the weapon's own rumble strength (0..1) in the weapon state of
// the hand that fired (0x529a1d). It was meant for the "Fire" and "Fire&Hit" vibration modes, of
// which the PC version only has the texts: nothing reads it. Taken here under the conditions the
// game sets for the rest (0x53f270: normal play, Vibration on; above 0.1, as at 0x59da8d).
static int ShotRumble() {
    uintptr_t player = Mem<uintptr_t>(0xa1d63c);
    int level = 0;
    if (!player || Mem<int>(0xa2bd34) != 5 || !Mem<int>(0x87c5cc)) return 0;
    for (uintptr_t hand : {0x220, 0x584}) {
        float &shot = Mem<float>(player + hand + 0xd0);
        if (!(shot > 0.1f)) continue;
        if ((int)(shot * 127) > level) level = (int)(shot * 127);
        shot = 0;
    }
    return level;
}

// The game stops running frames when its window loses focus (0x416e70), so neither the hold below
// nor SDL's own time limit would end a buzz. Stopped here, in the sound pause of that handler.
static void __cdecl hDeactivate() {
    PadRumble(0, 0, 0);
    ((void(__cdecl *)())0x60bff0)();
}

static void MergeGamepad(GamePad *pad) {
    // The game sets pad->rumble during the previous frame's logic and clears it right after
    // this input update (0x43c378). A hit fades out within about 6 frames, too short for a motor
    // to be felt, so each level is held for 0.2 s unless a stronger one comes.
    static int level;
    static DWORD until;
    if (g_cfg.rumble && g_cfg.pad) {
        DWORD now = GetTickCount();
        int want = ShotRumble();
        if (pad->rumble > want) want = pad->rumble;
        if ((want && want >= level) || (level && (int)(now - until) >= 0)) {
            level = want;
            until = now + 200;
            PadRumble(level / 127.0f, level / 127.0f, 300);
        }
    }
    if (!g_have) return;

    pad->cur |= g_bits;
    if (!Capturing()) { // the builder reports no edges while the controls menu waits for a key
        pad->pressed = pad->cur & ~pad->prev;
        pad->released = pad->prev & ~pad->cur;
    }

    // Left stick, unless the keyboard is already pushing that axis harder.
    float x = ThroughDeadzone(g_st.lx, pad->deadzone), y = ThroughDeadzone(-g_st.ly, pad->deadzone);
    if (fabsf(x) > fabsf(pad->axis[1])) pad->axis[1] = x;
    if (fabsf(y) > fabsf(pad->axis[2])) pad->axis[2] = y;

    if (g_cfg.padLog) {
        static uint32_t last;
        if (pad->cur != last)
            Log("game pad 0: cur %08X pressed %08X released %08X", last = pad->cur, pad->pressed, pad->released);
    }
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

    // Space, Tab, mouse buttons; on the gamepad: bottom face button, Start, triggers.
    const uint32_t kSkipKeys = JOY_DOWN2 | JOY_START | JOY_L2 | JOY_R2;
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
    MergeGamepad(pad);
    if (g_cfg.skipCutscenes) CutsceneSkip(pad);
}

void InputInit() {
    RetargetCall(0x53f8f2, 0x53fba0, hPoll);
    RetargetCall(0x416f84, 0x60bff0, hDeactivate);
    RetargetCall(0x53f8b2, 0x540830, hBuildPad);
    if (!g_cfg.pad) return;
    // Story levels give the player fixed profile flags (0x8d, 0x59e194) without the vibration
    // bits 0x30, which the player's own rumble (hits taken, falls, explosions) asks for at 0x59dab2. The
    // Vibration option is tested later, in the setter 0x53f270.
    if (g_cfg.rumble) PatchBytes(0x59dab2, {0x75, 0x3d}, {0x90, 0x90});
    // While the player is tranquillised, the drain (damage type 0x31) sets a near-zero rumble strength
    // every tick, over that of the dart itself and of later hits. Return before it does.
    if (g_cfg.rumble) PatchBytes(0x5dee6e, {0xd9, 0x44, 0x24, 0x04}, {0xc3});

    oPromptName = (decltype(oPromptName))Hook(0x53fde0, {0x8b, 0x44, 0x24, 0x04, 0x33, 0xc9}, hPromptName);
    if (!oPromptName) oPromptName = (decltype(oPromptName))0x53fde0;

    oStickPhrase = (decltype(oStickPhrase))Hook(0x53fea0, {0x8b, 0x44, 0x24, 0x04, 0x48}, hStickPhrase);

    // Icon pack: all or nothing.
    if (Check(0x6121a3, {0xe8, 0x00, 0x34, 0x1a, 0x00}) && Check(0x6121ba, {0x83, 0xf8, 0x09}) &&
        Check(0x6109ed, {0x83, 0xf8, 0x09}) && Check(0x612218, {0xe8, 0x03, 0xda, 0xdf, 0xff}) &&
        Check(0x612299, {0xe8, 0x82, 0xd9, 0xdf, 0xff}) &&
        (oExpand = (decltype(oExpand))Hook(0x610260, {0x53, 0x8b, 0x5c, 0x24, 0x08}, hExpand)) &&
        JumpTo(0x6121cc, {0x8b, 0x34, 0x85, 0xa0, 0xd4, 0xa0, 0x00}, hIconHandle)) {
        RetargetCall(0x6121a3, 0x7b55a8, hIsIconCode);
        Set<uint8_t>(0x6121bc, 16);
        Set<uint8_t>(0x6109ef, 16);
        RetargetCall(0x612218, 0x40fc20, hIconBind);
        RetargetCall(0x612299, 0x40fc20, hIconUnbind);
        g_packIcons = true;
    }

    // Menus: all or nothing, the pieces depend on each other.
    if (Check(0x4b2230, {0xa1, 0x90, 0x71, 0xa5, 0x00}) && Check(0x4b9490, {0x53, 0x55, 0x56, 0x57, 0x33, 0xc0}) &&
        RetargetCall(0x4b513f, 0x53ef00, hMenuHeld)) {
        oMenuReset = (decltype(oMenuReset))Hook(0x4b9490, {0x53, 0x55, 0x56, 0x57, 0x33, 0xc0}, hMenuReset);
        JumpTo(0x4b2230, {0xa1, 0x90, 0x71, 0xa5, 0x00}, hEnableCursor);
        RetargetCall(0x4ba7cc, 0x53efa0, hMenuConsumeBack);
    }
    RetargetCall(0x5d10cc, 0x53fd00, hPointerClick);
    RetargetCall(0x5d1121, 0x53f100, hPointerAxis);
    RetargetCall(0x58378a, 0x53ef40, hPdaPressed);
    RetargetCall(0x581e8b, 0x53fda0, hScrollWheel);
    if (Mem<uintptr_t>(0x87c764) == 0x4a9840) Set<uintptr_t>(0x87c764, (uintptr_t)hSoundMenu);
    if (Mem<uintptr_t>(0x87c834) == 0x4ab7c0) Set<uintptr_t>(0x87c834, (uintptr_t)hSoundMenu);
    if (Mem<uintptr_t>(0x87c774) == 0x4a9d20) Set<uintptr_t>(0x87c774, (uintptr_t)hVideoMenu);
    if (Mem<uintptr_t>(0x87c784) == 0x4aa120) Set<uintptr_t>(0x87c784, (uintptr_t)hControlsMenu);
    if (Check(0x60eb42, {0xe8}) && Check(0x60ece6, {0xe8}) && Check(0x60eb73, {0xe8}) && Check(0x60ee2d, {0xe8})) {
        RetargetCall(0x60eb42, 0x60dea0, hSampleVolume), RetargetCall(0x60ece6, 0x60dea0, hSampleVolume);
        RetargetCall(0x60eb73, 0x60e850, hFalloff), RetargetCall(0x60ee2d, 0x60e850, hFalloff);
    }
    if (Check(0x585499, {0xe8}) && RetargetCall(0x60c98b, 0x60dea0, hStreamVolume)) RetargetCall(0x585499, 0x60dea0, hStreamVolume);
    JumpTo(0x4a1540, {0xa1, 0x90, 0x71, 0xa5, 0x00}, hScreenPressed);
    if (g_cfg.padLog) { // after every RetargetCall above: those check the call's original target
        oHeld = (decltype(oHeld))Hook(0x53ef00, {0xa1, 0x04, 0x52, 0x96, 0x00}, hTraceHeld);
        oPressed = (decltype(oPressed))Hook(0x53ef40, {0xa1, 0x04, 0x52, 0x96, 0x00}, hTracePressed);
    }
    if (RetargetCall(0x5c64a1, 0x53fd20, hFlickX)) {
        RetargetCall(0x5c64b3, 0x53fd60, hFlickY);
        RetargetCall(0x5c64ba, 0x53fd60, hFlickY);
    }
    RetargetCall(0x4c247e, 0x4a1540, hNameCancel);
    RetargetCall(0x4c24c0, 0x416340, hNameChar);
}
