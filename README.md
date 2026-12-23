# ssmod

A mod that makes the Steam and GOG versions of **Second Sight** (2004, Free Radical Design) work properly on a modern PC.

Without it, the game stretches its picture on wide screens, draws its on-screen text tiny at high resolutions, and
doesn't support controllers at all. The mod fixes those problems, and brings back a few features that are still in the
PC version but were never switched on.

It's two files that you copy into the game folder. None of the game's own files are changed.

## What it does

### Picture

- **Any resolution and refresh rate**, in fullscreen, in a window, or in a borderless window that covers the screen.
- **Proper widescreen.** You see more to the left and right, instead of a stretched picture.
- **A PDA, lock-on crosshair and power effects with the right shape.** A wide screen used to stretch them.
- **Adjustable field of view**, so you can see more (or less) around you in the normal camera and in first person.
- **Fixed cameras that stay inside the room.** Some rooms are shown from a camera that doesn't move. On a wide screen it
  would show past the edge of the level, so the mod zooms it in slightly.
- **Readable text and icons.** The on-screen display, hints, subtitles and level captions grow with your resolution.
- **Smoother edges** (anti-aliasing), **sharper floors and walls** at a distance (anisotropic filtering) and **sharper
  character shadows**. These are off until you turn them on.
- **No black bars** in cutscenes or on the pause screen. You can have them back if you prefer.
- **Fewer things popping into view** at the sides of the picture during cutscenes.
- **A Brightness option that also works in a window.** Normally it only works in fullscreen.

### Controller

- **Works with most controllers**, including Xbox, PlayStation, Switch Pro, Steam Deck and Steam Controller.
- **Controllers can be connected, switched off and swapped while you play.** If several are connected, the game follows
  the one you're using.
- **The buttons are laid out as in the console versions**, and prompts show the icons for your controller (Xbox, Nintendo
  or PlayStation).
- **Menus, level select and the PDA all work from the controller**, including the Brightness and Mouse Sensitivity
  sliders, which the game only lets you change with a mouse.
- **On the PDA and on computer screens**, either stick moves the pointer, and the right stick also scrolls pages.
- **Vibration** when John is hit, fires a weapon, lands hard or is near an explosion, when something he holds with
  Telekinesis knocks into something, and when he enters Projection. The PC version works all this out but never tells
  the controller.
- **Your own settings** for camera speed, aiming speed while locked on, inverted up and down, and how far you have to
  push a stick before it reacts.

### Easier grabs

Grabbing a guard from behind is hard in the original. On any difficulty but Easy, guards notice John from about 1.7 metres
away, even from behind. He has to be within 1.1 metres to grab them, and he can't do it while crouched. Two settings
change that. Both are off until you turn them on:

- **Longer reach** (`GrabRange`). Try 1.5 metres.
- **Grabbing while crouched** (`GrabCrouched`). John stands up as part of the grab.

### Restored features

These were left in the PC version but never used. Each one has its own setting in `ssmod.ini`.

Off until you turn them on, because they make sneaking easier:

- **Radar** (`Radar`). A small map in the top right corner showing walls, guards and what the guards can see.
- **Carrying bodies** (`CarryBodies`). Pick up a knocked-out guard with the action button, carry him somewhere out of
  sight, and put him down with the crouch button. This also changes tranquilliser darts and knocking a guard out from
  behind. In the original both kill, which would leave nobody to carry. With this on, most guards pass out first, and die
  at the point where they would have woken up.

On from the start:

- **Extra lines from the psychic soldier**, spoken when his shield breaks.
- **Remarks from John during the same fight.** The recordings are the game's own. Nothing in the game says when they were
  meant to play, so the mod decides that.
- **Raindrops on the camera** in the rainy levels.
- **Murmuring patients** in the asylum.
- **Quieter music while someone nearby is talking.** The game had a volume control for this but nothing that used it, so
  the mod supplies the missing part.
- **Automatic pause** if your controller disconnects while you're playing with it.

### Small improvements

