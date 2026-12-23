// Things the PC version still contains but never uses, switched back on. Each has a setting.
#include "mod.h"
#include <cmath>
#include <intrin.h>

// ---- stealth radar -----------------------------------------------------------
// 0x63ea50, tail-called by the HUD root, draws walls, guards and vision cones in the top right
// corner when [0x964b10] is set, which nothing does. It lays the box out in 640ths of the screen
// width and projects the map with a 640x480 view, so both stretch on a wide screen. Here the
// view is as wide as the screen's shape asks for and keeps its right edge at 640.
static float g_radarX[2]; // left and right edge of the box, in 640ths of the screen width
static float g_radarLeft;

static void __cdecl hRadarView(float *m, float, float bottom, float right, float top, float zn, float zf) {
    ((void(__cdecl *)(float *, float, float, float, float, float, float))0x616e80)(m, g_radarLeft, bottom, right, top, zn, zf);
}

static void __cdecl hRadar() {
    using State = int(__cdecl *)(int);
    using Matrix = void(__cdecl *)(const float *);
    const auto depth = (State)0x40cb60, blend = (State)0x40d110, writeMask = (State)0x40fc50;
    const auto projection = (Matrix)0x40d9c0, view = (Matrix)0x40db20;

    float width = 480.0f * Mem<int>(0x872500) / Mem<int>(0x872504);
    g_radarLeft = 640 - width;
    g_radarX[0] = 640 - 150 * 640 / width; // 490 to 620 at 4:3
    g_radarX[1] = 640 - 20 * 640 / width;

    // The portraits of companions start in the same corner, 40 units from the edge: put them left of the box.
    int portraits = 26 + 150 * Mem<int>(0x872504) / 480;
    if (Mem<int>(0x63bb9d) != portraits) Set(0x63bb9d, portraits);

    // It leaves all of this changed. The emptied function at its end was to reset the clip box.
    float oldProjection[16], oldView[16];
    memcpy(oldProjection, (void *)0x8dae40, sizeof oldProjection);
    memcpy(oldView, (void *)0x8dae00, sizeof oldView);
    int oldDepth = Mem<int>(0x8da548), oldBlend = Mem<int>(0x8da538), oldMask = writeMask(1);
    ((void(__cdecl *)())0x63ea50)();
    ((void(__cdecl *)(int, int, int, int))0x40d3a0)(0, 0, 0x7fff, 0x7fff); // clamped to the screen
    writeMask(oldMask), blend(oldBlend), depth(oldDepth);
    view(oldView), projection(oldProjection);
}

static void RadarInit() {
    if (!Check(0x63ea97, {0xd9, 0x05, 0x4c, 0x26, 0x7e, 0x00}) || !Check(0x63eabd, {0xd8, 0x0d, 0x48, 0x26, 0x7e, 0x00}) ||
        !Check(0x63e52d, {0xe8, 0x4e, 0x89, 0xfd, 0xff}) || !Check(0x63bb99, {0xc7, 0x44, 0x24, 0x24, 0x28, 0x00, 0x00, 0x00}) ||
        !Check(0x63e1d2, {0x0d, 0x00, 0x00, 0x00, 0x02}) || !Check(0x63dc2f, {0x81, 0xc9, 0x00, 0x00, 0x00, 0x02}) || !JumpTo(0x6384db, {0xe9, 0x70, 0x65, 0x00, 0x00}, hRadar))
        return;
    Set(0x63ea99, &g_radarX[0]);
    Set(0x63eabf, &g_radarX[1]);
    RetargetCall(0x63e52d, 0x616e80, hRadarView);
    // It marks whoever is on the map as "on the radar", which level scripts and patients react to. Only draw.
    Set(0x63e1d3, 0);
    Set(0x63dc31, 0);
    Set(0x964b10, 1);
}

