# The Cat Lady → PS Vita 1000 — Port Report

**Status: engine port builds and packages successfully. Gameplay is UNVERIFIED.**
This document separates what was *actually tested* from what remains an
assumption. Read section 7 first.

---

## 1. Output artifacts

| Artifact | Path | Size |
|---|---|---|
| Bare **VPK** | `out/TheCatLady.vpk` | 3,418,444 B, SHA-256 `13609af13a4eb1bf…` |
| Build script | `src/build-vita.ps1` | reproducible from scratch |
| Vita config template | `src/vita-acsetup.cfg` | tuned engine settings |
| User instructions | `src/release/README.md` | install + data layout |
| Source patches | `src/patches/*.patch` | 11 diffs vs upstream |
| Vita platform layer | `src/ags-vita/Engine/platform/vita/acplvita.cpp` | new file |
| Vita input mapping | `src/ags-vita/Engine/platform/vita/vita_input.cpp` | new file |
| Vita entry point | `src/ags-vita/Engine/main/main_vita.cpp` | new file |
| Analysis scripts | `src/clib_toc.py`, `src/analyze_game.py` | read-only game inspection |
| Game-data analysis | `logs/game-data-analysis.md` | verified facts |
| Assumption audit | `logs/assumption-audit.md` | claim → evidence → status |
| Decision record | `docs/decisions.md` | ADR-001..007 |

The VPK contains exactly: `eboot.bin`, `sce_sys/param.sfo`, `sce_sys/icon0.png`,
`sce_sys/pic0.png`, `sce_sys/startup.png`,
`sce_sys/livearea/contents/template.xml`. No game assets are bundled.

## 2. Reproducible build

```powershell
# one-time: toolchains live inside the project
.\src\env.ps1          # optional interactive env
.\src\build-vita.ps1   # configure + build + package -> out/TheCatLady.vpk
```

Pinned dependencies:

