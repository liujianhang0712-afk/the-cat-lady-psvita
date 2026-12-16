# 交接文档 — The Cat Lady PS Vita 移植

写给接手的人（Gemini）。目标是把 2012 年的 AGS 冒险游戏《The Cat Lady》移植成能在
**未破解超频的原装 PS Vita 1000** 上运行的原生 `.vpk`。

**当前状态一句话：已能启动并进入主菜单，但帧率约 2–8 FPS（目标 30 FPS），按键不可用。**

---

## 一、最重要的事：先读这一节

### 1.1 不要相信 Vita3K 的性能数据

这是本次移植最大的坑。同一份 eboot：

| 环境 | 每帧渲染耗时 |
|---|---|
| Vita3K（模拟器） | 12 ms |
| 真机 PS Vita 1000 | **151 ms** |

**差 12.6 倍。** 我在前 7 轮优化里全部基于模拟器数据做判断，全部无效。任何性能结论
必须来自真机。

### 1.2 不要用 boot.log 的探针行数推断"流畅度"

前 6 轮我用「探针推进到哪一行」来定位崩溃，这在**启动崩溃阶段**有效，但**完全不适用
于性能问题**。性能必须在真机上测整帧周期。

### 1.3 真机时钟 vs 文件时间

Vita 设备时钟停在 **2015 年**。`boot.log` / `psp2core-*.psp2dmp` 的文件时间是假的，
判断"是不是这次运行产生的"要用修改时间互相对比（通常相差 1–2 秒）。

### 1.4 每次构建必须确认版本

`boot.log` 开头有：
```
 build: <__DATE__> <__TIME__>     ← 只在该文件重编时变，不可靠
 stamp: 2026-11-25 14:48:57        ← 权威，每次构建都变
```
**只看 `stamp:`。** 我曾经因为 `build:` 戳没更新，误判"修复已上线但无效"，实际跑的是
旧包。

---

## 二、工程环境

### 2.1 路径

```
D:\AI workspace\cat lady移植\          ← 工程根（含中文，工具链无法处理）
P:\                                    ← subst 映射到上面，所有构建都走这个
```
重启后映射会丢失，**必须重建**：
```powershell
cmd /c subst P: "D:\AI workspace\cat lady移植"
```

### 2.2 目录

| 路径 | 内容 |
|---|---|
| `src\ags-vita\` | AGS 3.6.3.17 引擎源码（上游 + 我们的 Vita 后端） |
| `src\ags-vita\Engine\platform\vita\` | **Vita 平台层（我们新增的）** |
| `src\build-vita.ps1` | 完整构建脚本（配置→编译→eboot→LiveArea→打包→校验） |
| `src\*.py` | 辅助脚本（见 2.4） |
| `tools\vitasdk\` | VitaSDK 工具链 |
| `deps\sdl2-vita-install\` | 交叉编译的 SDL2（带 gxm 渲染器） |
| `build\ags-vita\` | CMake 构建目录 |
| `build\pkg\` | eboot.bin / ags.velf / sce_sys |
| `out\TheCatLady.vpk` | **交付物** |
| `assets\vita-game\` | 游戏数据工作副本（1.38 GB） |
| `docs\` | 本文档 + PORT-REPORT.md + decisions.md |

### 2.3 构建

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File "P:\src\build-vita.ps1"
```
一次跑完，失败会 `throw`。首次全量约 10–15 分钟（LTO）。

**每次构建后必须做**：`vita-elf-create` 重新生成 `ags.velf`，再 `vita-make-fself` 生成
`eboot.bin`。脚本已自动处理；手动编译时**务必不要漏掉**，否则打包的是旧 eboot（踩过一次）。

### 2.4 辅助脚本

| 脚本 | 用途 |
|---|---|
| `validate_vpk.py` | 打包前校验：zip 完整性、SCE 魔数、PSF 字段、LiveArea PNG 格式。**构建脚本会自动调用，失败即中止** |
| `deploy_vpk.py <vpk> <title_id>` | 解包到 Vita3K 的 `ux0/app/CATLADY01`（Vita3K 自带安装器需要 GUI） |
| `make_livearea.py` | 生成 LiveArea 图片，**必须 8-bit indexed PNG**（见 5.3） |
| `analyse_dump.py <dump> [elf]` | 解析 `psp2core-*.psp2dmp` 崩溃转储 |
| `parse_psp2dmp.py` | 同上（早期版本，功能被 analyse_dump 覆盖） |
| `prepare-game-data.ps1` | 从 Steam 目录复制 5 个必要文件 |

