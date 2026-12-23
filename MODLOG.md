# Second Sight mod log

These are the working notes behind the mod: how the game works inside, what was changed and why, and which attempts
failed. You don't need any of it to use the mod. The [README](README.md) covers that.

Most sections start with a short summary marked **In short**. Everything below it is detail for anyone who wants to
check the work or continue it.

**Reading the details**

- Numbers such as `0x5a4482` are addresses: the place in the game's memory where a piece of code or data sits. They only
  match the Steam version named below.
- A **patch** changes a few bytes of the game's code while it runs. A **hook** makes the game call the mod's code at a
  certain point.
- The **virtual screen** is an imaginary screen at a low resolution. The game draws its text and icons for that size, and
  the mod enlarges the result to fit the real one.
- `[V]` means it was seen working in the game. `[S]` means it was worked out from the game's code,
  outside the game.
- "User" is the mod's author, reporting what they saw while playing.
- This is a diary, so later entries sometimes correct earlier ones. "Untested" means it was untested when the entry was
  written. A later line often says how it turned out.

Steam app 11550, `secondsight.exe` SHA-256 `b6402f7b…b637ba` (PE timestamp 2004-10-31, x86, base 0x400000, no ASLR).
All addresses are for this build. Tags: [V] verified in game, [S] static analysis only.

## Route

**In short:** The game's program file is encrypted on disk and only unlocks itself as it starts. The mod leaves that
file alone. It takes the place of a Windows file the game loads anyway (`dinput8.dll`), waits until the game has
unlocked itself, and then makes its changes in memory.

- `.text` is SteamStub-encrypted on disk (`.bind` section). Analysis image = memory read from the running game
  (`scratchpad/ss_mem.bin`, flat, file offset = VA - 0x400000). Exe on disk is never modified.
- Game loads `d3d9.dll` by full System32 path (0x64ab30), so a d3d9 proxy is impossible. `DINPUT8.dll` is a normal
  import: **dinput8.dll proxy** in the game folder.
- DllMain runs before the stub decrypts code. IAT hook on `KERNEL32!GetVersionExA` fires from CRT startup after
  decryption and before game init; signature check on 0x416120 gates patching. [V]
- Build: `build.bat [deploy]` (MSVC BuildTools 2022 x86, CMake+Ninja, SDL3 3.4.2 static from a local source tree).
- Test: `scratchpad/run.py <secs>` launches via `steam://rungameid/11550` and kills its own PID;
  `um win shot --exe secondsight.exe out.png` captures the window (windowed only; exclusive fullscreen captures black);
  `um win drive --proc secondsight "focus" "key 0x20"` presses SPACE at the title.
- Backup: original cfg at `scratchpad/secondsight.cfg.orig` (only change: scr_fullscreen T->F, which the exe ignores).

## Config (exe side)

**In short:** Where the game reads its own settings file, and which settings in that file it never looks at.

- cfg loader 0x416120: `scr_width`->0x8724f4, `scr_height`->0x8724f8, `scr_hz`->0x8724fc (chosen values).
  WinMain 0x419d90 reads the same names into the live device values 0x872500 / 0x872504 / 0x872508.
  Getter 0x4051b0 cdecl(name, default)->char*. Calls for scr_*: 0x41615e, 0x416178, 0x416192, 0x419eb9, 0x419ed3, 0x419eed. [V]
- `scr_fullscreen`, `MOUSE_X`, `MOUSE_Y`, `JOY_RELOAD`, `JOY_GUN_9`, `mouse_sens` in the shipped cfg are unknown to the exe.

## Render / UI

**In short:** How the game sets up its picture, and how the wide view was made: by showing more at the sides instead
of stretching. Text and icons are placed by counting pixels, which is why they shrink at high resolutions.

- DXUT (2004). 0x41a0a0 calls DXUTFindValidDeviceSettings(out, in, match) 0x645a30, cdecl. Settings: +0x0C behavior
  flags (0x80), +0x10 W, +0x14 H, +0x30 Windowed, +0x40 Hz, +0x44 interval. Match options: +0x34 refresh, +0x38 interval
  (0 ignore / 1 preserve / 2 closest). Windowed and vsync overrides work. [V]
- Device ptr 0x8dd0f4. Options-menu mode whitelist 0x4171b0. ChangeRes 0x417070(w,h,hz).
- Aspect: callers compute (H*[0x7ccc70]=1/3)/(W*[0x7ccc48]=1/4), SetCamProj 0x4433a0(near, far, aspect, fovDeg) multiplies
  by vpW/vpH, BuildProj 0x616e00; FOV is vertical. 21 `fmul [0x7ccc70]` sites (list in display.cpp) repointed to a
  float 0.25*W/H gives hor+. [V at title and profile menu, 16:9 and 16:10]
- Leftovers [S]: 0x4a16ae/0x4a16df, 4/3 users 0x47f43f
  0x4f4623 0x52a576 0x555577.
- 2D: pixel-space XYZRHW via immediate mode Begin 0x40dcf0 / End 0x40e100 (vertex ptr 0x8daf00, count 0x8daf14,
  FVF flags 0x8dafa0, deferred list flag 0x8daf6c). Layout is ad hoc: x*W/512 helpers (0x615db0, 0x615e70, 0x615ea0,
  0x616170), W/640 and H/480 in 0x63ea50, raw pixel offsets. HUD insets 0xa05b60 / 0xa05b68 (left/right), 0xa05b64 / 0xa05b6c.
  Text 0x612c10, sprite 0x411270 (int16 12.4 UVs), rect 0x412d30, scissor 0x40d3a0, viewport 0x40f9a0, FMV quad 0x62fc91.
- ">1080p scanlines" hypothesis [S]: 12.4 UVs in signed 16 bits overflow at >= 2048 px (movsx at 0x4112cf, 0x4112ff,
  0x4113b4, 0x411449; framebuffer distortion effect 0x4d4af3-0x4d4f62). Screen-size render targets are pow2-rounded (0x4140a0).
- Reference: ThirteenAG's fix is at `source/SecondSight.FusionFix/` in WidescreenFixesPack (pillarboxes the HUD via the insets).

## Input [S]

**In short:** The PC version can't read a controller, but the console version's button handling is still inside it.
The mod reads a modern controller and passes the buttons on to that old code.

- DirectInput init 0x416c80; keyboard dev 0x8dd0fc (NONEXCLUSIVE|FOREGROUND), mouse dev 0x8dd100 (EXCLUSIVE|FOREGROUND). No joystick code.
- Poll 0x53fba0 cdecl(): `u8 key[256]` 0x95aec0 (prev 0x95abc0), DIMOUSESTATE 0x95b648 (lX, lY +4, lZ +8, buttons +0xc).
- Name table 0x891528, 12-byte `{name, value, textId}`; buttons at 0x891b28, axes at 0x891cc0 (X1=1, Y1=2, X2=3, Y2=4).
- Button masks: LEFT1 1, RIGHT1 2, UP1 4, DOWN1 8, LEFT2 0x10, RIGHT2 0x20, UP2 0x40, DOWN2 0x80, BACK 0x100,
  START 0x200, L/L2 0x400, R/R2 0x800, PRESS1 0x1000, PRESS2 0x2000, R1 0x4000, L1 0x8000, SCREENSHOT 0x10000,
  ESCAPE 0x20000, ENTER 0x40000, CURSOR_UP/DOWN/LEFT/RIGHT 0x80000/0x100000/0x200000/0x400000, GUN_n 0x800000<<n.
- Pads: `Pad pads[5]` 0x959910 stride 0x3c; playerPad[4] 0x959900. Pad: +00 float deadzone 0.25, +04 connected,
  +08 prev, +0c cur, +10 pressed, +14 released, +18 float axis[7] (X1 +1c, Y1 +20, X2 +24, Y2 +28), +34 int rumble 0..127, +38 suppress.
- Builder 0x540830 cdecl(Pad*, idx); idx != 0 clears. Call site 0x53f8b2. Poll call site 0x53f8f2. Per frame: 0x43c35e -> 0x580450 -> 0x53f8f0.
- Accessors: held 0x53ef00, pressed 0x53ef40, released 0x53ef70, axis 0x53f100 (per-axis deadzone rescale except ids 3, 4), consume 0x53efa0.
- Signs: Y1+ forward, X1+ right, X2+ look right, Y2+ look up.
- Look: third-person aim 0x5c52d0 adds axis 3/4 straight into the aim offsets (per-frame deltas, clamped by tp_clamp_*);
  0x5c64a1 switches lock-on target on a mouse flick over `tp_change`; 0x5d10b0 is an in-world pointer (mouse getters + LMB).
