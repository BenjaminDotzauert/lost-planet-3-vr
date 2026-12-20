# Lost Planet 3 VR

An unofficial VR mod for **Lost Planet 3** on PC. You play seated, with motion controllers, in real stereo 3D.

> **You need the original game.** This mod contains no game content. It was only tested with the **Steam version** of Lost Planet 3 (App 226720). Other versions may not work.

*Deutsch: siehe [unten](#deutsch). Die deutsche Anleitung liegt dem Download bei.*

## Features

- Real stereo 3D: the game draws both eyes for every moment, so the world and your weapon stay together when you turn or strafe.
- Motion controllers: the weapon follows your right hand, and your left hand can grab it.
- Scope: hold the left trigger to raise a 2x scope to your eye. It replaces the game's own first-person aiming, also when shooting from cover.
- Left-handed mode: hold the weapon in your left hand, movement stays as it is. Swapping the sticks is a separate option.
- The Rig (the mech) is fully playable, with head steering and both arms.
- Videos, cutscenes, menus and a few special scenes are shown on a large floating screen. Afterwards the mod switches back to VR by itself.
- Comfort options: snap turning (30°, 45° or off) and no camera shake in the head view.
- A Windows installer that installs and removes the mod with one click. Your saves and the game files are left untouched.

## Requirements

| | |
|---|---|
| Game | Lost Planet 3, Steam version (tested) |
| Headset | Any OpenXR headset. Tested: Meta Quest 3 over Virtual Desktop. Prepared but not tested: Pimax Crystal Super and Pimax Dream Air (Pimax Play). SteamVR as the OpenXR runtime should also work. |
| PC | Windows 10 or 11 and a strong graphics card. Drawing every frame twice needs about twice the GPU power of the normal game. |

## Installation

1. Download `LP3VR-Mod-0.9.6.1.zip` from [Releases](../../releases) and unpack it.
2. Close the game and run `LP3VR-Installer.exe`. It finds the game through Steam. If it does not, click *Choose folder* and select the Lost Planet 3 folder.
3. Click *Install*.
4. Start your headset's VR software, connect the headset, then start the game through Steam.

To remove the mod, run the installer again and click *Remove*. Remove the mod before you play multiplayer.

The installer copies three files to `Binaries\Win32`: `d3d9.dll`, `lp3vr-host.exe` and `openxr_loader.dll`. An existing `d3d9.dll` from another mod is backed up and restored on removal. The installer's slider sets the game resolution (100 to 200 %), or press *Auto* to follow the headset's resolution (up to 200 %). The change applies the next time you start the game. The two buttons at the bottom switch the left-handed mode (*Weapon: left hand*) and, separately, *Sticks + buttons: swapped*; they apply within two seconds, even while playing.

The installer is in English and German (button at the top right). The detailed guide is in German. The controls are shown in `Controls.png` (English) and `Steuerung.png` (German).

![Controls](docs/Controls.png)

If the world looks like a miniature (as if you were a giant), lower the 3D eye distance: create `%LOCALAPPDATA%\LP3VR\eye-distance.txt` with a number from 20 to 100 (default 80).

**Saving in fights:** do not use the mod's save menu in the middle of the final fight (or other scripted fights). Loading such a save can leave the game stuck – for example, the enemy Rig explodes but the following scene never starts. Use a save from before the fight instead.

## Building from source

You need [llvm-mingw](https://github.com/mstorsjo/llvm-mingw), the [OpenXR loader](https://github.com/KhronosGroup/OpenXR-SDK) and [MinHook](https://github.com/TsudaKageyu/minhook) in one tools folder. Then run:

```powershell
.\build.ps1 -Tools C:\path\to\tools
```

The files are written to `build\`. `build.ps1` describes the expected folder layout.

## Status

Version 0.9.6.1. The game can be played through, but some scenes may still show issues. Please report problems in [Issues](../../issues). Use *Collect logs* in the installer to collect the log files. The zip is saved on your desktop and is never sent automatically. It contains only the mod's logs and settings: headset and VR runtime, graphics card, resolution and timing, and what happened in the game (scenes, view switches). No names, accounts, save games, window titles or user folder names.

## Legal

Lost Planet 3 VR is an unofficial fan project and is not affiliated with Capcom, Meta or Pimax. Lost Planet is a trademark of Capcom. The mod's own code is released under the MIT licence (see [LICENSE](LICENSE)). Third-party parts and their licences are listed in [CREDITS.md](CREDITS.md).

---

## Deutsch

Inoffizielle VR-Mod für **Lost Planet 3** am PC, sitzend gespielt, mit Motion-Controllern und echtem 3D.

- **Das Originalspiel wird benötigt.** Die Mod enthält keine Inhalte des Spiels.
- Getestet wurde nur die **Steam-Version** (App 226720).
- Den Download findest du unter [Releases](../../releases). Im Zip liegen der Installer (Englisch und Deutsch umschaltbar), die deutsche Anleitung (`Anleitung.html`), das Steuerungsbild und die Einstellungen.
