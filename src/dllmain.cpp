// Second Sight modernisation mod: dinput8.dll proxy.
// The game exe is fixed at base 0x400000 (no ASLR) and its .text is decrypted by the
// Steam stub at startup, so patches are applied from an early IAT hook once the code is readable.
#define WIN32_LEAN_AND_MEAN
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>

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

// ---- memory patch helpers -------------------------------------------------
void Patch(void *addr, const void *data, size_t n) {
    DWORD old;
    VirtualProtect(addr, n, PAGE_EXECUTE_READWRITE, &old);
    memcpy(addr, data, n);
    VirtualProtect(addr, n, old, &old);
}
template <class T> void Set(uintptr_t addr, T v) { Patch((void *)addr, &v, sizeof v); }
// Write "E8/E9 rel32" at addr; nops pads the rest of an overwritten instruction sequence.
void Detour(uintptr_t addr, void *target, bool call, int nops = 0) {
    BYTE buf[16];
    buf[0] = call ? 0xE8 : 0xE9;
    *(int *)(buf + 1) = (int)((uintptr_t)target - (addr + 5));
    memset(buf + 5, 0x90, nops);
    Patch((void *)addr, buf, 5 + nops);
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
            Patch(&slots->u1.Function, &repl, sizeof repl);
            return orig;
        }
    }
    return nullptr;
}

// ---- startup trigger ------------------------------------------------------
// First bytes of the cfg loader at 0x416120 once decrypted; identifies the supported exe build.
static const BYTE kSig[] = {0x68, 0x38, 0xC4, 0x7C, 0x00, 0x68, 0x28, 0xC4, 0x7C, 0x00};
static bool g_patched;

static void ApplyPatches() {
    Log("game code decrypted; applying patches");
}

static void TryPatch(const char *from) {
    if (g_patched) return;
    if (memcmp((void *)0x416120, kSig, sizeof kSig)) return;
    g_patched = true;
    Log("trigger: %s", from);
    ApplyPatches();
}

static BOOL(WINAPI *oGetVersionExA)(LPOSVERSIONINFOA);
static BOOL WINAPI hGetVersionExA(LPOSVERSIONINFOA p) {
    TryPatch("GetVersionExA");
    return oGetVersionExA(p);
}

// ---- dinput8 proxy --------------------------------------------------------
extern "C" HRESULT WINAPI DirectInput8Create(HINSTANCE inst, DWORD ver, const GUID &iid, void **out, void *outer) {
    static HRESULT(WINAPI * real)(HINSTANCE, DWORD, const GUID &, void **, void *);
    if (!real) {
        char path[MAX_PATH];
        GetSystemDirectoryA(path, MAX_PATH);
        strcat_s(path, "\\dinput8.dll");
        real = (decltype(real))GetProcAddress(LoadLibraryA(path), "DirectInput8Create");
    }
    TryPatch("DirectInput8Create");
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
        Log("GetVersionExA hook: %p", oGetVersionExA);
    }
    return TRUE;
}