- Mouse: X2 = lX / ((opt-8)*0.5+8) * mouse_sense_factor (opt [0x87c5d0]=8; getters 0x53fd20 / 0x53fd60). X2/Y2 are
  per-frame deltas, not rates. Direct getter callers bypass the pad (0x4a09c4, 0x4b512a, 0x5c64a1, 0x5d118d), so the
  right stick is injected as mouse counts after the poll.
- Menus (widget system, update 0x4ba2f0 / 0x4ba310, input gather 0x4b50c0): four screens at 0xa56e00 stride 0xe4,
  current index [0xa57190]; screen +0x0c root menu, +0x10 cursor enabled (only writer 0x4b2230; reset 0x4b9490 clears all),
  +0x18 / +0x1c cursor position (sprite 0x197 drawn by 0x4a32c0, 0x582990, 0x57cc50). Menu +0x40 flags (0x40000 = no cursor),
  +0x174 first item, +0x180 / +0x184 column / row, +0x194 selected item, +0xc0 pressed, +0xc4 held.
  Input masks, table 0x921b28: up/down/left/right = CURSOR bits, accept 0x40000, back 0x20000, extras 0x10, 0x40.
  With the cursor on, 0x4b50c0 skips the four directions and 0x4b8680 selects by hover (nothing selected off-item).
  With it off the console path runs: directions from CURSOR bits or |X1|,|Y1| > 0.5, accept acts on +0x194;
  0x4b7e90(menu, item) selects, 0x4b81d0(root) returns the innermost open menu.
- Second front-end layer (per-player panes [0xa5be34], 0x4a0730): CURSOR bits or left stick with auto-repeat; its mouse flag
  (+0x18 bit 2) has no writer.
- Title "press start": pressed & 0x40280 (0x4a83f8).
- Rumble: setter 0x53f270(player, int), needs [0xa2bd34]==5 and option [0x87c5cc] != 0; value at pad+0x34, reset after the poll (0x43c378). No output path. State 5 is normal play (0x50de10).
- Prompts: 0x53fde0(mask)->"'KEY'" from table 0x95acc0 (16 bytes per bit: key, name, key2, name2); 0x53fea0(axis);
  0x53f4c0(action) looks the mask up in the player's action table (+0x24 + action*4).
- Gamepad mod (input.cpp) [S]: SDL3 pad merged into pad 0 after the builder; right stick added to DIMOUSESTATE as counts;
  cursor flag held at 0 while the pad is the active device (shadowed via hooks on 0x4b2230 / 0x4b9490), A/B add the
  accept/back bits at the menu's held read (0x4b513f), prompt names from 0x53fde0 hook. Replaced functions must keep
  ecx/edx if the original did (the exe was built with LTCG; callers of 0x4b2230 and 0x53fd00 were checked).

## Timing

**In short:** How the game keeps time. Its speed is tied to its frame rate, and a number of effects would run slowly
above 60 frames per second. An early version of the mod ran at up to 240. That was dropped later.

- WinMain loop 0x41a230 -> DXUT render 0x646550 -> render callback 0x417720 (state 0x8dd2f8) -> 0x43e080 -> 0x43e020
  -> 0x43c310 (logic+draw) -> timeTickEnd 0x61c4f0 -> timeTickStart 0x61c1d0 (called at 0x43e06a) -> TimerUpdate 0x4243e0.
- Stock timer: RDTSC / registry MHz computed in 24-bit x87, so seconds-since-boot is rounded to float; the quantum grows
  with uptime (about 1 ms under 4.5 h, 15.6 ms at 73 h). Timer struct: +0 freq, +8 start, +0x10 now, +0x18 delta (doubles).
  Instances 0xa0cb80 (game), 0xa0cd40 (loading), stack local in the movie player 0x62f4e0. Init 0x4242e0(Timer*).
- timeTickStart: acc (float 0x9ebdcc) += delta*60; total = ftol(acc) -> 0x9ebdd0; diff clamped to <= 5 (7 in cutscene) and >= 1 (0x61c308).
  Globals: int game ticks 0x8bb378 (359 refs), float 0x8bb380 (720 refs), int real ticks 0x8bb374, float 0x8bb37c,
  pause 0x9ebddc (-1 = single step), fast-forward 0x90a31c, cutscene ptr 0xa0a704. Cutscene float tick = clamp(delta*60, 0.7, 7).
- Limiter: minDelta 1/61 s imm at 0x61c26e. Stock vsync: fullscreen DEFAULT interval (0x644bef).
- Mod: QPC timer, limiter imm from ini, >=1 clamp removed (0x61c30a jne->jmp), float ticks = delta*60 each frame. [V: 240 fps, 60.0 ticks/s]
- High-fps hazards [S, not fixed]: 111 sites gate on int tick == 0, 31 of them use the float tick in the body and would
  run slow (0x445877 0x4859c2 0x4d8840 0x4dafd0 0x4db620 0x4dfcee 0x4faf79 0x4fdd0c 0x504900 0x5084c4 0x51e060 0x51ebeb
  0x51fe30 0x523bc0 0x523d15 0x524c79 0x52f321 0x54efa0 0x567820 0x56dbd0 0x59d3f0 0x5b1ff8 0x5b9000 0x5bc504
  0x5bec6b 0x5c0d6e 0x5e7870 0x5f4690 0x608938 0x60c6ab 0x61ece1). Candidate fix per site: retarget the gate operand
  0x8bb378 -> 0x8bb380 (float 0.0 is all-zero bits) where the loaded value is not reused as an int.
  `rand % (N / tick)` at 0x4fc0f0, 0x4fcf58, 0x518cee may divide by zero on 0-tick frames; 15 fdiv by float tick; 13 sites special-case tick == 1.

## Status (2026-12-19)

**In short:** Where the mod stood in its first days. Much of this has changed since.

- [V] loader, resolution override (2560x1600@240 fullscreen, 1280x720 windowed), vsync, hor+ at title/menu,
  precise timer, 240 fps at exactly 60.0 ticks/s (ini `[Debug] Stats=1` logs this).
- [S] gamepad rebuilt 2026-12-20 from static analysis only (menus via the console navigation path); untested in game.
- [S] Lock-on switch: 0x5c5f30 takes mouse x/y (calls 0x5c64a1, 0x5c64b3/0x5c64ba; y negated unless [0x91c890]), and if the length beats `tp_change` passes the unit direction to 0x5c30c0 -> 0x5c3220(target). Mod: right-stick push past 0.9 (re-arms under 0.5) returns a large value from those three calls for one frame. Untested.
- [S] Name entry: 0x4c2470, state [0xa56d00] (+0x18 length, +0x34 text, +0x38 max, +0x20 done, +0x24 cancelled). Esc = pressed bits via 0x4a1540 (call 0x4c247e); chars from the WM_CHAR queue 0x8dc8c8 (push 0x416320, pop 0x416340, call 0x4c24c0): 13 accept, 8 delete. Mod feeds both from the pad. Untested.
- [S] Button icons: text code 0x0B + '1'..'5' draws textures/misc/stdbutton1..5 (PS circle, cross, triangle, square, select; handles at 0xa0d4a0, loaded by 0x4ad600) in renderer 0x611f70. PC swaps the codes for key names in 0x610260 via 0x53fde0. 0x0B + 'A'..'K' (table 0x8ba3a0) has no textures on PC. P4CK paks: header magic, dir offset, dir size, names size; 16-byte entries {name offset from dir start, data offset, size, 0}; DDS inside has dwSize 128. Mod returns the codes from the prompt hook (`ButtonIcons`). Untested.
  Earlier attempt (2026-12-19): sticks worked for the user, buttons/menus/prompts did not, at 240 fps and with menus in cursor mode.
- Not done: UI un-stretch/scale, the 31 gate fixes, the >= 2048 px artifact, any in-level testing.

## Gotchas

**In short:** Traps met while building the mod, followed by early notes on the field of view, the PDA and the menus.
1. Ghidra (REA) needs the PE EXECUTABLE flag and found few functions; capstone on the flat image is the reliable tool
   (dump everything once to a text file split at padding-aligned function starts, then grep it).
2. CMake target must not be named `dinput8`, and its import lib must not be `dinput8.lib` (SDL links the system one).
3. `WIN32_LEAN_AND_MEAN` drops `IUnknown`; the proxy signature uses `void*`.
4. `python -I` hides user-site capstone; a script named `dis.py` shadows the stdlib module capstone imports.
5. Python `open(p, 'w')` on Windows defaults to cp1252: pass `encoding='utf-8'` or a failed write truncates the file.

