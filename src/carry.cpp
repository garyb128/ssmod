// Pick up, carry and drop knocked-out and dead men. The game has all of it (prompts, animations, sounds, the
// carried man's own behaviour) except the one store that offers "Pick up body". It was evidently
// dropped before it was finished: the rest of this file closes the holes that leaves.
#include "mod.h"
#include <cmath>

using Ptr = char *;
static Ptr Player() { return Mem<Ptr>(0xa1d63c); }
static int &I(Ptr p, int off) { return *(int *)(p + off); }
static float &F(Ptr p, int off) { return *(float *)(p + off); }
static Ptr &At(Ptr p, int off) { return *(Ptr *)(p + off); }

constexpr int kCarrying = 0x100000, kHostage = 0x80000; // player flags, +0x10
static bool Carrying() { return Player() && (I(Player(), 0x10) & kCarrying); }
static Ptr BodyState(Ptr body) { return body ? ((Ptr(__cdecl *)(Ptr))0x5d9850)(body) : nullptr; } // null unless it lies there

// ---- what may be carried, and the offer --------------------------------------
// Guards, orderlies, agents, soldiers and the street gang. Not John's doubles, children, squad mates or bosses.
static bool MayCarry(Ptr who) {
    static const uint8_t kinds[] = {0, 1, 7, 8, 9, 0xa, 0x10, 0x11, 0x13, 0x17, 0x29, 0x2a, 0x2b, 0x2f, 0x30, 0x31, 0x32, 0x33, 0x34, 0x36, 0x37, 0x39, 0x3a, 0x44, 0x45, 0x46};
    int kind = *(short *)(who + 0x18e);
    return kind >= 0 && kind < 0x100 && memchr(kinds, kind, sizeof kinds) && (I(who, 0x8e8) == 1 || I(who, 0x8e8) == 0x100 /* gang */);
}
static int __cdecl hUnconscious(Ptr obj) { // GrabCrouched lets the search run while John is crouched: no lifting then
    if (Mem<int>(0xa246dc) == 60 || !((int(__cdecl *)(Ptr))0x47c790)(obj)) return 0; // 60: its script counts sleepers in a room, and two together start talking
    return MayCarry(At(obj, 0xbc)) && !(I(At(obj, 0xbc), 0x18) & 8 /* dead */) && !(I(Player(), 0x10) & 1);
}

