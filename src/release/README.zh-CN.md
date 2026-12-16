# The Cat Lady — PS Vita 1000 移植版

**The Cat Lady**（Harvester Games，2012）的原生 PS Vita 移植版，基于开源引擎
**Adventure Game Studio 3.6.3.17** 构建。

本版本**不包含任何游戏资源**。你必须自备合法购买的正版 PC 版本。

---

## 1. 准备工作

* 一台运行 HENkaku/Enso 的 PS Vita 1000（或 2000），任意较新的 CFW 均可。
* 你自己合法购买的《The Cat Lady》PC 版。
* `ux0:` 上约 1.4 GB 可用空间。

## 2. 安装应用程序

把 `TheCatLady.vpk` 拷到 Vita，用 VitaShell 安装；或者：

```
# 在 PC 上通过 VitaShell 的 FTP/USB 挂载 Vita 后
ux0:  -> TheCatLady.vpk
```

在 VitaShell 里选中该文件，选择 *Install*。

程序会安装到 `ux0:app/CATLADY01/`。

## 3. 拷贝游戏数据（必需）

在 Vita 上创建这个目录：

```
ux0:data/TheCatLady/game/
```

把你 PC 版《The Cat Lady》安装目录里的**这些文件**拷进
`ux0:data/TheCatLady/game/`：

| 文件 | 大小（约） | 作用 |
|---|---|---|
| `TheCatLady.ags` *或* `TheCatLady.exe` | 54 MB | 主游戏库：含 `game28.dta`（全部游戏逻辑、165 个房间的引用、字体、精灵索引） |
| `TheCatLady.001` | 824 MB | 精灵库（`acsprset.spr`） |
| `TheCatLady.002` | 194 MB | 房间数据（165 个 `roomN.crm`）+ 片头动画 |
| `audio.vox` | 216 MB | 音乐 / 音效 |
| `speech.vox` | 197 MB | 配音 |

注意事项：

* 原版 PC 发行版把主库**附接在 .exe 文件尾部**。如果你手上只有
  `TheCatLady.exe`，把它改名为 `TheCatLady.ags`（文件*内容*本来就是 AGS
  多文件库，本移植版是按扩展名来发现它的），或者直接保留 `.exe` 名字——
  两者都能被识别。
* `TheCatLady.001` 和 `TheCatLady.002` **必须保持原名**。引擎会从主文件的
  目录表（TOC）里读取分卷清单。
* **不要**拷贝 PC 的 `.dll` 文件、`acsetup.cfg` 或 `winsetup.exe`。它们只
  适用于 Windows，Vita 版用不到。

完成后目录结构应该是这样：

```
ux0:data/TheCatLady/
├── game/
│   ├── TheCatLady.ags      （或 TheCatLady.exe）
│   ├── TheCatLady.001
│   ├── TheCatLady.002
│   ├── audio.vox
│   └── speech.vox
├── config/                 （自动创建；acsetup.cfg 放在这里）
└── saves/                  （自动创建；你的存档）
```

首次启动时，移植版会自行创建 `config/` 和 `saves/`。

## 4. 首次运行

在 LiveArea 里启动 **The Cat Lady**。

如果游戏数据缺失，移植版会打印明确提示，并停留 15 秒后退出，同时告诉你
它具体去哪个目录找过。

首次启动会自动生成配置文件
`ux0:data/TheCatLady/config/acsetup.cfg`。

### 中文化（可选汉化包）

默认是英文。想要中文界面与对白，把汉化包里的 `German.tra` 和
`agsfnt0.ttf` … `agsfnt13.ttf` 复制到 `ux0:data/TheCatLady/game/`
（覆盖同名文件），然后在游戏主菜单里选择 **OPTIONS → LANGUAGE → 德语**。
选择会被记住，下次启动仍是中文。切换回英文：同菜单选 ENGLISH，或把
`ux0:data/TheCatLady/config/acsetup.cfg` 中 `[language]` 下的
`translation=German` 改为 `translation=`。

**汉化包来源与致谢：** 汉化译文和中文字体不是本移植版作者制作的，来自 PC 版
V0.3 民间汉化补丁：汉化作者 **繁世空城**（B 站、小黑盒、小红书同名），
V0.3 文本润色 **Hugerock**。原补丁的 `汉化说明.txt` 写明这是个人汉化，
免费分享、欢迎转载，但切勿用于商业目的。本移植版只是把该补丁里的
`German.tra` 和 `agsfnt*.ttf` 重新打包成 Vita 用的汉化包，**没有重新翻译或
修改译文**。汉化包不包含游戏本体资源；中文文本与字体的功劳归原作者所有。

### 关于片头动画

**片头动画（OGV 视频）当前默认关闭。** 视频解码路径存在缺陷会导致崩溃，
关闭后游戏主菜单与后续内容完全正常。

如果你想让片头动画尝试播放（可能崩溃），编辑配置文件，把

```
[misc]
video=0
```

改成 `video=1`。崩溃的话改回 `0` 即可。

## 5. 操作方式

| Vita 输入 | 对应动作 |
|---|---|
| 左摇杆 | 移动鼠标光标 |
| 十字键 | 按固定步长移动光标 |
| ✕（Cross） | 左键 / 确认 |
| ○（Circle） | 右键 / 取消 |
| □（Square） | `Esc`（跳过过场动画 / 打开菜单） |
| △（Triangle） | `Enter` / 确认对话选项 |
| L / R 肩键 | `Page Up` / `Page Down`（跳过对白文字） |
| Start | `Esc` —— 主菜单 |
| Select | 切换屏幕 FPS 显示 |
| 正面触摸屏 | 绝对坐标定位光标 |

实际映射实现在 SDL2 Vita 层，源码为
`src/ags-vita/Engine/platform/vita/vita_input.cpp`（修改光标速度、死区、
按键绑定都在这里）。

## 6. 存档

存档写在 `ux0:data/TheCatLady/saves/`，就是普通的 AGS 存档文件。
备份时直接拷这个目录即可。

## 7. 卸载

在 LiveArea 里删除应用，然后删除 `ux0:data/TheCatLady/`。

---

## 法律声明

本移植版的引擎代码是 Adventure Game Studio，采用 **Artistic License 2.0**
授权（授权全文见上游仓库 `License.txt`）。The Cat Lady 及其全部资源版权归
Harvester Games / Michalski 所有。**本安装包不包含、也不再分发任何游戏
资源。** 你必须拥有该游戏才能使用本移植版。

请勿分发任何包含游戏数据文件的构建产物。