### 2.5 Python

构建需要一个安装了 Pillow 的 Python。可通过环境变量 `VITA_PYTHON` 指定解释器路径，
否则 `build-vita.ps1` 会依次尝试 PATH 上的 `py` 和 `python`。

---

## 三、游戏数据（法律约束）

**原始 Steam 游戏目录（你本机安装 The Cat Lady 的位置）应保持只读，绝对不要修改。**
**游戏资源不随 VPK 分发**，用户必须自己提供。

需要的 5 个文件（复制到 `assets\vita-game\`）：

| 文件 | 大小 | 说明 |
|---|---|---|
| `TheCatLady_original.exe` | 53,988,582 B | **真正的游戏数据**（多文件 CLIB 库追加在 exe 后）。复制后重命名为 `TheCatLady.ags` |
| `TheCatLady.001` | 824,344,547 B | 精灵库分卷 1 |
| `TheCatLady.002` | 193,988,480 B | 精灵库分卷 2 |
| `audio.vox` | 215,517,850 B | 音频包 |
| `speech.vox` | 197,239,946 B | 语音包 |

**注意陷阱**：`TheCatLady.exe`（3,166,720 B）和 `开始游戏.exe` 都是**汉化组的启动器**，
不含游戏数据（前者里的 "Adventure Creator Game File v2" 只是错误提示字符串）。
必须用 `TheCatLady_original.exe`。

真机上放到 `ux0:data/TheCatLady/game/`。

**已验证的游戏事实**：
- `game28.dta` 头部 = `Adventure Creator Game File v21`，编译引擎版本 **3.4.1.11**
- 资源总量 1,430,857,678 B ≈ 1.33 GiB
- 370 个资源条目：165 个 `roomN.crm`、99 个 `.mp3`、56 个 `.wav`、32 个 `.ogg`、
  14 个 `agsfntN.ttf`、`acsprset.spr`（824 MB）、`sprindex.dat`、`s7lo800.ogv`（9.2 MB）
- **无 AVI/MPG**

---

## 四、已完成且有效的工作

### 4.1 移植架构（这是可复用的基础）

选了 **AGS 3.6.3.17**（不是 3.4.1，后者没有 CMake、没有可移植平台抽象）。

新增 `Engine/platform/vita/` 平台层，实现 `AGSPlatformDriver` 抽象：

| 文件 | 职责 |
|---|---|
| `acplvita.cpp` | 平台驱动：文件路径（`ux0:`）、`sceIoGetstat` 替代 `stat`、日志、时钟、Delay |
| `vita_input.cpp` | **手柄→鼠标/键盘映射**（AGS 无原生手柄支持，这层是必需的） |
| `vita_probe.h` | 裸 `sceIoWrite` 探针，绕开 AGS `String`/`vsnprintf`，带栈余量 |
| `main_vita.cpp` | 入口点：写默认 `acsetup.cfg`、提频、参数处理、日志 |
| `CMakeLists.txt` 的 VITA 分支 | 工具链、Vita 专用编译选项 |

渲染：AGS 软件渲染器（`ali3dsw.cpp`）→ SDL2 原生 **`VITA gxm`** 渲染器
（`SDL_RENDERER_ACCELERATED | TARGETTEXTURE`）。GPU 只做最后的缩放呈现。

**PVR/GLES 路径不可用**：`gpu_es4/psp2_pvr_hint.h` 在 VitaSDK 里不存在，
`SDL_VIDEO_VITA_PVR` 是 `#undef`。想走硬件渲染必须自己接 VitaGL/PVR。

### 4.2 已修复的启动崩溃（全部经真机验证）

这一路修了 **7 个真实 bug**，从「装不上」到「进主菜单」：

