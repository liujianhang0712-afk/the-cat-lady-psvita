# The Cat Lady → PS Vita 1000 : Game Data Analysis (verified facts)

All numbers below were produced by parsing the user's legally-owned local copy in
read-only mode. Nothing here was guessed.

## 1. Source path (read-only input)

```
<your local Steam install of The Cat Lady>
```

Total on-disk footprint: **1,430,857,678 bytes ≈ 1.33 GiB**

## 2. Which engine built the game

`game28.dta` begins with:

```
Adventure Creator Game File v21\0\0\0\x08\0\0\03.4.1.11\0\0
```

* Main-game signature: `Adventure Creator Game File v2`
* Data version: **21** (i.e. `kGameVersion_341` family)
* Compiled-with string: **`3.4.1.11`**

Cross-check: `TheCatLady_original.exe` contains the banner
`Adventure Game Studio v%s Interpreter` and the literal `3.4.1.11` twice,
plus PE timestamp 2017-12-23.

**Conclusion: the game is genuinely AGS 3.4.1.11 data.** The v1.7 (2018-01-10)
announcement's "rebuilt with AGS 3.4.1" claim is correct.

> Note: the *installed* launcher `开始游戏.exe` is **AGS 3.6.0.47** because the
> Chinese fan-translation replaced the engine exe. That is a
> community-modified engine, not the game's own baseline.

## 3. Asset container layout (this is the crux of the port)

`TheCatLady_original.exe` is a **multi-file AGS library** appended to a PE
executable:
* head signature `CLIB\x1a` at absolute offset **2,523,136**
* tail signature `CLIB\x01\x02\x03\x04SIGE` at end of file
* MFL version **21** (encrypted TOC)
* declared library parts (in TOC order):
  1. `TheCatLady.ags`  (lib_uid 0 — the EXE itself)
  2. `TheCatLady.001`  (lib_uid 1)
  3. `TheCatLady.002`  (lib_uid 2)

`audio.vox` and `speech.vox` are separate MFL **version 6** containers
(legacy single-lib style), matching what the original engine expects.

### 3.1 Asset inventory (embedded library, 370 assets)

| ext | count | notes |
|---|---|---|
| `.crm`  | 165 | rooms `room1..room165` — room data |
| `.mp3`  |  99 | music / ambient |
| `.wav`  |  56 | sound effects |
| `.ogg`  |  32 | sound / music |
| `.ttf`  |  14 | `agsfnt0..13.ttf` — fonts |
| `.spr`  |   1 | `acsprset.spr` — **824,344,540 bytes** |
| `.dat`  |   1 | `sprindex.dat` — 31,984 bytes sprite index |
| `.dta`  |   1 | `game28.dta` — 3,654,629 bytes (game logic) |
| `.ogv`  |   1 | `s7lo800.ogv` — 9,256,798 bytes (intro movie) |

**There is no AVI and no MPG in this game.** Video is **Theora OGV**
(`s7lo800.ogv`). Audio is WAV + MP3 + OGG. This means:
* the legacy `apeg`/MPG path is irrelevant,
* the engine needs `theora`+`vorbis` (OGV) and MP3 decoding to be complete.

### 3.2 Where the bytes actually live

| component | bytes | lives in |
|---|---|---|
| `acsprset.spr` (sprites) | 824,344,540 | `TheCatLady.001` @ offset 7 |
| 165 × `roomN.crm` | ~194,000,000 | `TheCatLady.002` @ offset 7 |
| `game28.dta` (logic) | 3,654,629 | inside EXE @ 48,925,533 |
| 14 × `agsfntN.ttf` | ~1,527,000 | inside EXE @ ~50,057,026 |
| `sprindex.dat` | 31,984 | inside EXE @ 7,918 |
| `s7lo800.ogv` | 9,256,798 | `TheCatLady.002` |
| `audio.vox` | 215,517,850 | standalone |
| `speech.vox` | 197,239,946 | standalone |

## 4. Consequences for the Vita port

1. **A single VPK cannot hold the game.** 1.33 GiB of assets will not fit in a
   typical Vita memory card install and is far beyond any sane VPK. The engine
   must read assets from a user-provided external directory.
2. The *only* files truly needed at startup are `game28.dta`, `sprindex.dat`
   and `acsprset.spr` (the latter is streamed, not fully resident).
3. `acsprset.spr` at 824 MB cannot be cached in RAM. AGS's sprite cache streams
   from it on demand — that behaviour must be preserved and its cache budget
   tuned for Vita, not for PC.
4. `s7lo800.ogv` needs a Theora decoder; AGS 3.6.3 already bundles
   `theora`+`vorbis` in `Engine/libsrc/`.
5. Room data is loaded per-room from `.002`; that is naturally stream-friendly.
6. The 14 TTF fonts are inside the EXE library. AGS 3.6.3 can render TTF via
   FreeType, which is already vendored in `Common/libsrc/freetype-2.1.3`.

## 5. Reproduce this analysis

```powershell
cd src
python clib_toc.py "<your local TheCatLady_original.exe>" --limit 40
```

`src/clib_toc.py` re-implements `MFLUtil::ReadSigsAndVersion`,
`MFLUtil::ReadMultiFileLib`, `ReadV21` and the pseudo-rand decryption from
`deps/ags-3.6.3/Common/data/multifilelib.cpp` exactly.
