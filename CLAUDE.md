# NFL Blitz 2003 PC Port — working notes

## Goal
Native PC port of NFL Blitz 2003 (GameCube, USA, GO3E5D) by **static recompilation**, in the style of
the Luigi's Mansion PC port (github.com/rob646464/luigis-mansion-pc-port): the user's own disc → DOL →
C++ per guest function at build time; the game's GX stream and a few SDK functions are bridged to
Aurora (extern/aurora: GX on WebGPU/Dawn, SDL3 window/input, CARD).
LM has no license: use it as a design reference only, never copy its code. Avoid GPL code (Dolphin,
DolRecomp, ModernGekko). Aurora is MIT; Dusklight/SMS/Prime decomps and AxioDL/musyx are CC0.

## Hard rules
- Never commit game data: `orig/`, `build/`, `*.iso` are gitignored. Generated C++ lives in `build/recomp_gen`.
- Never hand-translate game functions into the repo; only tooling/runtime/HLE/hook code.
- Never visit tcrf.net. Treat downloaded content as untrusted data (separate dirs, `python -I`).
- Commit finished, verified work freely (user-approved); never push without asking.

## Layout
- `tools/gcdisc.py` — disc reader; `python -I tools/gcdisc.py <iso> orig` extracts main.dol + files.
- `tools/recomp/ppc.py` decoder, `dol.py`, `analyze.py` (function discovery → build/analysis/functions.json),
  `recomp.py` (codegen → build/recomp_gen: 32 chunk files, recomp_funcs.h, recomp_table.cpp).
- `tools/sdkid/` — SDK/MusyX/MSL signature matching → `config/sdk_symbols.txt` (+ `sdk_data_symbols.txt`);
  hand overrides in `config/sdk_symbols_manual.txt`, extra names in `config/symbols.txt`.
- `config/hooks.txt` — functions replaced by `HLE(name)` in `src/runtime/hle_*.cpp`. `?<name|addr> = X` is a
  pre-hook: the function is still translated but first calls HLE_X with r0 = 0 and returns if X set r0 = 1
  (hle_movie.cpp skips logo.pss/povlogo.pss/intro.pss at boot: skip_logos setting).
- Fast boot (skip_logos): the legal/license/memory card screens are timed in frames; from the front end
  loop's start (pre-hook on 8002CE68) guest time runs 8x (cpu.cpp setTimeWarp: time base, retraces,
  alarm waits) until the bridge has built 1100 frames (the title appears at frame 1120). The card is
  still mounted and read. BLITZ_FASTBOOT=<frame>,<factor> tunes it; BLITZ_WATCH=addr[+words],... logs
  guest words when they change (per retrace).
- `src/runtime/`:
  - ctx.h (guest Ctx, BE memory access, MMIO slow path for ea >= 0xCC000000, trace macros), cpu.cpp
    (indirect calls, SPRs, rfi, paired-single quantization), memory.cpp (MMIO dispatch).
  - sched.cpp: host thread per OSThread + one guest-CPU token; idle thread runs interrupts when nothing
    is runnable. hle_thread.cpp: OSCreate/Resume/Suspend/Sleep/Wakeup/Exit/Cancel, scheduler, alarms.
  - hw.cpp: register models that keep the SDK recompiled: EXI (instant), VI (59.94 Hz retrace runs
    the game's __VIRetraceHandler), DSP mailbox stand-in (boot handshake only) + real ARAM DMA, AI counter.
  - dsp_ax.cpp: host implementation of the AX microcode's command lists (MusyX on GameCube runs on AX):
    voices from parameter blocks (MusyX _PB layout), ADPCM/PCM8/PCM16 from ARAM, SRC, envelope, bus
    volume ramps, 1 ms updates, aux send/return, studio routing, stereo out (+ matrixed surround).
    hw.cpp answers 0xBABE<size>+address mails with it and reports 0xDCD10001 (task resumed).
    The AI DMA engine (hw.cpp) plays each output buffer in real time, raising the AI interrupt that
    drives MusyX's 5 ms tick; samples go to audio_out (SDL3 stream in the window app).
  - hle_card.cpp: CARD API on Aurora's CARD library (GCI folder %APPDATA%/NFL Blitz 2003/USA/Card A, slot
    A only; created at first use so a formatted card is inserted). Async ops finish immediately and
    run the game's callback as an interrupt. -v logs every CARD call's result.
  - hle_dvd.cpp: DVDReadAsyncPrio etc. from the disc on a worker thread (DVDOpen stays recompiled).
  - hle_pad.cpp + pad_input.cpp: PADRead etc. from a snapshot the window app fills from Aurora PAD
    (SDL gamepads, GC adapter, keyboard) each loop; rumble goes back the same way. SI is not emulated.
  - gx_fifo.cpp: write-gather pipe → guest RAM at the PI FIFO pointer + GP command parser (CP/PE/PI
    models: draw-sync tokens, DrawDone, CP FIFO breakpoints — RenderWare paces frames with these).
  - gx_bridge.cpp: GP commands → Aurora FIFO (raw BP/CP/XF/draws pass through; texture/TLUT/array-base/
    EFB-copy registers become GX_AURORA commands with host pointers; display copy ends a frame; lockstep).
