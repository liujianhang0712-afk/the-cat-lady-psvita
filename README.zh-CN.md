# The Cat Lady — PS Vita 移植

**中文** | [English](README.md)

[![License: Artistic 2.0](https://img.shields.io/badge/license-Artistic%202.0-blue.svg)](License.txt)

一个把 2012 年 Harvester Games 的冒险游戏 **The Cat Lady** 移植到 PS Vita 的原生移植版，
基于开源引擎 **Adventure Game Studio 3.6.3.17** 与 SDL2（Vita GXM 渲染）。

> **本仓库不包含任何游戏资源（美术、音频、剧情数据等）。**  
> 你必须使用自己合法购买的 PC 版游戏数据才能运行这个移植版。  
> The Cat Lady 与相关资源版权归 Harvester Games / Michalski 所有。

用户安装说明（中/英）：[src/release/README.zh-CN.md](src/release/README.zh-CN.md) ·
[src/release/README.md](src/release/README.md)

## 当前状态与测试范围

> **注意：目前只测试了游戏开头的场景，并没有跑完全程。**
> 后续章节、存档/读档、长流程稳定性、视频播放等均未完整验证，可能会遇到卡关、崩溃或画面/音频异常。
> 当前版本仅在一台 PS Vita 1000 上测试过，PS Vita 2000 与 PS TV 尚未测试。
> **v0.2 起支持中文汉化**：安装 v0.2 发布页的可选汉化包，然后在游戏里选择
> **OPTIONS → LANGUAGE → 德语** 即可。默认仍为英文，需要手动切换。
> 欢迎在 Issues 中反馈问题（请附上场景、操作步骤与现象）。

## 中文汉化（v0.2 新增）

v0.2 增加了中文汉化包（PC 版 V0.3 汉化：`German.tra` + 14 个 `agsfnt*.ttf`
字体），并在引擎里支持语言切换与记住选择。

1. 解压 `TheCatLady-ChinesePack.zip`，把 `German.tra` 和
   `agsfnt0.ttf` … `agsfnt13.ttf` 复制到 `ux0:data/TheCatLady/game/`
   （有同名文件就覆盖）。
2. 启动游戏，进入 **OPTIONS → LANGUAGE → 德语**。
3. 选择会被记住，下次启动就是中文。切回英文：同菜单选 **ENGLISH**，或把
   `ux0:data/TheCatLady/config/acsetup.cfg` 中 `[language]` 下的
   `translation=German` 改为 `translation=`。

### 汉化包来源与致谢

**汉化译文和中文字体都不是本移植版作者制作的。** 它们来自 PC 版 V0.3 民间汉化
补丁：汉化作者 **繁世空城**（B 站、小黑盒、小红书同名），V0.3 文本润色
**Hugerock**。原补丁的 `汉化说明.txt` 写明这是个人汉化，免费分享、欢迎转载，
但切勿用于商业目的。

本移植版只是把该补丁里的 `German.tra` 和 `agsfnt0.ttf` … `agsfnt13.ttf`
重新打包成 Vita 用的汉化包，**没有重新翻译或修改译文**。汉化包不包含游戏本体
资源；中文文本与字体的功劳归原作者所有。完整安装说明见
[src/release/README.zh-CN.md](src/release/README.zh-CN.md)。

## 目录结构

| 路径 | 内容 |
|---|---|
| `src/ags-vita/` | 修改后的 AGS 3.6.3.17 引擎源码（含 Vita 后端） |
| `src/build-vita.ps1` | 一键构建脚本：配置 → 编译 → eboot → LiveArea → VPK |
| `src/*.py` | LiveArea 生成、VPK 校验、游戏数据分析等辅助脚本 |
| `src/vita-acsetup.cfg` | Vita 版引擎配置模板 |
| `deps/sdl2-vita-install/` | 预编译的 SDL2 / SDL_sound for Vita（构建依赖） |
| `docs/` | 移植报告、决策记录、交接与调试文档 |

## 构建

环境：Windows + VitaSDK + CMake 3.31.6 + Ninja + Python（需 Pillow）。
各工具版本与来源见 [docs/PORT-REPORT.md](docs/PORT-REPORT.md)。

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File "src\build-vita.ps1"
```

脚本会在 `out/TheCatLady.vpk` 生成安装包。**该 VPK 不含游戏数据**，
运行前还需按安装说明把 5 个游戏数据文件放到 Vita 的 `ux0:data/TheCatLady/game/`。

## 许可证

引擎源码基于 Adventure Game Studio，采用 **Artistic License 2.0**，
详见 [License.txt](License.txt) 与 [Copyright.txt](Copyright.txt)。
The Cat Lady 游戏本体及其资源不属于本仓库，版权归各自权利人所有。
