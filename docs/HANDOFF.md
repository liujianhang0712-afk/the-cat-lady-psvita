# 交接状态 — 2026-11-22（下午更新）

> 上午在模拟器跑通主菜单；下午收到**真机崩溃报告**（C2-12828-1）。以下是真机诊断的进展。

---

## 一、真机崩溃诊断（进行中）

### 用户提供的真机 boot.log（第二版，带引擎日志）——**决定性证据**

```
================================================================
 The Cat Lady - PS Vita port
 engine: AGS 3.6.3.17
================================================================
sceSysmoduleLoadModule(APPUTIL) = 0x00000000
directories ensured
game data present
using absolute game-data paths (no chdir)
free memory before engine: user=119537664 KiB cdram=117440512 KiB phycont=27262976 KiB
clocks: arm=333 bus=222 gpu=0 MHz
video playback DISABLED (--novideo)
handing over to ags_entry_point (argc=2)
Adventure Game Studio v3.6 Interpreter
Copyright (c) 1999-2011 Chris Jones and 2011-2026 others
Engine version 3.6.3.17, 32-bit LE

[boot] engine_init_backend: PreBackendInit
Initializing backend libs
[boot] engine_init_backend: calling sys_main_init (SDL)
SDL Version: 2.30.11
[boot] engine_init_backend: sys_main_init OK
[boot] engine_init_backend: calling install_allegro
[boot] engine_init_backend: install_allegro OK
[boot] engine_init_backend: complete
Initializing game data
Opened game data file: game28.dta
Game data version: 49
Compiled with: 3.4.1.11
Startup directory: 
Data directory: ux0:data/TheCatLady/game/
Setting up game configuration
Voice pack found: speech.vox
audio.vox found and initialized.
```

**崩溃点：`audio.vox found and initialized.` 之后。**

### 崩溃位置的精确定位（第四版日志，最新）

用户第四次提供的 boot.log（46 行）末尾：

```
[boot] init: engine_assign_assetpaths
[boot] assetpaths: AddLibrary(GamePak) 'ux0:data/TheCatLady/game/TheCatLady.ags'
[boot] assetpaths: AddLibrary(GamePak) OK, libs=3
[boot] assetpaths: AddLibrary(DataDir) 'ux0:data/TheCatLady/game/'
[boot] assetpaths: AddLibrary(DataDir) OK, libs=4
[boot] assetpaths: AddLibrary(AudioPak) 'ux0:data/TheCatLady/game/audio.vox'
[boot] assetpaths: AddLibrary(AudioPak) OK, libs=4
[boot] assetpaths: AddLibrary(SpeechPak) 'ux0:data/TheCatLady/game/speech.vox'
[boot] assetpaths: AddLibrary(SpeechPak) OK, libs=4
[boot] assetpaths: all libraries registered      ← 最后一行
```

**`engine_assign_assetpaths()` 完整执行完了！** 所有 4 次 `AddLibrary` 都成功。

对比模拟器日志（同一位置）：

| 行 | 模拟器 | 真机 |
|---|---|---|
| `all libraries registered` | ✅ | ✅ |
| `[boot] init: engine_init_fonts` | ✅ | ❌ **缺** |

崩溃发生在 `engine_assign_assetpaths()` **返回之后**、打印下一个标记**之前**。

这中间只有两行代码：

```cpp
engine_assign_assetpaths();
set_our_eip(-194);                       // 只是 our_eip = -194
platform->WriteStdOut("[boot] init: engine_init_fonts");
```

### 第五版（当前 VPK）加的区分手段

为了区分「`WriteStdOut` 本身崩」还是「前一个函数返回时崩」，
在 `WriteStdOut` **之前**插入了一个**完全绕过 AGS 日志系统**的裸标记：

```cpp
static const char kRawMarker[] = "[boot] RAW: about to call engine_init_fonts\n";
SceUID fd = sceIoOpen("ux0:data/TheCatLady/boot.log",
    SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0777);
sceIoWrite(fd, kRawMarker, sizeof(kRawMarker) - 1);
sceIoClose(fd);
platform->WriteStdOut("[boot] init: engine_init_fonts");
```

