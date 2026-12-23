// Resolution override, windowed / vsync control, hor+ widescreen.
#include "mod.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <d3d9.h>

// The game derives its projection aspect as (H * 1/3) / (W * 1/4) and then multiplies by
// viewportW / viewportH, which pins a full-screen view to 4:3. Each of these sites loads the
// shared 1/3 constant; they are repointed to this value (0.25 * W / H) so the expression becomes 1.
static float g_aspectK = 1.0f / 3;

static const uintptr_t kAspectSites[] = {
    0x442f7f, 0x444c38, 0x448ad7, 0x44975b, 0x421ca0, 0x4223bc, 0x424775, 0x4c90d2, 0x4cab80, 0x4e0741, 0x4e0940,
    0x4e0b7d, 0x4e0e36, 0x4e489d, 0x4e4b61, 0x4e50ba, 0x505b65, 0x506ff0, 0x507dda, 0x52be9c, 0x5c3c3b,
};

// Three things drawn over the level at a projected point: the Telekinesis glow (0x4f0190), the
// marker on a psychic power's target (0x4f1170) and the gun's lock-on crosshair (0x4f1b40). They are
// sized as a fraction of the picture's width, with the height times (H / W) * 4/3 to suit a stretched
// 4:3 picture. Unstretched, that makes them too wide: the 4/3 becomes W / H, so they are as high as
// wide, and the size shrinks by the width the picture gained, so they stay as big next to people.
static float g_aspect = 4.0f / 3, g_glowSize = 0.25f, g_markerSize = 1.5f, g_crosshairSize = 0.5f;

// The PDA has a camera of its own, fixed at 4:3.
static void __cdecl hPdaProj(float *m, float, float fov, float zNear, float zFar) {
    ((void(__cdecl *)(float *, float, float, float, float))0x616e00)(m, g_aspect, fov, zNear, zFar);
}

static int &ScreenW() { return Mem<int>(0x872500); }
static int &ScreenH() { return Mem<int>(0x872504); }

// [Display] FOV: SetCamProj(near, far, aspect, fovDegrees), vertical field of view. Scaled
// through the tangent so the picture widens by exactly the factor at any base angle.
static void(__cdecl *oSetCamProj)(float, float, float, float);
// Cutscenes: cinematics (level flag 0x20000000, index 0x2d is the front-end loop) and script
// cutscenes ([0xa0a704] = owning script).
// Camera type at camera+0x218 (from the level's camera object), as logged in play:
// 14 fixed room camera, 15 dynamic camera, 0 first person, 24 the stick-steered psi camera
// (0x5a88b0), which keeps the framing of the camera it was entered from; 16 cinematic,
// 27 script cutscene, 3 front end. 13 is handled with 14 and 15 by the game and not seen yet.
// Factor on the tangent of the view angle for the camera in use.
//  - Cameras the player steers (15, 0) take the FOV setting; other types (24, 17, 19, 23...)
//    keep the framing of the camera they were entered from.
//  - Fixed room cameras (13, 14) are framed for 4:3, and the widescreen fix adds width, which
//    shows past the room at the sides. They are zoomed in until the sides match the 4:3
//    framing; the top and bottom are cropped.
//  - Cutscenes are staged for the 4:3 frame too: characters wait and pop in just outside it,
//    and things close to the camera are cut by the near plane there. They were letterboxed
//    to 16:9 inside that frame, so with the bars removed the same zoom shows exactly the
//    authored picture on a 16:9 screen. With the bars kept they are left alone.
static float FovK() {
    static bool free;
    auto cam = Mem<uintptr_t>(0xa7bb94);
    if (!cam) return 1;
    float zoom = g_cfg.widescreen && ScreenW() * 3 > ScreenH() * 4 ? ScreenH() * 4.0f / (ScreenW() * 3.0f) : 1;
    if (((Mem<unsigned>(0xa2beb8) & 0x20000000) && Mem<int>(0xa2beec) != 0x2d) || Mem<int>(0xa0a704))
        return g_cfg.removeLetterboxing ? zoom : 1;
    int type = Mem<int>(cam + 0x218);
    if (type == 3) return 1;
    if (type == 13 || type == 14) free = false;
    else if (type == 15 || type == 0) free = true;
    if (free) return g_cfg.fov > 0 ? g_cfg.fov : 1;
    return zoom;
}
static float ScaleFov(float fov) {
    float k = FovK();
    if (k == 1) return fov;
    const float kHalfRad = 3.14159265f / 360;
    float f = atanf(tanf(fov * kHalfRad) * k) / kHalfRad;
    return f > 1 && f < 170 ? f : fov;
}
static void __cdecl hSetCamProj(float zNear, float zFar, float aspect, float fov) {
    // Camera type (camera+0x218, from the level's camera object), logged to tell the fixed
    // room cameras from the free one.
    static int lastType = -1, lines;
    auto cam = Mem<uintptr_t>(0xa7bb94);
    if (cam && Mem<int>(cam + 0x218) != lastType && lines < 200) {
        lines++;
        Log("camera: type %d, flags %08X, fov %.1f", lastType = Mem<int>(cam + 0x218), Mem<unsigned>(cam + 0x21c), fov);
    }
    oSetCamProj(zNear, zFar, aspect, ScaleFov(fov));
}
// The culling frustum is built separately (0x442f40(camera, planes), call at 0x44a4f6) from the
// camera's own angle at +0x374, so it has to see the widened angle too or the level is
// culled at the edges of the picture.
static void __cdecl hCullFrustum(uintptr_t cam, void *planes) {
    float &fov = Mem<float>(cam + 0x374), saved = fov;
    fov = ScaleFov(saved);
    ((void(__cdecl *)(uintptr_t, void *))0x442f40)(cam, planes);
    fov = saved;
}
// The room renderer 0x436bd0 draws its depth-biased layers (0x4c9040, 0x4cab00) with a
// projection of their own, built from the camera's angle at +0x374 (near and far * 1.005).
// Both load the angle with a 6-byte fld, replaced by a call that leaves the widened angle on
// the FPU stack instead.
static float __cdecl CamFov() { return ScaleFov(Mem<float>(Mem<uintptr_t>(0xa7bb94) + 0x374)); }
__declspec(naked) static void hLoadCamFov() {
    __asm {
        push eax
        push ecx
        push edx
        call CamFov
        pop edx
        pop ecx
        pop eax
        ret
    }
}
static void CallAt(uintptr_t addr, std::initializer_list<uint8_t> expect, void *fn) { // 6-byte site
    if (!Check(addr, expect)) return;
    uint8_t code[6] = {0xe8, 0, 0, 0, 0, 0x90};
    int32_t rel = (int32_t)((uintptr_t)fn - (addr + 5));
    memcpy(code + 1, &rel, 4);
    Patch(addr, code, sizeof code);
}

