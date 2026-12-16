# The Cat Lady — PS Vita 1000 port

A native PS Vita port of **The Cat Lady** (Harvester Games, 2012) built on the
open-source **Adventure Game Studio 3.6.3.17** engine.

This build does **not** contain any of the game's assets. You must supply your
own legally purchased copy of the PC version.

> 中文版说明：本文件有对应中文翻译 `README.zh-CN.md`。

---

## 1. What you need

* A PS Vita 1000 (or 2000) running HENkaku/Enso (any recent CFW).
* Your own legally purchased PC copy of The Cat Lady.
* ~1.4 GB of free space on `ux0:`.

## 2. Install the application

Copy `TheCatLady.vpk` to the Vita and install it with VitaShell, or:

```
# from a PC with the Vita mounted via VitaShell FTP/USB
ux0:  -> TheCatLady.vpk
```

Install it from within VitaShell (select the file, *Install*).

The application installs to `ux0:app/CATLADY01/`.

## 3. Copy the game data (required)

Create this folder structure on the Vita:

```
ux0:data/TheCatLady/game/
```

Copy **these files** from your own PC installation of The Cat Lady into
`ux0:data/TheCatLady/game/`:

| File | Size (approx.) | Why it is needed |
|---|---|---|
| `TheCatLady.ags` *or* `TheCatLady.exe` | 54 MB | Main game library: contains `game28.dta` (all game logic, 165 rooms references, fonts, sprite index) |
| `TheCatLady.001` | 824 MB | Sprite library (`acsprset.spr`) |
| `TheCatLady.002` | 194 MB | Room data (165 × `roomN.crm`) + the intro movie |
| `audio.vox` | 216 MB | Music / sound effects |
| `speech.vox` | 197 MB | Voice acting |

Notes:

* The original PC release stores the main library **appended to the .exe**.
  If you only have `TheCatLady.exe`, rename it to `TheCatLady.ags` (the file
  *contents* are already an AGS multi-file library; the extension is what
  matters for discovery on this port), or keep the `.exe` name — both are
  recognised.
* `TheCatLady.001` and `TheCatLady.002` **must keep their exact names**. The
  engine reads the library part list from the main file's table of contents.
* Do **not** copy the PC `.dll` files, `acsetup.cfg` or `winsetup.exe`. They are
  Windows-only and are not used by the Vita port.

When done, the folder should look like:

```
ux0:data/TheCatLady/
├── game/
│   ├── TheCatLady.ags      (or TheCatLady.exe)
│   ├── TheCatLady.001
│   ├── TheCatLady.002
│   ├── audio.vox
│   └── speech.vox
├── config/                 (created automatically; acsetup.cfg lives here)
└── saves/                  (created automatically; your save games)
```

On first launch the port creates `config/` and `saves/` itself.

## 4. First run

Launch **The Cat Lady** from the LiveArea.

If the game data is missing, the port prints a clear message and waits 15
seconds before exiting, telling you exactly which folder it looked in.

On first launch the port writes its configuration to
`ux0:data/TheCatLady/config/acsetup.cfg`.

### Chinese localization (optional pack)

The game starts in English. To get the Chinese interface and dialogue, copy
`German.tra` and `agsfnt0.ttf` … `agsfnt13.ttf` from the Chinese pack into
`ux0:data/TheCatLady/game/` (overwriting the bundled fonts), then choose
**OPTIONS → LANGUAGE → 德语** in the game's main menu. The choice is remembered
on the next launch. To switch back to English, pick ENGLISH there or change
`translation=German` to `translation=` under `[language]` in
`ux0:data/TheCatLady/config/acsetup.cfg`.

**Source and credits:** the translation and fonts are not this port's work.
They are taken from the PC V0.3 Chinese fan-translation patch by **繁世空城**
(Bilibili / Xiaohongshu / 小黑盒), with V0.3 text polishing by **Hugerock**.
Its `汉化说明.txt` states that the patch is a free personal fan translation:
redistribution is welcome, but commercial use is not. This port only
repackages the patch's `German.tra` and `agsfnt*.ttf` for the Vita without
re-translating or editing the text. The pack contains no game assets of its own;
all credit for the Chinese text and fonts goes to the original authors.

### About the intro movie

**OGV video playback is disabled by default.** The video decode path currently
crashes the process; with it disabled the game boots to its main menu and runs
normally.

To try playback anyway (it may crash), edit the config file and change

```
[misc]
video=0
```

to `video=1`. Change it back to `0` if it crashes.

## 5. Controls

| Vita input | Action |
|---|---|
| Left analog stick | Move the mouse cursor |
| D-Pad | Move the cursor in discrete steps |
| Cross (✕) | Left click / confirm |
| Circle (○) | Right click / cancel |
| Square (□) | `Esc` (skip cutscene / open menu) |
| Triangle (△) | `Enter` / confirm dialog option |
| L / R shoulder | `Page Up` / `Page Down` (skip dialogue text) |
| Start | `Esc` — main menu |
| Select | Toggle on-screen FPS counter |
| Front touch | Absolute cursor positioning |

The exact mapping is implemented in the SDL2 Vita layer; see
`src/ags-vita/Engine/platform/vita/vita_input.cpp` for the code (cursor
speed, dead zone and button bindings are all in that one file).

## 6. Saves

Saves are written to `ux0:data/TheCatLady/saves/`. They are ordinary AGS save
files. Back them up by copying that folder.

## 7. Uninstalling

Delete the application from the LiveArea, then delete `ux0:data/TheCatLady/`.

---

## Legal

This port's engine code is Adventure Game Studio, licensed under the
**Artistic License 2.0** (full text: upstream `License.txt`). The Cat Lady and
all of its assets are © Harvester Games / Michalski. **No game assets are
included or redistributed by this package.** You must own the game to use this
port.

Do not redistribute a build that contains the game's data files.
