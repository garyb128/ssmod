// Second Sight modernisation mod: dinput8.dll proxy.
// The game exe is fixed at base 0x400000 (no ASLR) and its .text is decrypted by the
// Steam stub at startup, so patches are applied from an early IAT hook once the code is readable.
#include "mod.h"
#include <cstdarg>
#include <cstdio>
#include <cstdlib>

Config g_cfg;
static char g_dir[MAX_PATH]; // game folder, with trailing backslash

void Log(const char *fmt, ...) {
    char path[MAX_PATH];
    snprintf(path, sizeof path, "%sssmod.log", g_dir);
    static bool first = true;
    FILE *f = fopen(path, first ? "w" : "a");
    first = false;
    if (!f) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

// ---- patch helpers -----------------------------------------------------------
bool Check(uintptr_t addr, std::initializer_list<uint8_t> expect) {
    if (!memcmp((void *)addr, expect.begin(), expect.size())) return true;
    Log("PATCH SKIPPED: unexpected bytes at %08X", (unsigned)addr);
    return false;
}

void Patch(uintptr_t addr, const void *data, size_t n) {
    DWORD old;
    VirtualProtect((void *)addr, n, PAGE_EXECUTE_READWRITE, &old);
    memcpy((void *)addr, data, n);
    VirtualProtect((void *)addr, n, old, &old);
}

bool PatchBytes(uintptr_t addr, std::initializer_list<uint8_t> expect, std::initializer_list<uint8_t> repl) {
    if (!Check(addr, expect)) return false;
    Patch(addr, repl.begin(), repl.size());
    return true;
}

static void WriteRel(uintptr_t addr, uint8_t op, void *target) {
    uint8_t buf[5] = {op};
    *(int32_t *)(buf + 1) = (int32_t)((uintptr_t)target - (addr + 5));
    Patch(addr, buf, 5);
}

bool RetargetCall(uintptr_t addr, uintptr_t oldTarget, void *fn) {
    if (Mem<uint8_t>(addr) != 0xE8 || addr + 5 + Mem<int32_t>(addr + 1) != oldTarget) {
        Log("PATCH SKIPPED: %08X is not a call to %08X", (unsigned)addr, (unsigned)oldTarget);
        return false;
    }
    WriteRel(addr, 0xE8, fn);
    return true;
}

bool JumpTo(uintptr_t addr, std::initializer_list<uint8_t> expect, void *fn) {
    if (!Check(addr, expect)) return false;
    WriteRel(addr, 0xE9, fn);
    return true;
}

void *Hook(uintptr_t addr, std::initializer_list<uint8_t> expect, void *fn) {
    if (!Check(addr, expect)) return nullptr;
    size_t len = expect.size();
    auto *tramp = (uint8_t *)VirtualAlloc(nullptr, len + 5, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    memcpy(tramp, (void *)addr, len);
    tramp[len] = 0xE9;
    *(int32_t *)(tramp + len + 1) = (int32_t)(addr + len - ((uintptr_t)tramp + len + 5));
    WriteRel(addr, 0xE9, fn);
    return tramp;
}

// ---- configuration -----------------------------------------------------------
static void LoadConfig() {
    char ini[MAX_PATH], buf[32];
    snprintf(ini, sizeof ini, "%sssmod.ini", g_dir);
    auto I = [&](const char *sec, const char *key, int def) { return (int)GetPrivateProfileIntA(sec, key, def, ini); };
    auto F = [&](const char *sec, const char *key, const char *def) {
        GetPrivateProfileStringA(sec, key, def, buf, sizeof buf, ini);
        return (float)atof(buf);
    };
    g_cfg.width = I("Display", "Width", 0);
    g_cfg.height = I("Display", "Height", 0);
    g_cfg.refresh = I("Display", "RefreshRate", 0);
    g_cfg.windowed = I("Display", "Windowed", 0);
    g_cfg.antiAliasing = I("Display", "AntiAliasing", 0);
    g_cfg.anisotropy = I("Display", "Anisotropy", 0);
    g_cfg.shadowSize = I("Display", "ShadowSize", 0);
    g_cfg.vsync = I("Display", "VSync", 1) != 0;
    g_cfg.widescreen = I("Display", "Widescreen", 1) != 0;
    g_cfg.uiScale = F("Display", "UIScale", "1.0");
    g_cfg.fov = F("Display", "FOV", "1.0");
    g_cfg.uiStats = I("Debug", "UIStats", 0) != 0;
    g_cfg.skipCutscenes = I("Game", "SkipCutscenes", 1) != 0;
    g_cfg.removeLetterboxing = I("Game", "RemoveLetterboxing", 1) != 0;
    g_cfg.skipIntro = I("Game", "SkipIntro", 1) != 0;
    g_cfg.grabRange = F("Game", "GrabRange", "1.14");
    g_cfg.grabCrouched = I("Game", "GrabCrouched", 0) != 0;
    g_cfg.pad = I("Gamepad", "Enabled", 1) != 0;
    g_cfg.invertY = I("Gamepad", "InvertY", 0) != 0;
    g_cfg.rumble = I("Gamepad", "Rumble", 1) != 0;
    g_cfg.pauseOnDisconnect = I("Gamepad", "PauseOnDisconnect", 1) != 0;
    g_cfg.buttonIcons = I("Gamepad", "ButtonIcons", 1);
    g_cfg.deadzone = F("Gamepad", "Deadzone", "0.15");
    g_cfg.lookX = F("Gamepad", "LookSpeedX", "1400");
    g_cfg.lookY = F("Gamepad", "LookSpeedY", "900");
    g_cfg.aimSpeed = F("Gamepad", "AimSpeed", "0.4");
    g_cfg.radar = I("Restored", "Radar", 0) != 0;
    g_cfg.bossLines = I("Restored", "BossLines", 1) != 0;
    g_cfg.johnLines = I("Restored", "JohnFightLines", 1) != 0;
    g_cfg.rainOnLens = I("Restored", "RainOnLens", 1) != 0;
    g_cfg.murmurs = I("Restored", "PatientMurmurs", 1) != 0;
    g_cfg.carryBodies = I("Restored", "CarryBodies", 0) != 0;
    g_cfg.musicDip = F("Restored", "MusicDip", "1.0");
    g_cfg.padLog = I("Debug", "PadLog", 0) != 0;
}

// ---- startup trigger ---------------------------------------------------------
// First bytes of the cfg loader at 0x416120 once decrypted; identifies the supported exe build.
static const uint8_t kSig[] = {0x68, 0x38, 0xC4, 0x7C, 0x00, 0x68, 0x28, 0xC4, 0x7C, 0x00};
static bool g_patched;

// GOG sells the same build without encryption, but with about 30 small edits in the code. These four
// clash with the mod, so the original bytes go back. The rest is replaced by the mod or does no harm.
static void UndoGogEdits() {
    if (Mem<uint8_t>(0x62fa43) != 0xe9) return; // Steam
    Log("GOG version");
    // Movie clock in raw counter ticks; the mod's timer counts in seconds, so no movie would advance.
    PatchBytes(0x62fa43, {0xe9, 0xfc, 0x2d, 0xdd, 0xff, 0x90, 0x90}, {0xdc, 0x8c, 0x24, 0xd8, 0x00, 0x00, 0x00});
    // Depth buffer of 8192x8192 at any resolution: 2 GB with 8x anti-aliasing.
    PatchBytes(0x417670, {0xb8, 0x00, 0x20, 0x00, 0x00}, {0xe8, 0x5b, 0xb9, 0xff, 0xff});
    PatchBytes(0x417680, {0xb8, 0x00, 0x20, 0x00, 0x00}, {0xe8, 0x4b, 0xb9, 0xff, 0xff});
    // Widescreen at five of the places DisplayInit changes.
    PatchBytes(0x44975b, {0xe9, 0xe4, 0x93, 0xfb, 0xff, 0x90}, {0xd8, 0x0d, 0x70, 0xcc, 0x7c, 0x00});
    PatchBytes(0x4f01cb, {0xe9, 0x15, 0x2a, 0xf1, 0xff, 0x90}, {0xd8, 0x0d, 0x7c, 0xad, 0x7d, 0x00});
    PatchBytes(0x4f11bd, {0xe9, 0x43, 0x1a, 0xf1, 0xff, 0x90}, {0xd8, 0x0d, 0x7c, 0xad, 0x7d, 0x00});
    PatchBytes(0x4f1b56, {0xe9, 0xcd, 0x10, 0xf1, 0xff, 0x90}, {0xd8, 0x0d, 0x7c, 0xad, 0x7d, 0x00});
    PatchBytes(0x58392f, {0xe9, 0x84, 0xf2, 0xe7, 0xff}, {0x68, 0xab, 0xaa, 0xaa, 0x3f});
}

static void TryPatch() {
    if (g_patched || memcmp((void *)0x416120, kSig, sizeof kSig)) return;
    g_patched = true;
    LoadConfig();
    Log("game code decrypted; applying patches");
    UndoGogEdits();
    TimingInit();
    DisplayInit();
    InputInit();
    UiInit();
    RestoreInit();
    GrabInit();
}

static BOOL(WINAPI *oGetVersionExA)(LPOSVERSIONINFOA);
static BOOL WINAPI hGetVersionExA(LPOSVERSIONINFOA p) {
    TryPatch();
    return oGetVersionExA(p);
}

// Replace an imported function of the main exe; returns the original.
static void *HookIAT(const char *dll, const char *func, void *repl) {
    BYTE *base = (BYTE *)GetModuleHandleA(nullptr);
    auto *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    auto &dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    for (auto *imp = (IMAGE_IMPORT_DESCRIPTOR *)(base + dir.VirtualAddress); imp->Name; imp++) {
        if (_stricmp((char *)base + imp->Name, dll) || !imp->OriginalFirstThunk) continue;
        auto *names = (IMAGE_THUNK_DATA *)(base + imp->OriginalFirstThunk);
        auto *slots = (IMAGE_THUNK_DATA *)(base + imp->FirstThunk);
        for (; names->u1.AddressOfData; names++, slots++) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
            if (strcmp(((IMAGE_IMPORT_BY_NAME *)(base + names->u1.AddressOfData))->Name, func)) continue;
            void *orig = (void *)slots->u1.Function;
            Patch((uintptr_t)&slots->u1.Function, &repl, sizeof repl);
            return orig;
        }
    }
    return nullptr;
}

// ---- dinput8 proxy -----------------------------------------------------------
extern "C" HRESULT WINAPI DirectInput8Create(HINSTANCE inst, DWORD ver, const GUID &iid, void **out, void *outer) {
    static HRESULT(WINAPI * real)(HINSTANCE, DWORD, const GUID &, void **, void *);
    if (!real) {
        char path[MAX_PATH];
        GetSystemDirectoryA(path, MAX_PATH);
        strcat_s(path, "\\dinput8.dll");
        real = (decltype(real))GetProcAddress(LoadLibraryA(path), "DirectInput8Create");
    }
    if (!g_patched) Log("WARNING: unsupported exe build, no patches applied");
    return real ? real(inst, ver, iid, out, outer) : E_FAIL;
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, void *) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst);
        GetModuleFileNameA(inst, g_dir, MAX_PATH);
        *(strrchr(g_dir, '\\') + 1) = 0;
        Log("ssmod loaded");
        oGetVersionExA = (decltype(oGetVersionExA))HookIAT("KERNEL32.dll", "GetVersionExA", hGetVersionExA);
        if (!oGetVersionExA) Log("WARNING: GetVersionExA import not found, no patches applied");
    }
    return TRUE;
}