// [Display] Windowed=2: a windowed device at the desktop resolution in a window with no frame
// that covers the screen. DXUT gives its window a caption and border; they are taken off
// before the device is made and again whenever they come back.
static BOOL CALLBACK FindGameWindow(HWND w, LPARAM out) {
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (pid != GetCurrentProcessId() || GetWindow(w, GW_OWNER)) return TRUE;
    *(HWND *)out = w;
    return FALSE;
}
static void Borderless() {
    static HWND wnd;
    if (!wnd || !IsWindow(wnd)) {
        wnd = nullptr;
        EnumWindows(FindGameWindow, (LPARAM)&wnd);
    }
    if (!wnd) return;
    LONG style = GetWindowLongA(wnd, GWL_STYLE);
    if (!(style & (WS_CAPTION | WS_THICKFRAME))) return;
    SetWindowLongA(wnd, GWL_STYLE, (style & ~WS_OVERLAPPEDWINDOW) | WS_POPUP);
    SetWindowPos(wnd, HWND_TOP, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), SWP_FRAMECHANGED);
    Log("borderless: frame removed, window set to %dx%d", GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
}

// [Display] Anisotropy: the device's SetSamplerState (vtable slot 69) is replaced so that every
// linear minification filter becomes anisotropic at the configured level.
static HRESULT(__stdcall *oSetSamplerState)(IDirect3DDevice9 *, DWORD, D3DSAMPLERSTATETYPE, DWORD);
static HRESULT __stdcall hSetSamplerState(IDirect3DDevice9 *dev, DWORD sampler, D3DSAMPLERSTATETYPE type, DWORD value) {
    if (type == D3DSAMP_MINFILTER && value == D3DTEXF_LINEAR) {
        oSetSamplerState(dev, sampler, D3DSAMP_MAXANISOTROPY, g_cfg.anisotropy);
        value = D3DTEXF_ANISOTROPIC;
    }
    return oSetSamplerState(dev, sampler, type, value);
}

// [Display] AntiAliasing. The game makes its own screen-sized depth buffer (0x417610,
// CreateDepthStencilSurface with multisample type 0 pushed at 0x41766b) and keeps it bound while
// it draws into its effect textures. Direct3D needs the depth buffer and the render target to have
// the same sample count, so the game's buffer is made with the back buffer's count, and a spare
// buffer without multisampling is bound whenever the target is a plain texture.
static bool g_camHooks; // the projection hooks are in
static int g_msaa; // sample count the device was made with
static IDirect3DSurface9 *g_spareDepth;
static UINT g_spareW, g_spareH;
static HRESULT(__stdcall *oSetRenderTarget)(IDirect3DDevice9 *, DWORD, IDirect3DSurface9 *);
static HRESULT(__stdcall *oSetDepth)(IDirect3DDevice9 *, IDirect3DSurface9 *);
static HRESULT(__stdcall *oReset)(IDirect3DDevice9 *, D3DPRESENT_PARAMETERS *);

template <typename T> static void Drop(T *&p) {
    if (p) p->Release();
    p = nullptr;
}

