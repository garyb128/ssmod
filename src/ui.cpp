// 2D / HUD correction in widescreen.
//
// The game lays out 2D in pixels, scaling x by screen width and y by screen height, so at
// wider-than-4:3 everything is stretched horizontally. All 2D goes through an immediate-mode
// layer: Begin (0x40dcf0) locks a vertex buffer, callers write pre-transformed (XYZRHW)
// vertices, End (0x40e100) draws them. At End, batches that do not span the full screen width
// are squeezed back to 4:3 proportions about the screen centre (and scaled by UIScale).
#include "mod.h"
#include <cfloat>

static uint8_t *g_verts; // start of the batch currently being built

static void *(__thiscall *const oLock)(void *, int, void *) = (decltype(oLock))0x40ca00;
static void *__fastcall hLock(void *self, void *, int count, void *p) {
    return g_verts = (uint8_t *)oLock(self, count, p);
}

struct Vtx { float x, y, z, rhw; };

// [Debug] UIStats=1: per End call site, what kind of batches it draws.
struct Site { uintptr_t ret; int n, wide; float zmin, zmax, xmin, xmax; };
static Site g_sites[128];
static void Record(uintptr_t ret, bool wide, float z0, float z1, float x0, float x1) {
    for (auto &s : g_sites) {
        if (s.ret && s.ret != ret) continue;
        if (!s.ret) s = {ret, 0, 0, FLT_MAX, -FLT_MAX, FLT_MAX, -FLT_MAX};
        s.n++;
        s.wide += wide;
        if (z0 < s.zmin) s.zmin = z0;
        if (z1 > s.zmax) s.zmax = z1;
        if (x0 < s.xmin) s.xmin = x0;
        if (x1 > s.xmax) s.xmax = x1;
        return;
    }
}
static void DumpSites() {
    static DWORD last;
    if (GetTickCount() - last < 10000) return;
    last = GetTickCount();
    for (auto &s : g_sites) {
        if (s.n) Log("ui %08X n=%d wide=%d z=%g..%g x=%g..%g", (unsigned)s.ret, s.n, s.wide, s.zmin, s.zmax, s.xmin, s.xmax);
        s.n = 0;
    }
}

static void __cdecl OnEnd(uintptr_t ret) {
    unsigned fvf = Mem<unsigned>(0x8dafa0);
    int count = Mem<int>(0x8daf14);
    if ((fvf & 0xE) != 4 /* D3DFVF_XYZRHW */ || Mem<int>(0x8daf6c) /* deferred list */ || !g_verts || count <= 0) return;
    int stride = ((int(__stdcall *)(unsigned))0x67c721)(fvf); // D3DXGetFVFVertexSize

    float w = (float)Mem<int>(0x872500), h = (float)Mem<int>(0x872504);
    float x0 = FLT_MAX, x1 = -FLT_MAX, z0 = FLT_MAX, z1 = -FLT_MAX;
    for (int i = 0; i < count; i++) {
        auto *v = (Vtx *)(g_verts + i * stride);
        if (v->x < x0) x0 = v->x;
        if (v->x > x1) x1 = v->x;
        if (v->z < z0) z0 = v->z;
        if (v->z > z1) z1 = v->z;
    }
    bool wide = x0 <= 1 && x1 >= w - 1; // fades, backdrops, screen effects: leave full-screen
    if (g_cfg.uiStats) {
        Record(ret, wide, z0, z1, x0, x1);
        DumpSites();
    }
    if (wide) return;

    float sy = g_cfg.uiScale, sx = sy;
    if (g_cfg.uiAspect && w * 3 > h * 4) sx *= h * 4 / (w * 3);
    if (sx == 1 && sy == 1) return;
    for (int i = 0; i < count; i++) {
        auto *v = (Vtx *)(g_verts + i * stride);
        v->x = w / 2 + (v->x - w / 2) * sx;
        v->y = h / 2 + (v->y - h / 2) * sy;
    }
}

static void *oEnd;
static __declspec(naked) void hEnd() {
    __asm {
        pushad
        pushfd
        push dword ptr [esp + 36] // return address of End's caller
        call OnEnd
        add esp, 4
        popfd
        popad
        jmp oEnd
    }
}

void UiInit() {
    if (!g_cfg.uiAspect && g_cfg.uiScale == 1 && !g_cfg.uiStats) return;
    oEnd = Hook(0x40e100, {0xa1, 0xa4, 0xaf, 0x8d, 0x00}, hEnd);
    if (oEnd) RetargetCall(0x40de69, 0x40ca00, hLock);
}
