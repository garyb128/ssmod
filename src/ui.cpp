// In-level HUD and text scaling.
//
// The HUD, hint boxes and subtitles are laid out in fixed pixels sized for a 640x480 screen,
// so at high resolutions they are tiny. Those passes are run against a virtual screen of
// (W/s) x (H/s): the screen-size globals and the current view rectangle are divided by s for
// the duration of the pass, and every pre-transformed (XYZRHW) vertex the pass emits through
// the immediate-mode layer (Begin 0x40dcf0 locks, End 0x40e100 draws) is multiplied by s.
// Edge and centre anchoring survive because the edges themselves are virtual. Front-end
// menus never reach these passes (they render into a texture) and are left alone.
#include <utility>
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

static float g_hud; // scale while inside a virtualised pass, else 0

static void __cdecl OnEnd(uintptr_t ret) {
    unsigned fvf = Mem<unsigned>(0x8dafa0);
    int count = Mem<int>(0x8daf14);
    if (!g_cfg.uiStats) return;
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
    if (g_cfg.uiStats) {
        Record(ret, x0 <= 1 && x1 >= w - 1, z0, z1, x0, x1);
        DumpSites();
    }
}

// ---- virtual screen ----

static int g_depth;
static uintptr_t g_rets[16];
static int g_saved[12], *g_view;

static float Scale() {
    float u = g_cfg.uiScale;
    if (u > 1.4f && Mem<int>(0xa246dc) == 0x68) u = 1.4f; // credits: the longest page is 320 lines high
    return u * Mem<int>(0x872504) / 480.0f;
}

static void __cdecl VsEnter(uintptr_t ret) {
    g_rets[g_depth & 15] = ret;
    if (g_depth++) return;
    float s = Scale();
    if (s <= 1.01f) return;
    int *wh = &Mem<int>(0x872500);
    g_view = Mem<int *>(0xa0a628); // x0, x1, cx, x1+1, halfW, y0, y1, cy, y1+1, halfH
    g_saved[0] = wh[0], g_saved[1] = wh[1];
    wh[0] = (int)(wh[0] / s), wh[1] = (int)(wh[1] / s);
    if (g_view)
        for (int i = 0; i < 10; i++) g_saved[2 + i] = g_view[i], g_view[i] = (int)(g_view[i] / s);
    g_hud = s;
}

static uintptr_t __cdecl VsLeave() {
    if (--g_depth == 0 && g_hud) {
        Mem<int>(0x872500) = g_saved[0], Mem<int>(0x872504) = g_saved[1];
        if (g_view)
            for (int i = 0; i < 10; i++) g_view[i] = g_saved[2 + i];
        g_hud = 0;
    }
    return g_rets[g_depth & 15];
}

// Runs `target` (any calling convention, any arguments) inside the virtual screen.
#define VIRTUAL(name, target)                                   \
    static void *target;                                        \
    static __declspec(naked) void name() {                      \
        __asm { pushad }                                        \
        __asm { pushfd }                                        \
        __asm { push dword ptr [esp + 36] }                     \
        __asm { call VsEnter }                                    \
        __asm { add esp, 4 }                                    \
        __asm { popfd }                                         \
        __asm { popad }                                         \
        __asm { add esp, 4 }                                    \
        __asm { call target }                                   \
        __asm { sub esp, 4 }                                    \
        __asm { pushad }                                        \
        __asm { pushfd }                                        \
        __asm { call VsLeave }                                    \
        __asm { mov [esp + 36], eax }                           \
        __asm { popfd }                                         \
        __asm { popad }                                         \
        __asm { ret }                                           \
    }
