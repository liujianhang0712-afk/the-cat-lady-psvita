# 崩溃排查工具链

真机崩溃排查的正确方法，以及为什么之前的方式低效。

## 一、PS Vita 会自动生成 core dump

进程 abort 时内核在 `ux0:data/` 写入：

```
psp2core-<unixtime>-0x<PC>-<进程名>.psp2dmp
```

- **文件名里直接带崩溃 PC**（内核报告的）
- 内容是 **gzip 压缩的 ELF32 ARM core**
- 每次崩溃都会生成，**不需要任何配置**

> 设备时钟可能停在很早的日期（本机是 2015-09-11），所以文件时间看着旧。
> 判断是否属于当前运行，用 `boot.log` 的修改时间对比，通常相差 1 秒内。

## 二、dump 里有什么、没有什么

**有（可靠）：**

| 内容 | note 类型 | 说明 |
|---|---|---|
| `PROCESS_INFO` | 4096 | 进程名、eboot 路径 |
| `THREAD_INFO` | 4099 | 线程名、入口点、栈范围 |
| `PT_LOAD` 段 | — | **数据内存镜像，含线程栈** |

**没有：**

- **程序代码段（`.text`）** —— dump 的 `PT_LOAD` 最低地址从 `0x814D1000` 开始，而 `.text` 在 `0x81000040`，完全不重叠
- **通用寄存器** —— gdb 明确报 `Couldn't find general-purpose registers in core file`

**因此：dump 不能直接给出崩溃指令地址。** 我最初把手写解析的某个偏移当成 `pc`，得到 `__hexnan`/`sscanf` 的结论是**错的**。识别特征是：所有 dump 的"PC"末字节只有 `2E`/`6E`/`EE`，LR 只有 `01`/`41`/`C1`——真实崩溃地址不会有这种规律。

## 三、能做什么：栈回溯

栈在 dump 里，所以可以扫描栈段，挑出落在 `.text` 范围内的值（候选返回地址），再用 gdb 解析符号。

```bash
python src/analyse_dump.py <dump.psp2dmp> P:\build\ags-vita\ags
```

局限：这是**候选**返回地址，不是精确调用栈（没有寄存器就无法精确展开）。但足以定位大方向。

## 四、修好 gdb（关键前置）

`arm-vita-eabi-gdb.exe` 在本机无法启动，原因是缺 MinGW 运行时 DLL：

| 错误码 | 含义 |
|---|---|
| `0xC0000135` | 找不到 DLL |
| `0xC0000139` | 找到 DLL 但入口点不匹配（版本不符） |

**解法：** 从 FileZilla 复制这两个 DLL 到 `P:\tools\vitasdk\vitasdk\bin\`：

```
C:\Program Files\FileZilla FTP Client\libgcc_s_seh-1.dll
C:\Program Files\FileZilla FTP Client\libstdc++-6.dll
```

**注意：** Git 自带的 `ucrt64` 版本会报 `0xC0000139`（GCC 主版本不同），**不能用**。

验证：

```bash
P:\tools\vitasdk\vitasdk\bin\arm-vita-eabi-gdb.exe --version
# 期望：GNU gdb (GDB) 15.2
```

## 五、用 gdb 读 dump

```bash
gdb -q -batch ^
  -ex "info files" ^
  -ex "x/64wx 0x8183f000" ^
  -ex "info symbol 0x8116d649" ^
  P:\build\ags-vita\ags  P:\out\crash.dmp
```

要点：

- **必须把 ELF 放在命令行**，否则 `info symbol` 一律返回 `No symbol matches`
- `info files` 会列出 dump 包含哪些段，可确认 `.text` 是否缺失
- 我们的 ELF **有完整调试信息**（`.debug_info`、`.symtab` 共 25681 个符号），符号解析正常
- gdb 会往 stderr 打 `could not convert 'main' from host encoding` 警告，**无害**

## 六、其他更高效的手段

按性价比：

1. **core dump + gdb**（本文档）—— 零成本、无需重编、崩溃现场直读
2. **全量探针** —— 用宏一次性插几百个点，一轮真机拿完整轨迹，而不是每轮加一个
3. **二分法** —— 在初始化流程中点分，log₂(N) 轮收敛
4. **网络上报** —— `sceNet` 开 TCP，崩溃前把日志实时推到电脑，免去手动拷文件

## 七、当前状态

- gdb 15.2 已修好，符号解析验证通过
- dump 解析器 `src/analyse_dump.py` 可用
- 现有 dump 均来自旧构建，栈内容是早期残留，**尚不能定位当前崩溃**
- 需要一次**当前构建**的真机崩溃，再跑解析器
