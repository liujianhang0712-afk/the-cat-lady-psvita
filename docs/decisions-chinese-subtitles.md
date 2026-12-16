# The Cat Lady PS Vita — 中文字幕 / 汉化决策记录

> 通过 `/grill`（强度 3：细问）逐步对齐。每条记录「结论 + 理由」；未定问题单列。

## 已确定

### D-CN-001｜范围：完整中文化
- **结论**：界面、菜单、物品、选项、全部对白都显示中文，即 PC 汉化补丁的效果。
- **理由**：现成 `German.tra` 已覆盖全部文本；只做对白或只做主线需要额外裁剪，成本更高、体验不一致。

### D-CN-002｜文本来源：现成汉化为底 + 自动检查
- **结论**：以 Steam 目录现有 `German.tra`（繁世空城 V0.3 汉化）为底；先做自动检查（格式符、漏译、乱码、字体覆盖），列出问题清单给用户确认，不擅自大改。
- **理由**：现成译文与游戏版本匹配，减少变量；用户选择“现成文本为底再校对”。

### D-CN-003｜交付形态：VPK 只升级引擎 + 独立汉化包
- **结论**：VPK 不打包汉化文本和字体；另生成独立汉化包（`German.tra` + `agsfnt0..13.ttf` + 安装说明），用户复制到 `ux0:data/TheCatLady/game/`。
- **理由**：延续 ADR-004“VPK 不含游戏资源”；汉化文本和字体属于第三方内容；独立包便于用户改译文，也避免 VPK 体积膨胀。

### D-CN-004｜验证环境：真机为主 + Vita3K 冒烟
- **结论**：功能与性能结论以 PSV 1000 真机为准；Vita3K 用于快速冒烟和截图检查。
- **理由**：模拟器性能数据不可信（历史上差 12.6 倍），但模拟器便于快速验证中文渲染、菜单、换行。

### D-CN-005｜默认语言：默认英文，手动开启中文
- **结论**：首次启动保持英文；用户手动开启中文。
- **理由**：用户明确选择；避免未经确认改变默认体验。

### D-CN-006｜字体策略：先按原样加载（复核后接受）
- **结论**：先不做引擎级字体共享/子集化，按 PC 汉化方式加载 14 个字体；真机实测 `freeH < 20MB` 才做优化。
- **理由**：用户选择“先按原样加载”，优先跑通；重新估算 14 份字体约 52MB 常驻（3.24MB 字体数据 + 约 0.5MB glyph 索引 × 14），用户接受并同意以 20MB 为优化阈值。

### D-CN-007｜中文开启方式：游戏内语言菜单 + 配置备用
- **结论**：把汉化文件放进游戏目录后，在游戏内语言菜单选 `German`（译文已把“德语”翻成中文）；`acsetup.cfg` 的 `[language] translation=German` 作为备用/默认方式。
- **理由**：沿用 PC 汉化用法，用户熟悉；游戏数据自带语言菜单与 `Game.ChangeTranslation`。

### D-CN-008｜语言选择持久化：记住，下次仍中文
- **结论**：修改引擎，让 `Game.ChangeTranslation` 在 Vita 上把选择写回 `ux0:data/TheCatLady/config/acsetup.cfg`；下次启动沿用。
- **理由**：原版只改运行时变量、不写配置（`Game_ChangeTranslation` 仅更新 `usetup.Translation`，游戏数据中无 `SaveConfigToFile`）；用户要求记住选择。

### D-CN-009｜汉化包内容：14 个字体全放
- **结论**：独立汉化包含 `German.tra` 和 14 个 `agsfnt0..13.ttf`（内容相同的 FZYaoTi 字体，约 45MB），不改引擎做字体映射。
- **理由**：游戏按 `agsfnt0..13` 分别查找字体；全放最简单、最稳，与“先不改引擎”一致。