// ---- dead bodies -------------------------------------------------------------
// Whoever dies (and darts and the knockout from behind kill) is replaced by an object with a small record of its own.
// The game can lift, carry, drop and keep those too: it never fades or recycles one that is being carried.
static float g_keep = 120; // seconds until a body fades, since he died or was put down, or since he was last on screen; the game has 30
constexpr int kOurs = 0x40000000; // in the record's flags, +4: he was somebody who may be carried
static bool Dead(Ptr body) { return I(body, 8) == 0x1000; }
static bool Exists(Ptr body) { // among the dead; the pointer may be an old one
    for (int i = 0; i < 10; i++) if (body && Mem<Ptr>(0xa10620 + 4 * i) == body) return true;
    return false;
}
// What guards notice of him is made where he dies. It goes when John lifts him (hArrive), and is made again where he then comes to rest.
static Ptr g_carried;
static void Noticeable(Ptr john) {
    if (!Exists(g_carried)) g_carried = nullptr;
    if (!g_carried) return;
    Ptr r = At(g_carried, 0xbc);
    if (I(r, 0x4c) || !(I(r, 0x50) & 1)) return; // not at rest yet
    if ((I(r, 4) & 0x62) == 0x42) { // had one, and is not fading: as at 0x5db039
        int id = ((int(__cdecl *)(int, Ptr, int, int, float, float))0x49c470)(-1, g_carried, I(john, 0x4a0), 4, 1, -1);
        if (id) ((void(__cdecl *)(int, float))0x49c310)(id, .5f);
    }
    g_carried = nullptr;
}
static Ptr __cdecl hDies(Ptr man) {
    bool ours = MayCarry(At(man, 0xbc));
    Ptr body = ((Ptr(__cdecl *)(Ptr))0x5db090)(man);
    if (body && ours) I(At(body, 0xbc), 4) |= kOurs;
    return body;
}
static bool MayLift(Ptr obj) {
    return Dead(obj) ? (I(At(obj, 0xbc), 4) & kOurs) && !I(At(obj, 0xbc), 0x4c) /* lies there */ && !(I(Player(), 0x10) & 1) : hUnconscious(obj);
}
// A psi blast, an explosion or a throw leaves him frozen as he fell, in a pose of his own (0x51d and up, one for each of
// the ten bodies). The walk to him and the lift only know the lying poses, so he is turned into one as John sets off.
static bool Limp(int pose) { return pose >= 0x51d && pose < 0x527; }
// In that pose his hips are 1.155 m above the spot where the game has him, so that spot is a metre under the floor. Put it
// on the floor and draw him where he was, as the game does for those who get up again (0x42e6d3).
static void OntoFloor(Ptr body) {
    Ptr m = At(body, 4);
    float hips[3] = {F(body, 0xa0), F(body, 0xa4) + F(m, 0x100) + 1.155f * F(At(body, 0xbc), 0x44) /* his size */, F(body, 0xa8)};
    float y = ((float(__cdecl *)(float *, float, float, Ptr *, Ptr *, int, int))0x57e810)(hips, .5f, 0, nullptr, nullptr, 0, 0);
    if (y < hips[1] - .5f) y = hips[1] - .15f; // he lies on something, a crate say
    if (fabsf(F(body, 0xa4) - y) < .01f) return; // done before
    F(m, 0x100) += F(body, 0xa4) - y;
    I(m, 0x114) |= 0x100;
    F(body, 0xa4) = y;
}
static int __cdecl hPose(Ptr obj, int group) { // not while he still sinks into it: the walk would go by the old pose, to anywhere
    Ptr m = At(obj, 4);
    if (F(m, 0x29c) > 0) return 0;
    if (!Dead(obj) || !Limp(I(m, 0xc4))) return ((int(__cdecl *)(int, int))0x42f2b0)(I(m, 0xc4), group);
    OntoFloor(obj); // before his distance is measured
    return 1;
}
static void __cdecl hSetOff() {
    Ptr body = Mem<Ptr>(0x97020c), m = At(body, 4);
    int was = I(m, 0xc4);
    if (Dead(body) && Limp(was)) { // as at 0x4891be for those who live, and at 0x5dae40 for how a body turns
        int chest = I(At(At(m, 0x7c), 0), 8), pose = !(I(body, 0xc) & 0x200000) /* not on screen */ || F(At(m, 0x14) + chest * 0x40, 0x24) < 0 ? 0x66 /* face down */ : 0x67;
        float yaw = ((float(__cdecl *)(int, int))0x5d9310)(was, pose);
        ((int(__cdecl *)(Ptr, int, float, float))0x42e560)(body, pose, .25f, 1);
        F(m, 0x108) = -yaw;
        I(m, 0x114) |= 0x200;
        F(body, 0xac) = F(body, 0x114) = fmodf(F(body, 0x114) + yaw + 720, 360);
        I(m, 0xc4) = pose; // for the walk
        ((void(__cdecl *)())0x5a66d0)();
        I(m, 0xc4) = was;
        return;
    }
    ((void(__cdecl *)())0x5a66d0)();
}

static const uintptr_t kHeldBack = 0x5bbe87, kHeldDone = 0x5bbebd;
__declspec(naked) static void hHeld() { // replaces: mov edx, [eax+0bch]. What follows is for the living: it writes far past the end of that record.
    __asm {
        cmp dword ptr [eax + 8], 8
        jne dead
        mov edx, [eax + 0bch]
        jmp kHeldBack
    dead:
        jmp kHeldDone
    }
}