它不经过 `vsnprintf`、`String`、`IOutputHandler`，只有 `sceIoWrite`。

**判读方式**：

| boot.log 末尾 | 结论 | 下一步 |
|---|---|---|
| 有 `RAW:`，无 `init: engine_init_fonts` | `platform->WriteStdOut()` 崩溃 | 简化 WriteStdOut（去掉 vsnprintf） |
| 两者都无 | `engine_assign_assetpaths()` 返回时崩溃 | 栈溢出或析构问题 |
| 两者都有 | 崩溃在 `engine_init_fonts()` 内部 | 检查 TTF 渲染器 |

### 已排除的假设

- ❌ **不是内存总量不足**：真机 USER_RW 空闲 114 MB，所有库 TOC 约 1–2 MB。
- ❌ **不是 MFL 解析吃掉整个文件**：流式读取。
- ❌ **不是 `AddLibrary` 失败**：4 次调用全部 OK（第四版日志证明）。
- ❌ **不是栈探测能解决的问题**：我试过读 `_stack` 符号，但它的值 `0x00080000`
  是链接脚本里的**段地址偏移**，不是运行时栈顶；实际 `sp=0x80045367` 在完全
  不同的地址空间。这个方法作废，已移除。

### 仍需验证的怀疑点

1. **`platform->WriteStdOut()` 自身崩溃**：它用 1024 字节栈缓冲 + `vsnprintf`，
   而 `vita_boot_log_line()` 又用 512 字节缓冲。嵌套调用共 1.5 KB 栈。
2. **栈溢出**：Vita 主线程栈 512 KiB（链接脚本 `.stack 0x80000`）。
   `engine_assign_assetpaths` 用了 `std::upper_bound` + `unordered_map` 深调用链，
   返回时可能已损坏返回地址。
3. **`std::bad_alloc` 未捕获**：C++ 异常在 Vita 上直接 abort。

```
engine_locate_audio_pak()    ← 真机日志停在这里的最后一行
engine_assign_assetpaths()   ← ★ 崩溃发生在这里
engine_init_fonts()
engine_init_keyboard()
engine_init_mouse()
engine_init_audio()
```

`engine_assign_assetpaths()` 做的事情：

```cpp
AssetMgr->AddLibrary(ResPaths.GamePak.Path, ",audio");   // 主库 370 个资产
...
AssetMgr->AddLibrary(ResPaths.DataDir, ",audio,voice");
AssetMgr->AddLibrary(ResPaths.AudioPak.Path, "audio");   // audio.vox
AssetMgr->AddLibrary(ResPaths.SpeechPak.Path, "voice");  // speech.vox
```

这是**真机上内存压力最大的一步**：
- 主库要解析 370 个资产的 TOC
- `.001` 是 824 MB 精灵库
- `audio.vox` 216 MB / `speech.vox` 197 MB，各有 4975 / 47 个资产
- 每个库都要建 `Lookup` 表（std::map）

**结论：真机很可能是内存耗尽（OOM）或 TOC 解析时的堆分配失败。**

而模拟器 Vita3K 报告的可用内存是 `134217728 KiB`（128 GB，假的 HLE 值），
所以从不复现。

### 已确认成功的前置步骤

- ✅ `sceSysmoduleLoadModule(APPUTIL)` = 0
- ✅ `sys_main_init`（SDL 2.30.11 初始化）
- ✅ `install_allegro`
- ✅ 游戏数据定位（`game28.dta`、version 49、3.4.1.11）
- ✅ `speech.vox` / `audio.vox` 找到并初始化
- ❌ **`engine_assign_assetpaths()` → 崩溃**

### 从日志读出的真机硬件事实