static void MatchDepth(IDirect3DDevice9 *dev) {
    IDirect3DSurface9 *rt = nullptr, *ds = nullptr;
    if (FAILED(dev->GetRenderTarget(0, &rt)) || !rt) return;
    if (SUCCEEDED(dev->GetDepthStencilSurface(&ds)) && ds) {
        D3DSURFACE_DESC r, d;
        rt->GetDesc(&r);
        ds->GetDesc(&d);
        if (r.MultiSampleType != d.MultiSampleType) {
            if (r.MultiSampleType != D3DMULTISAMPLE_NONE) {
                if (auto main = Mem<IDirect3DSurface9 *>(0x8dd10c)) oSetDepth(dev, main);
            } else {
                if (g_spareDepth && (g_spareW < r.Width || g_spareH < r.Height)) {
                    g_spareDepth->Release();
                    g_spareDepth = nullptr;
                }
                if (!g_spareDepth) {
                    g_spareW = r.Width > (UINT)ScreenW() ? r.Width : ScreenW();
                    g_spareH = r.Height > (UINT)ScreenH() ? r.Height : ScreenH();
                    dev->CreateDepthStencilSurface(g_spareW, g_spareH, d.Format, D3DMULTISAMPLE_NONE, 0, TRUE, &g_spareDepth, nullptr);
                }
                if (g_spareDepth && SUCCEEDED(oSetDepth(dev, g_spareDepth)))
                    dev->Clear(0, nullptr, D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, 0, 1.0f, 0);
            }
        }
        ds->Release();
    }
    rt->Release();
}

// Two effects draw a character into the screen-sized texture [0x9417a0] against the depth of the
// scene, so that walls hide it, then lay the texture over the picture with no depth test: a
// projection (0x4ec760) and Charm (0x4ec260). The spare buffer is empty, so projections showed
// through walls. For these a multisampled surface stands in for the texture, the scene's depth
// stays bound, and the surface is copied into the texture when the game sets its next target.
static bool g_wantScene; // the target being set is one of those
static IDirect3DSurface9 *g_standIn, *g_standInFor;

static bool UseStandIn(IDirect3DDevice9 *dev, IDirect3DSurface9 *texture) {
    static bool failed;
    IDirect3DSurface9 *rt = nullptr;
    if (failed || FAILED(dev->GetRenderTarget(0, &rt)) || !rt) return false;
    D3DSURFACE_DESC r, t;
    rt->GetDesc(&r);
    rt->Release();
    texture->GetDesc(&t);
    // The picture for a monitor in the level is itself drawn into a plain texture: left as it is.
    if (r.MultiSampleType == D3DMULTISAMPLE_NONE || t.Width < r.Width || t.Height < r.Height) return false;
    if (!g_standIn) {
        failed = FAILED(dev->CreateRenderTarget(r.Width, r.Height, t.Format, r.MultiSampleType, r.MultiSampleQuality, FALSE, &g_standIn, nullptr));
        Log("projections: %ux%u surface with multisampling %s", r.Width, r.Height, failed ? "failed, they will show through walls" : "made");
        if (failed) return false;
    }
    if (FAILED(oSetRenderTarget(dev, 0, g_standIn))) return false;
    (g_standInFor = texture)->AddRef();
    return true;
}
static HRESULT __stdcall hSetRenderTarget(IDirect3DDevice9 *dev, DWORD i, IDirect3DSurface9 *surface) {
    if (i == 0 && g_wantScene && !g_standInFor && surface && UseStandIn(dev, surface)) return D3D_OK;
    HRESULT hr = oSetRenderTarget(dev, i, surface);
    if (i != 0) return hr;
    if (g_standInFor) {
        D3DSURFACE_DESC d;
        g_standIn->GetDesc(&d);
        RECT all = {0, 0, (LONG)d.Width, (LONG)d.Height}; // the texture is larger
        dev->StretchRect(g_standIn, nullptr, g_standInFor, &all, D3DTEXF_NONE);
        Drop(g_standInFor);
    }
    MatchDepth(dev);
    return hr;
}
static void __cdecl hSceneTarget(int texture, int side) {
    g_wantScene = true;
    ((void(__cdecl *)(int, int))0x40fcd0)(texture, side);
    g_wantScene = false;
}
static HRESULT __stdcall hSetDepth(IDirect3DDevice9 *dev, IDirect3DSurface9 *surface) {
    HRESULT hr = oSetDepth(dev, surface);
    MatchDepth(dev);
    return hr;
}

// The Brightness option. The game turns it into a gamma ramp (0x417220), which Direct3D only
// applies to a fullscreen device. In a window the finished picture is redrawn through the same
// curve just before it is shown: colour ^ (1 + (8 - setting) / 16), 8 = neutral.
static int &Brightness() { return Mem<int>(0x8724d8); }
static IDirect3DTexture9 *g_copy; // the finished picture
static IDirect3DStateBlock9 *g_saved;
static IDirect3DPixelShader9 *g_gammaPs;
// ps_2_0: rgb = pow(tex2D(s0, uv).rgb, c0.x), a = 1
static const DWORD kGammaPs[] = {
    0xffff0200, 0x05000051, 0xa00f0001, 0x3f800000, 0x00000000, 0x00000000, 0x00000000, 0x0200001f,
    0x80000000, 0xb0030000, 0x0200001f, 0x90000000, 0xa00f0800, 0x03000042, 0x800f0000, 0xb0e40000,
    0xa0e40800, 0x0200000f, 0x80010001, 0x80000000, 0x0200000f, 0x80020001, 0x80550000, 0x0200000f,
    0x80040001, 0x80aa0000, 0x03000005, 0x80070000, 0x80e40001, 0xa0000000, 0x0200000e, 0x80010001,
    0x80000000, 0x0200000e, 0x80020001, 0x80550000, 0x0200000e, 0x80040001, 0x80aa0000, 0x02000001,
    0x80080001, 0xa0000001, 0x02000001, 0x800f0800, 0x80e40001, 0x0000ffff,
};
static HRESULT(__stdcall *oPresent)(IDirect3DDevice9 *, const RECT *, const RECT *, HWND, const RGNDATA *);