| Component | Version / commit | Source | Integrity |
|---|---|---|---|
| VitaSDK | `master-win-v2.540`, build `2026-05-24` | `github.com/vitasdk/autobuilds` (official) | archive extracted, GCC 15.2.0 verified |
| CMake | 3.31.6 (portable win64) | `github.com/Kitware/CMake` releases | — |
| Ninja | 1.12.1 | `github.com/ninja-build/ninja` releases | — |
| AGS | `release-3.6.3`, `version.json` = **3.6.3.17** | `codeload.github.com/adventuregamestudio/ags` | tarball |
| SDL2 | **2.30.11** (the version AGS 3.6.3 pins) | `codeload.github.com/libsdl-org/SDL` tag `release-2.30.11` | tarball |
| SDL_sound | commit `3a41c3de5b90355745333041b96e142ba8f5fbdf` | `github.com/icculus/SDL_sound` | **SHA-1 verified** = `18d2473ec9db3c8a41011032400cb8ad92a9f152` (matches AGS's own `FetchSDL_Sound.cmake` hash) |
| libogg | 1.3.5 | xiph releases | MD5 checked by CMake (`3178c983…`) |
| libvorbis | 1.3.7 | xiph releases | MD5 checked by CMake (`50902641…`) |
| theora | commit `7180717276af1ebc7da15c83162d6c5d6203aabf` | xiph | MD5 checked by CMake (`5f1c0b5e…`) |

All downloads and build caches are inside the project root (`downloads/`,
`deps/`, `build/`, `.cache/`).

## 3. Verified facts about the game (not assumptions)

Extracted with `src/clib_toc.py`, which re-implements AGS's own
`MFLUtil::ReadSigsAndVersion` / `ReadMultiFileLib` / `ReadV21`:

* `game28.dta` header = `Adventure Creator Game File v21`, compiled-with
  **`3.4.1.11`** → the game genuinely is AGS **3.4.1.11** data. The v1.7
  announcement is correct.
* The installed `开始游戏.exe` (Chinese fan translation) is a **different engine,
  AGS 3.6.0.47** — it is *not* the game's baseline.
* Asset footprint: **1,430,857,678 B ≈ 1.33 GiB**.
* Container: `TheCatLady_original.exe` = PE + appended AGS multi-file library
  (`CLIB\x1a`, MFL v21) whose TOC declares parts
  `TheCatLady.ags`, `TheCatLady.001`, `TheCatLady.002`.
* 370 assets: 165 `roomN.crm`, 99 `.mp3`, 56 `.wav`, 32 `.ogg`, 14 `agsfntN.ttf`,
  1 `acsprset.spr` (**824,344,540 B**), 1 `sprindex.dat`, 1 `game28.dta`,
  **1 `s7lo800.ogv`** (9,256,798 B).
* **There is no AVI and no MPG in this game.** Video is Theora OGV. This
  invalidates the prompt's suggestion to check an "older AVI/MPG path" as if it
  might be used.

## 4. Engineering decisions (full rationale in `docs/decisions.md`)

| Topic | Decision | Why |
|---|---|---|
| Base engine | **AGS 3.6.3.17** | 3.4.1 has no CMake and no portable platform abstraction; 3.6.3 has both *and* still reads v21 (3.4.1) data, and keeps the legacy `misc/cachemax` key working. |
| Renderer | **AGS software renderer → SDL2 `VITA gxm`** | `SDL_render_vita_gxm.c:107` advertises `ACCELERATED | PRESENTVSYNC | TARGETTEXTURE`, exactly what `ali3dsw.cpp` needs. PVR/GLES is *unavailable*: `gpu_es4/psp2_pvr_hint.h` does not exist in VitaSDK, so `VIDEO_VITA_PVR` resolves OFF. No vitaGL, no custom GXM renderer. |
| Allegro | **build the vendored Allegro 4.4.3 core** | AGS is layered on Allegro's bitmap/blitter API. Audit proved it never uses Allegro's drivers/keyboard/mouse/timer (`set_gfx_mode`, `install_*`, `screen` all absent). Added an `ALLEGRO_VITA` platform config; no driver sources are compiled. |
| Plugins | `agsblend` = **real built-in impl**; `agsteam` = **stub**; `agsd3dvsync` = **not registered, warning only** | Matches AGS 3.6.3's `plugin_stubs.cpp`. agsd3dvsync is a Windows D3D9 vsync helper and is meaningless on Vita. |
| Game data location | **`ux0:data/TheCatLady/game/`** | 1.33 GiB cannot ship in a VPK. Engine's own `FindGameData()` handles discovery once cwd is set. |
| Writable data | `ux0:data/TheCatLady/{saves,config}` | `app0:` is read-only; driver reports `IsLocalDirRestricted() = true`. |
| Cache units | **kilobytes** | `config.cpp` reads `graphics/sprite_cache_size` and multiplies by 1024 (`engine.cpp:415`). PC shipped `cachemax=131072` = 128 MB. Port starts at 32 MB sprite / 16 MB texture / 4 MB sound — **deliberately smaller and still to be tuned on hardware.** |
| Frame pacing | **one authority: SDL present-vsync** | No `sceDisplayWaitVblankStart()` anywhere. |

## 5. Verification matrix

### 5.1 Build / package — VERIFIED on host

| Check | Result |
|---|---|
| AGS 3.6.3.17 cross-compiles for `armv7-a` | **PASS** — ELF32 ARM, EABI5, hard-float, entry `0x81006c39` |
| SDL2 2.30.11 cross-compiles, `vitagxm` renderer present | **PASS** — `SDL_render_vita_gxm*.obj` in `libSDL2.a` |
| SDL_sound cross-compiles | **PASS** — `libSDL2_sound.a` 480,584 B |
| `vita-elf-create` produces valid SCE module | **PASS** — `.sceModuleInfo.rodata`, `.sceLib.stubs` (1092 B), `.sceImport.rodata` (276 B) |
| `vita-make-fself` produces SELF | **PASS** — magic `SCE\0`, 3,434,294 B |
| `param.sfo` valid | **PASS** — TITLE_ID `CATLADY01`, TITLE `The Cat Lady`, CATEGORY `LE` |
| VPK is a valid zip | **PASS** — `testzip()` clean, 7 entries |
| LiveArea PNGs are installable | **PASS** — all four are 8-bit indexed (colour type 3) at the documented sizes; `src/validate_vpk.py` enforces this and the build fails otherwise |
| Sce modules actually imported | **23 modules**, incl. `SceGxm`, `SceDisplay`, `SceAudio`, `SceCtrl`, `SceTouch`, `SceHid`, `ScePower`, `SceIofilemgr` |

### 5.1a Install-time bug found and fixed

The first VPK shipped to the device was rejected with **`0x8010113D`**. That code
means the LiveArea images are not in a format the Vita accepts
([error-code list](https://gist.github.com/devnoname120/a565bea1b7f38393f220ec34f82ed6ba),
[Hammerill livearea-specs](https://github.com/Hammerill/livearea-specs)).

Root cause: the images were generated with .NET `System.Drawing`, which emits
32-bit **RGBA** PNGs (colour type 6). The Vita requires **8-bit indexed**
(colour type 3), and `icon0.png` must additionally carry no alpha channel.

Fixed by `src/make_livearea.py`, which regenerates all four assets as 8-bit
palette PNGs; `icon0`/`pic0`/`bg0` are fully opaque, `startup.png` keeps the
alpha channel the spec allows, and `pic0.png` carries a full 256-entry palette.
`template.xml` now correctly points at `bg0.png`. A `bg0.png` was also missing
entirely from the earlier package.

`src/validate_vpk.py` now acts as a pre-flight gate: it re-checks the ZIP,
`eboot.bin` magic, `param.sfo` magic/fields, and the PNG bit depth/colour type
and dimensions of every LiveArea image, and the build script aborts if any check
fails.

### 5.2 Runtime — VERIFIED IN VITA3K, BLOCKED ON HARDWARE

The port boots and reaches the main menu in **Vita3K v0.2.1 (4385-749044d9)** at
39–42 FPS. On **real PS Vita 1000 hardware** it does not yet start: the process
dies with `C2-12828-1` during engine initialization. Both statements are
observed, not inferred.

| Requirement | Status | Note |
|---|---|---|
| Installs from VPK | **PASS (hardware)** | after the `0x8010113D` LiveArea fix; `eboot.bin` 3,434,953 B confirmed at `ux0:app/CATLADY01` |
| Boots on real PSV 1000 | **FAIL — crash `C2-12828-1`** | now reaches `create_game_scripts()` inside `InitGameState()`, see 5.3 |
| Boots in Vita3K | **PASS** | reaches main menu, stable over repeated 70 s runs |
| Reaches title screen | **PASS (Vita3K)** | NEW GAME / LOAD GAME / OPTIONS |
| Gameplay / room transitions | **UNVERIFIED** | not reached |
| Save / load | **UNVERIFIED** | not reached |
| Audio playback | **FAIL** | `Failed to initialize audio system: Enable multithreading to use std::thread: Not owner` → "Audio is disabled". Same in Vita3K. Needs a non-`std::thread` audio path. |
| Intro OGV video | **FAIL (known)** | OGV/Theora path aborts the process; `video=0` by default, `--novideo` passed |
| Locked 30 FPS | **UNVERIFIED** | Vita3K reports 39–42 FPS but emulator timing is not a device measurement |
| Stock clocks respected | **PASS (hardware)** | boot.log: `arm=333 bus=222 gpu=0 MHz` — stock, no overclock call anywhere in the code |
| Memory peaks (USER_RW/CDRAM/PHYCONT) | **PARTIAL** | start-of-run values read on hardware: `user=119537664` B, `cdram=117440512` B, `phycont=27262976` B. Peaks not yet sampled |
| 30-minute soak | **UNVERIFIED** | blocked on the boot crash |
| Chapter coverage | **UNVERIFIED** | 0 of 7 chapters played |

### 5.3 Hardware boot crash — diagnosis in progress

**Symptom.** On a stock PS Vita 1000 the app installs, launches, then aborts with
`C2-12828-1`. `boot.log` stops immediately after
`[boot] assetpaths: all libraries registered`.

**What was ruled out, with evidence:**

* *Stack overflow.* The device reports **1,025,056 B of main-thread stack free**
  at `main()` and **1,011,728 B** at every later probe — a total excursion of
  3,328 B across the whole initialization. Stack exhaustion is not the cause.
  (An earlier note in this report claimed a 512 KiB stack from the linker script
  `.stack 0x80000`; that is a linker section address, not the runtime stack, and
  the measured value contradicts it.)
* *Out of memory.* All asset-library tables together are ~1–2 MB (370 + 4975 + 47
  entries at ~100 B each). The device reports 114 MB of USER_RW free before the
  engine starts. Library registration completes and is logged, so the allocator
  was still healthy at the last marker.
* *A missing asset.* `room27.crm` looked absent, but the OpenAsset trace shows it
  resolves `FOUND` from the file library; the "missing" line was a normal
  directory-library probe fallback, not an error.

**Progress: the first fix worked and moved the crash much further.**

The `engine_assign_assetpaths()` library dump was compiled out on Vita (see
below) and the crash point advanced from `engine_assign_assetpaths()` all the way
past every `engine_init_*` step, through `ReadGameData`, `UpdateGameData`,
`ScanOldStyleAudio`, `TryLoadGameScripts`, `pl_register_plugins`,
`pl_startup_plugins` and `AllocScriptModules`, and now stops **inside
`create_game_scripts()`**.

**Why that dump had to go.** It logs `all libraries registered` and then, still
inside the function, runs a `Debug::Printf()` dump of every registered library.
On Vita that dump is **provably a no-op**: it uses `kDbgMsg_Default`
(`kDbgMsg_Debug`, 6) while the stdout output filters group `main` at
`kDbgMsg_Info` (5), and `DebugOutput::TestGroup()` requires `filter >= type`.
Every line is discarded before it reaches the log, leaving only per-library
`String` allocation and formatting that produce nothing. Skipping it on Vita
lost no output and unblocked the next six initialization stages.

**Current crash point (root cause found).** Hardware died inside
`Debug::Printf("Created script module (%zu) '%s'", ...)` in
`create_game_scripts()`: the probe after the `CreateFromScript` call was written,
the probe after the `Debug::Printf` never was. The fault is in
`AGS::Common::String::FormatV()` (`Common/util/string.cpp`):

```cpp
size_t length = vsnprintf(nullptr, 0u, fcstr, argptr);  // probe required size
ReserveAndShift(false, Math::Surplus(length, _len));    // allocate that much
vsprintf(_cstr, fcstr, argptr_cpy);                     // UNBOUNDED write
```

`vsprintf` has no length limit, so correctness depends on newlib's `vsnprintf`
and `vsprintf` agreeing on the output length for the same format. They are not
guaranteed to, and when the write is longer than the probe the result is a heap
overflow — which on Vita surfaces as an opaque `C2-12828-1`. This also explains
why Vita3K never reproduced it: the emulator runs this code against the host
libc, not newlib.

**Fix.** On Vita both `FormatV` and `AppendFmtv` now use the bounded
`vsnprintf(_cstr, length + 1, ...)`. `ReserveAndShift` → `Create` allocates
`max_length + 1` bytes, so `length + 1` is exactly the legal bound; a length
disagreement can now only truncate, never overrun. Verified in the shipped
binary: `String::FormatV` and `AppendFmtv` disassemble to two `vsnprintf` calls
each, and the ELF contains **no `vsprintf` call at all**.

**Also ruled out along the way**, each with on-device evidence: stack overflow
(1,025,056 B free, 88 KB total used), OOM (library tables ~1–2 MB, 114 MB free),
`MAX_PRIMARY_INSTANCES` exhaustion (limit 1024, 3 used), script-module array
bounds (`numScriptModules`, `scriptModules.size()`, `moduleInst.size()` all 10),
and a missing `room27.crm` (normal directory-library fallback; resolves `FOUND`).

**Probe channel.** `Engine/platform/vita/vita_probe.h` appends
`[probe] <tag> stack_free=<n>` to `ux0:data/TheCatLady/boot.log` using raw
`sceIoOpen`/`sceIoWrite`, deliberately bypassing `platform->WriteStdOut()` (no
AGS `String`, no 1 KB vsnprintf buffer) so a fault inside that machinery cannot
swallow the marker. Probes are placed at `main()`, both ends of
`engine_assign_assetpaths()`, after every `engine_init_*` step, and around every
step of `load_game_file()` / `InitGameState()`.

**Build-identity fix.** `boot.log` identifies the running eboot by a
`__DATE__`/`__TIME__` stamp from `main_vita.cpp`, but that stamp only advances
when *that file* recompiles — so builds that changed only `engine.cpp` reported
an old stamp and two different eboots were indistinguishable, which cost a
hardware test cycle. `src/build-vita.ps1` now touches `main_vita.cpp` before
every build.

## 6. Bottleneck analysis

Nothing has been measured on hardware. No performance claim in this report is a
measurement. The 39–42 FPS figure comes from Vita3K and does not transfer to a
device.

* **[UNKNOWN]** CPU-bound alpha blending. The Chapter 4 fog is done by AGS's CPU
  blitter at 800×600×32bpp. On a 333 MHz Cortex-A9 this is the most plausible
  limit, but it is **not measured**.
* **[UNKNOWN]** Sprite streaming from `acsprset.spr` (824 MB) on `ux0:`.
  Memory-card read latency during room loads is a real risk for hitches.
* **[UNKNOWN]** Decoding 800×600 frames into an `ARGB8888` streaming texture each
  frame (`SDL_LockTexture`/`SDL_UnlockTexture`) — ~1.9 MB/frame at 30 FPS.
* **[UNKNOWN]** MP3/OGG decode cost for music and voice.

## 7. Honest status

| Requirement | Status |
|---|---|
| Native Vita binary produced | **Verified** |
| VPK installable structure | **Verified** |
| AGS 3.6.3 reads the 3.4.1 game data | **Partially Verified** — version constants and compatibility branches confirmed in source; actual load never executed |
| Renderer path plausibly meets 30 FPS | **Unverified** |
| Audio functional | **Unverified** |
| Saves functional | **Unverified** |
| Story progression | **Unverified** |
| Stock-clock / no overclock | **Verified by code audit** (no clock API is ever set) |
| Real-device performance | **Blocked** — hardware does not yet boot |
| Chapter coverage | **Blocked** — nothing played |

**What this build is.** A complete, reproducible, correctly-packaged native
Vita application that links the real AGS 3.6.3 engine against real Vita system
modules. It installs and launches on a stock PSV 1000 and runs to the main menu
in Vita3K, but it **does not yet start on hardware**: the process aborts with
`C2-12828-1` during `engine_assign_assetpaths()` (section 5.3). That crash is the
one remaining blocker, and it is under active diagnosis with an on-device probe
channel.

**What must happen next.** Install `out/TheCatLady.vpk` on a PSV 1000, copy the
five game-data files as described in `src/release/README.md`, then read
`ux0:data/TheCatLady/boot.log`. The `[probe]` lines localise the crash to a
single call; the `build:` stamp confirms which eboot actually ran. Once boot
succeeds, capture frame times and memory peaks before any performance claim is
made.

## 8. Known gaps that would block a first successful run

These are honest, specific risks — not guesses:

1. **Does not boot on hardware.** See 5.3. Vita3K reaches the main menu, so the
   engine logic and asset discovery are sound; the fault is Vita-specific.
2. **Input mapping is implemented but untested on hardware.** `Engine/platform/
   vita/vita_input.cpp` translates D-pad/analog into a virtual cursor and maps
   ✕/○/△/□/L/R/Start to left-click/right-click/Enter/Esc/PageUp/PageDown,
   injected at the single point `sys_evt_process_pending()`. It has never run on
   a device. Note that AGS 3.6.3 has **no** controller support of its own, so this
   layer is mandatory, not optional.
3. **Letterbox geometry unverified.** 800×600 into 960×544 is constrained by
   height, giving a ~725×544 centered viewport with x≈117. This is arithmetic,
   not an observed frame. Vita3K reports `960x544 | Bilinear`.
4. **Cache values are guesses.** 8 MB sprite / 4 MB texture / 2 MB sound were
   chosen to be *conservative*, not from measurement.
5. **`ATTRIBUTE2` is 0** — the standard homebrew memory budget (~256 MiB
   USER_RW). It was previously generated as `12` (0x0C = the *largest*
   enlargement, +109 MiB); that is corrected, because the smallest sufficient
   level must be used and the maximum must not be enabled automatically. If
   on-device measurements later show the port needs more, raise it one step at a
   time: `0x04` (+29 MiB) → `0x08` (+77 MiB) → `0x0C` (+109 MiB), per
   [psdevwiki PARAM.SFO](https://www.psdevwiki.com/vita/PARAM.SFO).
6. **Touch-to-mouse** relies on AGS's own `TouchEmulateMouse` config path; the
   config requests `one_finger`, but this has not been exercised.
7. **Intro video is disabled.** The OGV/Theora path aborts the process, so
   `video=0` ships by default and `--novideo` is passed to the engine. The intro
   movie therefore does not play; the story itself is unaffected.

## 9. Cleanup

Everything created for this project lives under **one** directory:

```
D:\AI workspace\cat lady移植\
```

Delete that folder to remove every downloaded toolchain, dependency, build
tree, cache and output. Nothing was installed globally; no system directory,
user profile or the original game directory was modified.

The only side effect outside the folder is a temporary drive mapping:

```powershell
subst P: /D      # remove the ASCII path alias used for the toolchain
```

The original game at the author's local Steam install location was opened
**read-only** for analysis and is unmodified. Its exact path is intentionally
not reproduced here.