// On the action button when that has nothing else to do. The game's code expects it on the crouch button,
// next to a test for walls that only looks at that button: hence the test here.
static void __cdecl Offer(int *action) {
    if (*action) return;
    Ptr p = Player(), body = nullptr;
    float best = 1e9f;
    for (int i = 0, men = Mem<int>(0x910438); i < men + 10; i++) {
        Ptr o = i < men ? At(Mem<Ptr>(0xa78e60 + 4 * i), 0) : Mem<Ptr>(0xa10620 + 4 * (i - men));
        if (!o || o == At(p, 0x20) || !MayLift(o) || !((int(__cdecl *)(Ptr))0x5a21d0)(o) /* in reach, in front */) continue;
        float at[3] = {F(o, 0xa0), F(o, 0xa4), F(o, 0xa8)}, hit[64];
        float x = at[0] - F(p, 0x144), z = at[2] - F(p, 0x14c), d = x * x + z * z;
        if (d >= best) continue;
        int wall = ((int(__cdecl *)(int, float *, float *, float, int, int, float *, int, int))0x5802d0)(
            -1, &F(p, 0x144), at, F(p, 0x128) + F(p, 0x130), I(p, 0x13c), 0, hit, 1, 8);
        if (wall & 0xe) continue;
        best = d;
        body = o;
    }
    if (!body) return;
    Mem<Ptr>(0x97020c) = body;
    *action = 0x1a;
}
static const uintptr_t kOfferBack = 0x5a468a;
__declspec(naked) static void hOffer() { // replaces: mov ebx, [esp+98h]; xor edi, edi
    __asm {
        push dword ptr [esp + 94h]
        call Offer
        add esp, 4
        mov ebx, [esp + 98h]
        xor edi, edi
        mov ecx, ds:[0a1d63ch]
        jmp kOfferBack
    }
}

// ---- doors while carrying ----------------------------------------------------
// Hinged doors need the action button, which carrying switches off, and pushing one is an animation that
// would leave the body hanging in the air. So the door is used and swung without John's part in it.
static void __cdecl OfferDoor(int *action) {
    *action = 0;
    Ptr door = ((Ptr(__cdecl *)(Ptr))0x5f9270)(At(Player(), 0x20));
    if (!door || I(door, 8) != 4) return;
    Ptr d = At(door, 0xbc);
    // Not 0x16, the hatches: John crouches through those.
    if (I(d, 8) != 0x14 /* hinged */ || I(d, 0x14) /* not closed */) return;
    Mem<Ptr>(0x970208) = door;
    *action = 0x21;
}
static const uintptr_t kDropBack = 0x5a4ced;
__declspec(naked) static void hDropOffer() { // replaces: mov edx, [esp+94h]; mov [ebx], 1bh; mov [edx], edi; jmp
    __asm {
        mov dword ptr [ebx], 1bh
        push dword ptr [esp + 94h]
        call OfferDoor
        add esp, 4
        jmp kDropBack
    }
}

static void __cdecl SwingDoor() {
    Ptr door = Mem<Ptr>(0x970208), john = At(Player(), 0x20);
    if (!door || !((int(__cdecl *)(Ptr, Ptr))0x5e4190)(door, john)) return; // locked: it says so itself
    Ptr d = At(door, 0xbc), mesh = At(At(door, 4), 4);
    mesh -= I(mesh, 0) * 0xb0;
    float *h = (float *)At(mesh, 0x6c); // a point on the door leaf
    float yaw = F(d, 0x18) * 0.01745329f, x = h[0] * cosf(yaw) + h[2] * sinf(yaw), z = -h[0] * sinf(yaw) + h[2] * cosf(yaw);
    float jx = F(john, 0xa0) - F(door, 0xa0), jz = F(john, 0xa8) - F(door, 0xa8);
    F(d, 0x30) = z * jx - x * jz > 0 ? -0.045f : 0.045f; // away from him, about half a second
}
static const uintptr_t kActionBack = 0x5a7be8, kActionDone = 0x5a7d99;
__declspec(naked) static void hUseDoor() { // replaces: mov eax, [970208h]
    __asm {
        mov eax, ds:[0a1d63ch]
        test dword ptr [eax + 10h], 100000h
        jnz carrying
        mov eax, ds:[970208h]
        jmp kActionBack
    carrying:
        call SwingDoor
        jmp kActionDone
    }
}

// ---- keeping it consistent ---------------------------------------------------
static void Drop() { ((int(__cdecl *)())0x5b4670)(); }