| 项目 | 值 | 说明 |
|---|---|---|
| CPU 时钟 | **333 MHz** | 标准非超频状态 ✅ |
| 总线 | 222 MHz | 正常 |
| **GPU 时钟** | **0 MHz** | ⚠️ 空闲/未就绪 |
| USER_RW 空闲 | **119,537,664 字节 = 114 MB** | 单位是**字节**不是 KiB |
| CDRAM 空闲 | 117,440,512 = 112 MB | 正常 |
| PHYCONT 空闲 | 27,262,976 = 26 MB | 偏紧 |

> 注意：我在日志里写的单位标注（KiB）是错的，实际是字节。已在下一版修正。

### 已排除的可能

- ✅ `sceSysmoduleLoadModule(APPUTIL)` 返回 0（成功）
- ✅ 游戏数据能被找到
- ✅ 目录创建成功
- ✅ 这不是内存不足（114 MB 可用，我们只要 8+4+2 MB 缓存）

### 真机 vs 模拟器的关键差异

| 阶段 | 模拟器 (Vita3K) | 真机 |
|---|---|---|
| `ags_entry_point` 之前 | 通过 | **通过** |
| `engine_init_backend` | 通过 | **未知（崩在这里或之后）** |
| SDL/GXM 初始化 | 通过 | 未知 |
| 到主菜单 | ✅ 42 FPS | ❌ 崩溃 |

**结论：真机崩在 `ags_entry_point` 内部的某个 SDL/GXM 相关步骤。**

---

## 二、今天做的修复（针对真机）

### 修复 1 — `SDL_CreateRenderer` 空指针未检查（高度可疑）

**位置**：`Engine/gfx/ali3dsw.cpp`

原始代码：

```cpp
_renderer = SDL_CreateRenderer(window, -1, rendererFlags);
SDL_RendererInfo rinfo{};
if (SDL_GetRendererInfo(_renderer, &rinfo) == 0) { ... }   // NULL 传入
...
SDL_RenderSetLogicalSize(_renderer, ...);                   // NULL 传入
```

`SDL_CreateRenderer` 在 Vita 上会驱动**整个 GXM 初始化**（`sceGxmInitialize`、context、render target、shader patcher、ring buffers）。任何一步失败就返回 `NULL`，而原代码**从不检查**，下一个调用直接空指针崩溃 → `C2-12828-1`。

Vita3K 的 HLE 让这些分配总是成功，所以模拟器**从不复现**。

**已修复**：加了 `_renderer == nullptr` 检查 + 日志，失败时清理窗口并返回 false。

### 修复 2 — `SDL_CreateTexture` 空指针未检查

`_screenTex = SDL_CreateTexture(...)` 同样没检查。失败后第一个 `SDL_LockTexture(nullptr)` 就崩。

**已修复**：加检查 + 日志。

### 修复 3 — `SDL_RenderSetLogicalSize` / `BlitToTexture` 空指针保护

两处 `SDL_RenderSetLogicalSize(_renderer, ...)` 和 `BlitToTexture()` 都加了 `_renderer` / `_screenTex` 判空。

### 修复 4 — 缓存下调（真机内存更保守）

| 项目 | 旧值 | 新值 |
|---|---|---|
| sprite_cache_size | 32 MB | **8 MB** |
| texture_cache_size | 16 MB | **4 MB** |
| sound cache_size | 4 MB | **2 MB** |

### 修复 5 — 真机日志通道（**最重要**）

之前真机是**完全静默崩溃**，什么都看不到。现在有两条通道：

1. **`ux0:data/TheCatLady/boot.log`** — 手写的启动阶段标记，每行立即落盘
2. **`ux0:data/TheCatLady/ags.log`** — AGS 引擎自己的完整日志（配置 `misc/log=1` 启用）

`platform->WriteStdOut()` / `WriteStdErr()` 现在也写入 boot.log，所以引擎内部进度可见。

**踩过的坑**：最初用「保持文件句柄打开 + 连续写」的方式，进程被 kill 时数据全丢（boot.log 是 0 字节）。改成**每行 open/append/close** 才可靠。

### 修复 6 — `sceAppUtilInit` 返回值检查