### D-CN-010｜真机测试分工：直接覆盖设备文件
- **结论**：用户已把 PSV 通过 USB 连接到电脑（`F:\`，即 `ux0:`）；由 agent 直接覆盖 `F:\app\CATLADY01\eboot.bin` 和拷贝汉化包到 `F:\data\TheCatLady\game\`。
- **理由**：用户明确授权“直接覆盖就行”；设备当前为 12/1 构建，boot.log 显示已能进房间、可操作（25 FPS 左右）。

### D-CN-011｜验证顺序：配置先行 + 再补菜单记忆
- **结论**：先验证中文能显示，再做语言选择持久化；但用户最终要求“直接做菜单记忆”，因此实现时一并完成持久化并在真机验证。
- **理由**：降低变量；最终体验要求记住选择。

## 已验证的技术事实

- 汉化文件：`German.tra` 701,877 B，6,993 条词条，UTF-8，GameID `The Cat Lady`；`ext_sopts` 声明 `encoding=UTF-8`；**无 `ext_fonts` 字体覆盖**。
- 字体：`agsfnt0..13.TTF` 14 个文件 MD5 完全相同（FZYaoTi / FZYTK--GBK1-0，3,241,748 B，10,968 glyphs）；覆盖译文全部 2,107 个不同汉字，0 缺失；`fsType=8`（可编辑嵌入）。
- 游戏数据内嵌 14 个字体 `agsfnt0..13.ttf`（30–155 KB）；资源管理器搜索优先级为“目录优先”，`ux0:data/TheCatLady/game/` 中的同名 TTF 会覆盖内嵌字体。
- 游戏数据包含语言菜单（`LANGUAGE: ENGLISH/DEUTSCHE/...`）和 `Game.ChangeTranslation` 导出；游戏内 `Game.ChangeTranslation` 只更新运行时 `usetup.Translation`，不写配置。
- 引擎启动时 `LoadFonts` 加载全部 14 个字体；每个字体 `alfont_load_font_from_mem` 复制 3.24 MB 数据，并分配 `num_glyphs × ~60 B` 的 glyph 索引表。
- 当前 Vita 配置：Newlib 堆 176 MB，精灵缓存 12 MB，纹理缓存 64 MB（CDRAM）；真机 boot.log 显示房间内 `freeH≈115–136MB`、`freeU=52MB`。
- 真机当前状态（12/1 构建）：可进房间、可操作，约 25 FPS；`F:\app\CATLADY01\eboot.bin` 为 12/1 23:08 构建。

## 实现与验证（2026-12-16）

- **已实现**：`Engine/ac/game.cpp` 的 `Game_ChangeTranslation` 增加 Vita 分支：选择语言后把 `translation=` 写回 `ux0:data/TheCatLady/config/acsetup.cfg`（`vita_save_translation_setting`）。
- **配置写入方式**：不能用 `IniUtil::Merge`（CRLF 配置合并会产生重复 `[language]` 段）；改为直接读文件、重建 `[language]` 段、经临时文件 + `sceIoRename` 替换，输出 LF。
- **默认配置**：`main_vita.cpp` 的配置模板新增 `[language] translation=`（空 = 英文），`config-rev` 升到 9。
- **汉化包**：`out/chinese-pack/`，含 `German.tra`、14 个 `agsfnt*.ttf`、`安装说明.txt`。
- **已部署到真机**：`F:\app\CATLADY01\eboot.bin`（最终 eboot SHA256 `78EFEAE8…`）和 `F:\data\TheCatLady\game\` 的汉化包文件（15 个文本/字体文件）。
- **Vita3K 验证**：中文主菜单（新游戏/加载游戏/选项/退出）正常显示；`[language] translation=German` 启动时加载成功，`[vita] saved translation='German'` 写入成功且配置无重复段、LF 一致；英文默认启动正常。
- **验证截图**：`out/v3k_80_final_cn.png`（中文主菜单）、`out/v3k_60_en.png`（英文主菜单）。
- **自动检查**：`German.tra` 6,993 条词条，0 格式符不匹配、0 空值、0 控制字符；`no CJK` 34 条全是数字/格式符/音标等不需要翻译的条目；`same` 仅 2 条（网址、`[Speech]`）。译文未做人工改写。
- **真机验证（2026-12-16 17:06，用户确认实机正常）**：`F:\data\TheCatLady\boot.log` 开头 `build/stamp: 2026-12-16 16:34:59`，即最新 eboot。日志显示 `Translation initialized: German (format: UTF-8)`、`[vita] saved translation='German'`，说明中文译文加载成功且语言选择已写回配置；配置里 `[language]` 段 1 个、`translation=` 1 行、无 CRLF。随后日志出现 `Restoring saved game '.../agssave.002'`，并成功载入房间 5、4。全程 `freeH` 最低 71 MB（房间 4，2500x600 双背景）、最高 95 MB、均值 80.3 MB，**高于 20 MB 优化阈值，无需做字体优化**。日志中无本次新产生的崩溃 dump（`*.psp2dmp` 均为 2015 年旧文件），无 WATCHDOG/STALLED。中途经历一次 suspend/resume（gap=2614ms），恢复后继续运行，仅 `reopen` 计数正常递增。
- **内存对照**：12/1 英文版进 room27 时 `freeH=147MB`；本版带 14 个中文字体进 room27 时 `freeH=95MB`，差约 52 MB，与估算（14 × 约 3.7 MB ≈ 52 MB）一致。

## 暂未确定

- 自动检查发现的是否要修的译文问题（未发现明显错乱；英文人名/署名条目属原译文有意保留）。
- PC 汉化中“写在主程序里”的英文独白是否接受（当前沿用原汉化，无法通过 TRA 翻译；注入脚本内字符串不在本轮范围）。
- 小字号中文可读性：是否允许调大字号或更换更清晰字体。