// The reverse: runs `target` on the real screen from inside a virtualised pass.
static uintptr_t g_realRet;
static float g_suspended;
static void __cdecl VsSuspend(uintptr_t ret) {
    g_realRet = ret;
    if (!g_hud) return;
    g_suspended = g_hud;
    for (int i = 0; i < 2; i++) std::swap(g_saved[i], (&Mem<int>(0x872500))[i]);
    if (g_view)
        for (int i = 0; i < 10; i++) std::swap(g_saved[2 + i], g_view[i]);
    g_hud = 0;
}
static uintptr_t __cdecl VsResume() {
    if (g_suspended) {
        for (int i = 0; i < 2; i++) std::swap(g_saved[i], (&Mem<int>(0x872500))[i]);
        if (g_view)
            for (int i = 0; i < 10; i++) std::swap(g_saved[2 + i], g_view[i]);
        g_hud = g_suspended, g_suspended = 0;
    }
    return g_realRet;
}
#define REAL(name, target)                                      \
    static __declspec(naked) void name() {                      \
        __asm { pushad }                                        \
        __asm { pushfd }                                        \
        __asm { push dword ptr [esp + 36] }                     \
        __asm { call VsSuspend }                                \
        __asm { add esp, 4 }                                    \
        __asm { popfd }                                         \
        __asm { popad }                                         \
        __asm { add esp, 4 }                                    \
        __asm { mov eax, target }                               \
        __asm { call eax }                                      \
        __asm { sub esp, 4 }                                    \
        __asm { pushad }                                        \
        __asm { pushfd }                                        \
        __asm { call VsResume }                                 \
        __asm { mov [esp + 36], eax }                           \
        __asm { popfd }                                         \
        __asm { popad }                                         \
        __asm { ret }                                           \
    }
REAL(hBlurA, 0x4d2df0) // cinematic screen effects, drawn inside the subtitle pass
REAL(hBlurB, 0x4d3060)

VIRTUAL(hHud, oHud)             // 0x638200 HUD root
VIRTUAL(hHudExtra, oHudExtra)   // 0x61e860 corner indicator
VIRTUAL(hSubtitles, oSubtitles) // 0x542d80 subtitles and letterbox text
VIRTUAL(hCaption, oCaption)     // 0x5443b0 level caption (place and date, bottom left)
// Credits ("level" 0x68, from the menu and after the last level): still pages over a slide show.
// Only the text: its layout step centres the page on the view's height, the draw places it.
VIRTUAL(hCreditsLayout, oCreditsLayout) // 0x4c6760
VIRTUAL(hCreditsText, oCreditsText)     // 0x4c6a00
VIRTUAL(hLoadBar, oLoadBar)             // 0x615ea0 loading bar, unlit, on the fade to black
VIRTUAL(hLoadFill, oLoadFill)           // 0x615fc0 and while loading
// Menu over the level: game over, mission aborted. Its update (0x57c7e0) hands the menu system a pixel rectangle taken
// from the real view, then the menu update lays out, moves the cursor and hit-tests in that
// rectangle, and the draw uses the cached layout. Give it the virtual rectangle and run
// update, draw and cursor in the virtual screen so all three agree.
VIRTUAL(hMenuUpdate, oMenuUpdate) // 0x4ba2f0
VIRTUAL(hMenuDraw, oMenuDraw)     // 0x4b7e10
VIRTUAL(hMenuCursor, oMenuCursor) // 0x57cc50
static void __cdecl DivRect(float *r) {
    float s = Scale();
    if (s > 1.01f)
        for (int i = 0; i < 4; i++) r[i] /= s;
}
#define RECT_ARGS(name, target)                                 \
    static __declspec(naked) void name() {                      \
        __asm { pushad }                                        \
        __asm { lea eax, [esp + 36] }                           \
        __asm { push eax }                                      \
        __asm { call DivRect }                                  \
        __asm { add esp, 4 }                                    \
        __asm { popad }                                         \
        __asm { mov eax, target }                               \
        __asm { jmp eax }                                       \
    }
RECT_ARGS(hMenuRectA, 0x4b2200)
RECT_ARGS(hMenuRectB, 0x4b6440)
// The menu is built as it opens, before that first update, and the build stores the height of each
// row as a share of the rectangle: until then the real screen, or the 256x256 of the PDA if it was
// used, so the rows did not fit the text.
static void __cdecl hMenuOpen() {
    ((void(__cdecl *)())0x57bfc0)();
    float s = g_hud ? 1 : Scale(); // inside a pass the size is virtual already
    if (s <= 1.01f) s = 1;
    float w = Mem<int>(0x872500) / s, h = Mem<int>(0x872504) / s;
    Mem<int>(0xa57190) = 0; // the menu screen in use, as the update sets it
    for (uintptr_t set : {0x4b2200, 0x4b6440}) ((void(__cdecl *)(float, float, float, float))set)(0, 0, w, h);
}