- Skips the company logos when the game starts.
- Lets you skip cutscenes the first time you see them.
- Closes the game properly if you quit during a movie or a loading screen. The original could keep running unseen.
- The Speech volume slider now also affects the voices you hear during levels.
- The volume sliders on the PDA can be changed with a controller.
- The title screen prompt is a readable size and names the right button.

## What you need

- The **Steam or GOG version** of Second Sight. The original disc release isn't supported: it's a
  different build of the game, locked by its StarForce copy protection.
- **Windows.** The mod hasn't been tested on Linux or Steam Deck, where Steam runs Windows games through Proton. If you
  want to try it there, add this to the game's launch options in Steam: `WINEDLLOVERRIDES="dinput8=n,b" %command%`

## Installing

1. Download `ssmod-<version>.zip` from the [Releases](../../releases) page.
2. Open the game folder. In Steam, right-click the game, then choose **Manage** and **Browse local files**. The GOG
   version is usually in `C:\GOG Games\Second Sight`.
3. On the GOG version only: rename the `dinput8.dll` that's already there to `dinput8-gog.dll`, so you can go back to it.
   It adds GOG's own controller support, which the mod replaces.
4. Copy `dinput8.dll` and `ssmod.ini` from the zip into that folder, next to `secondsight.exe`.
5. If you play with a controller on Steam, turn Steam Input off for this game, or set it to a plain gamepad layout. With a
   keyboard and mouse layout, every button press would count twice.

To change a setting, open `ssmod.ini` in Notepad, edit it, save it and restart the game. Every setting is explained in the
file.

## Uninstalling

Delete `dinput8.dll`, `ssmod.ini` and `ssmod.log` from the game folder. On the GOG version, then rename `dinput8-gog.dll`
back to `dinput8.dll`.

## If something goes wrong

- **Effects or menus look broken.** If you turned on anti-aliasing, turn it off again with `AntiAliasing=0`.
- **The controller does nothing.** Check that `Enabled=1` is set under `[Gamepad]`, and that Steam Input is set up as
  described under [Installing](#installing).
- **The controller doesn't vibrate.** Check that `Rumble=1` is set. If you use Steam Input, also check that vibration is
  on in Steam's controller settings.
- **You want a higher frame rate.** The game's speed is tied to its frame rate, so the mod doesn't raise it. A separate
  program that adds in-between frames, such as Lossless Scaling, works if you set `Windowed=2`
  (borderless window).
- **Something else.** Look at `ssmod.log` in the game folder. The mod writes a new one every time the game starts, and
  notes there whether it loaded and whether any of its changes had to be skipped. Include this file if you report a
  problem.

## How it works

When the game starts, it loads a Windows file called `dinput8.dll`, which handles the keyboard and mouse. The mod uses the
same name, so the game loads the mod instead. The mod passes everything meant for the real file on to Windows, then makes
its changes to the running game in memory. The files on your disk stay as they are.

[MODLOG.md](MODLOG.md) has the full working notes. It's written for people who want to know how the game works inside, but
each section starts with a short summary.

## Building it yourself

You only need this if you want to change the mod's code.

Install Visual Studio 2022 Build Tools (with C++ for x86), CMake and Ninja, then run:

```
build.bat
```

The result is `build\dinput8.dll`. The first build downloads SDL3 3.4.2, the library that handles controllers. If you
already have its source code, give CMake `-DSDL3_SRC=<path>` when you first set up the build.

If your copy of this project sits inside the game folder, `build.bat deploy` also copies the finished file into the game.

The button icons are already packed in `src/icons.bin`. To rebuild them from the original icon pack, use
`tools/make_icons.py`.

## Credits

- Controller support: [SDL3](https://libsdl.org), zlib license
- Xbox and Nintendo button icons: [Free Input Prompts](https://juliocacko.itch.io/free-input-prompts) by Julio Cacko, CC0
- The game was studied and the code written with Claude Code (Anthropic's Claude models), and tested in the game by the
  author

## License

The mod is under the MIT license, see [LICENSE](LICENSE). Second Sight belongs to its rights holders, and this project
doesn't include any of its code or artwork.