| # | 问题 | 根因 | 修法 |
|---|---|---|---|
| 1 | 安装报 `0x8010113D` | LiveArea PNG 是 RGBA（colour type 6） | 改 8-bit indexed（type 3），并补上缺失的 `bg0.png` |
| 2 | 启动即崩 | `config_defaults()` 非 Windows 默认 `driver="OGL"`，Vita 没有 | Vita 分支改 `"Software"` |
| 3 | 路径错误 | `ux0:` 被当相对路径 → `app0:/ux0:data/...` | 扩展 `PATH_DEVICE_SEPARATOR` / `IsRelativePath` / `MakeAbsolutePath` |
| 4 | 找不到游戏数据 | `GetGameDataFile()` 返回目录而非主库路径 | 返回 `ux0:data/TheCatLady/game/TheCatLady.ags` |
| 5 | 崩在 `engine_assign_assetpaths` | 一段 `Debug::Printf` dump 循环在 Vita 上被日志过滤（`kDbgMsg_Default`=6 > 过滤器 5），零输出却分配 String | Vita 上整段跳过。**崩溃点立刻前移六个阶段** |
| 6 | 崩在 `create_game_scripts` | 同上，另外三条 `Debug::Printf` | 同样跳过 |
| 7 | OGV 视频杀进程 | Theora 解码走 newlib `_exit` 路径 | `--novideo` + `acsetup.cfg` 里 `video=0` |

另外修了 `ccInstance::CreateGlobalVars()` 里一处**无边界检查的越界读**
（`globaldata[ScAddress]`，`ScAddress` 直接来自脚本文件）。实测数据：
模块 7 的 `globaldata` 只有 0 字节却要处理 73 个 fixup。加了边界检查并记录。

### 4.3 有效但未解决问题的性能改动

| 改动 | 效果 | 证据 |
|---|---|---|
| CPU 333→444 MHz，BUS→222，GPU→166 | **真实有效**，真机确认 `clocks after: arm=444` | boot.log |
| `std::this_thread::sleep_for` → `sceKernelDelayThread` | 睡眠超时从 200+ ms 降到 13 ms | `[frame]` 探针 |
| 强制关闭 vsync | 游戏脚本会调 `System.VSync=true` 覆盖配置，已拦截 | ags.log `SetVsync: switched to 1` |
| 编译选项 `-funroll-loops -mfpu=neon -ftree-vectorize` 等 | 生成 53,229 条 NEON 指令 | objdump |
| `BlitToTexture` 用行 `memcpy` 替代 Allegro `blit` | texcopy 降到 0 ms | `[perf]` |
| `String::FormatV` 避免 `vsnprintf(NULL,0,...)`（newlib 不安全） | 修掉一处潜在崩溃 | 见 5.2 |

**这些加起来只把真机 151ms 的主瓶颈部分解决了很小一块。** 见第五节。

---

## 五、当前阻塞问题（接手重点）

### 5.1 【主要】帧率 2–8 FPS，瓶颈已定量确认

真机 `[perf]` 探针（每 5 秒一条）：

```
[perf] 43 fr: bb=95  spr=95   alpha 7x(5 big)/2367px/95ms
[perf] 18 fr: bb=151 spr=151  alpha 7x(5 big)/2367px/151ms
```

- `bb` = `RenderToBackBuffer()` = `spr` = **全部时间都在精灵合成**
- `clear` / `stretch` / `texcopy` / `present` 全部 ≈ 0
- `alpha 7x(5 big)/2367px` = 每帧 **7 次 alpha 混合，其中 5 次是 ≥75% 屏幕大小，
  合计 236 万像素**（约 5 个全屏）

**定量结论**：
```
真机：2,367,000 px ÷ 151ms × 444MHz ≈ 28.3 周期/像素
模拟器：2,367,000 px ÷ 12ms × 444MHz ≈ 2.25 周期/像素
```
同样的工作量，**真机每像素慢 12.6 倍**。

**用 `[blits]` 探针看到的逐层 alpha 分布**（这是最关键的现场数据）：
```
573x644 [op81% z17% ga255]    ← 81% 全不透明 + 17% 全透明，仅 2% 需混合
573x644 [op81% z17% ga255]
696x313 [op82% z0%  ga255]
711x594 [op77% z15% ga255]
800x597 [op0%  z0%  ga175]    ← 全局半透明，必须混合
194x161 [op34% z19% ga215]
800x600 [op0%  z100% ga255]   ← 采样行全透明
```