VIRTUAL(hHints, oHints)         // 0x63a480 hint box layout (target Y from the view bottom)
VIRTUAL(hMessage, oMessage)     // 0x639b50 creates a hint box (stores its centre)
VIRTUAL(hMessage2, oMessage2)   // 0x639db0 likewise

static void __cdecl ScaleVerts() {
    unsigned fvf = Mem<unsigned>(0x8dafa0);
    int count = Mem<int>(0x8daf14);
    if ((fvf & 0xE) != 4 || Mem<int>(0x8daf6c) || !g_verts || count <= 0) return;
    int stride = ((int(__stdcall *)(unsigned))0x67c721)(fvf);
    // Screen effects drawn in the same pass (cinematic blur/feedback) sample a copy of the
    // frame, with texture coordinates derived from the same virtual pixel positions: those
    // must grow with the quad or the effect shows only the top-left 1/s of the image.
    int tex = Mem<int>(0x8da4d0);
    bool frameCopy = (fvf & 0xF00) == 0x100 && stride >= 24 &&
                     (tex == Mem<int>(0x8da4e0) || tex == Mem<int>(0x8da4e4) || tex == Mem<int>(0x8da4e8));
    for (int i = 0; i < count; i++) {
        auto *v = (Vtx *)(g_verts + i * stride);
        v->x *= g_hud, v->y *= g_hud;
        if (frameCopy) {
            auto *uv = (float *)((uint8_t *)v + stride - 8);
            uv[0] *= g_hud, uv[1] *= g_hud;
        }
    }
}

static void __cdecl ScaleScissor(int *r) {
    for (int i = 0; i < 4; i++) r[i] = (int)(r[i] * g_hud);
}
static void *oScissor;
static __declspec(naked) void hScissor() {
    __asm {
        cmp dword ptr g_hud, 0
        je done
        pushad
        lea eax, [esp + 36]
        push eax
        call ScaleScissor
        add esp, 4
        popad
    done:
        jmp oScissor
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
        cmp dword ptr g_hud, 0
        je skip
        call ScaleVerts
    skip:
        popfd
        popad
        jmp oEnd
    }
}

// Title screen prompt ("Press SPACE key", text table +0x62bc), drawn by 0x4a3580 straight to
// the screen in a fixed-pixel font: centred, 80% down the view, through 0x613130(x, y, text,
// colour, alpha) at 0x4a36f4. Drawn in the virtual screen instead, and with the pad in use
// it shows the console line "Press START" (+0x598); the screen takes Start, A or Enter.
static bool g_vsReady;
static void __cdecl hTitlePrompt(float x, float y, const char *text, unsigned colour, int alpha) {
    auto table = Mem<uintptr_t>(0x90a338);
    if (PadActive() && table) text = Mem<const char *>(table + 0x598);
    if (g_vsReady) VsEnter(0);
    if (int *view = Mem<int *>(0xa0a628)) {
        x = (view[3] - ((float(__cdecl *)(const char *))0x611940)(text)) * 0.5f;
        y = (view[8] - ((float(__cdecl *)(const char *))0x6119a0)(text)) * 0.8f;
    }
    ((void(__cdecl *)(float, float, const char *, unsigned, int))0x613130)(x, y, text, colour, alpha);
    if (g_vsReady) VsLeave();
}

// Tutorial lines are wrapped once, when level code sets them (0x62fe80, to the screen width less
// 40), but drawn in the HUD pass, so they need the virtual width. An expiring line is set from
// inside that pass, where the width is virtual already.
static int __cdecl hTutorialWidth() {
    float s = Scale();
    if (g_hud || s <= 1.01f) s = 1;
    int radar = g_cfg.radar ? 140 * Mem<int>(0x872504) / 480 : 0; // it covers the right end of these lines
    return (int)((Mem<int>(0x872500) - radar) / s);
}