之前完全忽略返回值。现在记录到日志。

---

## 三、当前版本能提供什么

新版 VPK 在真机上运行后，`boot.log` 会包含完整阶段：

```
[boot] engine_init_backend: PreBackendInit
Initializing backend libs
[boot] engine_init_backend: calling sys_main_init (SDL)
SDL Version: 2.30.11
[boot] engine_init_backend: sys_main_init OK
[boot] engine_init_backend: calling install_allegro
[boot] engine_init_backend: install_allegro OK
[boot] engine_init_backend: complete
Initializing game data
...
[boot] SDL_CreateRenderer OK
Created SDL Renderer: VITA gxm
[boot] SDL_CreateTexture OK (800x600)
...
```

**崩溃点会直接显示在最后一行。** 这是下一步定位的关键。

---

## 四、下一步

1. **用户在真机上装新版 VPK**（SHA256 `AA303E25D91EE04260228582C679D3992E1353656E85DDD76224578049E91CD9`，`out\TheCatLady.vpk`，3,430,278 B）
2. 启动
3. **如果没崩溃** → 进入主菜单，可以开始验证输入/音频/存读档
4. **如果仍崩溃** → 把 `ux0:data/TheCatLady/boot.log` 和最新的 `psp2core-*.psp2dmp` 拷出来

### 本轮定位结果：`String::FormatV` 缓冲区溢出

真机日志最后一条是 `[probe] loop: CreateFromScript returned`（i=1），
下一条 `loop: Debug::Printf done` 没出现。**崩溃在 `Debug::Printf` 里。**

代码顺序：

```cpp
moduleInst[i] = ccInstance::CreateFromScript(scriptModules[i]);
vita_probe("loop: CreateFromScript returned");        // ← 最后一条
if (!moduleInst[i]) ...
Debug::Printf("Created script module (%zu) '%s'", ...);  // ← 崩在这里
vita_probe("loop: Debug::Printf done");                // ← 从未出现
```

**根因**（`Common/util/string.cpp`）：

```cpp
size_t length = vsnprintf(nullptr, 0u, fcstr, argptr);  // 探测长度
ReserveAndShift(false, Math::Surplus(length, _len));    // 按探测值分配
vsprintf(_cstr, fcstr, argptr_cpy);                     // ← 无界写入
```

`vsprintf` **没有长度上限**。这依赖 `vsnprintf` 探测值与 `vsprintf` 实际写入长度完全一致。
newlib 的这两个函数对同一格式串不保证一致，一旦实际写入更长就是**堆溢出**。

这也解释了为什么模拟器不崩：Vita3K 用宿主机的 libc，行为与 newlib 不同。

**修复**：Vita 上改用有界 `vsnprintf(_cstr, length + 1, ...)`。
`ReserveAndShift` → `Create` 分配的是 `max_length + 1` 字节，所以 `length + 1` 正好是合法上界。
即使探测长度偏小，最坏结果是截断，**不会越界**。

已确认编译进产物：`String::FormatV` 和 `AppendFmtv` 反汇编中都是两次 `vsnprintf`，
整个 ELF **已无任何 `vsprintf` 调用**。

### 上一轮的关键数据

`numScriptModules=10`，`scriptModules.size=10`，`moduleInst.size=10` —— 三者一致，
**排除数组越界**。模块 [0]、[1] 完整创建成功，崩在第 3 次迭代的 `Debug::Printf`。

### 已排除

- **栈溢出** —— 真机栈 1,025,056 B，全程只消耗 88 KB
- **内存不足** —— 资源库表约 1–2 MB，启动前 USER_RW 剩 114 MB
- **`MAX_PRIMARY_INSTANCES` 耗尽** —— 上限 1024，只用了 3 个
- **脚本模块数组越界** —— 三个 size 都是 10
- **`room27.crm` 缺失** —— 目录库正常回退，实际 `FOUND`

### 已确认的独立问题（启动崩溃修好后要处理）