- [S] FOV: culling frustum 0x442f40(camera, planes) (call 0x44a4f6) reads camera+0x374 itself, so the SetCamProj hook alone culled the level at the picture edges. Mod scales +0x374 around that call. Many other readers of +0x374 (world-to-screen helpers) still see the stock angle. Cutscenes (cinematic or script) are left unscaled. Untested.
- [S] PDA pages: 0x5836b0 reads pad pressed bits directly: 0x300 (Back/Start) closes, 0x20000 (Esc) goes back a page (call 0x58378a). Mod adds Esc for B there. Untested.
- [S] Menu gather 0x4b50c0: loops pads 0..3 by menu+0x3c bit mask; cursor flag is taken from screen menu+0x38, cursor position from the current screen; nine actions, masks at 0x921b28 (up, down, left, right, accept, back, 3 extras), timers at screen+0x7c, last held at screen+0x78. Front-end screens 0x4afbd0 / 0x4b0820 / 0x4b0da0 read pressed bits via 0x4a1540 (d-pad 4/8, face buttons, Esc).
- [R] Level select is a carousel inside the menu system: buttons type 7 with item flag 4 (+0x20). Menu items: types 4/7/8 are the selectable ones (0x4b2d20); flag 4 is skipped by the pad navigation (0x4ba8e8..) and by accept (0x4baaec tests flags 5 before calling item+0x2c). Log on that screen showed selected = 0 and no reads through 0x4a1540, so the list screens 0x4afbd0/0x4b0820/0x4b0da0 are not it.
- [S] Mod keeps cursor mode on for a menu with no pad-selectable item (pointer driven by the game's own cursor code, A = click). Untested. PadLog also traces callers of 0x53ef00 / 0x53ef40.

## Icon pack for non-PlayStation pads

**In short:** The game only has pictures of PlayStation buttons. This is how the mod gets it to draw Xbox and Nintendo
ones in the same places.

- Inline icon codes are 0x0B plus a character. The renderer 0x611f70 takes the icon path when
  isdigit passes (call 0x6121a3) and `char - '1'` is below 9 (0x6121ba; the width pass has the
  same limit at 0x6109ed). Characters from 'A' up are a separate animated-sprite path (table
  0x8ba3a0), so the icon range can grow to exactly 16: '1'..'@'.
- Handle table 0xa0d4a0: slots 0-4 are stdbutton1..5 (32x32), 5-7 empty, 8 another texture.
- Icon draw: handle loaded at 0x6121cc, bound at 0x612218, drawn immediately through the
  callback, font texture bound again at 0x612299. The bind reads the entry size, and the
  texture apply 0x415f70 reads the D3D texture pointer from the entry at draw time with no
  caching, so swapping entry+0 between the two binds draws any texture at the icon's place.
- Texture table: `[0x872278]` -> {entries, ..., low mark +8, count +0xc}, 32 bytes per entry:
  +0 IDirect3DTexture9*, +0x14/+0x15 filter flags, +0x18 width, +0x1a height.
- Icons: CC0 controller icon pack, "Default" style, Xbox and Nintendo sets, scaled to 64x64
  by tools/make_icons.py into src/icons.bin and linked as a resource. Not tested in game yet.
- Code expansion 0x610260 (jump table 0x61039c, index bytes 0x6103cc, codes '1'..'I'):
  '1' 0x20 circle, '2' 0x80 cross, '3' 0x40 triangle, '4' 0x10 square, 'A' left/right pair,
  'B' up/down pair, 'D'/'E' strings from [0x90a338], 'G' 0x400, 'H' 0x4000, 'I' 0x800; every
  other code is dropped. Some text is expanded twice, so an icon code returned from the
  prompt hook is read again as a console code: the crouch prompt (square, west button) came
  out as "\x0b3", was re-read as triangle and drew the north button. Pack icons 0-3 now use
  the game's numbering and 0x610260 is wrapped to carry '5'..'@' through.
- Expansion codes 'D' and 'E' are whole phrases ("movement keys", "the mouse", text table
  +0x65d8/+0x65dc); with the pad in use the mod writes "the left stick"/"the right stick"
  (English only).
- Tutorial text is expanded when it appears and then kept, so it shows the device that was
  in use at that moment.

## FOV: second projection in the room renderer

**In short:** Parts of each room are drawn separately, with their own viewing angle. They have to be widened as well,
or they don't line up with the rest of the picture.

- Room visibility is a portal flood (driver 0x43aa10, recursion 0x4385c0, clipper 0x4381f0).
  It projects portals with the matrix at [camera+0x20c] = view * projection, and the
  projection ([camera+0x204]) is the one SetCamProj builds, so it follows the FOV hook.
  Per-room screen rectangles land at camera+0x3b0 + room * 12, the visible list at +0x1092.
- The room renderer 0x436bd0 draws extra layers through 0x4c9040 (three calls) and 0x4cab00,
  each with its own BuildProj 0x616e00 from camera+0x374 (near and far * 1.005). Those kept
  the stock angle, so their geometry did not line up with the widened picture. Mod replaces
  the fld at 0x4c90b7 and 0x4cab6a. Other BuildProj callers use fixed angles. Untested.
- Tutorial lines ("Try moving %3 to select different items") fill %n from 0x53fea0(1..4):
  1, 2 "movement keys", 3, 4 "the mouse". Reached by tail jump from 0x53f4c0 for action codes
  0x30..0x3b and by three direct calls. Hooked to name the sticks while the pad is in use.
  The 0x610260 'D'/'E' codes are a different route to the same phrases.

## FOV and fixed cameras

**In short:** Some rooms are filmed by a fixed camera placed outside the walls. A wider view would show past the edge
of the room, so the mod zooms these cameras in slightly, and the field of view setting leaves them alone.

- Camera type is camera+0x218, set from the first field of the level's camera object
  (0x446fc0 -> 0x43ebc0). Logged in Isolation: 14 fixed room camera, 15 dynamic camera,
  0 first person, 24 stick-steered psi camera (0x5a88b0), 16 cinematic, 27 script cutscene,
  3 front end. The game groups 13 with 14 and 15 (0x449817); 13 not seen yet.
- Fixed room cameras sit outside the walls, looking in through back faces, framed so the
  picture stays inside the room. Any wider view shows past the room, so the FOV setting
  now applies to types 15 and 0 only, and to 24 when entered from one of those.
- Fixed cameras are also framed for 4:3; the widescreen fix adds width, which showed past the
  room at the sides. On widescreen they are zoomed by (4/3)/(W/H) through the same hook, so
  the sides match the 4:3 framing and the top and bottom are cropped.

## Title screen prompt

**In short:** "Press SPACE key" was tiny at high resolutions. It is now a readable size, and says "Press START" when a
controller is in use.

- Front-end overlay 0x4a3580, state [0xa5bc88] == 1: "Press SPACE key" (text table +0x62bc),
  font 0x18 (0x610590), centred and 80% down the view ([0xa0a628] +0xc, +0x20), drawn by
  0x613130(x, y, text, colour, alpha) at 0x4a36f4. Fixed pixel size, so tiny at high
  resolution. The update 0x4a8320 leaves the state on pressed & 0x40280 (Enter, Start, cross).
- Mod runs that draw in the virtual screen and, with the pad in use, shows "Press START"
  (text table +0x598, the console line). A connected pad now counts as the device in use
  until the first key press, so the title shows it from the start.

## Borderless, multisampling, anisotropic filtering (untested)

**In short:** The first version of three display options: a borderless window, smoother edges (anti-aliasing, also
called multisampling) and sharper surfaces at a distance (anisotropic filtering). It took more work, described in the
next section.

- DXUTDeviceSettings present parameters: +0x20 MultiSampleType, +0x24 quality, +0x28
  SwapEffect; match options +0x20 multisample, +0x24 swap effect.
- Windowed=2: windowed device at the desktop size; the DXUT window's caption and frame are
  removed (before device creation and whenever they return) and it is placed at 0,0.
- AntiAliasing: multisample count asked for with "closest" matching, swap effect discard.
  Not known yet whether the game's render-to-texture effects accept a multisampled depth
  buffer.
- Anisotropy: IDirect3DDevice9 vtable slot 69 (SetSamplerState) replaced; linear min filters
  become anisotropic. The calls at 0x41602f/0x416061 set address modes U and V, not filters.

## Named textures

**In short:** Where the game keeps the pictures for its menus, followed by two more rounds of getting the display
options above to work.

- Resource list 0x915a58, 24 bytes each, count [0x91974c]: +0 type (3 = named texture),
  +0xc name, +0x14 texture handle. Lookup by name 0x49f850; a fixed UI table at 0x87c950
  (24 bytes: name, handle) is resolved by 0x4ad600 and read by id through 0x4ad350.
- At the front end the list holds only textures/misc/* (39 entries: button art, logos, legal
  screens, glows, igmtex, amountbar, book). The in-level HUD's own textures are not in that
  dump; they need a dump taken in a level.
- First test: borderless gave a 2540x1500 back buffer (DXUT fits windowed sizes to the work
  area), multisample stayed 0 (DXUT's combination list only offers none here, the "closest"
  request is ignored), and anisotropy had no effect: the game sets its filters once, from
  win32/fx/_startup.fx (Min/Mag/Mip LINEAR on samplers 0 and 1), before the vtable hook is in,
  and GetSamplerState is no help on this device. Now the result of FindValidDeviceSettings is
  edited instead (desktop size; multisample count checked with CheckDeviceMultiSampleType,
  swap effect discard, lockable back buffer flag off), and the hook sets samplers 0 and 1
  again when it goes in. Untested.
- Second test: device got 2560x1600, multisample 8, but the picture was dark and see-through.
  The game makes its own screen-sized depth buffer at 0x417610 (CreateDepthStencilSurface,
  D24S8, multisample type 0 pushed at 0x41766b, pointer [0x8dd10c], bound in 0x417720), and
  keeps it bound while drawing into effect textures (0x40fcd0 switches only the target).
  A depth buffer must have the target's sample count. Now: the pushed type is set to the
  device's count, and device vtable hooks (Reset 16, SetRenderTarget 37,
  SetDepthStencilSurface 39) bind a spare non-multisampled depth buffer, cleared, whenever
  the target is a plain texture, and the game's buffer when it is the back buffer. Effects
  drawn into textures therefore no longer see the scene's depth. Untested.

## Pak files and UI textures

**In short:** How the game packs its files, and an attempt at sharper artwork for the on-screen display. That artwork
was dropped later.

- pak\*.pak are "P4CK": header = magic, directory offset, directory size, names size;
  16-byte entries = name offset (from directory start), file offset, size, 0. 15083 files.
- UI/HUD art is textures/misc/*.dds (508 files, mostly in storymem\l_52_stm.pak and
  arcade\l_101m.pak): DXT1/DXT3/RGB32, 16 to 128 px, stored upside down, standard DDS
  apart from header size 128 and empty flags. HUD: hud*, inv_*, ammo_*, g2health*,
  g2stamina/telekinesis icons, g2guntarget*, g2sniper*, crosshair_*, digital0-9, bud_*,
  psiinner/outer, pda/*. tools/extract_textures.py writes them all to PNG.
- Loading: resources name ".raw", changed to ".dds" in 0x49f900. By name 0x413a60, by id
  0x413b70 ("textures/%06x.dds"); both: size 0x49ddf0(name), in-memory pointer
  0x49dd70(name) or read 0x49e4e0(name, buf, size), then 0x4133b0 (size in ebx) calls
  D3DXCreateTextureFromFileInMemoryEx 0x6a845d at 0x4133f5 and stores the reported image
  size in the texture table (+0x18, +0x1a).
- Mod (textures.cpp): with a folder ssmod_textures\ next to the exe, the size queries record
  the name and the D3DX call loads ssmod_textures\<name minus "textures/">.dds or .png
  instead, reporting the original's size. Untested.
- HUD/UI art pass: tools/upscale_hud.py runs ComfyUI's 4x-PBRify_UpscalerV4 model (through
  ComfyUI's Python with spandrel, no server) over 192 HUD/UI textures, colour and alpha
  separately, soft glows resized smoothly instead, output to <game>\ssmod_textures\misc.
  VectorCraft's image trace (vectorcraft-cli run, imageTrace.makeAndExpand) was tried for the
  line art and rejected: on 16-128 px sources it follows the pixel staircase. Untested in game.

## Widescreen cutscenes, near plane, PDA volume (untested)

**In short:** On a wide screen, things popped into view at the sides of cutscenes, and some objects could be seen
through. This section has what was tried for both, and a first attempt at changing the PDA's volume sliders with a
controller.

- User report at 3840x2160, AA 8x, FOV 1.0, bars removed: characters and objects pop in at the
  sides in cutscenes, some things see-through in cutscenes, level still see-through in play.
- Cutscenes (cinematic flag or script owner set) now take the fixed-camera zoom
  (4/3)/(W/H) when RemoveLetterboxing is on: the stock bars are 60 of 480 lines each, so the
  authored picture is 16:9 inside the 4:3 frame and the zoom shows exactly that on 16:9.
  Types other than 13/14/15/0/3 (24, 17, 19, 23 seen) keep the last camera's framing.
- Near plane is one global, float 0x875ed0 = 0.15 (far 0x875ed4 = 1800), read by the
  SetCamProj callers, the culling frustum and the two layer projections. Written each frame as
  0.15 / (horizontal widening), so the near plane's corners stay where they are at 4:3.
- PDA sound page: page table entry 0x8aaa60 {.., build 0x5826c0, update 0x5824d0, 0, draw};
  rows id 0x10 music on/off, 0x11 music, 0x12 sound on/off, 0x13 sound, 0x14 speech
  (ints 0x87c5c0/c4/c8, 0..16; drawn by 0x582500). 0x4a0730(player) turns held CURSOR bits or
  |X1| > 0.5 into repeat steps (bits 4/8/0x10/0x20 of pane [0xa5be34]+0x18, counters at
  0x87bfe0), 0x4a54e0(menu) applies left/right to the selected row. Nothing found statically
  that stops the pad, so the hook on the table entry logs each pad step and applies it through
  0x4a54e0 when the game did not.
- Not addressed: cutscene see-through could also be the spare depth buffer used with
  multisampling (cleared at every switch to a texture target). Test with AntiAliasing=0.

## PDA volume (real cause), level caption scale (untested)

**In short:** The first attempt at the PDA's volume sliders changed the wrong page. This one has the right page. The
caption with the place and date in the bottom left is also enlarged now.

- Previous PDA hook was on the wrong page (0x8aaa60 / 0x5824d0, never reached; no log lines).
  The PDA options page is 0x8aa960 (build 0x582a60, update 0x582c20 -> menu 0x4ba2f0), menu
  descriptor 0x87c830 with update 0x4ab7c0 (twin 0x4a9840 in descriptor slot 0x87c764).
  Both call 0x4a54e0, but the step bits it reads come from 0x4a0730, called only by the front
  end. `hSoundMenu` replaces both slots and feeds pad left/right as a step.
- Level caption (place/date, bottom left) is 0x5443b0, tail-jumped from 0x546168 and
  0x54634c; now run in the virtual screen like the subtitles.
- Shadows: casters in play come from 0x4f7280 (visible characters via 0x5f0ec0, nearest N);
  in cinematics from 0x585c90, a per-cutscene list with authored on/off times. Not changed.

## Cutscene shadow pop-in (untested)

**In short:** In one cutscene, a woman's shadow suddenly appeared on a wall just before she came into the picture. The
mod now gets her ready a moment early, so her shadow is there from the start. Several earlier attempts failed. This
one was confirmed in the game, although it's still not known why the game leaves the shadow out.

- Cinematic actors: table [0x9674b0], entries 0x28 bytes from +0x30 {start, end, ..., track +0x10,
  obj +0x14, actor +0x18}. Drawn by 0x585960 inside [start, end] when the visibility track
  (0x584480, frame ranges) shows them. Shadow casters picked by 0x585c90 (window only), shadow
  maps rendered by 0x585b50 (window and track).
- Patch 0x585bb0 (je after the track test in 0x585b50) to nops: shadow no longer waits for the
  track. Risk: shadow of an actor hidden mid-frame on purpose.
- 0x585bb0 alone did nothing. The actor update 0x585e70 (from 0x585ee0) tests the same track:
  hidden means no pose update (0x584810) and no queued shadow draw (0x6164c0 with 0x5857e0).
  Also patched: 0x585e7f je -> nops.
- Both track patches (0x585bb0, 0x585e7f) did not stop the pop-in: removed. Added `ShadowLog`
  (display.cpp) to log caster-count changes during cutscenes; remove once the cause is known.
- Log result: caster count (0x944640) stays 0 through cinematic 6, so cinematic actors do not
  use the caster list. Their shadow comes from track channel 1 in 0x584810 (per-frame samples
  via 0x434aa0: dir xyz, strength; alpha = strength * 128 into shadow +0xfa, actor +0x8f = on
  only if > 0). `ShadowLog` removed; `hShadowKey` at 0x5849c8 keeps the shadow on frames keyed
  to zero (logs "shadow kept", 40 lines).
- `hShadowKey` never fired in cinematic 6 (no "shadow kept" lines over ~21 s) and the pop-in
  remained: the popping shadow is not a cinematic actor shadow either. Hook removed. Open:
  need a before/after screenshot to identify what is drawn (static decal layer? prop?).
- Clip from the user (cinematic 6, pan to the woman in the cell): her shadow appears on the
  wall right of the window about 0.5 s before she enters the frame; that wall was already in
  view. Added `ShadowLog` (per-actor window / track / on / alpha / receiver rooms, on change).
- Log: the woman (actor 4) is in window from the start but `shown 0 on 0` until t=14.32, when
  shown and on flip together; the cell shot starts at 13.52. Earlier attempts each removed
  only part: track tests alone (key still 0 while hidden?) or the key alone (actor not posed).
  Now all three together: 0x585e7f, 0x585bb0 nopped, `hShadowKey` at 0x5849c8 looks up to 300
  frames ahead for the actor's next key with a shadow. `ShadowLog` removed. Untested.
- Live read of game memory (scratch watch.py, ReadProcessMemory while the user plays): with
  the three patches the woman's actor/shadow state is constant from t=0 (on 1, alpha 32, room
  146, same bbox), receivers = room object 01366060 only. Nothing recorded flips at 14.32, yet
  the user still sees a pop. Next suspect: receiver traversal 0x4f7980 skips mesh nodes whose
  group (node+0x50) is not in instance+0x34 (drawn groups). Patched 0x4f79b7 je -> nops.
  Untested. `ShadowLog` still in.
- Third capture: instance+0x34 groups mask constant (0xE001) across the pop, pop still there:
  0x4f79b7 patch removed. `hShadowKey` removed too.
- Working theory (unproven): pose data of hidden frames is unusable (e.g. scaled to nothing),
  so the shadow map is empty until the first shown frame. `hActorUpdate` (call at 0x585f4a)
  runs a hidden actor's update at the time of its next shown frame. Untested.
- User confirmed fixed with `hActorUpdate` + the two track-test nops. Fourth capture: bones
  full scale while hidden, so why hidden-frame poses give no shadow is still unknown; posing
  from the next shown frame works. `ShadowLog` removed.

## Audio: quiet voices

**In short:** Some voices were hard to hear. Speech in cutscenes followed the Sound slider instead of the Speech
slider, and voices in levels faded too quickly with distance. Both were changed.

- Volume: sliders 0..16 (music 0x87c5c0, sound 0x87c5c4, speech 0x87c5c8; defaults 6/8/10),
  gain = n/16, dB = 2000*log10 (0x64ce40). 0x60dea0(isSpeech) picks sound or speech. Samples
  flagged 0x4000 are speech. Gain is capped at 1, nothing can be boosted.
- Streams: mixer 0x60c880; a stream with index >= 4 (0x60bf40; cutscene tracks) is scaled by
  0x60dea0(0) = Sound volume, also in the cinematic fade (0x585499). So cutscene dialogue
  ignores the Speech slider. Both calls retargeted to return the speech level. Untested.
- User: the quiet voices are in game, not cutscenes. Samples: gain = slider * two per-sound
  factors * 0x60e850 = clamp(1 - dist/range) (listener 0x5b1900(i)+0x28c, nearest). 3D buffers
  (mono, DSBCAPS_CTRL3D) get min distance 100 / max 101, so DirectSound only pans. Speech
  samples now fade as 1 - (dist/range)^2 (`hFalloff`). Untested. Stream change kept.
- User screenshot (briefing cutscene): dark band across the table. Suspect: hidden actors with
  no shown frame soon were still posed/shadowed. Look-ahead cut to 2 s; with no shown frame in
  that time the update is skipped and +0x8f cleared. Untested; may be a stock shadow.

## Right stick aim

**In short:** Aiming with the right stick was twitchy, so it got its own, slower speed. It was later limited to aiming
while locked on to a target.

- User: aiming with the right stick is twitchy. Added [Gamepad] AimSpeed (0.4): stick look is
  scaled by it in first person (camera type 0) or while 0x5c5f30 (lock-on, calls hFlickX) ran
  since the last frame. Untested; which aim mode the user means is a guess.

## HD textures dropped

- User dropped the HD font/HUD/menu work: texture loader (src/textures.cpp), extract and
  upscale tools removed. Earlier sections about them are history only.

## Left stick pointer, stick scrolling (untested)

**In short:** Getting the left stick to move the pointer on the PDA and computer screens, and the right stick to
scroll. It took several tries, because early versions also moved things they shouldn't, such as the camera.

- Pointer readers of the mouse getters 0x53fd20/0x53fd60: menu gather 0x4b50c0 (calls 0x4b512a,
  0x4b5133; also reads pad axes 1, 2 via 0x53f100) and computer screens 0x5d10b0 (0x5d118d,
  0x5d119e; reads axes 3/4 and falls to the mouse when they are idle). Left stick added as
  counts around those calls; in menus only when the game's own axes 1, 2 read zero.
- PDA scroll 0x581c60: wheel getter 0x53fda0 at 0x581e8b, or +-0.5 on held cursor up/down
  (0x80000 up = +0.5, 0x100000 down = -0.5), times [0x7dc72c] = 200.1. Right stick Y added
  as wheel, squared, up to 4; right stick Y pointer movement off while the page asks.
- User: stick scroll works, left stick pointer does not. The "game reads axes 1, 2" test was
  always true (the mod feeds the left stick to the pad) and blocked it; 0x4b50c0 stores those
  axes at [esp+0x18]/[esp+0x14] and overwrites both (0x4b5186, 0x4b51d3) before moving the
  pointer, so the test guarded nothing. Removed. Untested.
- Still nothing on the PDA: its pointer is the pane pointer, 0x4a09b0 (pane [0xa5be34] +0x30,
  +0x34, mouse getters at 0x4a09c4 / 0x4a09cd, mouse only), not 0x4b50c0. Left stick added
  there too. Untested.
- User: PDA still nothing, and the left stick now moved the pointer on level select
  (unwanted). All three call-site hooks removed. The PDA runs the computer-screen pointer
  (0x5836b0 -> 0x5d13a0 -> 0x5d10b0), which only takes the mouse getters when pad axes 3/4
  are off centre, so counts added at the call never got used. Now: while 0x5d10b0 ran in
  the last 100 ms (stamp in hPointerClick), the left stick is added to the global mouse
  counts, the same route the right stick takes. Untested.
- User: PDA pointer works with the left stick, but it also turned the camera in play:
  0x5d10b0 runs for every screen in the level each frame (0x54b420). The stamp moved to the
  axis read at 0x5d1121, reached only for the screen in use (ebp == [0x970a68]). Untested.
- User: first person aiming extremely slow at AimSpeed 0.4. AimSpeed now applies to lock-on only.

## Tutorial lines running off the screen (untested)

**In short:** Long tutorial lines ran off the edge. Their line breaks were worked out for the full width of the real
screen, but the text is drawn on the narrower virtual screen.

- User: the possession tutorial (text table +0x45f8, set at 0x557525) trailed off the screen.
- Tutorial lines: set by 0x62ffa0(text, ticks) / 0x62ffe0, wrapped once in 0x62fe80 to
  [0x872500] - 40, kept in two 512-byte buffers at 0x9f4700, drawn at x = 20 by 0x630080 from the
  HUD root (0x638200 -> 0x63d570 -> 0x63d78f). The wrap ran on the real width (2520 px), the
  draw in the virtual screen (768 px at 2560x1600). `hTutorialWidth` replaces the load at
  0x62feae with the virtual width.
- Other callers of the wrap 0x611c70 with a screen-based width (0x5430f5, 0x63f917, 0x63fa54,
  0x63fb6c) wrap while drawing, inside the virtual screen, so they agree already.

## Camera judder: stock timer precision (untested in game)

**In short:** The camera shook slightly while aiming and in cutscenes. The game's clock becomes less exact the longer
the PC has been on, so some frames moved the game twice as far as others. The mod gives it a more exact clock.

- User: camera shake or bobble when aiming or in cutscenes. Measured live (read-only, 15 s, PC up
  4.9 h, 240 Hz, borderless): every frame delta exactly 17.578 ms (9/512 s, the float step of
  seconds-since-boot), 56.9 fps, 53 of 853 frames with 2 ticks. The camera moved x1.95 as far on
  those frames as on their neighbours: about 3.5 jolts a second while it moves.
- Went back to stock with 5c69b40, which removed the high-fps feature and the timer fix with it.
- timing.cpp: hooks 0x4242e0 (init) and 0x4243e0 (update). QPC clock; with the limiter on, time
  advances in whole 1/60 s ticks on a fixed schedule. Minimum 0 (loading 0x6162e8, movies
  0x62fa3a, fast-forward) stays a plain measurement. Still 60 fps, no high-fps mode.
- Harness with simulated vsync, 20 s each: 60, 144 and 239.96 Hz no 2-tick frames, 59.94 Hz one.
- Frame counter 0x9ebde4 goes up once per timeTickStart (use it to sample per frame; the timer's
  own "now" also changes inside the wait loop). View matrix: [camera+0x208].
- Screenshot of hanging in the inner corner of a ledge, forearms through the slab: nothing in the
  mod touches climbing, animation or collision. Assumed stock, not compared with the mod off.

## Rumble, shadow size, brightness in a window

**In short:** Three improvements: controller vibration, which the PC version works out but never sends to the
controller, sharper character shadows, and a Brightness option that works in a window and can be changed with a
controller.

- Rumble: the player's own rumble (0x59da80, strength player+0x968, decay +0x96c per tick; hits taken 0x5dee30 with
  strength by weapon from 0x889f40, falls 0x59f720, explosions by distance 0x5185b0 / 0x51d450; own shots: see
  Firing below) is only sent when the profile flags [[player+0xdbc]+2] have both bits 0x30. Profiles have them (0xfc), but levels with flag
  0x800000 in [0xa2beb8] give the player a fixed profile 0x96ff30 with 0x8d (0x59e194), so it never fired. The jump at
  0x59dab2 is removed. The Vibration option (profile +0x12c -> [0x87c5cc]) still applies, in the setter,
  but no PC menu has its row (0x18) and it is on by default, so `Rumble=` is the only switch.
  The other two sources never had that test: 0x602740, a prop held with Telekinesis knocks into something (full strength), and
  0x5caaf0, entering Projection (animations 0x3cd standing, 0x3d1 crouched).
- Shadow size: atoi of fx_shadows_dim (call 0x4f7d7d) replaced. [0x88970c] is the only size used: texture 0x4f7e37, clear
  0x4f7f10, viewport 0x4f7f23. fx_shadows_filter ([0x94463c]) is stored and never read.
- Brightness: 0x417220 sets a gamma ramp, i ^ (1 + (8 - b) / 16), which Direct3D ignores for a windowed device. Present
  (slot 17) copies the back buffer and redraws it through the same curve, only when windowed and b != 8.
- Standalone Direct3D test of that pass (not the game): settings 0, 4, 9, 16 within 1/255 of the curve, device state restored,
  Reset succeeds, with 0 and 8 samples. Direct3D puts slot 69 (SetSamplerState) back on Reset; slots 16 and 17 stay.
- User: Brightness cannot be changed with the controller. Slider rows (click 0x4a75a0, table 0x4a76c4; draw 0x4a4fd0): 0x11
  music, 0x13 sound, 0x14 speech, 0x1e Brightness, 0x28 Mouse Sensitivity. Only the volume page steps on left/right (0x4a54e0).
  Graphics Options (descriptor 0x87c770, update 0x4a9d20) and Control Options (0x87c780, 0x4aa120) never look at the step bits,
  so those two sliders were mouse only. Both update slots are hooked; range 1..16 as with the mouse.
- Graphics Options: only Save Changes (row 0x23, 0x4a7dc0) writes secondsight.cfg. Back (0x4a7e50) reads the file again and
  drops the change, Brightness included.
- User: that worked with the stick, not the d-pad. The front end runs 0x4a0730 twice per frame (0x4a83bf -> 0x4a12e0 -> 0x4a119b,
  then 0x4a83c6) on the same counters, and the second call clears the step the first one made on the press. Only a hold of 7
  frames or more got through. The same thing moved the volume sliders two notches on a press of 7 frames or more, since
  hSoundMenu added its own. All sliders now use the menu's direction bits, menu+0xc0 & 0x40000 left / 0x80000 right (0x4b50c0: on
  the press, again after 0.37 s, then every 0.1 s). With the pointer on those are not gathered, and the pane's bits still count.
- Offline test: the real input.cpp against the game's own code from a memory dump (0x4a12e0, 0x4a0730, 0x4b50c0, both updates,
  0x4a75a0, 0x417220, 0x59da80; menu structs faked). Presses of 1 to 20 frames all give one step, on all four pages.
- User: still no rumble, though the log had "rumble: working" (SDL accepted it). A hit asks for 0.9 and loses 30% per frame, so 7
  frames in all. Each level is now held for 0.2 s after the last time it was asked for, unless a stronger one comes.
  User: hits are felt now. (1.1.0 has `[Debug] RumbleTest=1`, a 1 s buzz on Back / View / Share plus a log of each level; removed since.)
- Firing: the texts have a "Vibration mode" of Off / Fire / Hit / Fire&Hit (ids 0x1a7, 0x1a8, 0x1a9, 0x1aa). Each fire mode of a weapon
  (record 0x88b940 + weapon * 0x2ac, mode at +0x60 + mode * 0xac) has a strength at +0x68 and a fade at +0x6c, the same pair as the hit
  table: 0.3 / 0.9, 0.7 / 0.6, 1 / 0.8. The player's shot (0x529760, from 0x52c300 and 0x52c419) copies the strength to +0xd0 of
  the firing hand's weapon state (player+0x220 and player+0x584; 0x529a1d) and nothing reads it. `ShotRumble` takes it from
  there, above 0.1 only (0x59da8d). The fade is not used, since the 0.2 s hold covers it. User: works.
- Darts: while the player is tranquillised the drain (damage type 0x31, 0x5c0e0d, every tick) overwrites the strength of a hit before
  it is sent (0x5dee6e), so the dart and later bullets gave no rumble. That branch now returns at once. [S] emulated and offline only.
- Not addressed: a connected pad also rumbles while keyboard and mouse are in use.
- Losing focus: WM_ACTIVATEAPP 0 (0x416e70) pauses the frame loop (0x6438c0), so MergeGamepad no longer runs and SDL, which ends a
  buzz only when pumped, does not either: the motor kept going until the game was back in front. The stop in bbd2c0d sat in
  MergeGamepad and never ran. It is now in the handler, at the sound pause call 0x416f84.

## GOG version (confirmed in game by the user)

**In short:** GOG sells the same build of the game, without the encryption and with about 30 small edits of its own. Every
address in these notes is valid there. The mod puts the original bytes back where an edit clashes with it or where it has a better fix.

`secondsight.EXE`, 5,484,544 bytes, same PE timestamp (2004-10-31) and layout, no `.bind` section. `.rdata` and `.data` are the same as in
the Steam file; `.text` differs from the unlocked Steam code in 274 bytes. The whole test list gives the same results on both. [S]

- Undone in `UndoGogEdits` (dllmain.cpp): movie clock 0x62fa43 (GOG keeps Timer.now in raw counter ticks and divides here; the mod's
  timer counts in seconds, so movies would stand still), depth buffer 0x417670 / 0x417680 (always 8192x8192, 2 GB with 8 samples),
  aspect 0x44975b (one of kAspectSites), and the four places in the next section.
- Replaced by the mod anyway: mode filter 0x4171b9 / 0x41720a (up to 7680 wide), timer 0x424422-0x424479 (more exact steps, no RDTSC).
- Left in: limiter minimum 0x61c26e (1/60 instead of 1/61; the mod only looks at whether it is 0).
- GOG's code sits in padding at 0x4027c3-0x402c3f, its scratch float at 0x8c8fd1 (used by nothing else).
- GOG's `dinput8.dll` ("GOG.com Input wrapper", settings in dixi.ini) turns a controller into keys and mouse. The mod takes its place.

## PDA, lock-on crosshair and power effects on wide screens (PDA confirmed in game by the user, the rest offline tests only so far)

**In short:** On a wide screen the PDA, the gun's lock-on crosshair, the marker on a psychic power's target and the
Telekinesis glow were still stretched. GOG had corrected their shape, but made all except the PDA too big. The mod now
gives them the right shape and the size they have at 4:3, on both versions.

[S]: disassembly, and the built DLL run over memory dumps of both versions: the game's own draw functions at seven resolutions.

- PDA draw 0x583860 has its own camera, 60 degrees and 4/3 (`push` at 0x58392f). `hPdaProj` replaces the projection call 0x583935 and passes W/H.
- Telekinesis glow 0x4f0190 (texture 0x232 g2tkglow), power target marker 0x4f1170 (0x245 psiinner, 0x246 psiouter), lock-on crosshair
  0x4f1b40 (0x241..0x244 g2guntarget*). All three project a point with 0x4e7bd0 and draw in a space that is 1 wide and H/W high, so its
  units are square. Sizes are a fraction of the width: size x size * (H/W * 4/3). That suits a stretched 4:3 picture only.
- At 16:9, against 4:3 and measured in picture heights: before, 1.33 wide and 1.00 high. GOG (4/3 replaced by W/H), 1.33 and 1.33. Now 1.00 and 1.00:
  GOG's factor, with the size constants (0x4f0976 0.25, 0x4f15f0 1.5, 0x4f2033 / 0x4f2084 / 0x4f2094 0.5) multiplied by (4/3) / (W/H).
- With Widescreen=0 all four stay as the original has them, on GOG too.
- 0x4a16ae / 0x4a16df (4/3 in the front end's own camera) is left alone; GOG leaves it too.

## Game left running after closing it during a movie (offline tests only so far)

**In short:** Closing the game while a movie or a loading screen was showing left it running without a window. That is a
fault of the original game, and the mod made it cost a whole processor core. The game now closes properly.

Found in a GOG process left over from a launch that was closed during the logo movie (trailers/stngf). [V in that process]

- 0x417320 waits until the window is the active one (flag 0x87250c), pumping messages. Callers: movie player 0x62fce9, loading screen 0x6162f0.
  Closing the window clears the flag and posts WM_QUIT; the loop takes WM_QUIT like any other message, so it waits for good.
- SDL's joystick thread meanwhile spins once a controller has come or gone, until the main thread polls again.
- `hWaitActive` replaces the loop and ends the process on WM_QUIT. In the offline test 1.4.0 never exits on either version, the new build does.

## Original disc release (not supported)

**In short:** The disc holds the same game data but a different build of the program, encrypted by StarForce. None of the
addresses in these notes fit it, and its code can't be read without breaking the copy protection, so the mod doesn't support it.

Looked at from the installer's archive on disc 1 (November 2004), nothing installed or run. [S]

- `secondsight.EXE` 3,945,472 bytes, MD5 `c1afcee1...ddaecd`, sections `.sforce3` / `.brick`, with StarForce's `secondsight.dll` (2004-11-05).
- Another layout: the first section, where the code should be, is 0x348000 long (Steam 0x3ca000), and the resources are at 0x43f4000 (Steam 0x451f000).
- 285 game files on the disc are identical to GOG's. The only others are the program, its StarForce files, the cfg and the DirectX setup.

## Swapping controllers while playing (reconnecting confirmed in game by the user, switching between two controllers untested)

**In short:** A wireless controller that switched off and on again stayed dead until the game was restarted, because
Windows never announces it: only its receiver counts as a device, and that stays plugged in. With several controllers
connected, only the first one worked. The mod now watches for controllers itself and follows the one being used.

All in `src/pad.cpp`. Run with the real pad.cpp and SDL against a stand-in XInput1_4.dll: 5 of 19 checks passed before, all 21 now.

- SDL 3.4.2 looks for controllers only after a HID arrival or removal (CM_Register_Notification, WM_DEVICECHANGE + 0.3 s and 2 s). Its
  XInput polling thread runs only if its message window is missing. Steam gives a pad behind a receiver its XInput slot without either.
- WatchSlots: XInputGetCapabilities on one of the four slots every 100 ms (about 0.15 ms each); a change calls SDL's own
  WINDOWS_RAWINPUTEnabledChanged, which only marks the device list as out of date. Both names are SDL internals: check them when SDL is updated.
  The new look takes up to 0.1 s, once per change.
- All pads are open. A press or a stick past half takes over if the pad in use has been at rest for a second, so that one controller
  seen as two pads (its own and an emulated one) does not swap on every press.

## Grabbing from farther away and while crouched (untested in game)

**In short:** Grabbing a guard from behind was hard because guards notice John from farther away than he can reach, and
because the game doesn't look for anyone to grab while he's crouched. Both can now be changed. A grab the original
wouldn't have offered is only allowed if nothing is in the way.

`GrabInit` in `src/carry.cpp`, settings `[Game] GrabRange`, `GrabCrouched`; works with CarryBodies on or off. [S]: disassembly, and the
built DLL run over a memory dump with the game's own animations, sweeps and collision lists; walls and floors made up.

- Offer: action 0x19 by the loop 0x5a44b0-0x5a467b. Distance 0x5a459d (squared, constant 0x7ccfb4 has 17 users, so the operand is
  redirected), crouched or crawling 0x5a4488 (0x41; now 0x40, crawling only). The 45 and 70 degree and 0.1 m tests stay.
- Why it was hard: guards sense John from 1.65-1.87 m all round (1.10-1.22 on Easy) whether he crouches or not, and the game offers no
  grab during the 36 frames in which he stands up.
- MayGrab (0x5a465a) lets through whatever the original offers. Anything new must have a free way to the spot 0.75 m behind the man
  (0x5802d0, people left out; a wall stops John's glide and then the man is pulled through it) and must not replace a nearer man.
  It also refuses a gap in the floor on the way (0x57e810, every eighth of it), and any moment when John's glide 0x146 may not
  interrupt what he is doing (0x430610), such as getting up from a crawl (0xe8, 44 frames): only the man would have moved.
- Press: 0x5bd440. It never cleared the crouch flag, so John would have stayed 1.0 m tall while holding; the mask at 0x5bd618 now does.
- He always gets there in 9 frames: 2.8 m/s from 1.14 m, 5.2 from 1.5, 7.2 from 1.8 (the most the setting allows).
- Fault of the original, removed with either setting: 0x5a2315 makes a man lying in reach the target of a grab offered for another.

## Restored: carrying bodies (confirmed in game by the user: sleeping men, and men killed by shots, a psi blast or telekinesis)

**In short:** The game still has the prompts, the animations and most of the code for carrying a body, asleep or dead,
but it never offers it. The mod does, and repairs what was left unfinished: John's gun, doors, scenes that start while
he carries someone, dead bodies that overwrote other data and faded after half a minute, and guards who wouldn't attack
him from the side the body was on.

`src/carry.cpp`. [S]: disassembly, and the built DLL run over a memory dump with stand-ins for level geometry and poses.

- The game has prompts 0x272/0x273, handler 0x5a66d0, arrival 0x5bd640, body states 0x5da410 (struct from 0x5d9850), carried
  behaviour (0x48e9a0, substate 3) and drop 0x5b4670. It still searches for a lying man every frame (0x5a4482-0x5a4681) and
  throws the result away. Only the store of action 0x1a was missing.
- Offered on slot A (action), not B (crouch); the nearest man not behind a wall. Drop stays on B (0x5a39b8).
- Player +0x10 bit 0x100000 = carrying; character +4 = the man.
- **Weapon**: the walk to him holsters with flag 2, which forgets the gun (0x5a8150); flag 4 remembers it (0x5a81a0). The redraw
  at 0x5c0f06 is held back while carrying, and so are the weapon keys (0x52d9ee).
- **Doors**: hinged ones (type 0x14) are used through 0x5e4190 and given a hinge speed, without John's push animation: the man only
  follows him while no such animation plays. Not switches, lifts, computers, nor hatches (0x16).
- **hPlayerUpdate** (0x546018): drops him for scenes and any state but 2, 8, 0x20; clears the flag if he is gone; frees a man
  whose lift never happened. It also runs for a second player the game never uses (state 0x1000000), always after John.
  0x5b47f1 used stack garbage as his speed when falling or dying.
- **Who**: 21 kinds of guard and the 5 of the street gang (class 0x100), by character +0x18e. No sleepers on level 60 (0x563248
  counts them); dead men are fine there.
- **Dead bodies**: whoever dies is replaced by an object of type 0x1000 (0x5db090) with a record of 0x84 bytes at 0x971748, ten at most
  (0xa10620; 3, 7 and 5 on levels 0x43, 0x4d and 0x51). The pick-up (0x5a675b, 0x5a689b), its search (0x5a21d8), the body states (from
  0x5da9ad) and the drop all have a case for that type, and all 41 death animations end in one of the three poses the lift knows
  (0x5d92a0). Recycling (0x5db3a0) and fading (0x5d91c0) skip one that is being carried. What was missing:
  - hOffer also goes through the ten. hDies (0x485456) marks those whose kind may be carried with 0x40000000 in the record's flags.
  - 0x5bbe81 copies John's floor, room and node into the man's record every frame, 0x4a0-0xc68 bytes in: for a dead man that is
    other data. hHeld skips it for him. This is the one place that did harm.
  - Guards notice a body through a record of kind 4 made where he dies (0x5db04d). It is deleted when John lifts him (0x49be80) and
    made again where he comes to rest, if he had one: men killed by others never do.
  - He faded 30 s after his death, even in plain view (0x5daa46), or 30 s after he was last on screen (0x5daa05). Both are now
    **120 s**, for every body, and start again when he is put down.
  - Whoever dies while the physics throw him about (psi blasts 0x520942 and 0x4eef9b, telekinesis 0x489968; nothing else does it, not
    even explosions) stays frozen as he fell, in a pose of his own (0x51d + slot, copied at 0x5dae13). Telekinesis (0x489340) lets go
    of a man into the very state a psi blast puts him in (0x488de0). What kills him in the air only marks him (0x482419), and he dies
    once he lies still. A dead body that is thrown again (0x5d9ac0) ends in the same pose. The search (0x5a21f0) and the walk to him
    (0x5a6530) only know the lying poses, so he was never offered: found in the user's log. hPose lets him through, and hSetOff turns
    him face down or face up as John sets off, by the test the game uses for thrown men who live (0x4891be); face down if he wasn't
    drawn in the last frame, because his joints are out of date then. Until John sets off he lies as he fell. Sideways, both poses put
    his hips where the object is, so he does not slide.
  - Not so in height: in that pose his hips are 1.155 m above the spot where the game has him, so the spot is a metre under the floor.
    John would walk to it, and the body would sink into the floor. OntoFloor puts it on the floor (0x57e810) and draws him where he
    was, as the game does for those who get up again (0x42e6d3). With no floor within half a metre below his hips he lies on
    something, a crate say, and the spot goes just below his hips.
  - hPose also waits until a man has sunk into his pose (a quarter of a second): the walk goes by the old pose until then.
- **Darts and the knockout from behind** kill in the original: both dart guns do damage kind 0x32 (0x485a84 lets only kind 0x30 pass
  out, which no gun has), and 0x48d58e does 99999 damage when the knockout's animation ends. Up to 1.4.2 the mod let those men pass
  out first and die later, because only living men could be carried. That is gone: they die at once, as in the original, so scripts and
  statistics get their death when they expect it.
- **Guards held back** (seen in game): their "comrade in my way" test 0x47e630 skips only men in a lying pose (0x47e747), and the poses
  on John's shoulder (0x175..0x17c) are not marked as one: no shot from 12 of 24 sides, no blow from 10. hLying says he lies.
  Punches and kicks count only if they meet their target first (0x5f4471), and the carried man took half: hBlow adds 0x200, the
  game's own "not the man John holds". Hostages are untouched. Bullets still hit the carried man; he keeps 0.7 health (0x48ac10).
- A sleeping man stays down 30 s at least after a drop (stock 3 s, shared constant 0x7ccff0, so the two operands are redirected).

## Restored: radar, boss lines, John's remarks, lens rain, music dip, disconnect pause (radar confirmed in game by the user, the rest untested)

**In short:** Features that are in the PC version but never switched on. Where nothing in the game says how something
was meant to work, the mod's own choice is marked in bold.

All in `src/restore.cpp` but the pause (`GamepadFrame`). [S] throughout: disassembly, and the built DLL run over a memory dump.

- **Radar**: 0x63ea50, last jump of the HUD root (0x6384db), draws only when [0x964b10] is set; nothing writes that. Box in 640ths of
  the width (0x63ea97), map through a 640x480 view (0x63e52d -> 0x616e80), so both stretch on a wide screen: the view is made as wide
  as the screen's shape asks, right edge at 640. It leaves clip box, write mask, blend, depth, view and projection changed.
  Companion portraits (0x63bad0) start in the same corner; their first offset (0x63bb9d, 40) becomes 26 + the box. Hint lines
  (0x62ffa0) run under it: wrapped 140 units earlier. It also sets 0x2000000 in object+0xc4 for everyone on the map, which the stock
  game never does: script command WaitPropNotDrawn (0x6211a2), objects with template flag 0x1000 (0x5f00e1) and bed patients
  (0x4742b3, 0x474548) look at it, in last frame's copy at object+0xc8 (0x5eff54). Both writes are zeroed, so the radar only draws.
- **Psychic soldiers** (level 76, PAN1..PAN4, handler 0x4629c0, state [0x910418]): 0x462820(character, kind) says a line. Kinds: 0 shield
  broken (lines 0x15a2..0x15a6, no caller), 1 shot, 2 powers, 3 getting up after a knockdown with shield left, 4 healing over, 5 John hit
  (return 0x520a4d a bolt, 0x5b29d4 a thrown object). The shield flag is cleared by 0x47f9d0, for them from 0x462b62, 0x462c7e and,
  when shot down, the bullet update 0x5222b7. All three now say kind 0.
- **John's remarks** 0x158a..0x1594: recorded, no reference anywhere. **The moments are this mod's choice**, see `Heard`; each once per load.
  Left out: 0x158c, 0x158d, 0x1595, and 0x1596, the soldiers' opening. Spoken through 0x453680 as John's line at 0x559c84. 0x456900 can
  refuse (player busy, stunned); then nothing is queued at brain+0x958 and he tries again. Silent while a script plays a scene:
  [0xa0a704] (0x61dd90). The cutscene bit 0x20000000 in [0xa2beb8] marks whole cutscene levels, not scenes within one.
- **Music dip**: 0x60e069 lowers music layer 3 by 0x60f480() / 10000 / 2, a stub returning 0. **The measure is this mod's**: the loudest
  voice slot (0x9e2040, 31 x 0x44; +0xc handle, +0x1c level, +0x40 paused) whose sample has flag 0x4000. Not counted: +0x40 == 1, lines
  loaded ahead by scripts (0x60e0b0), silent. Off while [0x9ab744] >= 4 (cutscene tracks) or [0x8b2234] >= 0 (0x60c230: a sound that
  replaces the music, 17 story scenes): those hold the dialogue and go through layer 3 themselves, -3.6 dB.
- **Lens rain**: only the snow update calls 0x508230, which moves the drops; the draw (0x509ea0 -> 0x505450 -> 0x5050c0) runs in rain too.
  Its first half uses blend mode 10 (DESTCOLOR / SRCALPHA): black boxes on PC. Mode 0x1c (DESTCOLOR / ONE) with the fade in the
  colour instead of alpha. The dark half jumped 2% of the screen per frame (0x505207, 0x505226): held still. Levels 52, 72, 75. Drops
  scale with the screen's width. The spray sheet 0x507890 is left out.
- **Disconnect**: 0x545510 opens the pause menu for a pad set in [0x959e0c]; nothing sets it. Kept set until the menu is open
  ([0x96536c]; [0x9ebddc] is also set by the weapon selector), the pad is back or a key is pressed. `PadPoll` reports the loss
  once even when a second pad takes over.

## Patients' murmurs, projections through walls, game over menu, credits (confirmed in game by the user)

**In short:** One more restored feature, the asylum patients who murmur to themselves, and three display fixes: the
child's blue projections showing through walls, the game over menu, and the credits.

[S]: disassembly, and the built DLL run over a memory dump; the projections with the game's own target switch, clear and depth mode on a
real Direct3D device.

- **Murmurs**: patients (AI 0x474260 type 0x80 in bed, 0x474500 types 0x10 / 0x20 on their feet) say sound 0x14d + rnd % 10 when rnd & 0x1ff
  is 0 and bit 0x2000000 of object+0xc8 is set, which only the unused radar does. The ten clips (SFX_52_BED_PATIENT_MURMER01..10) load in
  level 52 only. The bit test is replaced by the game's hearing test (0x456ba0, 10 m). The generator 0x61b270 returns its low bits: the stock
  roll reaches five of the ten clips, and none at all with some steady counts of calls per frame, so its high half is used. By the
  stock odds a ward of five would start one every 2.4 s; **the pause of 8 to 16 s for all patients together is this mod's**. They follow the
  Sound slider, guards do not hear them, nothing plays during a scene or under a conversation. Line flag 0x80 lets a cry of pain cut one off
  (0x5dff81); without it a patient who is hit stays calm.
- **User: the child's blue projections show through walls.** Fault of the mod's AntiAliasing. 0x4ec760 (psi type 4: the projected children,
  character types 27..35, and the player's own) draws the character into the screen-sized texture [0x9417a0] against the scene's depth buffer, clearing
  only the colour, then lays it over the picture with no depth test. `MatchDepth` had put the empty spare buffer there. Charm (0x4ec260) does
  the same. Of the 24 calls of 0x40fcd0 only these two (0x4ec833, 0x4ec3f1) need the scene's depth. They now draw into a multisampled
  surface (`g_standIn`, about 265 MB at 3840x2160 with 8 samples, made on first use), copied into the texture at the next target switch. The game's own
  depth buffer is made without "discard" (0x417667), since the mod is what swaps it in mid-frame.
- **User: the UI of the game over screen is not scaled correctly.** That screen is the widget menu 0x8aa1cc (Restart from checkpoint, Retry, Abort
  mission), opened by 0x57cbb0; the code called the pause menu above is this one. It was drawn in the virtual screen, but row heights
  are stored when it is built, as a share of menu screen 0's rectangle, and that was still the real screen (rows a quarter of
  their size, text cut off) or the PDA's 256x256 (rows too far apart). `hMenuOpen` (0x57c10e) sets the rectangle first.
- **User: credits text is not scaled correctly.** Credits are "level" 0x68 (0x4c6df0 update, 0x4c6e20 draw): 30 still pages, table 0x880e80, in raw
  pixels. The text draw 0x4c6a00 and the layout step 0x4c6760, which centres the page on the view height, now run in the virtual screen. The
  slide show behind is left alone; it is drawn for 4:3. UIScale counts as 1.4 at most there: the longest page is 320 lines high.
- Loading bar (0x615ea0 on the fade, 0x615fc0 while loading): 8 px high, 64 px from the bottom at any resolution. Also in the virtual screen now,
  the fade itself (0x4aee30) not.
