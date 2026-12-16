# Engineering Decision Record (ADR)

Each decision lists the verified evidence that drove it. Anything not yet
proven on hardware is explicitly marked as an assumption.

---

## ADR-001 — Base engine: AGS **3.6.3** (not 3.4.1)

**Context.** The game data was compiled by AGS 3.4.1.11 (verified from
`game28.dta`'s header string and the exe banner). The prompt suggests 3.4.1 as
the baseline.

**Evidence for 3.6.3:**
1. `deps/ags-3.4.1` has no CMake build at all — only MSVC solutions plus
   per-platform makefiles. Cross-compiling it to Vita means writing a build
   system from scratch.
2. `deps/ags-3.6.3` ships a full `CMakeLists.txt`, a modular
   `AGSPlatformDriver` abstraction, `Engine/platform/{linux,android,ios,bsd,
   emscripten}/`, and vendored `ogg`/`vorbis`/`theora`/`miniz`/`tinyxml2`/
   `freetype`/`mojoAL`.
3. AGS 3.6.3 still **reads and runs version-21 (3.4.1) game data**:
   `Common/ac/game_version.h` starts at `kGameVersion_245 = 21` and
   `Engine/main/game_file.cpp` merely branches on `loaded_game_file_version`
   for behaviour, never rejecting old data outright.
4. 3.6.3 keeps the *legacy* config keys working:
   `Engine/main/config.cpp:359` reads `misc/cachemax` into
   `setup.SpriteCacheSize` for backward compatibility, and then
   `graphics/sprite_cache_size` overrides it. So the game's existing
   `acsetup.cfg` remains meaningful.

**Decision.** Port **AGS 3.6.3.17** (tag `v3.6.3.17`, tarball pinned in
`downloads/`). Keep the on-disk game data untouched; 3.6.3 consumes it directly.

**Trade-off / risk.** Using a newer engine than the game was compiled with can
introduce behavioural drift. Mitigation: the port keeps every
`loaded_game_file_version` compatibility branch intact — no engine source was
modified to "fix" game behaviour. Save-game format compatibility between 3.4.1
and 3.6.3 saves is **not yet tested** and is marked Unverified.

---

## ADR-002 — Rendering path: AGS software renderer → SDL2 `VITA gxm`

**Context.** The prompt suggests investigating SDL2 Vita GLES (`VIDEO_VITA_PVR`)
first, then vitaGL, then sceGxm as a last resort.

**Verified facts:**
1. `VIDEO_VITA_PVR` in SDL2 2.30.11 requires `gpu_es4/psp2_pvr_hint.h`.
   That header **does not exist** in the installed VitaSDK
   (`arm-vita-eabi/include/psp2/` has `deci4p io kernel net np paf` only), so
   CMake reports `VIDEO_VITA_PVR (Wanted: ON): OFF`. Only the `libSceGpuEs4_*`
   and `liblibScePiglet_*` stub libraries are present. PVR/GLES is therefore
   not a zero-effort path.
2. SDL2 2.30.11 ships a **native GXM renderer**: `src/render/vitagxm/`,
   which was compiled into our `libSDL2.a` (confirmed:
   `SDL_render_vita_gxm.c.obj`, `SDL_render_vita_gxm_memory.c.obj`,
   `SDL_render_vita_gxm_tools.c.obj`).
3. That renderer advertises exactly what AGS needs
   (`src/render/vitagxm/SDL_render_vita_gxm.c:107`):
   `SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC |
   SDL_RENDERER_TARGETTEXTURE`.
4. AGS's software renderer (`Engine/gfx/ali3dsw.cpp`) only needs:
   `SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED[|PRESENTVSYNC])`,
   `SDL_CreateTexture(..., SDL_PIXELFORMAT_ARGB8888,
   SDL_TEXTUREACCESS_STREAMING, ...)`, `SDL_LockTexture`/`SDL_UnlockTexture`,
   `SDL_RenderCopyEx`, `SDL_RenderPresent`.

**Decision.** Use AGS's **software renderer** as the drawing path, presented by
SDL2's **VITA gxm** renderer. No GL context, no shaders, no PVR, no vitaGL, no
custom GXM renderer.

**Why this is the simplest correct path.** The game is 800x600 at 32bpp, 2D,
with alpha blending. All blending is done on the CPU by AGS's own blitter; the
GPU only needs to upload one 800x600 ARGB texture and scale it to the display.
That is a small, well-understood workload.

**Known limitation.** CPU-side alpha blending for the Chapter 4 fog is a
*possible* bottleneck on a 333 MHz CPU. This is **Unverified** — it must be
measured on hardware. If it turns out too slow, the documented fallback is to
accelerate AGS's blitter, not to rewrite the engine.

---

## ADR-003 — Allegro: minimal compatibility shim, not full Allegro 4

**Context.** AGS is historically built on Allegro 4. `Common/gfx/allegrobitmap.h`
does `#include <allegro.h> // BITMAP`, and 31 engine files include `allegro.h`.
AGS 3.4.1's own PSP port links a patched Allegro (`PSP/lib/liballeg.a`), which
looks tempting to reuse.

**Verified facts that changed the plan:**
1. Full Allegro 4.4.3 is vendored at `libsrc/allegro` (25 core `.c` files +
   16 colour-depth files + platform drivers). Its `CMakeLists.txt` hard-fails on
   `CMAKE_SYSTEM_NAME=Generic` (which is what the Vita toolchain sets).
2. Crucially, **AGS never uses Allegro's runtime, graphics driver, or input**.
   A precise search over `Common/` and `Engine/` (excluding `libsrc`) found
   *zero* uses of `set_gfx_mode`, `install_keyboard`, `install_mouse`,
   `install_timer`, `screen`, or any Allegro driver symbol. The only real
   Allegro runtime call is a single `allegro_exit()` in `quit.cpp:264`.
3. The actual Allegro API surface AGS touches is ~20 functions, all pure
   software bitmap operations:

   `bitmap_color_depth`, `blit`, `circle`, `clear_to_color`,
   `create_bitmap_ex`, `destroy_bitmap`, `exists`, `getpixel`,
   `line`, `makeacol32`, `makecol`, `rect`, `set_alpha_blender`,
   `set_palette`, `set_trans_blender`, plus fixed-point helpers `fixmul`,
   `fixdiv`, `itofix`, `ftofix`.

   That is the entire dependency. No Allegro subsystem is linked in.

**Decision.** Provide a **small self-contained Allegro-compatible header +
implementation** (a shim) inside the port tree, defining `BITMAP`, `RGB`,
`RGB_MAP`, `COLOR_MAP`, `PALETTE`, `MASK_COLOR_x`, the fixed-point helpers, and
the ~20 functions above, implemented on top of AGS's own `Bitmap` machinery and
SDL2. Do **not** compile the bundled Allegro 4.

**Benefit.** Removes a large, unportable dependency; keeps every AGS call site
source-identical (no engine-wide rewrite); makes the port buildable purely with
VitaSDK + SDL2.

**Risk.** Any Allegro function I missed will fail at link time (loudly, not
silently). The build is the oracle here. This risk is being resolved
empirically while compiling.

---

## ADR-004 — Game data lives outside the VPK

**Verified fact.** The game's assets total **1,430,857,678 bytes ≈ 1.33 GiB**;
`sprset.spr` alone is 824,344,540 bytes and lives at offset 7 of
`TheCatLady.001`. No VPK can ship that.

**Decision.** The VPK contains only `eboot.bin`, `sce_sys/param.sfo` and the
LiveArea assets. The user's own asset files are copied *by the user* to
`ux0:data/TheCatLady/game/`, preserving the library part names the engine
expects (`TheCatLady.ags`, `TheCatLady.001`, `TheCatLady.002`, `audio.vox`,
`speech.vox`, …). The engine's own `FindGameData()` / asset manager performs the
mapping — no custom asset code is written.

---

## ADR-005 — Writable data under `ux0:data/TheCatLady/`

**Verified fact.** A retail Vita treats `app0:` as read-only; `AGSPlatformDriver`
exposes `GetUserSavedgamesDirectory`, `GetUserConfigDirectory`,
`GetAppOutputDirectory` and `IsLocalDirRestricted()` for exactly this.

**Decision.** `acplvita.cpp` returns:
* saves → `ux0:data/TheCatLady/saves`
* config → `ux0:data/TheCatLady/config`
* logs/output → `ux0:data/TheCatLady`
* `IsLocalDirRestricted() = true` (no writes into `app0:`)

All directories are created on first launch by the driver itself.

---

## ADR-006 — No clock manipulation

**Decision.** The port never calls `scePowerSetCpuClockFrequency`,
`scePowerSetGpuClockFrequency`, or any overclock/boost API, and depends on no
kernel plugin. The only power API used is
`scePowerGetCpuClockFrequency` / `...BusClockFrequency` /
`...GpuClockFrequency` for *observability*, plus disabling auto-suspend during
play. Any clock figures reported by the port are observations, not settings.

---

## ADR-007 — 30 FPS pacing: one mechanism only

**Verified fact.** SDL2's VITA gxm renderer reports
`SDL_RENDERER_PRESENTVSYNC`, and AGS asks for it by default.

**Decision.** Use exactly one pacing authority: SDL's presentation
(`SDL_RENDERER_PRESENTVSYNC`). Do **not** additionally call
`sceDisplayWaitVblankStart()` anywhere. On a 60 Hz panel, AGS's own frame
limiter (which divides by the game's configured frame rate) produces a 30 FPS
presentation, giving one presented frame per two vblanks.

**Status.** The "one frame per two vblanks" claim is a design target, **Unverified
on hardware**. Frame-time statistics must be captured on a real PSV 1000 before
claiming a locked 30 FPS.