// ---- psychic soldier fight ---------------------------------------------------
// The soldier comments on six kinds of event through 0x462820(character, kind), each at most once
// in 10 s. Kind 0, his shield breaking, has five recorded lines but no caller: the shield flag is
// cleared (0x47f9d0) in two places of his damage handler and one of the bullet update, silently.
static bool InFight() { return Mem<int>(0xa246dc) == 0x4c && Mem<uintptr_t>(0x910418); }

// John recorded his own remarks for the same fight. Nothing says when they were meant to play, so
// the moments are this mod's choice. Times are the game's clock, 60 to the second. A remark waits
// a second for the soldier to start talking, then for silence, and lapses after ten.
static struct { int text, asked; bool said; } g_remarks[] = { // most pressing first
    {0x158a}, // What the hell ARE these guys?
    {0x158b}, // Let me guess... Grienko's research with Hanson at the helm.
    {0x1591}, // Whoa! Not psychic bolts, too?
    {0x1592}, // Wait - the children in Dubrensk couldn't throw psychic bolts. So where...?
    {0x1590}, // They've got telekinesis? My God, Hanson's scientists and surgeons have been busy...
    {0x1593}, // He's healing himself! I must have hurt him!
    {0x1594}, // Looks like I can only injure him when his shield's down.
    {0x158f}, // Those shields! They're just like the ones the children had!
    {0x158e}, // This is getting me nowhere! They must have a weakness...
};
static const int kLapse = 10 * 60;
static int g_quietUntil, g_shieldHit; // g_shieldHit: when the shield first held, -1 once it has broken
static int &Clock() { return Mem<int>(0xa2bd40); }

static void Remark(int text) {
    for (auto &r : g_remarks)
        if (r.text == text && Clock() - r.asked > kLapse) r.asked = Clock(); // under steady fire, the first shot counts
}

static void(__cdecl *oFightSetup)(int) = (decltype(oFightSetup))0x4628d0;
static void __cdecl hFightSetup(int config) { // once per load of the level
    oFightSetup(config);
    for (auto &r : g_remarks) r.asked = -10000, r.said = false;
    g_quietUntil = g_shieldHit = 0;
}

static void Heard(int kind, bool bolt) {
    Remark(0x158a);
    switch (kind) { // 3, getting up after a knockdown, has no remark of its own
    case 0: // shield broken
        g_shieldHit = -1;
        Remark(0x1594);
        break;
    case 1: // shot at,
    case 2: // or attacked with powers, and the shield held
        Remark(0x158f);
        if (!g_shieldHit) g_shieldHit = Clock();
        if (g_shieldHit > 0 && Clock() - g_shieldHit > 20 * 60) Remark(0x158e);
        break;
    case 4: Remark(0x1593); break;
    case 5: Remark(bolt ? 0x1591 : 0x1590); break; // hit John with a bolt, or with an object he threw
    }
}

static void(__cdecl *oTaunt)(uintptr_t, int);
static void __cdecl hTaunt(uintptr_t chr, int kind) {
    bool bolt = (uintptr_t)_ReturnAddress() == 0x520a4d; // the bolt's update; a held object's is 0x5b29d4
    oTaunt(chr, kind);
    Heard(kind, bolt);
}

static void __cdecl hShieldBreaks(uintptr_t chr) {
    ((void(__cdecl *)(uintptr_t))0x47f9d0)(chr);
    if (!InFight()) return;
    if (g_cfg.bossLines) ((void(__cdecl *)(uintptr_t, int))0x462820)(chr, 0); // hooked above for John
    else Heard(0, false);
}

static void SpeakRemark(float speech) {
    int now = Clock();
    if (!InFight() || Mem<int>(0xa0a704) /* a script is playing a scene */ || speech > 0.05f || now < g_quietUntil) return;
    auto john = Mem<uintptr_t>(0xa1d604), body = john ? Mem<uintptr_t>(john + 0x20) : 0;
    if (!body || Mem<float>(body + 0x208) <= 0 /* health */) return;
    auto brain = Mem<uintptr_t>(body + 0xbc);
    for (auto &r : g_remarks) {
        int age = now - r.asked;
        if (r.said || age < 60 || age > kLapse) continue;
        ((void(__cdecl *)(int, uintptr_t, int, float, int, int, void *, int, int, int, int, float))0x453680)(
            -1, brain, r.text, 25.0f, 7, 0, nullptr, 0, 0, 0, -1, -1.0f); // as at 0x559c84
        if (!Mem<int>(brain + 0x958)) return; // nothing queued: he can not speak right now, try again
        r.said = true;
        g_quietUntil = now + 5 * 60;
        if (r.text == 0x158a || r.text == 0x1591) Remark(r.text + 1); // the second half of the thought
        return;
    }
}