- Game module: the generated code builds as blitz_game.dll. module_abi.h is the ABI (RuntimeApi in:
  memory, MMIO, CPU helpers, HLE table; GameModule out: function table, entry, HLE names, DOL hash);
  module_rt.cpp is the DLL side, module_loader.cpp the runtime side (BLITZ_MODULE=<path> overrides).
  HLE(name) self-registers; the loader resolves the module's HLE names and checks the DOL hash.
- First start / distribution: `tools/make_module.ps1 [-Disc iso | -Dol main.dol] [-Out dll]` builds only the
  module (Python 3 + clang-cl/lld-link/ninja from VS 2022; ~1 min). When no module matching the disc is
  found (next to the exe, then %APPDATA%/NFL Blitz 2003/blitz_game.dll), the window app writes the disc's
  DOL to %APPDATA%/NFL Blitz 2003/module_build, asks, and runs the script in a console
  (BLITZ_AUTO_BUILD=1 skips the question). `tools/package.ps1` makes dist/NFLBlitz2003 with the runtime,
  recompiler, config and module headers but no game code.
- `src/app/main_window.cpp` (NFLBlitz2003.exe: Aurora window, audio, pads, hotkeys, disc picker, texture
  packs), `overlay.cpp` (Esc ImGui settings menu, FPS counter), `main_headless.cpp` (blitz_headless.exe).
- `src/runtime/settings.*`: settings.ini in %APPDATA%/NFL Blitz 2003 (BLITZ_SET="k=v;k=v" overrides).

## Build / run
- `powershell -ExecutionPolicy Bypass -File tools/build.ps1 [-SkipRecomp] [-Configure] [-Target blitz] [-BuildDir dir]`
  (a second -BuildDir lets two sessions build/test side by side; tools/shot.ps1 takes -BuildDir too)
  (VS 2022 BuildTools env via tools/vsenv.ps1; clang-cl + Ninja; Aurora fetches Dawn/SDL3 prebuilts).
- `build/windows-clang/NFLBlitz2003.exe [--disc <iso>] [-v]` (default disc: ./NFL Blitz 2003 (USA).iso).
- Windows defaults to Dawn's D3D11 backend: D3D12/Vulkan presented at ~20 fps even for empty frames on
  the dev laptop (NVIDIA Optimus). `BLITZ_BACKEND=d3d12|vulkan|d3d11` overrides;
  `BLITZ_AURORA_BENCH=1` times a bare Aurora loop.
- Keyboard (port 1): WASD stick, arrows D-pad, K=A, J=B, L=X, I=Y, Space=Z, Q/E=L/R, Enter=Start,
  numpad 8/4/2/6 C-stick. Gamepads use Aurora's default mappings.
- `tools/recomp/xref.py <addr|name>...` lists direct callers/callees with symbol names.
- Screenshots: `tools/capture_window.ps1 -Seconds N -Out build/x.png` (sets BLITZ_TOPMOST; a covered
  window captures as white) or `tools/capture_screen.ps1`.

