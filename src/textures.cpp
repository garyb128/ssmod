// Replacement textures: loose files in ssmod_textures\ next to the exe, used in place of
// the ones in the pak files.
//
// The game loads a texture by name (0x413a60, "textures/misc/<name>.dds") or by id (0x413b70,
// "textures/%06x.dds"): it asks the file system for the size (0x49ddf0), gets the bytes, and
// 0x4133b0 hands them to D3DXCreateTextureFromFileInMemoryEx (0x6a845d, call at 0x4133f5).
// The image size D3DX reports is stored in the texture table and used for drawing, so a
// replacement of any resolution reports the original's size.
#include "mod.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

static const char *g_name; // file being loaded, set by the size query just before the create
static char g_dir[MAX_PATH];

static int __cdecl hFileSize(const char *name) {
    g_name = name;
    return ((int(__cdecl *)(const char *))0x49ddf0)(name);
}

using CreateFn = HRESULT(__stdcall *)(void *, const void *, UINT, UINT, UINT, UINT, DWORD, int, int, DWORD, DWORD, DWORD,
                                      UINT *, void *, void **);

static void *ReadReplacement(const char *name, UINT *size) {
    if (strncmp(name, "textures/", 9) != 0) return nullptr;
    const char *dot = strrchr(name, '.');
    if (!dot) return nullptr;
    for (const char *ext : {".dds", ".png"}) {
        char path[MAX_PATH * 2];
        snprintf(path, sizeof path, "%s%.*s%s", g_dir, int(dot - name - 9), name + 9, ext);
        FILE *f = fopen(path, "rb");
        if (!f) continue;
        fseek(f, 0, SEEK_END);
        long n = ftell(f);
        fseek(f, 0, SEEK_SET);
        void *buf = n > 0 ? malloc(n) : nullptr;
        if (buf && fread(buf, 1, n, f) != (size_t)n) free(buf), buf = nullptr;
        fclose(f);
        if (buf) {
            *size = n;
            return buf;
        }
    }
    return nullptr;
}

static HRESULT __stdcall hCreateTexture(void *dev, const void *data, UINT size, UINT w, UINT h, UINT mips, DWORD usage,
                                        int format, int pool, DWORD filter, DWORD mipFilter, DWORD key, UINT *info,
                                        void *palette, void **texture) {
    auto create = (CreateFn)0x6a845d;
    const char *name = g_name;
    g_name = nullptr;
    UINT newSize = 0;
    void *file = name && size >= 20 ? ReadReplacement(name, &newSize) : nullptr;
    if (file) {
        HRESULT hr = create(dev, file, newSize, w, h, mips, usage, format, pool, filter, mipFilter, key, info, palette, texture);
        free(file);
        if (SUCCEEDED(hr)) {
            if (info) { // D3DXIMAGE_INFO starts with Width, Height; a DDS header has height at +12, width at +16
                info[0] = ((const UINT *)data)[4];
                info[1] = ((const UINT *)data)[3];
            }
            Log("texture replaced: %s", name);
            return hr;
        }
        Log("texture replacement failed to load: %s (%08lX)", name, hr);
    }
    return create(dev, data, size, w, h, mips, usage, format, pool, filter, mipFilter, key, info, palette, texture);
}

void TexturesInit() {
    GetModuleFileNameA(nullptr, g_dir, MAX_PATH);
    if (char *slash = strrchr(g_dir, '\\')) strcpy(slash + 1, "ssmod_textures\\");
    if (GetFileAttributesA(g_dir) == INVALID_FILE_ATTRIBUTES) return; // no folder, nothing to replace
    RetargetCall(0x413af5, 0x49ddf0, hFileSize);
    RetargetCall(0x413bf6, 0x49ddf0, hFileSize);
    RetargetCall(0x4133f5, 0x6a845d, hCreateTexture);
    Log("replacement textures from %s", g_dir);
}
