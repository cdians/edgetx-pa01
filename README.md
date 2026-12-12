# PA01 定制固件（中文）

基于 [EdgeTX](https://github.com/EdgeTX/edgetx) **3.1** 源码的**非官方**定制分支，面向 **FlySky PALADIN EV（PA01）** 遥控器。在官方源码基础上**重做了主界面顶栏、状态区、页面标题与组件配色（深色主题）**，扩展了 **RGB 灯效场景引擎**，并内置了 **FC（NES / 红白机）模拟器**，附带配套的中文 Lua 配置工具与定制 SD 卡内容。

> 本仓库与 FlySky、EdgeTX 官方均无关联，详见文末「免责声明」。

---

## 界面预览

| 主界面 | 主菜单 | 系统设置 |
| --- | --- | --- |
| ![主界面](design/ui_main.png) | ![主菜单](design/ui_menu.png) | ![系统设置](design/ui_settings.png) |

| LED 场景列表 | 场景编辑 | 颜色设置 |
| --- | --- | --- |
| ![场景列表](design/ledfx_scenes.png) | ![场景编辑](design/ledfx_edit.png) | ![颜色设置](design/ledfx_ui.png) |

| FC 模拟器 ROM 列表 | FC 模拟器运行中 |
| --- | --- |
| ![FC ROM 列表](design/fcsim_roms.jpg) | ![FC 运行中](design/fcsim_game.png) |

> FC 模拟器实机画面：左侧 `LCD FPS` 为面板刷新率，右侧 `NES FPS` 为模拟器帧率。

---

## 下载预编译固件

不想自己搭工具链编译的话，直接下 Release：

| 版本 | 链接 | 产物 |
| --- | --- | --- |
| **最新版** | [Releases · latest](https://github.com/cdians/edgetx-pa01/releases/latest) | `pa01-cn-<日期>.uf2` / `.bin` |
| 2026-12-12 | [pa01-20261212](https://github.com/cdians/edgetx-pa01/releases/tag/pa01-20261212) | **推荐**：FC 模拟器支持音频与电池存档 |
| 2026-12-11 | [pa01-20261211](https://github.com/cdians/edgetx-pa01/releases/tag/pa01-20261211) | 首个含 FC 模拟器的版本（无音频、无存档） |

| 文件 | 用途 |
| --- | --- |
| `*.uf2` | **推荐**：USB 刷机 / 放入 SD 卡 `FIRMWARE/` 用 `SYS → 固件更新` |
| `*.bin` | 备用：配合 EdgeTX Buddy、dfu-util 等工具刷写 |

刷写步骤：

1. 遥控器**关机**，USB 连接电脑，进入 U 盘模式。
2. 把 `.uf2` 拷到遥控器 U 盘根目录（或 SD 卡 `FIRMWARE/` 目录）。
3. 安全弹出、拔线、重新上电，固件即生效。
4. SD 卡按「SD 卡内容」章节补齐 `fc/`、`ledfx.cfg` 等定制内容。

> 刷写非官方固件有风险，请先阅读文末免责声明；升级前建议备份 `MODELS/` 与 `RADIO/` 配置。

---

## 主要改动

### 1. RGB 灯效场景引擎（固件）

新增文件：

- `radio/src/targets/pa01/led_scene.cpp`
- `radio/src/targets/pa01/led_scene.h`

接入点：

| 文件 | 作用 |
| --- | --- |
| `radio/src/targets/pa01/battery_driver.cpp` | 充电/开机阶段的周期调度 `ledSceneTick()` |
| `radio/src/targets/pa01/led_driver.cpp` | 场景接管时跳过原有开关灯逻辑 |
| `radio/src/edgetx.cpp` | 主界面 10ms 周期驱动、开机场景时序 |
| `radio/src/audio.cpp` | 报警音触发「报警」场景 |
| `radio/src/lua/api_general.cpp` | Lua 设置 LED 时临时让出灯带控制权 |

功能要点：

- 支持全部 **14 颗灯**：`0-7` 功能键 1-4、`8-9` 电源键、`10-11` 右侧环绕灯、`12-13` 左侧环绕灯。
- 9 个事件场景 + 1 个独立的电源键场景，按优先级自动切换：
  `开机 > 告急 > 低电 > 报警 > 充电中 > 已充满 > 油门 > 待机`
- 11 种灯效：静态、脉动、光谱、流动、循环、警灯、油门条（兼容保留）、星点、交替、光谱脉动。
- 每个场景可配置 **1~2 组颜色**（由所选灯效决定），如「交替」为左组/右组双色，「循环」为亮点/底色。
- 开机时间线：原厂电源键灯 → 播放配置中的「开机」场景 → 进入主界面后 600ms 交叉淡出到当前场景。
- 灯效行为完全由 `/RADIO/ledfx.cfg` 决定，固件不再内置默认灯效。

### 2. Lua 配置工具

- `pa01_sd/SCRIPTS/TOOLS/ledfx.lua`：工具菜单中的「LED 灯效」。
  - 场景列表：预览灯带、切换场景、一键全部应用、保存并退出
  - 场景编辑：灯效宫格、速度、亮度、颜色组、启用开关、恢复默认
  - 颜色页：预设色、自定义 RGB（长按方向键调值）
- `pa01_sd/RADIO/ledfx.cfg`：唯一配置源，工具保存后立即生效。
- 保存行为：编辑页「保存」或列表页「保存并退出」写盘；直接在列表页按 EXIT 时，若有改动会自动保存。列表页右上角显示「未保存」提示。

### 3. 界面与主题（PA01 UI）

针对 320×240 屏幕与深色配色，对 `radio/src/gui/colorlcd/` 做了以下调整（57 个文件，约 +1500 行）：

- **顶栏**：原版左上角的 EdgeTX 图标框替换为「强调点 + 机型名」品牌行；保留原有点击区域，点击仍可呼出快捷菜单；切换模型后机型名自动更新。
- **状态区**：日期（10px）与时间（17px）两行右对齐排布，文本变化后重新锚定，避免末位数字被裁切。
- **页面标题**：中文界面下父标题与标签标题相同时自动隐藏重复的一行，并垂直居中剩余标题。
- **快捷菜单**：分隔线与品牌徽标对齐到顶栏底边，形成通栏抽屉式效果。
- **主题配色**：以 PA01 深色底板为基准调整 `PRIMARY2` 等表面色与前景色对比，修正深色背景上标题不可读的问题。
- **主界面组件**：计时器、机型信息、通道输出、仪表、文本/数值、机型图片等重新排版与配色；对模型文件中保存的旧版浅色配色做**对比度回退**，避免文字在深色底板上消失。
- **中文支持**：内置简体中文字库与翻译（`-DTRANSLATIONS=CN` 构建），并对中文特有的长文本、重复标题做了布局适配。

### 4. 关机充电（界面 + 灯效）

- **充电画面**：关机插电充电时，LVGL 尚未启动，充电提示文字以 8-bit 透明蒙版位图直接写入帧缓冲，显示自定义中文「充电中 / 已充满」（`radio/src/targets/pa01/charge_text.h`，由 `build-tools/gen_charge_text.py` 生成）。
- **充电灯效**：同一状态下 RGB 灯带由场景引擎接管，按配置里的「充电中 / 已充满」场景显示灯效，充满后自动切换到「已充满」。
- 上电瞬间会先播放约 3 秒「开机」场景，随后进入充电场景。

### 5. FC 模拟器（内置 NES / 红白机）

- 工具菜单新增 **FC Simulator** 入口（`radio/src/gui/colorlcd/radio/radio_fcsim.{cpp,h}`）。
- 移植 **InfoNES** 核心到 PA01：`radio/src/targets/pa01/nes/`（`InfoNES.cpp`、`K6502.cpp`、`InfoNES_pAPU.cpp`、mapper 0-5）。
- 支持 `0/1/2/3/4/5` 号 mapper：NROM、MMC1、UxROM、CNROM、MMC3、MMC5。
- 256×240 原生分辨率居中显示，左右各 32px 侧栏显示 **LCD FPS** 与 **NES FPS**。
- 物理按键/摇杆可自由映射到 8 个 NES 按键，配置保存在 `/RADIO/fc-controls.cfg`。
- **APU 音频**：5 个声道（Pulse×2 / Triangle / Noise / DPCM）实时合成，经 PA01 音频队列与系统音量输出，可在 Controls 页开关。
- **电池存档**：自动写回 `<ROM同名>.sav`（运行中每 2s + 退出前），带 `.tmp`/`.bak` 兄弟切换，掉电不会写坏原档。
- 大缓冲区（CPU RAM、PPU RAM、Sprite RAM、Mapper DRAM）放入 8MB SDRAM，`.disk_cache` 一并从 AXI SRAM 迁出，为模拟器腾出 RAM_D1。

### 6. 构建脚本

- `build_pa01_cn.cmd`：PA01 + 简体中文固件构建脚本
- `build_pa01.cmd`、`build_simu_*.cmd`：英文固件与本机模拟器构建脚本
- `启动PA01模拟器_本地改动.cmd` / `启动PA01模拟器_原版.cmd`：一键启动 PC 模拟器（本地改动版 / 官方原版）

---

## FC 模拟器使用说明

### 准备工作

1. 在 SD 卡根目录创建 `fc/` 文件夹（仓库中已带一个说明文件：`pa01_sd/fc/readme.txt`）。
2. 把 `.nes` ROM 拷进去（可再建子目录分类，模拟器支持目录浏览）。
3. 只支持 `.nes`：不支持 `.fds`、`.unf`、`.zip`、IPS 补丁；ROM 不随仓库分发。

### 启动

```
主菜单 → 工具（Tools） → FC Simulator
```

进入后是文件浏览器，用方向键选 ROM，按 ENT 开始游戏。

| 位置 | 操作 | 结果 |
| --- | --- | --- |
| ROM 列表 | ENT | 载入并全屏运行该 ROM |
| ROM 列表 | 长按 RTN | 退出工具，回到工具菜单 |
| ROM 列表 | 长按 P> | 打开「Controls」按键映射页 |
| 游戏中 | 长按 RTN | 停止模拟器，回到 ROM 列表 |
| 游戏中 | 长按 P> | 无效（游戏中按键全部交给 NES） |

> 游戏运行时短按 RTN 不会退出，避免误触丢失进度；必须**长按** RTN。屏幕右下角会提示 `Hold RTN ROMs`。

### 默认按键映射

NES 手柄位序为 `A B SELECT START UP DOWN LEFT RIGHT`，出厂默认：

| NES 按键 | PA01 物理输入 |
| --- | --- |
| A | 开关 **SE**（拨到下方） |
| B | 开关 **SF**（拨到下方） |
| SELECT | 短按 **P>**（PageDown） |
| START | 短按 **MDL** |
| UP / DOWN / LEFT / RIGHT | 摇杆上 / 下 / 左 / 右 |

摇杆使用校准后的 `-1024..1024` 量程，死区 **400**（约 39%），避免漂移误触发方向。若油门通道配置为「右手油门」，方向键自动改用**右摇杆**（`inputMappingGetThrottle()`），无需手动切换。

### 自定义按键（Controls 页）

在 ROM 列表长按 **P>** 进入：

- **Sound**：`Off` / `On`，控制模拟器音频输出（默认 `On`）。
- 8 行按键映射，每行一个 NES 按键，可选值：`Unbound`、`SE`、`SF`、`ENT`、`P<`、`P>`、`MDL`、`Stick up`、`Stick down`、`Stick left`、`Stick right`。
- **Defaults**：恢复出厂映射与声音开启（不写盘，需再按 Save）。
- **Save**：写入 `/RADIO/fc-controls.cfg` 并立即生效；写盘失败会弹窗提示。
- 配置文件为 13 字节二进制（magic `FCP1` + 8 字节映射 + 1 字节声音开关）。旧的 12 字节文件仍可读，声音按默认开启处理；文件缺失、长度不符、magic 不符或映射值越界时整体回退出厂设置，不会因坏配置启动失败。

### 画面与性能提示

游戏界面左右两侧各有一条 32px 侧栏：

| 文字 | 含义 |
| --- | --- |
| `LCD xx FPS` | 屏幕实际刷新率 |
| `NES xx FPS` | 模拟器实际执行帧率（目标 60） |

- 面板为 SPI 屏，刷新远低于 60Hz，因此**模拟器时间与屏幕刷新解耦**：CPU 按真实时间以 60fps 推进，画面帧率独立统计。
- 卡顿积压上限 **150ms**，单次回调最多补 **3 帧**，避免一次性补算造成「快进」；欠下的时间会分散到后续回调慢慢还。
- 游戏运行时 `menusTask` 周期从 50ms 临时降到 **5ms**，保证按键响应；退出时恢复。
- **音频**：APU 以 NES 时钟实时合成，按 `AUDIO_SAMPLE_RATE` 重采样后送入 PA01 音频队列（与语音提示共享 mixer 与系统音量）。队列低水位时做波形拼接拉伸，卡顿不会爆音或跳变；`Sound=Off` 时完全不入队。

### 存档

| 项 | 说明 |
| --- | --- |
| 文件 | 与 ROM 同目录同名 `.sav`，如 `fc/Game.nes` → `fc/Game.sav` |
| 触发 | 运行中每 2s 检查脏页写回；长按 RTN 停止、关闭工具、退出页面时各写一次 |
| 安全 | 先写 `.tmp` → 旧档改名 `.bak` → `.tmp` 转正 → 删 `.bak`；掉电残留时下次启动自动从 `.bak` 恢复 |
| 容量 | 按卡带头 SRAM 声明（默认 8KB；mapper 5 用 WRAM 容量，最大 64KB） |
| 失败 | 读档失败提示 `Unable to read cartridge save`；写回失败提示 `Unable to save game to SD` |

### 兼容性与限制

| 项 | 说明 |
| --- | --- |
| Mapper | 0/1/2/3/4/5（NROM / MMC1 / UxROM / CNROM / MMC3 / MMC5） |
| PRG ROM | ≤ 64 × 16KB（1MB） |
| CHR ROM | ≤ 128 × 8KB（1MB）；CHR-RAM 卡带按 8KB 零填充处理 |
| Trainer | 512 字节 trainer 自动跳过 |
| 存档 | 支持电池存档，自动 `.sav`（见上节）；不支持即时存档/读档 |
| 音频 | 支持，单声道 44.1kHz 输出（与系统音量共用） |
| 画面 | 4:3 拉伸由面板像素决定，无缩放/滤镜，无金手指 |

若 ROM 载入失败（文件不存在、非 `NES\x1a` 头、尺寸超限、内存不足），会弹出 `Unable to load ROM`，不会破坏当前界面。

---

## 灯效系统说明

### 场景与触发

| 场景 | 触发条件 |
| --- | --- |
| 充电中 / 已充满 | 充电状态 |
| 低电 / 告急 | 电量警告 / 电量低于 8% |
| 开机 | 上电后读取配置即播放 |
| 报警 | 系统警告音（`AU_WARNING1/2`） |
| 油门 | 油门通道（默认 CH3）超过设定百分比 |
| 待机 | 无其他场景时兜底 |
| 电源键 | 独立控制 8-9 号灯，常驻 |

### 颜色组

| 灯效 | 颜色组 | 用法 |
| --- | --- | --- |
| 静态 / 脉动 | 1 | 全部灯使用色 1 |
| 循环 | 2 | 色 1 亮点，色 2 底色 |
| 警灯 | 2 | 奇偶灯交替 色 1 / 色 2 |
| 星点 | 2 | 色 1 底色，色 2 光点 |
| 交替 | 2 | 左组色 1、右组色 2，定时互换 |
| 光谱 / 流动 / 光谱脉动 | 0 | 算法自动配色 |

### 配置文件格式

`/RADIO/ledfx.cfg`：

```
global=事件时长,生效灯位,总开关
场景=效果,速度,亮度,R,G,B,启用,触发,副色R,副色G,副色B
```

- `生效灯位`：`1` 功能键灯、`2` 电源键灯、`3` 全部
- `效果`：`0` 关闭 `1` 静态 `2` 脉动 `3` 光谱 `4` 流动 `5` 循环 `6` 警灯 `7` 油门条 `8` 星点 `9` 交替 `10` 光谱脉动
- `触发`：仅「油门」场景使用，`0` 表示不触发，其余为油门百分比
- 场景键名：`charge` `full` `low` `crit` `boot` `idle` `thr` `alarm` `pw`

---

## 编译（可选）

如已能直接下载 Release 固件，本章节可跳过。

前置条件：

- Visual Studio 2022（含 C++ 工作负载）
- `arm-none-eabi` 工具链（默认位于 `D:\edgetx\build-tools\ArmGNU`）
- CMake + Ninja、Python 虚拟环境（默认位于 `D:\edgetx\build-tools\.venv`）

执行：

```bat
build_pa01_cn.cmd
```

产物：

```
build\pa01-cn\firmware.bin
build\pa01-cn\firmware.uf2
```

脚本中的路径为作者本机路径，请按实际情况修改。

FC 模拟器源码随 PA01 target 自动编译（`radio/src/targets/pa01/CMakeLists.txt` 中的 `nes/` 源文件列表），仅在 `PCBPA01` 构建中生效；其他机型与 PC 模拟器构建不受影响。

---

## SD 卡内容

`pa01_sd/` 中收录了**定制部分**：

- `RADIO/ledfx.cfg`：灯效配置
- `RADIO/fc-controls.cfg`：FC 模拟器按键映射（首次保存后生成）
- `SCRIPTS/TOOLS/ledfx.lua`：灯效配置工具
- `SCRIPTS/`：随卡附带的 Lua 脚本
- `IMAGES/`、`MODELS/`、`TEMPLATES/`：机型图片、模型与模板
- `fc/`：FC 模拟器 ROM 目录（仅含说明文件，ROM 需自行放入）

`SOUNDS/`、`THEMES/`、`WIDGETS/` 为 EdgeTX 官方 SD 卡内容，体积较大，未纳入仓库，请从 EdgeTX 官方 SD 包获取后合并使用。

---

## 免责声明

1. 本固件为个人/社区兴趣项目，**非 FlySky 官方、非 EdgeTX 官方发布**，与上述公司及项目无任何隶属或背书关系。
2. 刷写非官方固件存在风险，可能导致设备无法启动、数据丢失或失去保修。**请自行评估风险，后果自负**。
3. 部分灯效依赖 PA01 特定 RGB 灯带硬件，其他机型不保证可用。
4. FC 模拟器仅供个人在自有设备上怀旧娱乐；**ROM 版权归各自权利人所有，本仓库不提供、不分发任何 ROM**，使用者应自行确保其所用 ROM 的合法性。
5. 使用本固件即表示你已知悉并接受上述风险；作者不对任何直接或间接损失承担责任。
6. 请遵守当地关于无线电设备与发射功率的法律法规。

## 许可证

本项目基于 EdgeTX，遵循 **GNU General Public License v2.0** 发布，保留原项目全部版权声明。FC 模拟器核心为 InfoNES（GPLv2）。
