# ssmod

Widescreen, gamepad and display fixes for the Steam release of **Second Sight** (2004, Free Radical Design).

One DLL dropped next to the game. No game files are modified or included.

## Features

**Display**
- Any resolution and refresh rate, fullscreen, windowed or borderless
- Correct aspect ratio on wide screens (more view to the sides instead of a stretched 4:3 picture)
- Field of view multiplier for the free camera and first person
- Fixed room cameras fitted to their 4:3 width, so the level edges stay out of view
- Anti-aliasing (2x to 8x) and anisotropic filtering (up to 16x)
- Sharper character shadows (`ShadowSize`)
- The Brightness option also works windowed and borderless
- HUD, hints, subtitles and level captions scaled with resolution instead of shrinking
- Optional removal of the cutscene and pause-screen black bars
- Cutscene shadows and objects no longer pop in at the sides of a wide frame

**Gamepad**
- Works with any controller SDL3 knows: Xbox, PlayStation, Switch Pro, Steam Deck, Steam Controller and others
- Button layout follows the console versions
- Button icons in prompts match the pad in use (Xbox, Nintendo or PlayStation)
- Menus, level select and the PDA work from the pad, including the Brightness and Mouse Sensitivity sliders, which the
  game only moves with the mouse
- On the PDA and computer screens: left or right stick moves the pointer, right stick scrolls pages
- Separate camera speed and lock-on aim speed, deadzone, invert Y
- Rumble when hit, when firing, on hard landings, near explosions, when an object held with Telekinesis knocks into
  something and when entering Projection, which the PC version never sent to the controller

**Restored** (left in the PC version but never used; each has a switch in `ssmod.ini`)
- Stealth radar in the top right corner: walls, guards and what they can see (`Radar`, off by default)
- Knocked-out guards can be picked up, carried and hidden (`CarryBodies`, off by default). Tranquilliser darts, which kill in the original, then make most of them pass out first
- The psychic soldier's lines for when his shield breaks
- John's remarks during the same fight. The recordings are the game's own, the timing is the mod's
- Raindrops on the camera in the rain levels
- The asylum's patients murmur to themselves now and then
- Music drops while someone nearby is talking. The game kept the volume control but not what drove it, so that part is new
- The game pauses if the controller disconnects while you are playing on it

**Quality of life**
- Skip the startup logos
- Skip cutscenes on first viewing
- Speech volume slider applies to in-level voices; PDA volume sliders adjustable from the pad
- Title screen prompt sized correctly and showing the right button

## Requirements

- Second Sight, Steam version (app 11550). The mod checks the executable when it loads and leaves the game
  untouched if it is a different build.
- Windows. Not tested under Proton; if you try, add `WINEDLLOVERRIDES="dinput8=n,b" %command%` to the launch options.

## Install

1. Download `ssmod-<version>.zip` from [Releases](../../releases).
2. Extract `dinput8.dll` and `ssmod.ini` into the game folder, next to `secondsight.exe`
   (Steam: right-click the game, Manage, Browse local files).
3. Edit `ssmod.ini` to taste. Every setting is explained in the file.
4. Steam Input: turn it off for this game, or leave it on a plain gamepad layout. A keyboard/mouse layout doubles
   every input.

## Uninstall

Delete `dinput8.dll`, `ssmod.ini` and `ssmod.log` from the game folder.

## Troubleshooting

- `ssmod.log` in the game folder is rewritten on every launch. It says whether the mod attached and which
  patches were applied.
- Broken effects or menus with anti-aliasing: set `AntiAliasing=0`.
- Controller does nothing: check `Enabled=1` under `[Gamepad]` and the Steam Input note above.
- No rumble: check `Rumble=1`, and rumble in Steam's controller settings if Steam Input is on. `ssmod.log` has a `rumble:` line once the
  first one is sent.
- Want a higher frame rate: the game's logic is tied to its frame rate, so the mod does not unlock it. A frame
  generation tool such as Lossless Scaling works with `Windowed=2`.

## Building

Needs Visual Studio 2022 Build Tools (C++, x86), CMake and Ninja.

```
build.bat
```

Output is `build\dinput8.dll`. SDL3 3.4.2 is downloaded on first configure, or point `-DSDL3_SRC=<path>` at a
local source tree. `build.bat deploy` also copies the DLL to the parent folder, for a checkout placed inside the
game folder.

`src/icons.bin` is prebuilt. `tools/make_icons.py` regenerates it from the icon pack.

## How it works

`dinput8.dll` is a proxy: it forwards DirectInput to the system DLL and patches the game in memory once Steam's
loader has decrypted it. Nothing on disk changes. [MODLOG.md](MODLOG.md) holds the reverse-engineering notes
and every address used.

## Credits

- [SDL3](https://libsdl.org) for controller input, zlib license
- Xbox and Nintendo button icons from [Free Input Prompts](https://juliocacko.itch.io/free-input-prompts)
  by Julio Cacko, CC0
- Reverse engineering and code written with Claude Code (Anthropic's Claude models), tested in game by the author

## License

MIT, see [LICENSE](LICENSE). Second Sight belongs to its rights holders; this project ships none of its code or
assets.
