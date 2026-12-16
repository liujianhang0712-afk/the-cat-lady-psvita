# The Cat Lady — PS Vita Port

**English** | [中文](README.zh-CN.md)

[![License: Artistic 2.0](https://img.shields.io/badge/license-Artistic%202.0-blue.svg)](License.txt)

A native PS Vita port of **The Cat Lady** (Harvester Games, 2012), built on the
open-source **Adventure Game Studio 3.6.3.17** engine with SDL2 (Vita GXM rendering).

> **This repository contains no game assets (graphics, audio, story data, etc.).**
> You must supply the game data from your own legally purchased PC copy to run this port.
> The Cat Lady and its assets are copyright Harvester Games / Michalski.

Installation guide (English/Chinese): [src/release/README.md](src/release/README.md) ·
[src/release/README.zh-CN.md](src/release/README.zh-CN.md)

## Status and test coverage

> **Note: only the opening scenes of the game have been tested — the game has not been played through to the end.**
> Later chapters, saving/loading, long-session stability and video playback are not fully verified;
> you may encounter blockers, crashes, or graphics/audio issues.
> This version has only been tested on a single PS Vita 1000; PS Vita 2000 and PS TV are untested.
> **Chinese localization is supported since v0.2** — install the optional
> Chinese pack from the v0.2 release and pick **德语** under
> **OPTIONS → LANGUAGE**. The game still starts in English unless you switch.
> Please report problems via Issues (include the scene, steps to reproduce, and what you observed).

## Chinese localization (v0.2)

The v0.2 release adds a Chinese fan-translation pack (PC V0.3 translation,
`German.tra` + 14 `agsfnt*.ttf` fonts) and engine-side support for switching
languages and remembering the choice.

1. Extract `TheCatLady-ChinesePack.zip` and copy `German.tra` and
   `agsfnt0.ttf` … `agsfnt13.ttf` into `ux0:data/TheCatLady/game/`
   (overwrite the existing fonts if present).
2. Start the game and go to **OPTIONS → LANGUAGE → 德语**.
3. The choice is remembered; the next launch starts in Chinese. To switch back,
   pick **ENGLISH** there or set `translation=` under `[language]` in
   `ux0:data/TheCatLady/config/acsetup.cfg`.

### Credits and source of the Chinese pack

**The translation and the CJK fonts are not the work of this port's author.**
They come from the PC V0.3 Chinese fan-translation patch by **繁世空城** (same
name on Bilibili, Xiaohongshu and 小黑盒), with V0.3 text polishing by
**Hugerock**. Details are in that patch's `汉化说明.txt`: it is a personal fan
translation shared for free — redistribution is welcome, but it must not be
used for commercial purposes.

This port only repackages the patch's `German.tra` and `agsfnt0.ttf` …
`agsfnt13.ttf` for the Vita; the text was not re-translated or edited.
The pack contains no game assets of its own. All credit for the Chinese text
and fonts belongs to the original authors. See
[src/release/README.md](src/release/README.md) for the full install guide.

## Repository layout

| Path | Contents |
|---|---|
| `src/ags-vita/` | Modified AGS 3.6.3.17 engine source (including the Vita backend) |
| `src/build-vita.ps1` | One-shot build script: configure → build → eboot → LiveArea → VPK |
| `src/*.py` | Helper scripts for LiveArea generation, VPK validation, game-data analysis, etc. |
| `src/vita-acsetup.cfg` | Vita engine configuration template |
| `deps/sdl2-vita-install/` | Prebuilt SDL2 / SDL_sound for Vita (build dependency) |
| `docs/` | Port report, decision records, handoff and debugging notes |

## Building

Requirements: Windows + VitaSDK + CMake 3.31.6 + Ninja + Python (with Pillow).
Tool versions and sources are listed in [docs/PORT-REPORT.md](docs/PORT-REPORT.md).

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File "src\build-vita.ps1"
```

The script produces `out/TheCatLady.vpk`. **That VPK contains no game data**;
before running it, copy the five game-data files to `ux0:data/TheCatLady/game/`
on the Vita as described in the installation guide.

## License

The engine source is based on Adventure Game Studio and is licensed under the
**Artistic License 2.0**; see [License.txt](License.txt) and [Copyright.txt](Copyright.txt).
The Cat Lady itself and its assets are not part of this repository and remain the
property of their respective rights holders.