// ---- music under speech ------------------------------------------------------
// The sound update 0x60e000 lowers music layer 3 by the result of 0x60f480 (0 to 10000, where
// 10000 halves the music), which on PC is a stub returning 0. The console's own measure is gone;
// this one is the loudest voice playing, faded with distance, whatever the Speech volume is.
static float SpeechLevel() {
    float level = 0, setting = ((float(__cdecl *)(int))0x60dea0)(1);
    for (uintptr_t v = 0x9e2040; v < 0x9e2040 + 31 * 0x44; v += 0x44)
        if (Mem<int>(v + 0xc) != -1 && Mem<int>(v + 0x40) != 1 /* loaded ahead by a script, silent */ &&
            Mem<uint32_t>(Mem<uintptr_t>(0x8b2248) + Mem<int>(v) * 32 + 4) & 0x4000)
            level = fmaxf(level, Mem<float>(v + 0x1c));
    return setting > 0.01f ? fminf(level / setting, 1.0f) : 0;
}

static int __cdecl hMusicDip() {
    float speech = SpeechLevel();
    if (g_cfg.johnLines) SpeakRemark(speech);
    static float held; // falls over a second, so that the music does not jump between sentences
    // Cutscene sound tracks (4 and up) and the sounds that replace the music in story scenes have
    // the dialogue in them, and layer 3 would lower that too.
    if (Mem<int>(0x9ab744) >= 4 || Mem<int>(0x8b2234) >= 0) return held = 0, 0;
    if (Mem<int>(0x9ebddc)) speech = 0; // paused: voices are frozen, the menu's music plays on
    held = fmaxf(speech, held - Mem<float>(0x8bb37c) / 60);
    return (int)(held * g_cfg.musicDip * 10000);
}

// ---- raindrops on the camera -------------------------------------------------
// The rain levels draw drops on the lens (0x505450) whenever there are any, but only the snow
// update moves them (0x508230), so in rain there never are. Nobody saw, then, that the blend mode
// they ask for (10, DESTCOLOR / SRCALPHA) is wrong on PC: where the texture is empty it gives black,
// a box around each drop. 0x1c, DESTCOLOR / ONE, brightens what is behind by the drop's colour.
static void __cdecl hRain() {
    ((void(__cdecl *)())0x5077f0)();
    ((void(__cdecl *)())0x508230)();
}

static void RainInit() {
    if (PatchBytes(0x5050f0, {0x6a, 0x0a}, {0x6a, 0x1c}) &&
        // That mode ignores alpha, so the fade goes into the colour: imul eax, 0x01010100; or al, 0xff
        PatchBytes(0x505169, {0x25, 0xff, 0x00, 0x00, 0x00, 0x0d, 0x00, 0x7f, 0x7f, 0x6e}, {0x69, 0xc0, 0x00, 0x01, 0x01, 0x01, 0x0c, 0xff, 0x90, 0x90}) &&
        PatchBytes(0x505158, {0xd8, 0x0d, 0x80, 0xaf, 0x7d, 0x00}, {0xd8, 0x0d, 0x04, 0xb0, 0x7d, 0x00}) && // 111 at most, not 175: as the dark half
        // The dark half is thrown up to 2% of the screen in a new direction every frame. Keep it still.
        PatchBytes(0x505207, {0xd8, 0x0d, 0x38, 0x7e, 0x7d, 0x00}, {0xd8, 0x0d, 0x68, 0xb4, 0x7c, 0x00}) &&
        PatchBytes(0x505226, {0xd8, 0x0d, 0x38, 0x7e, 0x7d, 0x00}, {0xd8, 0x0d, 0x68, 0xb4, 0x7c, 0x00}))
        RetargetCall(0x50a5f2, 0x5077f0, hRain);
}