static void __cdecl hPlayerUpdate() {
    Ptr p = Player(), john = p ? At(p, 0x20) : nullptr;
    if (Ptr c = john ? At(john, 0xbc) : nullptr) {
        int &state = I(p, 0x1b0);
        if (Carrying()) {
            Ptr body = At(c, 4);
            if (BodyState(body) && Dead(body)) {
                I(At(body, 0xbc), 0x3c) = Mem<int>(0xa2bd40); // seen just now
                g_carried = body;
            }
            if (!BodyState(body)) { // a script took him away or woke him
                I(p, 0x10) &= ~kCarrying;
                At(c, 4) = nullptr;
            } else if (Mem<int>(0xa0a704) /* scene */ || (state != 2 && state != 8 && state != 0x20)) {
                int old = state;
                state = 8; // falling: he is let go without a throw
                Drop();
                state = old;
            }
        } else if (At(c, 4) && !(I(p, 0x10) & kHostage) && (state != 0x10000 /* walking to him */ || Mem<int>(0xa0a704))) {
            // John never got to him: a man held ready to be lifted would sleep for ever. He may be gone, so look him up.
            for (int i = 0; i < Mem<int>(0x910438); i++) {
                Ptr g = Mem<Ptr>(0xa78e60 + 4 * i);
                if (!g || At(g, 0) != At(c, 4) || I(g, 0x10) != 0x1000000 || I(g, 0xc) != 3 || I(g, 0x7fc)) continue;
                ((void(__cdecl *)(Ptr, int))0x424500)(g, 1);
                At(c, 4) = nullptr;
                break;
            }
            if (Exists(At(c, 4))) At(c, 4) = nullptr;
        }
        if (!Carrying()) Noticeable(c);
    }
    ((void(__cdecl *)())0x5a0900)();
}

static void __cdecl hArrive(int ok) { // John has walked up to him, or got stuck on the way (0)
    Ptr p = Player(), c = At(At(p, 0x20), 0xbc), body = At(c, 4);
    float x = F(p, 0x144) - F(p, 0xe9c), z = F(p, 0x14c) - F(p, 0xea4);
    bool stuck = !ok && x * x + z * z > 1; // more than a metre short: he would fly onto the shoulder
    if (BodyState(body)) {
        if (!stuck) {
            if (Dead(body)) ((void(__cdecl *)(Ptr))0x49be80)(body); // guards no longer see him
            return ((void(__cdecl *)(int))0x5bd640)(ok);
        }
        if (!Dead(body)) ((void(__cdecl *)(Ptr, int))0x424500)(At(body, 0xbc), 1); // lies as before
    }
    At(c, 4) = nullptr;
    ((void(__cdecl *)(Ptr, int))0x59dd50)(p, 2);
}

static const uintptr_t kLetGoBack = 0x5b47f8;
__declspec(naked) static void hLetGo() { // replaces: mov [ebp+8], 0. Without this he keeps whatever speed was on the stack.
    __asm {
        xor eax, eax
        mov [ebp + 8], eax
        and dword ptr [ebp + 0ch], 0fffffffeh
        mov [esp + 0ch], eax
        mov [esp + 10h], eax
        mov [esp + 14h], eax
        jmp kLetGoBack
    }
}

// The gun is put away and remembered (patched into the walk to him), and would come back as soon as the lift ends.
// A weapon chosen meanwhile waits for the drop.
static int __cdecl hCanRedraw() { return Carrying() ? 0 : ((int(__cdecl *)())0x5b33c0)(); }
static int __cdecl hWeaponsOff() {
    if (!Carrying()) return ((int(__cdecl *)())0x57a8f0)();
    ((void(__cdecl *)())0x5a81a0)();
    return 1;
}
static void __cdecl hFirstPerson(Ptr p) { // that view takes the button away that drops him
    if (!p || !(I(p, 0x10) & kCarrying)) ((void(__cdecl *)(Ptr))0x5c1820)(p);
}

// ---- guards ------------------------------------------------------------------
// A man on John's shoulder is not "lying down", so guards took him for a comrade in the way: from his side of
// John they neither shot nor struck. A hostage still stops them.
static int __cdecl hLying(Ptr obj, int pose) {
    return Carrying() && obj == At(At(At(Player(), 0x20), 0xbc), 4) || ((int(__cdecl *)(Ptr, int))0x42ea30)(obj, pose);
}
// A punch or kick counts only if it meets its target first, and the carried man swallowed half of them.
static Ptr __cdecl hBlow(int room, float *from, float *way, int a, float *at, float *normal, int b, int skip, int flags, int c) {
    if (Carrying()) flags |= 0x200; // the game's own "not the man John holds", as for their sight
    return ((Ptr(__cdecl *)(int, float *, float *, int, float *, float *, int, int, int, int))0x439730)(room, from, way, a, at, normal, b, skip, flags, c);
}