**音频初始化失败**（真机与模拟器相同）：

```
Failed to initialize audio system: Enable multithreading to use std::thread: Not owner
Audio is disabled
```

AGS 音频核心用 `std::thread`，Vita 的 newlib/pthread-embedded 默认不支持。
**与启动崩溃无关**，但不修就没声音。

**核心 dump 分析**：见 `docs/CRASH-DEBUGGING.md`。gdb 已修好可用，
但 dump 不含代码段和通用寄存器，只能做栈回溯，精度有限。

---

## 五、待验证的可疑点

### GPU 时钟 0 MHz

真机日志显示 `gpu=0 MHz`。可能是省电降频（正常），也可能 GXM 尚未初始化。
模拟器上 `SDL_CreateRenderer` 成功（`VITA gxm`），但真机还没走到那一步。

---

## 六、代码状态

### 今天修改的文件

| 文件 | 改动 |
|---|---|
| `Engine/gfx/ali3dsw.cpp` | SDL_CreateRenderer/CreateTexture 空指针检查 + 日志 |
| `Engine/main/engine.cpp` | `engine_init_backend` 各阶段日志 |
| `Engine/main/main_vita.cpp` | 日志改文件输出、缓存下调、`misc/log=1`、内存诊断 |
| `Engine/platform/vita/acplvita.cpp` | `WriteStdOut/Err` 写文件、`sceAppUtilInit` 检查 |

### 构建 & 打包

```powershell
$env:VITASDK="P:\tools\vitasdk\vitasdk"
$env:PATH="$env:VITASDK\bin;P:\tools\cmake\cmake-3.31.6-windows-x86_64\bin;P:\tools\ninja;$env:PATH"
$env:TMP="P:\.cache\tmp"; $env:TEMP="P:\.cache\tmp"

cmake --build "P:\build\ags-vita" --parallel 8

Push-Location "P:\build\pkg"
& "$env:VITASDK\bin\vita-elf-create.exe" "P:\build\ags-vita\ags" ags.velf
& "$env:VITASDK\bin\vita-make-fself.exe" -c ags.velf eboot.bin
Pop-Location

python P:\src\make_livearea.py P:\build\pkg\sce_sys
# 然后 vita-pack-vpk（见 build-vita.ps1）
python P:\src\validate_vpk.py P:\out\TheCatLady.vpk
```

### 模拟器验证命令

```powershell
python P:\src\deploy_vpk.py P:\out\TheCatLady.vpk CATLADY01
$dst = "D:\AI workspace\cat lady移植\tools\Vita3K"
Push-Location $dst
Start-Process -FilePath "$dst\Vita3K.exe" -ArgumentList @('-z','-r','CATLADY01') -NoNewWindow -Wait
Pop-Location
Get-Content "$env:APPDATA\Vita3K\Vita3K\ux0\data\TheCatLady\boot.log"
```

---

## 七、诚实状态

| 项目 | 状态 |
|---|---|
| 模拟器跑到主菜单 | ✅ 已验证（42 FPS） |
| **真机启动** | ❌ **崩溃 C2-12828-1** |
| 真机崩溃根因 | ⚠️ 已定位到 `ags_entry_point` 内部，**具体行待新版日志确认** |
| 空指针修复是否有效 | ⚠️ 未验证（需要真机测试） |
| 音频 | ⚠️ 模拟器无固件不可用；真机未验证 |
| 输入 | ⚠️ 未验证 |

**不要声称已修好**——这一版的空指针检查是**基于代码审查的合理修复**，但没有真机证据证明它就是崩溃原因。

---

## 历史

- **2026-11-21**：模拟器首次跑通引擎，修复 4 个 bug，卡在 room27
- **2026-11-22 上午**：发现 room27 其实正常，真正问题是 OGV 视频解码崩溃；用 `--novideo` 绕过，模拟器到主菜单 42 FPS
- **2026-11-22 下午**：真机报告 C2-12828-1；加了完整日志通道 + 空指针保护 + 缓存下调，等待真机复测