void UiInit() {
    RetargetCall(0x4a36f4, 0x613130, hTitlePrompt);
    if (!g_cfg.uiScale && !g_cfg.uiStats) return;
    oEnd = Hook(0x40e100, {0xa1, 0xa4, 0xaf, 0x8d, 0x00}, hEnd);
    if (!oEnd || !RetargetCall(0x40de69, 0x40ca00, hLock) || !g_cfg.uiScale) return;
    oScissor = Hook(0x40d3a0, {0x8b, 0x4c, 0x24, 0x0c, 0x8b, 0x44, 0x24, 0x10}, hScissor);
    if (!oScissor) return;
    g_vsReady = true;
    oHud = (void *)0x638200, oHudExtra = (void *)0x61e860, oSubtitles = (void *)0x542d80;
    RetargetCall(0x545011, 0x638200, hHud);
    RetargetCall(0x545016, 0x61e860, hHudExtra);
    RetargetCall(0x546163, 0x542d80, hSubtitles);
    oCaption = (void *)0x5443b0; // tail-jumped to after the subtitles
    JumpTo(0x546168, {0xe9, 0x43, 0xe2, 0xff, 0xff}, hCaption);
    JumpTo(0x54634c, {0xe9, 0x5f, 0xe0, 0xff, 0xff}, hCaption);
    oCreditsLayout = (void *)0x4c6760, oCreditsText = (void *)0x4c6a00;
    if (Check(0x4c6e7f, {0xe8, 0x7c, 0xfb, 0xff, 0xff}) && JumpTo(0x4c6e0d, {0xe9, 0x4e, 0xf9, 0xff, 0xff}, hCreditsLayout))
        RetargetCall(0x4c6e7f, 0x4c6a00, hCreditsText); // both or neither
    oLoadBar = (void *)0x615ea0, oLoadFill = (void *)0x615fc0;
    RetargetCall(0x4aeeb8, 0x615ea0, hLoadBar);
    RetargetCall(0x6163e1, 0x615fc0, hLoadFill);
    oMenuUpdate = (void *)0x4ba2f0, oMenuDraw = (void *)0x4b7e10, oMenuCursor = (void *)0x57cc50;
    if (Check(0x57c934, {0xe8, 0xc7, 0x58, 0xf3, 0xff}) && Check(0x57c958, {0xe8, 0xe3, 0x9a, 0xf3, 0xff}) &&
        Check(0x57ca10, {0xe8, 0xdb, 0xd8, 0xf3, 0xff}) && Check(0x57ce2a, {0xe8, 0xe1, 0xaf, 0xf3, 0xff}) &&
        Check(0x57ce39, {0xe9, 0x12, 0xfe, 0xff, 0xff}) && RetargetCall(0x57c10e, 0x57bfc0, hMenuOpen)) { // all or nothing
        RetargetCall(0x57c934, 0x4b2200, hMenuRectA);
        RetargetCall(0x57c958, 0x4b6440, hMenuRectB);
        RetargetCall(0x57ca10, 0x4ba2f0, hMenuUpdate);
        RetargetCall(0x57ce2a, 0x4b7e10, hMenuDraw);
        JumpTo(0x57ce39, {0xe9, 0x12, 0xfe, 0xff, 0xff}, hMenuCursor);
    }
    oHints = (void *)0x63a480;
    JumpTo(0x630340, {0xe9, 0x3b, 0xa1, 0x00, 0x00}, hHints);
    RetargetCall(0x542dde, 0x4d2df0, hBlurA);
    RetargetCall(0x542e09, 0x4d3060, hBlurB);
    if (Check(0x62feae, {0xa1, 0x00, 0x25, 0x87, 0x00})) { // mov eax, [0x872500] -> call
        Set<uint8_t>(0x62feae, 0xe8);
        Set<int32_t>(0x62feaf, (int32_t)((uintptr_t)hTutorialWidth - 0x62feb3));
    }
    oMessage = Hook(0x639b50, {0x53, 0x55, 0x8b, 0x6c, 0x24, 0x14}, hMessage);
    oMessage2 = Hook(0x639db0, {0x8b, 0x44, 0x24, 0x0c, 0x8b, 0x4c, 0x24, 0x08}, hMessage2);
}