### 5.2 【已尝试但失败】方案三：跳过冗余全屏混合

我实现了两条"数学恒等"快速路径：
- 全不透明 → 改走 `Blit`（`dst + (src-dst)*256/256 == src`）
- 全透明 → 直接跳过（`dst + (src-dst)*0/256 == dst`）

**结果：`opaque 0x`，一次都没触发。**

原因：`SourceOpacityClass()` 全扫（不采样）后发现**每一层都含真正的半透明像素**，
类别都是 mixed。之前的 `op98%` 是每 16 行采样的假象。

**结论：这 7 次混合都是游戏真实需要的，方案三在数据上被否定。**

代码里保留了这两条快速路径（无害、`IsSourceOpacityClass` 结果缓存在 DDB 上），
但没有收益。

### 5.3 【未解决】按键不可用

这是一个**确凿的、尚未在真机验证过的** bug，我修了但没机会确认：

`VitaInput::Init()` 原本**从未被任何代码调用**，`Poll()` 第一行是
`if (!g_state.initialized) return;`，所以每帧直接返回，手柄从未被读取。

已在 `sys_events.cpp:1189` 加上 `VitaInput::Init()` 调用。反汇编确认
`sceCtrlSetSamplingMode` 和 `sceCtrlPeekBufferPositive` 都在调用链里了。

**但用户反馈（修复前）：只有三角键有反应（黑屏），其他键无反应。** 三角键映射的是
Enter。需要真机重新验证。注意：**帧率 2FPS 时按键盘体感也不可靠**，
建议先解决性能再测输入。

映射表（`vita_input.cpp`）：
| PSV | 映射 |
|---|---|
| 摇杆 / 十字键 | 光标移动 |
| ✕ | 左键（交互） |
| ○ | 右键（查看） |
| △ | Enter |
| □ / Start | Esc（菜单、跳过） |
| L / R | PageUp / PageDown（翻页） |

### 5.4 【独立问题】音频初始化失败

真机和模拟器一致：
```
Failed to initialize audio system: Enable multithreading to use std::thread: Not owner
Audio is disabled
```
AGS 音频核心用 `std::thread`，Vita 的 newlib/pthread-embedded 默认不支持。
**与性能/崩溃无关，但不修就没声音。**

### 5.5 【独立问题】视频不可用

OGV/Theora 解码杀进程。默认 `video=0` + `--novideo`，片头动画不播。

---

## 六、给接手者的建议

### 6.1 剩下可行的方案（数据算过）

**必须放弃纯软件渲染路线。** 236 万像素 × 28 周期 ÷ 444MHz = 151ms 是算力上限，
不是代码质量能解决的。

| 方案 | 预期 | 代价 | 备注 |
|---|---|---|---|
| **降低内部分辨率** 640×480 | 像素减 36%，约 3× | 画面变糊 | **用户明确拒绝过** |
| **480×360** | 约 5× → 稳超 30fps | 更糊 | 同上 |
| **GPU 批处理**（重写软件合成层，把 `TransBlendBlt` 换成纹理批次走 `SDL_RenderCopy`） | 治本，理论 10×+ | 1–2 周，需重写 AGS 合成语义，有画面错误风险 | 参考 Celeste/FNA 移植的做法：render targets + sprite batching |
| **接 VitaGL/PVR 启用 AGS 的 OGL 驱动** | 治本 | 中，但 Ren'Py Vita 团队在这上面挣扎很久还退回了 | `ali3dogl.cpp` 是现成的 |
| **NEON 优化 Allegro blitter** | 3–4× | 中到大，代码晦涩 | `_blender_alpha32` 是逐像素函数指针调用 |

### 6.2 建议的下一步顺序

1. **先确认真机是否真的 444MHz**（`clocks after:` 行）
2. **测输入**（先不管帧率，看 `VitaInput::Init` 修复后按键是否有反应）
3. **做 GPU 批处理**——这是唯一不牺牲画质的治本方案

### 6.3 调试工具（都验证过可用）

**真机 perf 探针**（已在代码里，每 5 秒输出）：
```
[perf]  <帧数> fr: bb=<ms> spr=<ms> | alpha <n>x(<big> big)/<px>px/<ms>ms opaque ...
[blits] <WxH>[op<n>%/z<n>%/ga<n>/COPY|BLEND] ...
[frame] avg period=<ms> target=<ms> => <fps> fps (sleep overshoot=<ms>)
```