static float g_sleep = 30; // seconds he stays down at least once put down; the game has 3, for falls

void CarryInit() {
    struct { uintptr_t at, old; void *fn; } calls[] = {
        {0x546018, 0x5a0900, hPlayerUpdate}, {0x5c0f06, 0x5b33c0, hCanRedraw}, {0x52d9ee, 0x57a8f0, hWeaponsOff},
        {0x5c19c6, 0x5c1820, hFirstPerson}, {0x5a44c7, 0x47c790, hUnconscious}, {0x485456, 0x5db090, hDies},
        {0x47e747, 0x42ea30, hLying}, {0x5f4471, 0x439730, hBlow}, {0x5a21f0, 0x42f350, hPose}, {0x5a7bb7, 0x5a66d0, hSetOff}};
    // All of it or nothing: half of it can crash.
    for (auto &c : calls)
        if (Mem<uint8_t>(c.at) != 0xe8 || c.at + 5 + Mem<int>(c.at + 1) != c.old) return Log("PATCH SKIPPED: carrying bodies, %x", c.at);
    if (!Check(0x5b47f1, {0xc7, 0x45, 0x08, 0, 0, 0, 0}) || !Check(0x5a6836, {0x68, 0x40, 0xd6, 0x5b, 0}) ||
        !Check(0x48ef42, {0xd8, 0x1d, 0xf0, 0xcf, 0x7c, 0}) || !Check(0x48ef59, {0xd8, 0x05, 0xf0, 0xcf, 0x7c, 0}) ||
        !Check(0x5a2315, {0x89, 0x35, 0x0c, 0x02, 0x97, 0}) || !Check(0x5a4681, {0x8b, 0x9c, 0x24, 0x98, 0, 0, 0, 0x33, 0xff}) ||
        !Check(0x5a39b8, {0x8b, 0x94, 0x24, 0x94, 0, 0, 0, 0xc7, 0x03, 0x1b, 0, 0, 0, 0x89, 0x3a, 0xe9}) || !Check(0x5a7be3, {0xa1, 0x08, 0x02, 0x97, 0}) ||
        !Check(0x5a685f, {0x6a, 0x0a}) || !Check(0x5bbe81, {0x8b, 0x90, 0xbc, 0, 0, 0}) ||
        !Check(0x5daa05, {0xd8, 0x1d, 0xc4, 0x7a, 0x7d, 0}) || !Check(0x5daa46, {0xd8, 0x1d, 0xc4, 0x7a, 0x7d, 0}))
        return;
    for (auto &c : calls) RetargetCall(c.at, c.old, c.fn);
    Set<void *>(0x5a6837, hArrive);
    Set<uint8_t>(0x5a6860, 0x0c); // 4 = put the gun away and remember it, instead of 2 = forget it
    Set(0x48ef44, &g_sleep);
    Set(0x48ef5b, &g_sleep);
    Set(0x5daa07, &g_keep);
    Set(0x5daa48, &g_keep);
    for (int i = 0; i < 6; i++) Set<uint8_t>(0x5a2315 + i, 0x90); // the search marked him as the one to grab
    JumpTo(0x5b47f1, {0xc7, 0x45, 0x08, 0, 0}, hLetGo);
    JumpTo(0x5a39b8, {0x8b, 0x94, 0x24, 0x94, 0}, hDropOffer);
    JumpTo(0x5a7be3, {0xa1, 0x08, 0x02, 0x97, 0}, hUseDoor);
    JumpTo(0x5bbe81, {0x8b, 0x90, 0xbc, 0, 0}, hHeld);
    JumpTo(0x5a4681, {0x8b, 0x9c, 0x24, 0x98, 0}, hOffer);
}

// ---- grabbing a man from behind ----------------------------------------------
// Settings of its own ([Game]), with or without the rest of this file. The game offers it within 1.14 m and to a
// standing John only, while guards sense him from about 1.7 m (1.1 on Easy).
static float g_grabReach = 1.3f; // metres, squared; this is the game's own