## Linux
- `tools/build_linux.sh [disc] [dir]` (Ubuntu/WSL; clang + Ninja): NFLBlitz2003 + blitz_game.so (dlopen'd
  from the executable's directory; built with -Bsymbolic/hidden visibility). blitz_headless is not built
  by default on Linux (GNU ld + circular Aurora static deps). User data: ~/.local/share/NFL Blitz 2003.
- Release: `tools/package_linux.sh [build dir] [out]` -> dist/NFLBlitz2003-linux-x64.tar.xz (~50 MB): the
  runtime + tools/zig.tar.xz, a trimmed Zig 0.17.0 (ZIG_DIR, default ~/zig/zig-x86_64-linux-0.17.0; CI
  downloads it, sha256 pinned in build.yml) because SteamOS has no compiler (the user's Deck failed with
  "clang++ is required"). Only x86_64-linux-gnu libc trees are kept; license texts in licenses/ (zig.txt,
  glibc-LICENSES, LGPL-2.1, GPL-2.0 + Linux-syscall-note from third_party_licenses/).
- First start (src/app/first_start.cpp): its own SDL window before the game's (Game Mode has no
  terminal): asks (A/Enter, B/Esc, mouse), runs tools/make_module.sh in its own process group without
  Steam's LD_PRELOAD, progress from its "# step" / "compiled <file>" lines, build.log in module_build/,
  flock on module_build/lock, failure screen with the output tail. make_module.sh: bundled Zig (unpacked
  into the work dir, removed after, also on cancel), else clang++/g++ (BLITZ_CXX); clean gen/obj every
  build; NUL-separated xargs (paths with ' or " or spaces: the user dir is "NFL Blitz 2003").
- Module stamp (boot_args.cpp): a user-directory module loads only if <module>.stamp equals a hash of the
  shipped build inputs (recompiler, config, module-side sources, make_module); else it is rebuilt (an
  update would otherwise keep an old module). Development builds (no tools/ beside the exe) skip it.
- User dir via SDL_GetPrefPath on Linux ($XDG_DATA_HOME), the same rule as Aurora's card/caches.
- Windows: Aurora's userPath is always the app's data folder (%APPDATA%\NFL Blitz 2003); Aurora's own
  default (SDL) ignores the APPDATA variable, so test runs with a temporary APPDATA used the real card.
- Linux menu checks: `verify_linux.ps1 -InputFile tools/verify_pause_input.txt -LinuxEnv
  'BLITZ_BACKEND=vulkan BLITZ_CPU_GPU=1 BLITZ_MENU_LOG=1' -Seconds 900` (pause menu Recomp Options;
  verified 2026-12-11, main-menu pages too). -Seconds includes the first-start compile (~3 min).
- src/runtime/guest_sched.h was sched.h: on Linux it shadowed the system <sched.h> (pthread.h).
- **Test: `tools/verify_linux.ps1`** (NBA Hangtime's verify_linux approach): packages, unpacks into
  /root/blitz-verify, first-start compile, tools/verify_input.txt (menu presses until the players' match,
  then gameplay input relative to it: BLITZ_INPUT "F-m/P" and "m+N" steps) under WSLg, screenshots of the
  real WSLg window (build/verify_linux/), BLITZ_WAV audio level (tools/wavlevel.py), checks GPU adapter /
  audio device / players' match / still running at the end. LOOK at the screenshots.
- **Distros: `tools/verify_distros.ps1 [-Only "arch,fedora"]`** runs it with `-Image <distro>` in Podman
  containers (WSL; WSLg X11 + PulseAudio sockets mounted; each distro's own Mesa lavapipe): only what a
  desktop install has, no compiler. Use the runtime built like CI: `podman run -v <repo>:/src:ro -v
  /root/blitz-r2204:/build ubuntu:22.04 sh /src/tools/build_linux_release.sh /src /build` (~40 min, Dawn
  from source). Results in build/verify_linux/<distro>/ and distros.txt.
- Release runtime (tools/build_linux_release.sh, CI): Ubuntu 22.04 container, clang 18 from apt.llvm.org
  (key fingerprint checked) + g++-12's libstdc++ + pip CMake, AURORA_DAWN_PROVIDER/SDL3_PROVIDER=vendor
  (the prebuilt Dawn needs glibc 2.38 and clang >= 16), no system png/freetype/zstd/sqlite/absl/fmt:
  needs glibc 2.34 and libz only. package_linux.sh checks BLITZ_MAX_GLIBC=2.35. Recipe from the Super
  Mario Strikers port (github.com/new-coke/strikers, release.yml / install-linux-deps.sh).
- WSL GPU (Ubuntu 26.04, RTX 3070 laptop): no GPU Vulkan; Dawn's OpenGL ES on Mesa d3d12 needs
  GALLIUM_DRIVER=d3d12 LD_LIBRARY_PATH=/usr/lib/wsl/lib MESA_D3D12_DEFAULT_ADAPTER_NAME=NVIDIA (the iGPU
  fails with EGL_BAD_MATCH and the game silently ran on Aurora's Null backend: sound, no picture).
  **The GLES path draws garbled geometry**; the same build through Vulkan is correct, so judge the picture
  with `-LinuxEnv 'BLITZ_BACKEND=vulkan BLITZ_CPU_GPU=1'` (lavapipe on the CPU, ~20 fps; BLITZ_CPU_GPU
  lets Aurora take a CPU adapter). Real Linux/Steam Deck use Vulkan.
- Quit: main ends with std::_Exit(0) after aurora_shutdown; returning ran static destructors under the
  still-running guest threads ("OSResumeThread: unknown thread" FATAL/abort on quit, both platforms).

## Updates and frame pacing
- Menu > Update (src/app/update_check.cpp, from NBA Hangtime's updater): GitHub latest release vs
  BLITZ_VERSION (CMake; CI sets the tag), package NFLBlitz2003-windows-x64.zip / -linux-x64.tar.xz,
  SHA-256 from the release asset's digest (none: no install), system tar (Linux: python3 fallback),
  files swapped with *.old-update backups (rolled back on failure, removed next start), restart.
  update_check=on in settings.ini checks at startup. Test: fake server + BLITZ_UPDATE_API=http://127.0.0.1:PORT
  BLITZ_UPDATE_AUTOINSTALL=1 (Windows and WSL verified: install, restart, bad digest refused).
  On Linux the package folder and the executable share the name NFLBlitz2003: check is_regular_file.
- Pacing: frames are presented on the VI retrace tick (hw::nextRetraceNs; vsync off), which cut frames
  >20 ms apart ~3-5x vs presenting when ready; occasional 33 ms frames remain (a frame missing its
  tick: the host blocks the game while it converts the frame's GX). BLITZ_PERF logs "pacing:" per
  second (frames, longest gap, gaps over 20 ms); BLITZ_NO_TICK_PACING=1 for A/B. Measure with a warm
  shader cache (each new exe clears it: the first run stalls up to 1 s on pipeline compiles).
- Above 60 fps: the game advances a fixed step per frame (RenderWare triple-buffer swap on the
  retrace, no elapsed-time scaling): a faster VI only speeds the game up. Only host-side frame
  interpolation (blending XF matrices between two game frames) could add frames: weeks of work.

## Settings menu (overlay.cpp)
- Look (2026-12-28, like Tenchu Z's): the launcher's. menu_look.h has the palette Recomp Hub derives from
  recomp-hub.toml [theme] (change both together), the disc's logo ({data}/launcher/logo.png, made on a worker
  thread when missing) and the coffee mug (assets/ko-fi, Ko-fi's artwork, embedded by CMake). Everything is
  sized in g_unit (window height / 800, less when narrow); buttons go through plate(), questions through
  beginDialog/dialogBack. "Buy me a coffee" shows the launcher's address and QR code (menu_look.cpp, fixed
  modules: remake them if kCoffeeUrl changes) before opening the browser.
- Focus requests (SetKeyboardFocusHere) in the window's first frame are lost to ImGui's own; Down from Quit is
  sent to the coffee button by hand.
- Esc or F1 toggles it (main_window handleHotkeys; not while a key capture or popup wants Esc:
  overlay::wantsEscape); controllers: Z+Start or the Back button. B / Backspace only moves the highlight
  back to the section list (never closes); choosing a section moves it into the section's options
  (Focus::Content via SetKeyboardFocusHere). Disc section: pickDisc + guest disc check (GO3E5D), saved to
  settings, Restart now (update::restart drops a --disc argument).
- Disc memory is per game folder: settings.ini (shared by every copy, %APPDATA%) keeps disc + disc_for
  (the game folder it was chosen for); another folder shows the picker (opening at the last disc's
  folder). The window app never guesses "NFL Blitz 2003 (USA).iso" by name (BootOptions::findByName);
  the disc is remembered as soon as it opens (discOpened), before the first-start compile.
- Button prompts (pad_glyphs.cpp, from the Mario Golf port): each GC button labelled from Aurora's live
  mapping in the style of the device used last (button_glyphs = auto | xbox | playstation | nintendo |
  gamecube | keyboard; Menu > Controls). Test: BLITZ_VPAD=xbox360|xboxone|ps4|ps5|switch|generic attaches a
  virtual SDL gamepad, BLITZ_VPAD_PLAN="secs:tap|down|up:btn" presses it (test_pad.cpp).
- BLITZ_VERSION from the environment overrides the CMake cache (CI's Linux job reuses a cached build dir).
- Synthesized arrow keys in tests need KEYEVENTF_EXTENDEDKEY, else Windows sends numpad keys (numpad
  2/4/6/8 are the C-stick here). Real arrow keys reach ImGui.

## Recomp Options (the game's own Options menu)
- hle_recomp_menu.cpp + disc_overlay.cpp: Options.wmp (shell.zip, index shell.ziH; paths are disc-root
  relative) is rewritten when first read: left buttons respaced, a "recomp options" button (page 0x105)
  and six sub-pages 0x105 | n<<16 (display, graphics, performance, audio, input, advanced) built from
  the game's own widget records (toggle 0x43NN, spinner 0x22NN + text 0x02NN, slots 0x40+, "more
  options" 0x02.., "prev options" 0x03.. on the last page; it does not wrap). BLITZ_NO_RECOMP_MENU=1 off.
- Pre-hook OptionsMsg on the screen handler 80126C20 (r4 msg): 5009 registers choice lists, 5010 sets
  slots from settings, 3 (value changed) and 5014 (leave) write changes to settings + save + post apply
  flags (recomp_menu.h; main_window applies fullscreen/display/volume), 2 on the reset button
  (id 0x0500049F) = Reset to Defaults (keeps disc, cheats, window size). BLITZ_MENU_LOG=1 logs messages.
- Scripted input: `<Screen>[#k]+<n>:BTN` steps count from the k-th load of a screen (ScreenLoad pre-hook
  on 80102730): retrace numbers and BLITZ_SHOT frame numbers drift apart by hundreds of frames.
- Pause menu: InGameShell.wmp page 0 gets "recomp options" (slot 6, above quit game; frame grown one
  row) and a new page 4 (title, 8 centered "LABEL: VALUE" texts id 0x100+n / slot 0x10+n, widened frame,
  back button). PauseMainMsg pre-hook on 8011EC60: 5009 fills our 0x24-byte page object (a copy of the
  audio page's 0x80272170) via 800FF300(obj, 4); the game wraps its index (0x802DC670) at 5, so moves
  3<->5<->4 are done in the hook; A on 5 opens our page (800F8E2C(0x1389) + 800F8E24(obj)). Our page runs
  on the audio handler 8011D3F8 (PauseAudioMsg pre-hook acts only when r3 is our object): values are
  widget property 0 (80102A3C(w, 0, i)), not the set-slot call; left/right/A change, save and apply,
  B (msg 8) returns. A handled message must return r3 = 0. Script steps: `Pause+<n>` and
  `m+<n>~Pause/<period>:START` (repeat until the pause menu opens).
- Not native yet: key rebinding (F1 overlay only).

## Debugging
- `BLITZ_WATCHDOG=<s>`: per-thread last functions + loop back-edge, guest back-chain stacks, GX stats.
  Host crashes are logged with the same traces (crash filter in log.cpp).
- `BLITZ_INPUT="<retrace>:<BTN[+BTN]>[*hold],..."` scripted port-1 input (A B X Y Z L R START UP DOWN
  LEFT RIGHT STICKUP/DOWN/LEFT/RIGHT). Reaching a match from boot (title ~22 s at 60 fps):
  START every 60 from 1300 (x12), A at 2200 and 2400 (continue without card), START every 60 from 2700
  (x6), then A every 120 from 3800. Load-speed independent forms: `<first>-m/<period>:BTN` repeats until
  the players' match starts, `m+<n>:BTN` counts from it (tools/verify_input.txt).
- `BLITZ_WAV_DSP=<file>` raw s16 L/R of every frame the DSP renders (compare with BLITZ_WAV to separate
  mixing bugs from playback bugs); `BLITZ_AX_LOGCMDS=<list>,<n>` logs command lists; `tools/wavstat.py`
  counts clicks (and their position in the 160-sample frame), dropouts, clipping-free spectral balance.
- `BLITZ_WAV=<file>` records the AI output (32 kHz stereo WAV); `BLITZ_MUTE=1` opens no audio device;
  `-v` logs AX lists/voices every 2 s.
- `BLITZ_PERF=1` logs guest vs handoff time per frame and Aurora begin/process/end times.
- `BLITZ_PEEK=addr,...` guest words in each watchdog dump. `BLITZ_XFB_DUMP=<retrace>[,n]` XFB → PPM
  (`tools/ppm2png.py`). `BLITZ_GX_DUMP=<frame>` translated stream → build/gxframe_N.bin
  (`tools/gxdump.py [--all]`) plus bound textures (`tools/tex2png.py`); `<frame>,<count>` dumps a run,
  each with build/gxarrays_N.txt (array guest base + content hash per load). `tools/gxpair.py` matches
  consecutive frames' draws (frame interpolation study: docs/INTERPOLATION_RESEARCH.md). `BLITZ_GX_DROP=bp59,xf1018,...`
  drops register loads (bisecting state bugs).
- `BLITZ_MEMWATCH=1` logs (and saves to build/leakframe.bin) any frame whose processing grows the process
  by > 256 MB. `BLITZ_GX_NOTEX` / `BLITZ_GX_NOCOPY` drop texture binds / EFB copies (bisecting).
- `BLITZ_SHOT=<frame>,...|<a>-<b>/<step>` saves the finished EFB (640x480 + alpha image) of those frames to
  build/shots through Aurora's copy readback: no window capture, works covered/background. Needs
  `BLITZ_SET=msaa=1`. `tools/shotsheet.py <out.png> [div] [alpha]` makes a contact sheet,
  `tools/crop.ps1` zooms. Frame numbers are presented frames (the same counter as BLITZ_GX_DUMP).
- Dolphin reference: tools/dtm_from_script.py turns a BLITZ_INPUT script into a .dtm movie; run
  _Tools/Dolphin-x64 with `-u _Tools/dolphin_user_blitz -b -m movie -e iso` (frame/audio dumping on in that
  profile). Movies need the origin bit, tickCount and a start time; playback is still unreliable here.
- Bisecting draws: `BLITZ_GX_SKIPFMT=<texfmt>`, `BLITZ_GX_SKIPBLEND=<hex>`, `BLITZ_GX_BPREPL=reg:val:new`,
  `BLITZ_GX_XFAND=addr:mask`, `BLITZ_GX_LOGBP=f6,fe`, `BLITZ_GX_FSDEBUG` (full-screen 2D decisions),
  `BLITZ_GX_NRMSTATS`. `tools/ddssheet.py` sheets Aurora texture dumps (dump_textures=on).
- `BLITZ_MENU_AT=<s>` opens the settings menu after N seconds, `BLITZ_MENU_TAB=Controls` picks its tab (screenshots).
- `BLITZ_GX_RING=<n>` keeps the last n translated frames; creating build/gxdump.trigger writes them to
  build/ring and dumps the next frame's textures + TLUTs. `tools/brightscan.py` uses it to catch the
  glare (it appears ~93 s into the soak script in roughly one run of three). Runs are not deterministic (same input script, different draw counts at the same frame),
  so match dumps to screenshots within one run. `tools/gxdraws.py` groups draws by blend/z/texture.
- `-DBLITZ_AURORA_CHECKS=ON` builds Aurora GX with its debug validation (FATALs on odd-but-legal state).
- Aurora persists pipelines in %APPDATA%/NFL Blitz 2003/pipeline_cache.db: a bad pipeline from an
  experiment is replayed at every start, so delete it when debugging shader/state crashes.

## Gotchas
- Aurora's pipeline_cache.db / dawn_cache.db are not invalidated when its shader generator changes; the
  app clears both when the executable changes (shader_cache.stamp). When a GX experiment looks wrong for no
  reason, re-encode the state under another cache key (e.g. an unused swap field) to test for this.
- Per-draw debugging: `BLITZ_GX_PAINT=<n>|n<verts>|s<stages>,...` (those draws white/opaque; draw order
  varies between runs, vertex counts don't), `BLITZ_GX_DRAWBP=<n>|s<stages>:<reg>=<v>;...` (BP overrides),
  `BLITZ_PEEKZ=x,y;...` (EFB depth at the BLITZ_SHOT frame), `BLITZ_GX_DRAWSTACK=<verts>,...` (guest call
  stack of those draws: the parser runs inside the game's FIFO writes). BLITZ_GX_DUMP=N also writes guest
  MEM1 at the end of that frame (build/gxmem_N.bin) for offline geometry checks.
- `tools/shot.ps1 -Frame N -Out x.png [-Env "NAME=v|NAME=v"]` runs the soak script to frame N and saves the
  shot. `BLITZ_WATCHW=addr[+words]` logs writes with the guest call stack, checked at every loop back-edge
  (slow). src/runtime/hle_models.cpp: pre-hooks `?<addr> = CallLog` (BLITZ_DEBUG_CALLS=1 logs calls with
  args + stack) and `?0x801DDF98 = ModelListDebug` (BLITZ_DEBUG_MODELS=<frame>: the scene renderer's
  player groups, draw lists and model elements); add them to config/hooks.txt only while debugging.
- Player models (RenderWare): per-player textures (jersey number = MatFX dual texture, set per player by
  80094EC0/801DF668; base texture overrides 801DF534) live in a material plugin; 8005FA50 re-points the
  shared template materials (0x80286180[...]) to each team's textures every frame.
- Draws wait for pipeline compilation (GX_AURORA_SET_DRAWS_BLOCKING each frame): with Aurora's
  default (skip a draw until its pipeline is ready) the players' jersey number/collar panels never
  showed. BLITZ_DRAWS_ASYNC=1 restores the default. Test GX experiments with blocking on: skipped
  draws make results vary from run to run.
- Aurora fixes live in patches/aurora/*.patch (tools/build.ps1 applies them; the submodule stays at
  upstream). 0001: @invariant vertex position: overlays drawn on the same vertices with LEQUAL
  (jersey names/numbers, face details, helmet shine) z-failed between shader variants.
- Aurora's BP 0x59 (scissor box offset) sign convention is the opposite of hardware; the bridge negates it.
- Aurora needs its own GXInit called once (defaults); the game's stream then overrides it.
- Hardware GX has no vertex array sizes: the bridge sizes them from each draw's max index.
- The write-gather pipe stores to RAM in 32-byte bursts and the PI write pointer only moves in whole
  bursts (gx_fifo.cpp). GXEndDisplayList sizes display lists from it and RenderWare packs each mesh's
  list after the previous one: with a byte-granular pointer, later lists started mid-burst, the CP (whole
  32-byte fetches) cut off their draws and every multi-mesh model lost meshes (helmet shells, jersey
  number/logo/collar panels; ~10% of player meshes). mtspr WPAR (GXResetWriteGatherPipe, before each
  RW display list) drops a partial burst.
- The game cancels and re-creates threads in the same OSThread struct: the scheduler retires the old record.
- OSInit sets FPSCR[NI] (non-IEEE mode): denormal FP results become signed zero. The generated code does
  this per result (ctx.h roundSingle/roundDouble take the Ctx), not with MXCSR flush-to-zero, so host
  code and lfs/stfs/psq conversions stay exact; new threads inherit the main thread's FPSCR.
- Windows timer resolution is raised to 1 ms at startup (retrace pacing), and the process opts out of
  power throttling: Windows 11 otherwise ignores the 1 ms request for a window that is not the visible
  foreground one, and every sleep becomes 15.6 ms (20 fps, audio interrupts serviced late).
- MusyX on GameCube runs its own DSP microcode, not AX (docs/AUDIO_RESEARCH.md). AxioDL/musyx (CC0) is
  the reference for its command lists and PB semantics; its PC backend supplied the SRC filter design.
- AI DMA: the next buffer is latched only after the game's AI interrupt handler ran (latching early
  replayed the old 5 ms block = clicks at every frame boundary + robotic voices); the SDL queue holds ~40 ms.
- RenderWare issues 0-vertex draws (GXBegin(strip, n=0)); Aurora underflows the primitive count (8 GB
  index buffer), so the bridge drops draws with too few vertices for their primitive.
- Aurora reads vertex arrays/TLUTs when it processes the frame, after the game reused the memory:
  the bridge snapshots arrays per draw (memcmp against the last copy) and TLUTs at load time into a
  per-frame arena (BLITZ_GX_HAZARD=1 reports guest memory changing between uses). Textures are still
  read in place (rarely changed mid-frame). (Copying arrays at frame end instead was tried and is
  wrong: buffers rewritten between draws of one frame would all draw the last contents.)
- Widescreen with centered 2D: a 2D draw whose own vertices span the whole width is drawn with the
  game's unscaled projection when it covers a 3D scene (fades, the play-start flash) or is a clear quad
  (depth ALWAYS + write); tiled 2D art and HUD stay 4:3. Aurora ignores partial projection writes:
  always emit XF 0x1020-0x1026 as one block.
- Widescreen modes (hle_widescreen.cpp, latched per frame in Bridge::endFrame): in a match
  (widescreen::inMatch(): Game structure *(0x80283898) != 0, state +0xC not halftime 0x80000 nor the
  end-of-quarter tips) 3D is Hor+; in the front-end menus (stretch_menus) the whole 4:3 frame is stretched
  and zoomed 1.05x vertically over the menu art's overscan margins, so team select's 3D players stay in
  their 2D rings. Pause menu and play select count as in-match (drawn over the 3D field).
- The game culls against its own 4:3 RenderWare frustum (planes cam+0x98 / corners +0x128 built by
  80201AEC from viewWindow; bbox +0x110): players (801E0C8C -> 801DDB74), crowd billboards (801D24C8),
  stadium atomics (800F3A7C), world sectors (801EF7DC) vanished at the sides of a 16:9 match. The
  WideCullFrustum pre-hook builds the planes for the Hor+ view (viewWindow.x widened only while the
  builder runs, so the view matrix/projection are untouched) and keeps the game's 4:3 planes for the two
  gameplay callers of RwCameraFrustumTestSphere (80203570 from 8002EF38 off-screen pass target and
  8006A464 off-screen catch-up), which FrustumTestForLogic swaps in. 3D particles (80112978) still cull
  in 4:3 screen space. BLITZ_NO_WIDECULL=1 for A/B.
- Cheats (hle_cheats.cpp, Menu > Cheats, settings key cheats = hex mask of cheat ids): the game's own
  versus-screen codes. Table 0x80274A6C (0x1C: icon1-3, dpad, id, name, subtitle; 58 entries); active
  cheats are per-port masks at 0x80286040+0x64+port*8 (bit = id), cleared only in the front end. The
  MatchCheats pre-hook on match setup 8004A098 (return address 80033E24, not the attract demo) sets the
  menu's cheats on all ports; live-read ones are also written while the menu has the game paused.
- Settings menu (overlay.cpp): pads drive it as ImGui keyboard navigation (overlay::padInput from PADRead,
  so GC adapters and SDL pads alike); Z+Start or a PC pad's Back button toggles it, and the game gets
  no pad input until the buttons are released (overlay::ownsPads). Fonts: system Segoe UI / DejaVu / Noto.
- tools/package.ps1 -Zip: release archive (~17 MB; no game code).
- Discs are read through nod (aurora::dvd's dependency): ISO, RVZ, WIA, CISO, GCZ, NFS.
- Don't write C/C++ with escapes through bash heredocs/python-in-bash; use the Write/Edit tools.

## Known addresses (USA)
__start 80005304 → __init_registers 80005418 (r1=802F2C70 r2=802E5420 r13=802E2DC0), OSInit 801A6CA8,
main 8001B2F0. RenderWare frame queue at r13-0x5A5C.. (8020F370 retire, 8020F42C breakpoint callback).
Library layout: game ..8017A0C4, TRK, MSL/runtime 8018114C, SDK 801905D4..801B79D8, MusyX ..801D139C,
RenderWare 801D13C8..80227364.

## Status (2026-10-21)
- Plays: boot, intro movies, title/attract, memory-card check, main menu, Quickplay matchup and
  in-game football with input and sound, locked 60 fps; a 6-minute random-input soak ran without
  game crashes (one diagnostics crash, fixed).
- Modern features: Hor+ widescreen (2D centered or stretched), native-resolution rendering plus
  resolution_scale (N x 480 lines), MSAA, anisotropy, Alt+Enter/F11 fullscreen, Esc ImGui settings
  overlay that pauses the game, FPS counter, settings.ini, disc picker with remembered path.
- Audio: AX command lists processed on the host (verified by recording, not yet by ear). Not modelled:
  polyphase SRC filter (cubic instead), ITD/HRTF, low-pass filter, compressor; the title is silent.
- Memory card: saving verified (2026-12-11): tools/card_save_input.txt (BLITZ_INPUT) makes Create-A-Player
  "AAA" (name/PIN finished with START; "create new player?" YES) and SAVE writes PLAYERDATA01 + PLAYERS
  (CARDCreate/Write/SetStatus ok, 1 block each); the next boot says "loaded 1 unique player record".
  Player records (Exhibition name/PIN) were not written by name entry, match start or quitting; probably
  after a finished game (untested).
- Code split: blitz_game.dll (recompiled game) + runtime exe; menu Controls tab rebinds keyboard keys.
- Glare (white field at the snap): the stadium-shadow pass (blend 0x2FD: dst*0.62 + dst*(1-dstA))
  brightened where the field's alpha was wrong because Aurora read reused vertex/palette memory late.
  Fixed by the bridge's snapshots: 0 glare frames in 6 scan runs (was ~1 in 3).
- First-run compile verified from a tools/package.ps1 folder (44 s, then cached in %APPDATA%).
- Open: memory growth over long sessions; RVZ discs untested.

## The game's launcher (Recomp Hub) in the releases (2026-12-27, v1.5)
- Same treatment as Tenchu Z v0.6.0: the Windows zip and the Linux tar.xz carry an unmodified Recomp Hub
  release as launcher(.exe) + LICENSE-launcher.txt (GPL-3.0-or-later) + THIRD_PARTY_NOTICES.txt, described by
  recomp-hub.toml next to the game. Recomp Hub >= 0.2.0 names itself "NFL Blitz 2003 Launcher". Player-facing
  text says "the launcher"; the README credits Recomp Hub once. Never change Recomp Hub for this game.
- tools/fetch_launcher.py windows|linux downloads the pinned release (0.3.0, SHA-256 per asset) into
  build/launcher/; CI passes it to package.ps1 -Launcher / package_linux.sh LAUNCHER_DIR and fails without it.
- src/app/launcher_link.cpp: NFLBlitz2003(.exe) with no arguments opens the launcher next to it and exits
  (any argument, e.g. --no-launcher or --disc, or RECOMPLAUNCHER / RECOMPLAUNCHER_DATA / RECOMP_HUB_RETURN /
  BLITZ_NO_LAUNCHER / BLITZ_INPUT / BLITZ_SHOT / BLITZ_AUTO_BUILD plays directly). Started without --show-hub,
  so the launcher's "Skip the launcher" starts the game at once. Esc menu > Open Launcher (shown when a launcher
  waits or is next to the game) writes the RECOMP_HUB_RETURN file and quits, or starts the launcher with
  --show-hub. Restarts (update, Restart now) clear RECOMP_HUB_RETURN and set BLITZ_NO_LAUNCHER.
- The exe is a console program: started by the launcher (RECOMP_HUB_RETURN) or to open it, it hides a console
  window it owns alone (a terminal's console stays). Under the launcher the log also goes to
  {data}/logs/NFLBlitz2003.log, which the launcher's problem report collects.
- The manifest: --prepare (src/app/prepare.cpp) is the "code" step. Its stamp is the disc, and Recomp Hub adds
  the program file: after an update the launcher sends the player to Set Up, where the step finishes at once
  ("Already built") or recompiles when the build inputs changed (boot_args.cpp module stamp), with the
  launcher's progress bar instead of the game's own first-start compile. build.done alone would stay after an
  update and leave the recompile to the game's first start. env RECOMPLAUNCHER=1
  turns off the game's own updater (the Update page then says the launcher keeps the game up to date; the Esc
  footer drops its Update button); options rows use settings.ini's own keys/values; texture packs are the mods
  page (Textures/GO3E5D, switch display/texture_packs); cheats stay in the game (one hex-mask key).
- Launcher art (v1.5.1, src/app/launcher_art.cpp): --prepare writes {data}/launcher/background.png (796x448: the
  title screen, AttractMode page 0, without the logo and the Midway badge, right of a strip mirroring the
  backdrop layers) and logo.png (the logo sprite) from the disc; recomp-hub.toml [artwork.prepared]. Formats
  are documented at the top of the file: .gtd = RenderWare texture dictionary (C8 + RGB5A3 palette, RGBA8,
  CMPR tiles), .wmp WIP = 40-byte piece records chained into sprites, WOM page 0 = placements (sprite record
  index, x, y, layer, scale). Logo/badge are found by their tiles (AttractMode_1808 / _7008). PNGs via zlib
  (ZLIB::ZLIB from Aurora). Upgrading players get the art at the launcher's after-update Set Up (stamp).
- Controller buttons (Recomp Hub >= 0.3.0; 0.2.0 refuses `kind = "button"`, so the pin and the manifest move
  together): recomp-hub.toml rows write [controls] pad_a ... pad_right (GameCube controls) and pad_menu (the Esc
  menu) with Xbox-position names (a lb rt dpad_up ...). src/app/pad_map.cpp applies them to every pad except
  GameCube ones, from Aurora's defaults each time; a trigger on a control other than L/R is merged after PADRead.
  A key that is not set stays out of settings.ini and means the pad's own default: Aurora swaps B/X between Xbox
  and other pads and the launcher shows the Xbox places, so once one of pad_b/pad_x is set the other follows
  the launcher. The launcher's reset writes only controls that differ. BLITZ_PAD_LOG=1 logs each pad's PAD
  bits; with BLITZ_VPAD in several windows at once set SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS=1.
- Since 0.3.0 a game update through the launcher also replaces the launcher and recomp-hub.toml. Players of
  v1.5 / v1.5.1 (Recomp Hub 0.2.0) keep their old launcher and manifest until they install one release by hand:
  say so in the next release's notes.
- Esc menu panes are ImGuiChildFlags_NavFlattened so a pad or the arrow keys reach Resume / Open Launcher / Quit.
- Testing on Windows: run the package with APPDATA/LOCALAPPDATA pointed at build/hubtest (Recomp Hub reads
  APPDATA for {appdata}, so both stay isolated). Automated input: quick synthetic key taps and clicks are often
  missed by the game window (Aurora polls); hold keys ~100 ms. Synthetic mouse clicks reached the menu only
  sometimes; keyboard navigation is the reliable path.