**崩溃转储**：Vita 内核崩溃时自动在 `ux0:data/` 写
`psp2core-<unixtime>-0x<PC>-eboot.bin.psp2dmp`，gzip 压缩的 ELF32 ARM core。

**关键限制**：dump **不含代码段、不含通用寄存器**，所以无法直接读崩溃指令。
只能扫栈内存里的返回地址做符号解析。`gdb` 会报
`Couldn't find general-purpose registers in core file`，这是正常的。

`arm-vita-eabi-gdb.exe` 在 Windows 上需要两个 MinGW DLL 才能启动（VitaSDK 不自带）：
```
C:\Program Files\FileZilla FTP Client\libgcc_s_seh-1.dll
C:\Program Files\FileZilla FTP Client\libstdc++-6.dll
```
拷到 `P:\tools\vitasdk\vitasdk\bin\`。**注意 Git 自带的 ucrt64 版本不行**（报 `0xC0000139`）。
`build-vita.ps1` 已自动处理。

### 6.4 AGS 侧的重要陷阱

**`%zu` 在 newlib 上不工作**，输出成字面 `zu`。`ags.log` 里能看到
`Sprite cache set: zu KB`。**所有给 Vita 用的格式化必须用 `%u` + `(unsigned)` 转换**，
这个坑我在探针里踩过多次。

**日志过滤**：`Debug::Printf` 默认类型是 `kDbgMsg_Default`（= `kDbgMsg_Debug` = 6），
而 stdout 输出对 `main` 组过滤在 `kDbgMsg_Info`（= 5）。`TestGroup()` 是
`filter >= type`，`5 >= 6` 为假，**所以绝大多数 `Debug::Printf` 在 Vita 上零输出**。
真正的日志通道是：
- `platform->WriteStdOut()` → `ux0:data/TheCatLady/boot.log`（我们的实现）
- `acsetup.cfg` 里 `log=1` → `ux0:data/TheCatLady/ags.log`（引擎自己的）
- `vita_probe()` → 裸 `sceIoWrite`，最可靠，绕过一切 AGS 抽象

---

## 七、当前交付物

```
out\TheCatLady.vpk   4,082,545 B
SHA256               8FC76606DB61387BB745EDA0A7C018D025AB394388C125B13F93646DE48F888A
构建戳               2026-11-25 14:48:57
eboot.bin            4,089,000 B
```
校验：`validate_vpk.py` 全部通过。

**这个 VPK 能启动、能进主菜单、帧率 2–8 FPS、无声音、按键待验证。**

---

## 八、文档索引

| 文档 | 内容 |
|---|---|
| `docs\PORT-REPORT.md` | 完整移植报告：架构决策、验证矩阵、崩溃排查历史 |
| `docs\CRASH-DEBUGGING.md` | core dump 分析方法、gdb 修复步骤 |
| `docs\decisions.md` | 技术选型记录（为什么 AGS 3.6.3、为什么 SDL gxm 等） |
| `docs\HANDOFF.md` | 上一版中文交接（部分内容已被本文档取代，注意 `stamp` 机制那段） |

---

## 九、我踩过的坑（省你时间）

1. **别信模拟器性能**（12ms vs 151ms）——最重要的教训
2. **别用 `build:` 戳判断版本**，用 `stamp:`
3. **`node_t` / `%zu`** 在 newlib 上是坏的
4. **改完代码必须重新 `vita-elf-create` + `vita-make-fself`**，否则打包旧 eboot
5. **Vita3K 的安装器需要 GUI**，用 `deploy_vpk.py`
6. **LiveArea 图片必须 8-bit indexed**，否则 `0x8010113D`
7. **游戏数据必须用 `TheCatLady_original.exe`**，不是 `TheCatLady.exe`
8. **`subst P:` 重启后要重建**
9. **`std::thread` 在 Vita 上不可用**（音频因此失败，`sleep_for` 也因此超时）
10. **栈溢出不是问题**：真机主线程栈空闲 1,025,056 B，全程只消耗 88 KB。
    （我曾误判为 512 KB 并据此推断栈溢出，是错的）