// The game's angle and height tests are passed. Whatever it would not have offered itself has to pass these too.
static int __cdecl MayGrab(int *action, Ptr man) {
    Ptr p = Player(), floor = At(At(At(p, 0x20), 0xbc), 0xc68);
    auto apart = [p](Ptr o) {
        float x = F(o, 0xa0) - F(p, 0x144), y = F(o, 0xa4) - F(p, 0x148), z = F(o, 0xa8) - F(p, 0x14c);
        return x * x + y * y + z * z;
    };
    float d = apart(man);
    if (!(I(p, 0x10) & 1)) {
        if (d <= 1.3f) return 1;
    } else if (!floor || floor[8] & 0x60) return 0; // too low to stand up, as for the crouch button (0x5a4d6b)
    // He may be in a movement the glide cannot interrupt, such as getting up from a crawl: then only the man would move.
    if (!((int(__cdecl *)(Ptr, int))0x430610)(At(p, 0x20), 0x146)) return 0;
    if (*action == 0x19 && apart(Mem<Ptr>(0x97020c)) <= d) return 0; // the last one found wins, so not over a nearer one
    // John glides to a spot behind him. A wall on the way would stop John, and the man be pulled through it.
    float yaw = F(man, 0xac) * 0.01745329f, hit[64];
    float spot[3] = {F(man, 0xa0) - 0.75f * sinf(yaw), F(man, 0xa4), F(man, 0xa8) - 0.75f * cosf(yaw)};
    for (float t = .125f; t < 1.2f; t += .125f) { // nor over a gap: he would fall into it
        float at[3] = {F(p, 0x144) + (spot[0] - F(p, 0x144)) * t, F(p, 0x148) + (spot[1] - F(p, 0x148)) * t, F(p, 0x14c) + (spot[2] - F(p, 0x14c)) * t};
        if (((float(__cdecl *)(float *, float, float, Ptr *, Ptr *, int, int))0x57e810)(at, .5f, .5f, nullptr, nullptr, 0, 0) < at[1] - .5f) return 0;
    }
    return !(((int(__cdecl *)(int, float *, float *, float, int, int, float *, int, int))0x5802d0)(
        -1, &F(p, 0x144), spot, F(p, 0x11c) /* standing height */, I(p, 0x13c), 0, hit, 1, 8) & 0xe);
}
static const uintptr_t kGrab = 0x5a4661, kNoGrab = 0x5a466d;
__declspec(naked) static void hGrab() { // replaces: mov edx, [esp+94h]
    __asm {
        push esi
        push dword ptr [esp + 98h] // [esp+94h] before the push above
        call MayGrab
        add esp, 8
        mov edx, [esp + 94h]
        test eax, eax
        jz no
        jmp kGrab
    no:
        jmp kNoGrab
    }
}

void GrabInit() {
    bool farther = g_cfg.grabRange > 1.1402f, crouched = g_cfg.grabCrouched;
    if (!farther && !crouched) return;
    if (!Check(0x5a4488, {0x83, 0xe0, 0x41}) || !Check(0x5a459d, {0xd8, 0x1d, 0xb4, 0xcf, 0x7c, 0}) || !Check(0x5a465a, {0x8b, 0x94, 0x24, 0x94, 0, 0, 0}) ||
        !Check(0x5bd616, {0x81, 0xe1, 0x5f, 0xfe, 0xff, 0xff}) || Mem<uint8_t>(0x5a2315) != 0x90 && !Check(0x5a2315, {0x89, 0x35, 0x0c, 0x02, 0x97, 0}))
        return;
    if (farther) {
        g_grabReach = fminf(g_cfg.grabRange, 1.8f); // as far as it was tried: John then glides at 7 m/s
        g_grabReach *= g_grabReach;
        Set(0x5a459f, &g_grabReach);
    }
    if (crouched) {
        Set<uint8_t>(0x5a448a, 0x40);    // the search is still off while he crawls
        Set<uint8_t>(0x5bd618, 0x5e);    // the grab ends the crouch as it ends the other stances
    }
    for (int i = 0; i < 6; i++) Set<uint8_t>(0x5a2315 + i, 0x90); // as above: a man lying near would be grabbed in his place
    JumpTo(0x5a465a, {0x8b, 0x94, 0x24, 0x94, 0}, hGrab);
}