static void DrawBrightness(IDirect3DDevice9 *dev) {
    IDirect3DSurface9 *back = nullptr, *copy = nullptr, *target = nullptr;
    D3DSURFACE_DESC d;
    if (FAILED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back))) return;
    back->GetDesc(&d);
    if (!g_copy) dev->CreateTexture(d.Width, d.Height, 1, D3DUSAGE_RENDERTARGET, d.Format, D3DPOOL_DEFAULT, &g_copy, nullptr);
    if (!g_saved) dev->CreateStateBlock(D3DSBT_ALL, &g_saved);
    if (!g_gammaPs) dev->CreatePixelShader(kGammaPs, &g_gammaPs);
    bool ok = g_copy && g_saved && g_gammaPs && SUCCEEDED(g_copy->GetSurfaceLevel(0, &copy)) &&
              SUCCEEDED(dev->StretchRect(back, nullptr, copy, nullptr, D3DTEXF_NONE)) && SUCCEEDED(g_saved->Capture());
    static int logged = -1;
    if (ok != (logged != 0) || logged < 0) Log("brightness: drawing the option in a window %s (setting %d)", ok ? "works" : "failed", Brightness());
    logged = ok;
    if (ok && SUCCEEDED(dev->BeginScene())) {
        dev->GetRenderTarget(0, &target);
        if (target != back) dev->SetRenderTarget(0, back);
        D3DVIEWPORT9 view = {0, 0, d.Width, d.Height, 0, 1};
        dev->SetViewport(&view);
        static const struct { D3DRENDERSTATETYPE state; DWORD value; } kStates[] = {
            {D3DRS_ZENABLE, 0}, {D3DRS_ZWRITEENABLE, 0}, {D3DRS_ALPHABLENDENABLE, 0}, {D3DRS_ALPHATESTENABLE, 0},
            {D3DRS_STENCILENABLE, 0}, {D3DRS_SCISSORTESTENABLE, 0}, {D3DRS_FOGENABLE, 0}, {D3DRS_CLIPPLANEENABLE, 0},
            {D3DRS_SRGBWRITEENABLE, 0}, {D3DRS_CULLMODE, D3DCULL_NONE}, {D3DRS_FILLMODE, D3DFILL_SOLID}, {D3DRS_COLORWRITEENABLE, 7},
        };
        for (auto &s : kStates) dev->SetRenderState(s.state, s.value);
        static const struct { D3DSAMPLERSTATETYPE state; DWORD value; } kSampler[] = {
            {D3DSAMP_MINFILTER, D3DTEXF_POINT}, {D3DSAMP_MAGFILTER, D3DTEXF_POINT}, {D3DSAMP_MIPFILTER, D3DTEXF_NONE},
            {D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP}, {D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP}, {D3DSAMP_SRGBTEXTURE, 0},
        };
        for (auto &s : kSampler) dev->SetSamplerState(0, s.state, s.value);
        float power[4] = {1 + (8 - Brightness()) * 0.0625f};
        float w = d.Width - 0.5f, h = d.Height - 0.5f; // Direct3D 9 pixel centres are at whole numbers
        const float quad[4][6] = {{-0.5f, -0.5f, 0, 1, 0, 0}, {w, -0.5f, 0, 1, 1, 0}, {-0.5f, h, 0, 1, 0, 1}, {w, h, 0, 1, 1, 1}};
        dev->SetTexture(0, g_copy);
        dev->SetVertexShader(nullptr);
        dev->SetPixelShader(g_gammaPs);
        dev->SetPixelShaderConstantF(0, power, 1);
        dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
        dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof quad[0]);
        if (target && target != back) dev->SetRenderTarget(0, target);
        g_saved->Apply(); // after the target: setting one resets the viewport
        dev->EndScene();
    }
    Drop(target);
    Drop(copy);
    Drop(back);
}
static HRESULT __stdcall hPresent(IDirect3DDevice9 *dev, const RECT *src, const RECT *dst, HWND wnd, const RGNDATA *dirty) {
    if (Brightness() != 8) DrawBrightness(dev);
    return oPresent(dev, src, dst, wnd, dirty);
}

static HRESULT __stdcall hReset(IDirect3DDevice9 *dev, D3DPRESENT_PARAMETERS *pp) {
    Drop(g_spareDepth); // Reset fails while these exist
    Drop(g_standIn);
    Drop(g_standInFor);
    Drop(g_copy);
    Drop(g_saved);
    return oReset(dev, pp);
}

