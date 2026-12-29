# NFL Blitz 2003 — PC port

<a href="https://recomplauncher.com/game/nflblitz2003-pc"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

[**Join 8bitninja64 on Discord**](https://discord.gg/sQuA4pDQE3)

A native Windows and Linux port of **NFL Blitz 2003** (GameCube, USA, GO3E5D) by static
recompilation: the game's PowerPC executable is translated to C++ from **your own disc image** and
compiled for your PC. Graphics run on [Aurora](https://github.com/encounter/aurora) (WebGPU/Dawn),
audio through a host implementation of the GameCube's audio DSP, input through SDL3.

> **This repository contains no game data and no game code.** You need your own legally obtained
> copy of NFL Blitz 2003 for the Nintendo GameCube (USA). The game module built from your disc
> (`blitz_game.dll` / `blitz_game.so`) contains code translated from the game: **do not share it.**
> This project is not affiliated with or endorsed by Midway, Electronic Arts, the NFL or Nintendo.

## Features

- **Widescreen**: native Hor+ 16:9 (or any aspect) gameplay; menus stretched to fill the screen
  (optional); players, crowd and stadium are no longer culled at the edges of the wider view
- Renders at your screen resolution, with optional supersampling up to 6x (2880p), MSAA and
  anisotropic filtering
- Locked 60 fps, D3D11 / D3D12 / Vulkan on Windows, Vulkan / OpenGL on Linux
- **Recomp Options in the game's own menus**: Options > Recomp Options (six pages + Reset to Defaults)
  and Pause menu > Recomp Options in a match, drawn with the game's own widgets and sounds; changes are
  saved to `settings.ini` at once
- **Settings menu** (Esc or F1; pauses the game), fully usable with a controller: settings, key rebinding, disc
  choice, updates from GitHub and
  **cheats** — the game's own codes (infinite turbo, big / huge / team big heads, fast passes,
  fast running, power-ups, super field goals, no punting, chrome ball and more) without entering
  them on the matchup screen
- **Its own launcher**: setup (your disc, the one-time compile, a graphics preset), the game's settings,
  texture packs, updates and problem reports, usable with a controller; Esc > Open Launcher goes back
  to it. It wears the game's title art, made from your own disc during setup
- Gamepads, GameCube controller adapters and keyboard; rumble; gamepad buttons can be changed in the launcher
- Memory card saves (Dolphin-compatible GCI folder)
- Reaches the title screen in about 6 seconds (skips the logo movies and the intro; optional)
- Dolphin-format HD texture packs and texture dumping
- Reads ISO and compressed dumps (RVZ, WIA, CISO, GCZ)

## Playing on Windows

1. Download `NFLBlitz2003-windows-x64.zip` from the
   [Releases](../../releases) page and unzip it anywhere.
2. Install [Python 3](https://www.python.org/downloads/) and
   [Visual Studio Build Tools](https://visualstudio.microsoft.com/visual-cpp-build-tools/) (2022 or newer,
   including 2026) with *Desktop development with C++*, *C++ Clang tools for Windows* and
   *C++ CMake tools for Windows*. They are needed once: on its
   first start the game compiles itself from your disc (about a minute).
3. Run `NFLBlitz2003.exe`. The NFL Blitz 2003 Launcher opens: it asks for your
   `NFL Blitz 2003 (USA)` disc image, compiles the game code from it once and then starts the game
   with Play. Its Settings change the same options as the game's menus. *Skip the launcher* (on its
   main page) makes `NFLBlitz2003.exe` start the game directly from then on; Esc > Open Launcher in the
   game brings it back. `NFLBlitz2003.exe --no-launcher` (or `--disc <image>`) always starts the game
   itself.

## Playing on Linux

1. Download `NFLBlitz2003-linux-x64.tar.xz` from the [Releases](../../releases) page and unpack it
   (`tar xf NFLBlitz2003-linux-x64.tar.xz`). It runs on x86-64 distributions from about 2022 on
   (glibc 2.35: SteamOS, Ubuntu 22.04, Linux Mint 21, Pop!_OS 22.04, Debian 12, Fedora, Arch, openSUSE
   Tumbleweed and newer) and needs a Vulkan driver (Mesa or
   NVIDIA's, standard on current distributions and the Steam Deck). The OpenGL ES fallback does not
   draw the game correctly yet.
2. Run `NFLBlitz2003/NFLBlitz2003`: the NFL Blitz 2003 Launcher opens, asks for your disc image and
   compiles the game code once, as on Windows. Started with `--no-launcher`, the game picks the disc
   itself (needs `zenity` or `kdialog`,
   which desktops including the Steam Deck have; otherwise start it with
   `--disc "path/to/NFL Blitz 2003 (USA).iso"`). The first start compiles the game code from your disc
   with the compiler the package carries (Zig): a window asks first and shows the progress (a minute
   or two on a desktop, about five on a Steam Deck; controller, keyboard or mouse). It needs
   `python3`, which SteamOS and desktop distributions include. The output is kept in
   `~/.local/share/NFL Blitz 2003/module_build/build.log`.

**Steam Deck:** unpack it in Desktop Mode (e.g. into `~/Games`), start `NFLBlitz2003` once there to
pick the disc and compile, then add `NFLBlitz2003` to Steam (*Add a Non-Steam Game*) to play in Game
Mode (the launcher works with the Deck's controls; turn on *Skip the launcher* to go straight to the
game). To
start with a particular disc image, set the shortcut's Launch Options to
`--disc "/path/to/NFL Blitz 2003 (USA).iso"`.

## Playing from RecompLauncher

[RecompLauncher](https://recomplauncher.com/game/nflblitz2003-pc) installs and updates the game, asks
for your disc image, compiles the game code from it and shows the main settings on the game's page.
The release carries `recomplauncher.json` for this. Played from the launcher, everything the game
writes (settings, memory card, compiled game code, caches, logs) stays in its `recompdata` folder,
and the launcher installs the updates (the game's own update check is off).

## Building from source

### Windows

Requirements: Windows 10/11, Visual Studio 2022 or newer (or its Build Tools) with the C++, Clang
and CMake components listed above, Python 3,
Git, and your disc image.

```bash
git clone --recursive https://github.com/8bitninja64/NFLBlitz2003-PC.git
```

```bash
powershell -ExecutionPolicy Bypass -File tools/build.ps1 -Target blitz -Disc "path/to/NFL Blitz 2003 (USA).iso"
```

Then run `build/windows-clang/NFLBlitz2003.exe`. `tools/package.ps1 -Zip` makes the release zip
(runtime only, ~17 MB).

### Linux

Requirements: clang, cmake, ninja, Python 3 and the SDL3 build dependencies (X11, Wayland, GL, ALSA /
PulseAudio, udev; the Ubuntu package list is in `.github/workflows/build.yml`).

```bash
tools/build_linux.sh "path/to/NFL Blitz 2003 (USA).iso"
```

Run `build/linux-clang/NFLBlitz2003 --disc "path/to/NFL Blitz 2003 (USA).iso"`.
`tools/package_linux.sh` makes the release archive (runtime only, ~6 MB).

## Controls

Gamepads and GameCube adapters work out of the box. To change a gamepad's buttons, open the launcher's
Controls > Controller buttons (GameCube controllers keep their own buttons). Keyboard (player 1):

| Controller | Keyboard |
|---|---|
| Control stick | W A S D |
| D-pad | Arrow keys |
| A / B / X / Y | K / J / L / I |
| Z | Space |
| L / R | Q / E |
| Start | Enter |
| C-stick | Numpad 8 4 2 6 |

**Menu:** Esc or F1, Z+Start on a GameCube pad, or Back/Select on a PC gamepad opens and closes it. In the
menu: D-pad or stick to move, A to choose a section (the highlight moves into its options) or an
option, B (Backspace) to go back to the section list, L / R to switch sections. Menu > Disc picks
another disc image. The menu shows the buttons of your controller (Xbox, PlayStation, Nintendo,
GameCube or keyboard, following what you used last; Menu > Controls > Button prompts picks one).
Alt+Enter or F11: fullscreen.

## Settings and saves

Windows: `%APPDATA%\NFL Blitz 2003\` — Linux: `~/.local/share/NFL Blitz 2003/`
(`settings.ini`, the memory card in `USA/Card A`, texture packs in `Textures/GO3E5D`).

## Credits

- [Aurora](https://github.com/encounter/aurora) (MIT): GX on WebGPU, windowing, input, memory cards
- [Dawn](https://dawn.googlesource.com/dawn), [SDL3](https://libsdl.org),
  [Dear ImGui](https://github.com/ocornut/imgui), [nod](https://github.com/encounter/nod) and the
  other libraries listed in `licenses/` of the release
- [AxioDL/musyx](https://github.com/AxioDL/musyx) (CC0), used as the reference for the MusyX audio
  microcode, and the CC0 GameCube decompilation projects whose SDK knowledge helped identify functions
- The launcher (`launcher.exe` / `launcher` in the release) is an unmodified build of
  [Recomp Hub](https://github.com/8bitninja64/recomp-hub) (GPL-3.0-or-later; `LICENSE-launcher.txt`,
  its source at that address), described to it by `recomp-hub.toml`
- Developer notes: `CLAUDE.md`, `docs/`

## License

See [LICENSE](LICENSE). This covers the port's own source code only; NFL Blitz 2003 and everything
derived from it remain the property of their owners.