// ---- murmuring patients ------------------------------------------------------
// The asylum's patients (AI 0x474260 in bed, 0x474500 on their feet) murmur at random, ten clips from
// 0x14d, when bit 0x2000000 of object+0xc8 is set: "was on the radar", so within about 11 m. A
// hearing test replaces it. The game rolls with the lowest bits of its random numbers, which only
// ever reach every second clip and, with a steady count of rolls per frame, may never hit; and by its
// odds a ward would talk all the time. So one patient at a time, with 8 to 16 s between them.
static int g_nextMurmur;
static unsigned Random() { return ((unsigned(__cdecl *)())0x61b270)() >> 16; }

static unsigned __cdecl hMurmurRoll() { // he may go on when the low nine bits are 0
    int wait = g_nextMurmur - Clock();  // the clock starts again with each level: then far too long
    bool quiet = Mem<int>(0xa246dc) != 52 /* the only level that loads the clips */ || Mem<int>(0xa0a704) ||
                 (Mem<unsigned>(0xa2beb8) & 0x20000000) /* cutscenes */ || (wait > 0 && wait <= 16 * 60) ||
                 SpeechLevel() > 0.05f /* not under a conversation */;
    return quiet ? 1 : Random();
}

static void __cdecl hMurmur(uintptr_t brain, int flags, int text, int, float range, int a5, int a6, int a7, int a8, int a9, int a10, int a11, float a12) {
    static int clip;
    if (!((int(__cdecl *)(uintptr_t, float, float *, int *))0x456ba0)(brain, range, nullptr, nullptr)) return; // out of earshot
    clip = (clip + 1 + Random() % 9) % 10; // never the same twice running
    ((void(__cdecl *)(uintptr_t, int, int, int, float, int, int, int, int, int, int, int, float))0x456900)(
        brain, flags | 0x80 /* pain cuts it off */, text, 0x14d + clip, range, a5, a6, a7, a8, a9, a10, a11, a12);
    if (Mem<int>(brain + 0x958)) g_nextMurmur = Clock() + (8 + Random() % 8) * 60; // the longest clip is 6 s
}

static void MurmurInit() {
    if (Check(0x4742bd, {0x74, 0x4d}) && Check(0x474552, {0x74, 0x4d}) && // je past the murmur without the bit
        RetargetCall(0x474281, 0x61b270, hMurmurRoll) && RetargetCall(0x474516, 0x61b270, hMurmurRoll) &&
        RetargetCall(0x474304, 0x456900, hMurmur) && RetargetCall(0x474599, 0x456900, hMurmur))
        for (uintptr_t at : {0x4742bd, 0x474552}) Set<uint16_t>(at, 0x9090);
}

void RestoreInit() {
    if (g_cfg.radar) RadarInit();
    if (g_cfg.carryBodies) CarryInit();
    if (g_cfg.rainOnLens) RainInit();
    if (g_cfg.murmurs) MurmurInit();
    if (g_cfg.johnLines) {
        g_cfg.johnLines = RetargetCall(0x56829e, 0x4628d0, hFightSetup);
        if (g_cfg.johnLines) oTaunt = (decltype(oTaunt))Hook(0x462820, {0x8b, 0x0d, 0x18, 0x04, 0x91, 0x00}, hTaunt);
    }
    if (g_cfg.bossLines || g_cfg.johnLines)
        for (uintptr_t at : {0x462b62, 0x462c7e, 0x5222b7}) RetargetCall(at, 0x47f9d0, hShieldBreaks);
    if (g_cfg.johnLines || g_cfg.musicDip > 0) JumpTo(0x60f480, {0x33, 0xc0, 0xc3, 0x90, 0x90}, hMusicDip);
}