template <typename F> static void HookSlot(IDirect3DDevice9 *dev, int index, F hook, F &original) {
    void **slot = *(void ***)dev + index;
    original = (F)*slot;
    void *fn = (void *)hook;
    Patch((uintptr_t)slot, &fn, sizeof fn);
}

static void HookDevice() {
    auto dev = Mem<IDirect3DDevice9 *>(0x8dd0f4);
    if (!dev) return;
    void **vt = *(void ***)dev;
    // Overlays replace these two as well. A slot that was ours and now holds something unknown
    // is left alone: that code calls us, and hooking it again would loop.
    if (vt[16] != (void *)hReset && (!oReset || vt[16] == (void *)oReset)) HookSlot(dev, 16, hReset, oReset);
    if (g_cfg.windowed && vt[17] != (void *)hPresent && (!oPresent || vt[17] == (void *)oPresent)) HookSlot(dev, 17, hPresent, oPresent);
    if (g_msaa > 1 && vt[37] != (void *)hSetRenderTarget) {
        HookSlot(dev, 37, hSetRenderTarget, oSetRenderTarget);
        HookSlot(dev, 39, hSetDepth, oSetDepth);
    }
    if (g_cfg.anisotropy <= 1 || vt[69] == (void *)hSetSamplerState) return;
    D3DCAPS9 caps;
    if (FAILED(dev->GetDeviceCaps(&caps)) || !(caps.TextureFilterCaps & D3DPTFILTERCAPS_MINFANISOTROPIC)) return;
    if ((DWORD)g_cfg.anisotropy > caps.MaxAnisotropy) g_cfg.anisotropy = caps.MaxAnisotropy;
    HookSlot(dev, 69, hSetSamplerState, oSetSamplerState);
    // The game sets its filters once, from win32/fx/_startup.fx (linear on samplers 0 and 1),
    // before this hook is in; set those two again through it.
    for (DWORD i = 0; i < 2; i++) dev->SetSamplerState(i, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    Log("anisotropic filtering: %dx", g_cfg.anisotropy);
}

// Cinematic actor shadows. Each actor of a cinematic (table [0x9674b0]: time +8, entries of
// 0x28 from +0x30: start, end) has a visibility track (0x584480(table, index), frame ranges at
// 60 frames a second). An actor waiting off screen is hidden, and a hidden actor is neither
// posed (0x585e70) nor has its shadow map rendered (0x585b50), so its shadow pops onto walls
// already in view when it is switched on just before it enters the picture. Both tests are
// removed, and while an actor is hidden its update runs at the time of its next shown frame
// (up to two seconds ahead; an actor with none that soon is left alone, shadow off, as the
// game had it: further ahead its shadow shows in shots it has no part in): the pose and shadow key of hidden frames are not usable, the
// shadow stays missing with them. The actor itself is still drawn only when shown.
static float g_actorTime;
static uintptr_t g_actorTable;
static int __cdecl ActorTimeEnter(uintptr_t table, int idx, uintptr_t actor) {
    auto shown = (int(__cdecl *)(uintptr_t, int))0x584480;
    float &t = Mem<float>(table + 8);
    g_actorTable = table, g_actorTime = t;
    if (shown(table, idx)) return 1;
    float end = Mem<float>(table + 0x30 + idx * 0x28 + 4), step = 1 / Mem<float>(0x7ccdf4);
    for (int n = 1; n <= 120; n++) {
        t = g_actorTime + n * step;
        if (t > end) break;
        if (shown(table, idx)) return 1;
    }
    t = g_actorTime;
    Mem<uint8_t>(actor + 0x8f) = 0;
    return 0;
}
static void __cdecl ActorTimeLeave() { Mem<float>(g_actorTable + 8) = g_actorTime; }
static void *const oActorUpdate = (void *)0x585e70; // eax = actor, ebx = table, edi = index
__declspec(naked) static void hActorUpdate() {
    __asm {
        pushad
        push eax
        push edi
        push ebx
        call ActorTimeEnter
        add esp, 12
        test eax, eax
        popad
        jz skip
        call oActorUpdate
        pushad
        call ActorTimeLeave
        popad
    skip:
        ret
    }
}

// The game's wait for its window to be the active one, called on every frame of a movie or a loading
// screen. The original throws the quit message away, so a game closed there kept running unseen.
static void __cdecl hWaitActive() {
    auto &active = Mem<volatile uint8_t>(0x87250c);
    Mem<uint8_t>(0x8dd118) = 1; // read by the window procedure
    do {
        MSG msg;
        if (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) TerminateProcess(GetCurrentProcess(), 0); // nothing to save here
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        if (!active) Sleep(50);
    } while (!active);
    Mem<uint8_t>(0x8dd118) = 0;
}

void DisplayFrame() {
    if (g_cfg.widescreen && ScreenW() > 0 && ScreenH() > 0) {
        g_aspect = (float)ScreenW() / ScreenH();
        g_aspectK = 0.25f * g_aspect;
        float k = 4 / (3 * g_aspect);
        g_glowSize = 0.25f * k, g_markerSize = 1.5f * k, g_crosshairSize = 0.5f * k;
    }
    // The near plane (float 0x875ed0, 0.15, read by every camera projection and the culling
    // frustum) is as wide as the picture, and the camera is kept off the walls for the 4:3
    // one. A wider view pokes its corners through walls beside the camera, so it is pulled in
    // by the same factor the picture was widened.
    if (g_camHooks) {
        float h = (g_cfg.widescreen ? g_aspectK * 3 : 1) * FovK();
        Mem<float>(0x875ed0) = 0.15f / (h > 1 ? h : 1);
    }
    if (g_cfg.windowed == 2) Borderless();
    if (g_cfg.windowed || g_cfg.anisotropy > 1 || g_msaa > 1) HookDevice();
}

// ---- resolution: answer the game's cfg lookups for scr_width / scr_height / scr_hz ----
static char g_sW[12], g_sH[12], g_sHz[12];

static const char *__cdecl hGetVar(const char *name, const char *def) {
    if (name == (const char *)0x7cc408) return g_sW;
    if (name == (const char *)0x7cc3f8) return g_sH;
    if (name == (const char *)0x7cc3ec) return g_sHz;
    return ((const char *(__cdecl *)(const char *, const char *))0x4051b0)(name, def);
}

// [Display] ShadowSize: width and height in pixels of each character shadow (fx_shadows_dim, 128).
// The game draws a shadow against its own screen-sized depth buffer, so it has to fit the screen.
static int __cdecl hShadowSize(const char *text) {
    int size = g_cfg.shadowSize > 0 ? g_cfg.shadowSize : atoi(text);
    if (g_cfg.shadowSize > 0) {
        int most = ScreenW() < ScreenH() ? ScreenW() : ScreenH();
        if (most <= 0) most = 480;
        while (size > most) size /= 2;
        if (size < 64) size = 64;
    }
    Log("character shadows: %dx%d", size, size);
    return size;
}

// ---- device settings: DXUTFindValidDeviceSettings(out, in, match) ----
// Offsets into DXUTDeviceSettings (D3DPRESENT_PARAMETERS starts at +0x10).
enum { kWidth = 0x10 / 4, kHeight = 0x14 / 4, kFormat = 0x18 / 4, kFlags = 0x3c / 4, kMultiSample = 0x20 / 4, kMsQuality = 0x24 / 4, kSwapEffect = 0x28 / 4,
       kWindowed = 0x30 / 4, kRefresh = 0x40 / 4, kInterval = 0x44 / 4 };
// Offsets into DXUTMatchOptions; values: 0 ignore input, 1 preserve input, 2 closest to input.
enum { kMatchRefresh = 0x34 / 4, kMatchInterval = 0x38 / 4 };

static int __cdecl hFindValidSettings(uint32_t *out, uint32_t *in, uint32_t *match) {
    if (g_cfg.windowed) {
        in[kWindowed] = 1;
        in[kRefresh] = 0;
    }
    if (g_cfg.windowed == 2) Borderless();
    match[kMatchRefresh] = 2;
    match[kMatchInterval] = 1;
    in[kInterval] = g_cfg.vsync ? 1 /* D3DPRESENT_INTERVAL_ONE */ : 0x80000000 /* IMMEDIATE */;
    int hr = ((int(__cdecl *)(uint32_t *, uint32_t *, uint32_t *))0x645a30)(out, in, match);
    if (hr >= 0) {
        if (g_cfg.windowed == 2) { // DXUT fits a windowed size to the work area; any size is valid
            out[kWidth] = GetSystemMetrics(SM_CXSCREEN);
            out[kHeight] = GetSystemMetrics(SM_CYSCREEN);
        }
        // DXUT's list of device combinations only offers "no multisampling" here, whatever is
        // asked for, so the count is checked with Direct3D and written into the result.
        if (g_cfg.antiAliasing > 1) {
            if (IDirect3D9 *d3d = Direct3DCreate9(D3D_SDK_VERSION)) {
                for (int n = g_cfg.antiAliasing > 16 ? 16 : g_cfg.antiAliasing; n > 1; n--)
                    if (SUCCEEDED(d3d->CheckDeviceMultiSampleType(out[0], (D3DDEVTYPE)out[1], (D3DFORMAT)out[kFormat],
                                                                  out[kWindowed], (D3DMULTISAMPLE_TYPE)n, nullptr))) {
                        out[kMultiSample] = n, out[kMsQuality] = 0;
                        out[kSwapEffect] = D3DSWAPEFFECT_DISCARD; // required with multisampling
                        out[kFlags] &= ~D3DPRESENTFLAG_LOCKABLE_BACKBUFFER;
                        Set<uint8_t>(0x41766c, g_msaa = n); // the game's own depth buffer
                        break;
                    }
                d3d->Release();
            }
        }
        Log("device: %ux%u @%u Hz, %s, interval %08X, multisample %u", out[kWidth], out[kHeight], out[kRefresh],
            out[kWindowed] ? "windowed" : "fullscreen", out[kInterval], out[kMultiSample]);
        // If the exact mode was unavailable DXUT picked the closest one; keep the game's
        // "device" and "chosen" sizes equal to what was really created.
        ScreenW() = Mem<int>(0x8724f4) = out[kWidth];
        ScreenH() = Mem<int>(0x8724f8) = out[kHeight];
        DisplayFrame();
    }
    return hr;
}

// Boot sequence (state machine on [0x91d534], function around 0x4af280): state 1 queues the
// two logo movies (trailers/stngf, stngc), state 2 waits 420 ticks (7 s, not skippable),
// state 3 waits another 420 or a button, then the front end starts.
static void SkipIntro() {
    // Jump over both logo movies (trailers/stngf, stngc: a blocking player with no skip).
    PatchBytes(0x4af460, {0x68, 0x3c}, {0xeb, 0x15});
    PatchBytes(0x4af4b4, {0x3d, 0xa4, 0x01, 0x00, 0x00}, {0x3d, 0x00, 0x00, 0x00, 0x00});             // cmp eax, 0
    PatchBytes(0x4af508, {0x81, 0xf9, 0xa4, 0x01, 0x00, 0x00}, {0x81, 0xf9, 0x00, 0x00, 0x00, 0x00}); // cmp ecx, 0
}

// The game has its own cutscene skip (fade out, fast-forward the script, fade in), polled in
// the skip state machine at 0x61ec70, but only for cutscenes the profile has already seen.
static void SkipCutscenes() {
    // Cinematics: "may skip" gate 0x50bf70, drop its two seen-bit tests (indices 0-31, 32-63).
    PatchBytes(0x50bfc1, {0x74, 0x47}, {0x90, 0x90});
    PatchBytes(0x50bff9, {0x74, 0x0f}, {0x90, 0x90});
    // Script cutscenes: "seen before?" call -> mov eax, 1
    PatchBytes(0x61ed2e, {0xe8, 0x9d, 0x29, 0x00, 0x00}, {0xb8, 0x01, 0x00, 0x00, 0x00});
    // Skip buttons: the stock mask is the action button plus both mouse buttons (0xc00);
    // add Space (0x80) and Tab (0x200).
    PatchBytes(0x61ed11, {0x81, 0xca, 0x00, 0x0c, 0x00, 0x00}, {0x81, 0xca, 0x80, 0x0e, 0x00, 0x00});
}

// The 2D quad writers take texture coordinates as 32-bit 12.4 fixed-point screen pixels but
// read only the low 16 bits (movsx r32, word [..]), so anything at x or y >= 2048 px wraps
// negative. Full-screen effects that sample the framebuffer copy (motion blur, soft focus,
// warps) then smear in bands at 2560 wide and above. Read the whole dword instead:
// "0F BF modrm.." (movsx) -> "8B modrm.. 90" (mov; nop).
static void WideUvFix() {
    static const struct { uintptr_t addr; int len; } kSites[] = {
        {0x412924, 5}, {0x412929, 5}, {0x412a02, 5}, {0x412acb, 5},                     // 0x412890
        {0x4112cf, 5}, {0x4112ff, 5}, {0x4113b4, 5}, {0x411449, 5},                     // 0x411270
        {0x411ce2, 5}, {0x411ce7, 5}, {0x411dbc, 5}, {0x411dc6, 5},                     // 0x411c50
        {0x411e96, 5}, {0x411ea0, 5}, {0x411f70, 5}, {0x411f75, 5},
        {0x40d58a, 5}, {0x40d5a4, 5}, {0x40d656, 5}, {0x40d710, 5},                     // 0x40d520
        {0x4d4b7a, 3}, {0x4d4e22, 3}, {0x4d4ea5, 8}, {0x4d4ec2, 8},                     // warp grid
        {0x410b59, 3}, {0x410c41, 3}, {0x410d29, 3}, {0x410e15, 3}, {0x410f32, 3},      // 0x410a70
        {0x410b66, 3}, {0x410c4e, 3}, {0x410d36, 3}, {0x410e21, 3}, {0x410f3e, 3},
    };
    for (auto &s : kSites) {
        if (!Check(s.addr, {0x0f, 0xbf})) continue;
        uint8_t b[8];
        b[0] = 0x8b;
        memcpy(b + 1, (void *)(s.addr + 2), s.len - 2);
        b[s.len - 1] = 0x90;
        Patch(s.addr, b, s.len);
    }
}

void DisplayInit() {
    WideUvFix();
    if (g_cfg.skipCutscenes) SkipCutscenes();
    if (g_cfg.skipIntro) SkipIntro();
    if ((g_cfg.fov > 0 && g_cfg.fov != 1) || g_cfg.widescreen)
        if ((oSetCamProj = (decltype(oSetCamProj))Hook(0x4433a0, {0xa1, 0x28, 0xa6, 0xa0, 0x00}, hSetCamProj))) {
            g_camHooks = Mem<float>(0x875ed0) == 0.15f;
            RetargetCall(0x44a4f6, 0x442f40, hCullFrustum);
            CallAt(0x4c90b7, {0xd9, 0x80, 0x74, 0x03, 0x00, 0x00}, hLoadCamFov);
            CallAt(0x4cab6a, {0xd9, 0x81, 0x74, 0x03, 0x00, 0x00}, hLoadCamFov);
        }
    // Cinematic shadows of hidden actors (see ActorTimeEnter). All or nothing.
    if (Check(0x585e7f, {0x74, 0x4e}) && Check(0x585bb0, {0x74, 0x42}) && RetargetCall(0x585f4a, 0x585e70, hActorUpdate)) {
        PatchBytes(0x585e7f, {0x74, 0x4e}, {0x90, 0x90});
        PatchBytes(0x585bb0, {0x74, 0x42}, {0x90, 0x90});
    }
    if (g_cfg.removeLetterboxing) {
        // Cinematics: the two bar quads (cdecl, the caller pops the arguments later).
        PatchBytes(0x542ffe, {0xe8, 0x2d, 0xfd, 0xec, 0xff}, {0x90, 0x90, 0x90, 0x90, 0x90});
        PatchBytes(0x54302a, {0xe8, 0x01, 0xfd, 0xec, 0xff}, {0x90, 0x90, 0x90, 0x90, 0x90});
        // Script cutscenes: the HUD draws two 60 px bars while HUD mode is 0x17 (no arguments).
        PatchBytes(0x63d76e, {0xe8, 0xad, 0xec, 0xff, 0xff}, {0x90, 0x90, 0x90, 0x90, 0x90});
        // Pause screen bars (cdecl, popped later).
        PatchBytes(0x57cdd5, {0xe8, 0x56, 0x5f, 0xe9, 0xff}, {0x90, 0x90, 0x90, 0x90, 0x90});
        PatchBytes(0x57cdea, {0xe8, 0x41, 0x5f, 0xe9, 0xff}, {0x90, 0x90, 0x90, 0x90, 0x90});
    }
    SetProcessDPIAware(); // real pixels for the desktop mode, window size and mouse

    DEVMODEA dm = {};
    dm.dmSize = sizeof dm;
    EnumDisplaySettingsA(nullptr, ENUM_CURRENT_SETTINGS, &dm);
    bool desktop = g_cfg.windowed == 2; // borderless is always the desktop size
    int w = g_cfg.width > 0 && !desktop ? g_cfg.width : dm.dmPelsWidth;
    int h = g_cfg.height > 0 && !desktop ? g_cfg.height : dm.dmPelsHeight;
    int hz = g_cfg.refresh > 0 ? g_cfg.refresh : dm.dmDisplayFrequency;
    snprintf(g_sW, sizeof g_sW, "%d", w);
    snprintf(g_sH, sizeof g_sH, "%d", h);
    snprintf(g_sHz, sizeof g_sHz, "%d", hz);
    Log("requesting %dx%d @%d Hz", w, h, hz);

    for (uintptr_t call : {0x41615e, 0x416178, 0x416192, 0x419eb9, 0x419ed3, 0x419eed}) RetargetCall(call, 0x4051b0, hGetVar);
    RetargetCall(0x41a0a0, 0x645a30, hFindValidSettings);
    RetargetCall(0x4f7d7d, 0x7b40c5, hShadowSize); // atoi of fx_shadows_dim
    Check(0x41766b, {0x6a, 0x00, 0x6a, 0x4b}); // push 0 (multisample type), push D3DFMT_D24S8
    if (g_cfg.antiAliasing > 1) {
        for (uintptr_t call : {0x4ec833, 0x4ec3f1}) RetargetCall(call, 0x40fcd0, hSceneTarget);
        // That buffer is made with "discard" on: its contents may go when another one is bound in between.
        PatchBytes(0x417667, {0x6a, 0x01}, {0x6a, 0x00});
    }

    JumpTo(0x417320, {0x83, 0xec, 0x1c, 0x55, 0x8b, 0x2d, 0x74, 0xb3, 0x7c, 0x00}, hWaitActive);

    // Options-menu mode filter (5 hard-coded 4:3/5:4 sizes, 60-85 Hz): accept every mode.
    PatchBytes(0x4171b0, {0x8b, 0x44, 0x24, 0x0c, 0x83, 0xf8}, {0xb8, 0x01, 0x00, 0x00, 0x00, 0xc3});

    if (g_cfg.widescreen) {
        for (uintptr_t site : kAspectSites)
            if (Check(site, {0xd8, 0x0d, 0x70, 0xcc, 0x7c, 0x00})) Set(site + 2, &g_aspectK);
        for (uintptr_t site : {0x4f01cb, 0x4f11bd, 0x4f1b56})
            if (Check(site, {0xd8, 0x0d, 0x7c, 0xad, 0x7d, 0x00})) Set(site + 2, &g_aspect);
        if (Check(0x4f0976, {0xd8, 0x0d, 0xb0, 0x96, 0x88, 0x00})) Set(0x4f0978, &g_glowSize);
        if (Check(0x4f15f0, {0xd8, 0x0d, 0x5c, 0xcc, 0x7c, 0x00})) Set(0x4f15f2, &g_markerSize);
        for (uintptr_t site : {0x4f2033, 0x4f2084})
            if (Check(site, {0xd8, 0x0d, 0xdc, 0xbd, 0x7c, 0x00})) Set(site + 2, &g_crosshairSize);
        if (Check(0x4f2094, {0xd9, 0x05, 0xb8, 0x96, 0x88, 0x00})) Set(0x4f2096, &g_crosshairSize);
        RetargetCall(0x583935, 0x616e00, hPdaProj);
    }
}
