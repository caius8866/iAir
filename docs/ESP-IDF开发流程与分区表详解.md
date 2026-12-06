# ESP-IDF 开发流程、menuconfig 与分区表详解

> 面向已有嵌入式基础（STM32/寄存器级）的 ESP32 开发者。本文把「项目初始化 → menuconfig 配置 → 分区表设计」串成一条主线，并拆解 NVS / OTA / PHY / FS / Bootloader / otadata 的作用与区别。

---

## 目录

1. [开发流程总览](#1-开发流程总览)
2. [配置系统：Kconfig / sdkconfig / sdkconfig.defaults](#2-配置系统)
3. [menuconfig 实用项速查](#3-menuconfig-实用项速查)
4. [分区表基础：它到底在干嘛](#4-分区表基础)
5. [app 类型：factory 与 ota_x](#5-app-类型)
6. [data 类型：NVS / OTA / PHY / FS / coredump](#6-data-类型)
7. [Bootloader 与 otadata 的关系](#7-bootloader-与-otadata)
8. [启动全流程闭环](#8-启动全流程闭环)
9. [完整 partitions.csv 模板](#9-完整-partitionscsv-模板)
10. [常见坑与决策口诀](#10-常见坑与决策口诀)
11. [烧录方式：区别与操作步骤](#11-烧录方式区别与操作步骤)
12. [UART 串口下载原理：EN 与 BOOT 时序](#12-uart-串口下载原理en-与-boot-时序)
13. [IDF 代码结构与组件化](#13-idf-代码结构与组件化)
14. [真实项目架构与组件分层](#14-真实项目架构与组件分层)

---

## 1. 开发流程总览

### 1.1 项目初始化主干（一次）
```bash
idf.py create-project my_proj      # 建目录骨架（CMakeLists.txt + main/）
cd my_proj
idf.py set-target esp32             # esp32s3 / esp32c3 / esp32c6 ... 定芯片
idf.py menuconfig                   # 逐项路径见第 3 节，逐条配置，不省略
# 需要自定义分区表时：先把 partitions.csv 放到工程根目录，再进 menuconfig 指过去
```

初始化阶段在 menuconfig 里**必须逐条确认**的配置（完整路径与取值见第 3 节）：
1. Serial flasher config → Flash size（按硬件选 4MB / 8MB / 16MB）
2. Serial flasher config → Flash SPI mode（默认 QIO，启动失败改 DIO）
3. Serial flasher config → Flash SPI speed（默认 80MHz，不稳改 40MHz）
4. Serial flasher config → Default serial port（填 `/dev/ttyUSB0` 或 `COMx`，省去每次 `-p`）
5. Serial flasher config → Baud rate（115200 提到 921600，不稳再降回）
6. Partition Table → Partition Table（选 `Single factory app, no OTA` / `Factory app, two OTA definitions` / `Custom partition table CSV`）
7. Partition Table → Custom partition table CSV file（仅第 6 项选 Custom 时出现，填 `partitions.csv`）
8. ESP System Settings → CPU frequency（默认 240MHz；电池供电改 160 或 80MHz）
9. Component config → ESP PSRAM → Support for external SPI-connected RAM（**带 PSRAM 的板子必须开**，无 PSRAM 保持关闭）
10. Component config → ESP PSRAM → SPI RAM config → Mode (Quad / Octal)（按板载 PSRAM 型号选）
11. Component config → ESP PSRAM → SPI RAM config → Speed（按芯片与 PSRAM 手册选，一般取最高可稳值）
12. Bootloader config → Bootloader log verbosity（调试期选 Info 或 Debug，量产选 Warning 或 Error）
13. Log output → Default log verbosity（调试期 Info / Debug，量产 Warning / Error）

> 保存与退出：按 `S` 保存 → 回车确认写入 `sdkconfig` → `Esc` 逐层退出。以上 13 项配完，初始化阶段的 menuconfig 就结束了，之后不再需要整轮走一遍。

### 1.2 日常开发循环（天天用）
```bash
idf.py build                        # 增量编译
idf.py -p /dev/ttyUSB0 flash monitor   # 烧录 + 看日志，Ctrl-] 退出 monitor
```

### 1.3 初始化完成的判据
走完 `set-target` + `menuconfig`（Flash/PSRAM）+ 分区表这三步，项目骨架、硬件配置、分区方案就定型了，后续只剩「改代码 → build → flash monitor」。

### 1.4 必须 `fullclean` 的场景
- 改了 **Flash size**
- 改了 **分区表**（增删分区 / 改大小 / 换 CSV）
- 换芯片 target

```bash
idf.py fullclean
idf.py build
# 分区大改时建议先 erase-flash 再烧，避免旧 otadata 残留
idf.py -p PORT erase-flash
idf.py -p PORT flash monitor
```

---

## 2. 配置系统

三个文件的关系（**别手改 sdkconfig**）：

| 文件 | 作用 | 谁动它 |
|---|---|---|
| **Kconfig** | 菜单定义（选项名/默认值/依赖），框架与各组件自带 | 不动 |
| **sdkconfig** | 当前配置快照，`CONFIG_XXX=y` 键值，构建系统读取生成 `sdkconfig.h` | 只经 menuconfig 改 |
| **sdkconfig.defaults** | 项目自己的「出厂设置」，供 git 复现与换机 | 手改，提交进 git |

加载优先级：**Kconfig 默认值 → sdkconfig.defaults → sdkconfig（已有则用它）**。

> 换芯片时 `set-target` 会把旧 sdkconfig 存为 `sdkconfig.old`，避免配置错乱。

---

## 3. menuconfig 逐项配置清单（初始化必配）

进 `idf.py menuconfig` 后，按下面路径逐条进入并确认取值。**这一节列出的是初始化阶段真正需要动手的每一项，不写「其余默认」「等」这类省略**。除此之外的一级菜单（Security features / Power Management / compiler options / Component config 下的 LWIP、mbedTLS、Bluetooth、FreeRTOS 子项等）在初始化阶段一律保持默认，等具体功能用上时再单独进入配置。

### 3.1 Serial flasher config（烧录与 Flash 硬件参数，第一次必查）

| 路径 | 选项名 | 推荐取值 | 什么时候改 |
|---|---|---|---|
| Serial flasher config | Flash size | 4MB（WROOM-32）/ 8MB（WROVER）/ 16MB（S3-N16 等） | **必须和板载 Flash 一致**，选大会烧录失败或启动崩溃，选小浪费空间 |
| Serial flasher config | Flash SPI mode | QIO（默认） | 烧完启动不了、日志报 Flash 读错时改 DIO |
| Serial flasher config | Flash SPI speed | 80MHz（默认） | 不稳时降 40MHz |
| Serial flasher config | Default serial port | `/dev/ttyUSB0`（Linux）/ `COMx`（Windows） | 设好后 `flash`/`monitor` 不用每次带 `-p` |
| Serial flasher config | Baud rate | 921600（默认 115200） | 烧录慢时提高；烧录报错时降回 115200 |

> 改 Flash size 或 SPI mode/speed 后必须 `idf.py fullclean` 再 build。

### 3.2 Partition Table（分区方案，选一个）

路径：**Partition Table → Partition Table**，三选一：

| 选项 | 适用场景 | 说明 |
|---|---|---|
| Single factory app, no OTA | 学习、原型、不远程升级 | 只有 factory 分区，默认 1MB |
| Single factory app (large), no OTA | 固件略大但不做 OTA | factory 给到 1.5MB |
| Factory app, two OTA definitions | 要做 OTA 且想留出厂兜底 | factory + ota_0 + ota_1 + otadata |
| Custom partition table CSV | 要文件系统 / coredump / 调槽大小 / Flash ≥ 8MB | 选此项后会出现下一行的路径输入 |

路径：**Partition Table → Custom partition table CSV file**（仅上一项选 Custom 时出现）
- 填 `partitions.csv`（相对工程根目录），文件需提前放好，格式见第 4、9 节。

### 3.3 ESP System Settings（系统级）

| 路径 | 选项名 | 取值 |
|---|---|---|
| ESP System Settings | CPU frequency | 240MHz（默认，性能优先）；160 或 80MHz（电池供电省电） |

> 同菜单下的「Main task stack size」「Main task core affinity」「Watchdog」初始化阶段不动，保持默认。

### 3.4 Component config → ESP PSRAM（仅带 PSRAM 的板子）

不带 PSRAM 的板子（如 WROOM-32）：**Support for external SPI-connected RAM 保持关闭**，下面两项不出现。

带 PSRAM 的板子（如 S3-N16R8、WROVER）：三项都要配。

| 路径 | 选项名 | 取值 |
|---|---|---|
| Component config → ESP PSRAM | Support for external SPI-connected RAM | 勾选（y） |
| Component config → ESP PSRAM → SPI RAM config | Mode (Quad / Octal) | 按板载型号：ESP32-S3-N16R8 用 Octal，WROVER 用 Quad |
| Component config → ESP PSRAM → SPI RAM config | Speed | 按芯片与 PSRAM 手册选最高可稳值（如 80MHz） |

### 3.5 Bootloader config 与 Log output（调试可见性）

| 路径 | 选项名 | 调试期 | 量产 |
|---|---|---|---|
| Bootloader config | Bootloader log verbosity | Info 或 Debug | Warning 或 Error |
| Log output | Default log verbosity | Info 或 Debug | Warning 或 Error |

> Bootloader config 下的 Security features / App rollback / UART download 等子项初始化阶段保持默认。

### 3.6 初始化阶段刻意不动的菜单（明确列出，避免误以为漏配）

以下菜单本阶段一律保持默认，不属于「省略」而是「确认不需要」：

- Security features（Secure Boot / Flash Encryption / NVS Encryption）——量产前再配
- Power Management —— 需要 Light-sleep / Deep-sleep 时再进
- Component config → FreeRTOS —— 出现栈溢出或需要调 tick 时再进
- Component config → LWIP / mbedTLS / Bluetooth / Wi-Fi —— 用到对应功能时再进
- Compiler options —— 特殊编译需求时再进

### 3.7 保存与落盘

```bash
# 在 menuconfig 界面内
# 按 S → 回车确认（写入 sdkconfig）→ Esc 逐层退出到命令行
idf.py fullclean        # 只要改了 Flash size / 分区表 / target 就执行
idf.py build
```

建议把上述非默认项同步写进工程根目录的 `sdkconfig.defaults`（例如 `CONFIG_ESPTOOLPY_FLASHSIZE_4MB=y`、`CONFIG_PARTITION_TABLE_CUSTOM=y`、`CONFIG_SPIRAM=y` 等），删掉 `sdkconfig` 后重新生成时会以它为准，方便 git 提交与换机复现。

---

## 4. 分区表基础

ESP32 外部 Flash 是一整块存储，分区表描述「谁从哪个地址开始、占多大」。Bootloader 启动后读 **Flash 0x8000**（默认位置）的分区表。

### CSV 五字段格式
```csv
# Name,   Type, SubType,  Offset,  Size,   Flags
nvs,      data, nvs,      0x9000,  0x6000,
factory,  app,  factory,  0x10000, 1M,
```
- **Name**：≤16 字符，代码按名字找
- **Type**：`app` / `data` / 自定义（0x40–0xFE）
- **SubType**：见第 5、6 节
- **Offset**：**留空让工具自动排**（推荐）；app 分区须 0x10000 对齐
- **Size**：`0x1000` / `24K` / `1M` 均可
- **Flags**：`encrypted` 表示 Flash 加密时加密

### 什么时候用默认 / 什么时候自定义
- 不 OTA、不存文件、固件 < 1MB → **用内置默认表，别写 CSV**
- 要 OTA / 文件系统 / coredump / 固件偏大 / Flash ≥ 8MB → **自定义 CSV**

---

## 5. app 类型

SubType 是固定枚举，只有：
- `factory`（0x00）—— 出厂固件
- `ota_0` ~ `ota_15`（0x10–0x1F）—— 16 个 OTA 槽
- `test`（0x20）—— 测试，基本不用

**常见组合**：
- 单固件：`app/factory` ×1
- 双槽 OTA：`ota_0` + `ota_1`
- 带兜底 OTA：`factory` + `ota_0` + `ota_1`

### factory 与 ota 同时存在时谁启动
由 **otadata** 决定：
- otadata 全 0xFF（从未 OTA）→ 启 **factory**
- otadata 有有效记录 → 启 **ota_0 / ota_1**，factory 被晾着当「黄金镜像」兜底

### 只留 OTA（无 factory）时烧哪
- `idf.py flash` 默认烧到 **ota_0**（第一个 app 分区）
- otadata 全 0xFF 时 Bootloader 自动启 **ota_0**
- 之后 OTA 在 ota_0 ↔ ota_1 交替

---

## 6. data 类型

SubType 常用六种，其余极少碰：

| SubType | 典型大小 | 用途 | 能删吗 |
|---|---|---|---|
| **nvs** | 0x6000（≥0x3000） | Wi-Fi 凭据 + NVS API 参数，带磨损均衡 | 不建议 |
| **otadata** | 固定 0x2000 | OTA 启动指针（双扇区备份） | 不做 OTA 则无 |
| **phy** | 0x1000 | 射频 PHY 初始化数据 | 可删（编进 app） |
| **spiffs / fat / littlefs** | 按需 | Flash 文件系统 | 不用 FS 则不建 |
| **coredump** | 0x10000 | panic 时写栈/寄存器供回溯 | 量产可删 |
| **nvs_keys** | ≥0x1000 | 开 NVS 加密才需要 | 按需 |

### 文件系统选型口诀
- 键值小参数 → **NVS**
- 要目录 / PC 可读 → **FAT**
- Flash 上存资源日志 → **LittleFS**（新项目首选）> SPIFFS（老项目）

### 自定义数据分区
```csv
model,   data,  0x40,   ,  0x200000,   # data + 自定义 SubType
vendor,  0x50,  0x01,   ,  0x100000,   # 完全自定义 Type
```
代码用 `esp_partition_find_first()` 找到后 `esp_partition_read/write` 裸读写。

---

## 7. Bootloader 与 otadata

### 两级 Bootloader
1. **ROM Bootloader**（芯片固化）：检查 strapping 引脚，加载 Flash 0x1000 的二级 Bootloader
2. **二级 Bootloader**（工程 `build/bootloader/`）：读分区表 → 读 otadata 选槽 → 校验 app → 跳转；app 起来后退场

### otadata 为什么占 0x2000（8KB）
- 真实数据（`esp_ota_select_entry_t`：seq/state/CRC）几十字节
- 但 Flash **擦除粒度 = 4KB 扇区**，最小也要占一扇区
- 双备份防掉电 → 2 扇区 × 4KB = **8KB = 0x2000**
- **不能改小**，改小会破坏双备份

---

## 8. 启动全流程闭环

```
上电
 └─ ROM Bootloader（芯片内）
     └─ 加载 Flash 0x1000 二级 Bootloader
         └─ 读 Flash 0x8000 分区表
             ├─ 有 data/ota 分区？
             │    ├─ 读 otadata 两份 → 取 seq 最新有效 → 得「该启 app_xxx」
             │    └─ otadata 全 0xFF → 有 factory 启 factory；无 factory 启 ota_0
             └─ 无 otadata → 直接启 factory
         └─ 校验 app 镜像头 → 跳 app 入口
             └─ app_main() 运行
```

---

## 9. 完整 partitions.csv 模板

### 4MB Flash 产品级（factory + 双 OTA + NVS + PHY + LittleFS + coredump）
```csv
# Name,     Type, SubType,  Offset,  Size,    Flags
nvs,        data, nvs,      0x9000,  0x6000,
otadata,    data, ota,      0xf000,  0x2000,
phy_init,   data, phy,      ,        0x1000,
factory,    app,  factory,  ,        1M,
ota_0,      app,  ota_0,    ,        1M,
ota_1,      app,  ota_1,    ,        1M,
littlefs,   data, littlefs, ,        0x80000,
coredump,   data, coredump, ,        0x10000,
```

### 4MB Flash 无 factory 双 OTA（省一份 app 空间）
```csv
# Name,     Type, SubType,  Offset,  Size
nvs,        data, nvs,      0x9000,  0x6000,
otadata,    data, ota,      0xf000,  0x2000,
phy_init,   data, phy,      ,        0x1000,
ota_0,      app,  ota_0,    ,        1.5M,
ota_1,      app,  ota_1,    ,        1.5M,
littlefs,   data, littlefs, ,        0x80000,
coredump,   data, coredump, ,        0x10000,
```

### 4MB Flash 无 OTA 原型（最简单）
```csv
# Name,    Type, SubType,  Offset,  Size
nvs,       data, nvs,      0x9000,  0x6000,
phy_init,  data, phy,      0xf000,  0x1000,
factory,   app,  factory,  0x10000, 0x1C0000,
littlefs,  data, littlefs, ,        0x200000,
```

> 用哪个：menuconfig → Partition Table → Custom partition table CSV，指到该文件。

---

## 11. 烧录方式：区别与操作步骤

先分清两个概念：**烧录方式**指「用什么通道把数据写进 Flash」，**烧录内容**指「写的是哪个分区」。日常开发最常用的是「串口烧 app」，量产和 OTA 各有自己的通道与边界。

### 11.1 五种烧录方式一览

| 方式 | 通道 | 谁在跑 | 能烧什么 | 典型场景 |
|---|---|---|---|---|
| 串口烧录（UART download） | USB-UART | 芯片 ROM Bootloader | 全部（bootloader / 分区表 / app / 任意分区） | 开发日常、首次烧录、救砖 |
| USB-Serial-JTAG 烧录 | USB 原生 | 芯片 ROM Bootloader | 全部 | S3/C3 等带 USB-Serial-JTAG 的芯片，免外接串口芯片 |
| esptool 直接烧 | 同上（UART/USB） | 芯片 ROM Bootloader | 任意偏移的任意 bin | 单独烧某个分区、烧 ota_1、烧文件系统镜像 |
| Factory 工厂烧录 | 量产治具 | ROM Download Mode | 整片 Flash | 产线批量烧 |
| OTA 网络升级 | Wi-Fi / 以太网 | **你的 app 自己** | 只写 ota_x app 分区 | 产品上线后远程升级 |

⚠️ 关键边界：**OTA 只能升级 app，不能改分区表、不能改 bootloader、不能改 Flash size**。分区结构一旦出货就锁死了，前期必须留够。

### 11.2 串口烧录（日常主用）

**进入下载模式**：ESP32 需要 GPIO0 拉低时复位。多数开发板用 DTR/RTS 通过 USB-UART 的配套电路自动完成，所以 `idf.py flash` 直接就能烧；自动进不去时手动按住 BOOT 键、按一下 RESET 键、松开 BOOT，再执行烧录命令。

```bash
# 一步烧齐 bootloader + 分区表 + app（最常用）
idf.py -p /dev/ttyUSB0 -b 921600 flash

# 烧完自动开串口监视器（日常循环就这一条）
idf.py -p /dev/ttyUSB0 flash monitor

# 只烧 app（不覆盖 bootloader/分区表，改代码后最快）
idf.py -p /dev/ttyUSB0 app-flash

# 只烧某个分区（如文件系统镜像）
idf.py -p /dev/ttyUSB0 partition-table-flash
```

常用子命令与对应偏移（默认）：bootloader → 0x1000，分区表 → 0x8000，app → 分区表里第一个 app 分区（有 factory 烧 factory，无 factory 烧 ota_0）。

烧录失败排查顺序：
1. 端口名对不对（`ls /dev/tty*` 或设备管理器），串口驱动装没装（CP210x / CH340）
2. 波特率太高 → 降到 115200 再试
3. 板子没进下载模式 → 手动 BOOT+RESET
4. Flash size 配置与硬件不符 → menuconfig 改对后 `fullclean`
5. 供电不足（USB 线长/劣质）→ 换线或外部供电

### 11.3 USB-Serial-JTAG 烧录（S3 / C3 / C6 等）

这类芯片内置 USB Serial JTAG 控制器，一根 USB 线直连芯片的 USB_D-/USB_D+ 即可，不需要外接 UART-to-USB 芯片。

```bash
# 端口通常显示为 /dev/ttyACM0 或 COMx（设备名含 ESP32-S3 等）
idf.py -p /dev/ttyACM0 flash monitor
```

要点：
- 需要芯片 USB 口在数据线上（不是只供电的口），长按 BOOT 再复位可强制进入下载模式
- 驱动：Windows 上新版 ESP-IDF 安装器会装 USB Serial JTAG 驱动；Linux 一般免驱，注意用户加 `dialout` 组
- 除烧录外，这条 USB 口还同时提供 JTAG 调试与串口日志，一根线三用

### 11.4 esptool.py 直接烧（精细控制）

`idf.py` 底层就是调 esptool，需要指定偏移或烧裸 bin 时直接用它：

```bash
# 先确保 esptool 在 PATH 里，或用 python -m esptool
ESPTOOL=python -m esptool

# 单独烧 app 到 ota_1（无 factory 双 OTA 布局时手动写另一槽）
python -m esptool -p /dev/ttyUSB0 -b 921600 write_flash 0x210000 build/your_app.bin

# 单独烧 LittleFS 文件系统镜像
python -m esptool -p /dev/ttyUSB0 write_flash 0x3C0000 spiffs.bin

# 读回 Flash 做校验（安装包能否启动）
python -m esptool -p /dev/ttyUSB0 read_flash 0x10000 0x100000 factory_backup.bin

# 全擦（换分区表、清 otadata 残留时用）
python -m esptool -p /dev/ttyUSB0 erase_flash
```

偏移地址怎么来：`idf.py partition-table` 会把当前分区表打印成表格，含每项的 Offset 与 Size，照着填即可。

### 11.5 Factory 工厂烧录（量产）

产线不跑 `idf.py`，用 esptool 配合合并镜像一次写完：

```bash
# 先把 bootloader / 分区表 / app / 文件系统合成一个整片镜像
esptool.py merge_bin -o factory.bin \
    0x1000   build/bootloader/bootloader.bin \
    0x8000   build/partition_table/partition-table.bin \
    0x10000  build/your_app.bin \
    0x3C0000 build/spiffs.bin

# 产线治具一次烧完（地址 0 开始写整片）
esptool.py -p /dev/ttyUSB0 -b 921600 write_flash 0 factory.bin
```

要点：
- 合并镜像的偏移必须与分区表一致，改动分区表后要重新 merge
- 量产前确认 Flash size、分区表、Secure Boot / Flash Encryption 配置全部冻结，出货后这些改不了
- 需要唯一设备信息（MAC 后缀、序列号）时用 NVS 分区产线写入，不要写死在固件里

### 11.6 OTA 烧录（网络升级，只写 app）

```bash
# 命令行用 espota 类工具或自写脚本，本质是 HTTPS 拉固件写进 ota_x
# 代码侧最小流程：
esp_ota_handle_t handle;
const esp_partition_t *update_part = esp_ota_get_next_update_partition(NULL);
esp_ota_begin(update_part, OTA_SIZE_UNKNOWN, &handle);
esp_ota_write(handle, chunk_data, chunk_len);   // 循环写
esp_ota_end(handle);
esp_ota_set_boot_partition(update_part);         // 只改 otadata 里的指针
esp_restart();
```

要点：
- 只能写 ota_0 / ota_1，写不了 factory、bootloader、分区表
- 新固件启动后要主动调用 `esp_ota_mark_app_valid_cancel_rollback()`，否则开启回滚时会被判失败退回旧槽
- OTA 前先 `idf.py size` 确认固件没超过 ota 分区大小

### 11.7 方式选型口诀

| 你要做什么 | 用哪个 |
|---|---|
| 日常改代码、看日志 | `idf.py flash monitor` |
| 只改了逻辑、分区没动 | `idf.py app-flash`（最快） |
| 单独写 ota_1 / 写文件系统 / 读回校验 | `esptool.py write_flash` |
| S3/C3 单线直连开发板 | USB-Serial-JTAG（`idf.py -p /dev/ttyACM0 flash`） |
| 批量生产 | `merge_bin` + `write_flash 0 factory.bin` |
| 产品出货后升级 | OTA（只动 ota_x） |

### 11.8 与前面章节的衔接

- 改了 Flash size / 分区表 / target → 任何烧录方式之前先 `idf.py fullclean`
- 换分区表后旧的 otadata 可能指向已不存在的槽 → 烧前 `esptool.py erase_flash` 最干净
- 「无 factory 双 OTA」首次烧录：直接 `idf.py flash`，固件落 ota_0，Bootloader 见 otadata 全 0xFF 自动启 ota_0

---

## 12. UART 串口下载原理：EN 与 BOOT 时序

### 12.1 硬件前提

- **EN（CHIP_PU）**：芯片复位脚，**低电平复位、高电平运行**。必须 10kΩ 上拉到 3.3V，并对 GND 接 100nF 电容（产生上电复位延时）。悬空或电容缺失会随机进不了下载模式。
- **GPIO0（BOOT）**：采样脚。**复位释放（EN 上升沿）瞬间被 ROM 采样**：低 → 进入 UART 下载模式；高（或悬空被上拉）→ 从 Flash 正常启动。
- **GPIO2 / GPIO12**（部分芯片）：同为 strapping 脚，影响 Flash 电压与启动日志，通常不干预。
- **USB-UART 芯片**（CH340 / CP2102）引出 **DTR#、RTS#** 两个 Modem 控制脚，经两个 NPN（或一枚双管）反相驱动 EN 与 BOOT 脚，实现“自动下载”。

### 12.2 自动下载时序（DTR / RTS → EN / BOOT 脚）

典型电路：DTR 经反相驱动 EN，RTS 经反相驱动 BOOT 脚。esptool 按下列顺序翻转这两个引脚：

```
        ┌────────────────────────────────────────────────────────── 时间 →
 DTR    │‾‾‾‾‾‾‾‾‾‾\____________________/‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾
 RTS    │‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾\____________/‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾
        │                ↑             ↑
 EN     │‾‾‾‾‾‾‾‾\________/‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾
 BOOT 脚    │‾‾‾‾‾‾‾‾‾‾‾\__________/‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾
        │              │采样窗口│
        │  ①进入复位   ②释放EN  ③ROM采样BOOT 脚=0 → 下载模式
        │                                ④烧录完成复位 → BOOT 脚已高 → 正常启动
```

按步骤拆开：

1. **DTR=1, RTS=1** → EN=0、BOOT 脚=0，芯片处于复位态（拉住至少几 ms）
2. **DTR=0** → EN 释放（靠 10k 上拉升到高电平），**此时 RTS 仍为 1，BOOT 脚 保持低**
3. **EN 上升沿后约 30~50ms 窗口内**，ROM 采样 BOOT 脚 = 0 → 判定进入 UART 下载模式，从 UART0 发同步序列
4. esptool 回以同步包 `C0 00 08 24 ... C0`，波特率协商（先 115200，可切 921600）
5. 后续 `write_flash` 按分区偏移逐块写入，每块带校验
6. **RTS=0** → BOOT 脚 恢复高；烧录结束 esptool 再拉 EN 复位一次 → ROM 采样 BOOT 脚=1 → 从 Flash 正常启动新固件

> 关键：**BOOT 脚必须在 EN 上升沿之后继续保持低约 30~50ms**，提前释放就会被判为正常启动，表现为“Connecting...”超时。

### 12.3 手工烧录时序（逐引脚电平操作）

前提：自动下载电路失效（板子没接 DTR/RTS、三极管坏了、或 USB-UART 只接了 TX/RX/GND）。此时由你手工把 EN 与 BOOT 脚 拉到指定电平。

**下载模式脚不是所有芯片都叫 GPIO0**：

| 芯片 | 进下载模式需拉低的脚 | 常见板子丝印 |
|---|---|---|
| ESP32 / S2 / S3 | **GPIO0** | BOOT |
| ESP32-C3 / C6 | **GPIO9** | BOOT |
| ESP32-H2 | **GPIO8** | BOOT |

下面表中用 **BOOT 脚** 指代该芯片对应的 strapping 脚；不要只按 “GPIO0” 接线。

**引脚默认状态**（板子空闲、未做任何操作）：

| 引脚 | 电平 | 靠什么维持 |
|---|---|---|
| EN | 高（3.3V） | 10kΩ 上拉到 3.3V，并对 GND 接 100nF |
| BOOT 脚 | 高（3.3V） | 板载 10kΩ 上拉（部分板子有） |
| TXD/RXD | 空闲高 | UART 空闲态 |

**操作步骤：每一步的电平目标**

| 步 | 动作 | EN | BOOT 脚 | 说明 |
|---|---|---|---|---|
| ① | 把 BOOT 脚 拉低 | 高 | **低（0V，对 GND 短接）** | 用导线/跳线帽把 BOOT 脚 接 GND；此时 EN 仍为高，芯片还在跑 Flash 里的旧固件，不影响 |
| ② | 把 EN 拉低（复位） | **低（0V，对 GND 短接）** | 低 | EN 对 GND 短接 ≥ 1ms（电容放电）；芯片进入复位，CPU 停摆，所有 IO 回到高阻 |
| ③ | 释放 EN（关键窗口） | **回到高（松开短接，靠 10k 上拉升起）** | **仍保持低** | EN 上升沿后 ROM 开始采样 strapping 脚；BOOT 脚必须在这之后继续低 30~50ms |
| ④ | 保持 BOOT 脚 低 | 高 | 低 | 维持到 esptool 打出 `Connecting....` 并握手成功（出现 `Chip is ESP32...`） |
| ⑤ | 释放 BOOT 脚 | 高 | **回到高（断开 GND 短接）** | 握手完成后即可松开；此后 UART 下载协议接管，与 BOOT 脚 无关 |
| ⑥ | 烧写 | 高 | 高 | 执行 `idf.py flash` / `esptool.py write_flash ...`，ROM 按偏移写 Flash |
| ⑦ | 烧完复位启动 | **先低后高（短接 EN 到 GND 再松开）** | 高 | ROM 在 EN 上升沿采到 BOOT 脚=高 → 从 Flash 正常启动新固件 |

**电平时序图**

```
        ┌──────────────────────────────────────────────────────── 时间 →
 EN     │‾‾‾‾‾‾‾‾‾‾‾\_______/‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾\___/‾‾
 BOOT 脚    │‾‾‾‾‾‾‾\__________________/‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾
        │       ①      ②      ③       ⑤            ⑦
        │              └── ④ 保持低 ──┘
        │        ③ EN 上升沿：ROM 采样 BOOT 脚=0 → 进入 UART 下载模式
        │        ⑦ EN 上升沿：ROM 采样 BOOT 脚=1 → 从 Flash 启动
```

**硬件实现手段（任选一种）**

- 板载 BOOT / RESET 按键：按下 = 对应引脚对 GND 短接（等价于上面①②⑤⑦）
- 导线/跳线帽手工把 BOOT 脚、EN 分别短接到 GND
- 外接 USB-UART 的 DTR/RTS 经两个 NPN 反相驱动（自动电路，第 12.2 节）
- 万用表/示波器测点：EN 对 GND、BOOT 脚 对 GND；量不到低电平就是没真正拉下去

**常见错误与现象**

| 错误 | 现象 |
|---|---|
| 先拉 EN 低、后拉 BOOT 脚 低，且释放 EN 前就松了 BOOT 脚 | ROM 采到 BOOT 脚=高 → 跑旧固件，esptool 报 `Connecting...` 超时 |
| BOOT 脚 被外设（I2C/LED/电平转换）拉高，短接到 GND 也拉不动 | 同上，需断开外设 |
| EN 上拉电阻缺失、100nF 缺失 | EN 释放后上升沿抖动，采样不稳定，偶发进不去 |
| EN 低电平时间太短（<1ms，电容太小） | 复位不彻底，ROM 未重新采样 |
| 烧完没复位 | 串口无输出，看起来像“没烧上” |

### 12.4 ROM 侧的握手流程（esptool 视角）

| 阶段 | 芯片 ROM 行为 | esptool 动作 |
|---|---|---|
| 同步 | UART0 循环发出 `0x07` 同步字 | 回 `C0 00 08 24 00 ... C0` 同步应答 |
| 协商 | 接受波特率切换命令 | 发 `change_baud` → 切 921600（可降） |
| 识别 | 返回芯片型号与能力 | 读 `get_security_info`、Flash 容量 |
| 擦/写 | 按地址执行 `erase_flash` / `write_flash` | 分包发送，带 MD5 校验 |
| 结束 | 收到 `flash_finish` 复位 | 拉 EN 复位 → 正常启动 |

### 12.5 进不去下载模式的排查顺序

1. **USB 线只供电无数据** → 换数据线
2. **串口被占用**（另一个 monitor 没关） → 关掉占用进程
3. **EN 上拉/电容缺失** → 补 10kΩ + 100nF
4. **BOOT 脚 被外设拉高**（外接电路、电平转换） → 断开外设试
5. **波特率太高** → `idf.py -b 115200 flash`
6. **芯片已启用 Secure Download / 禁用 UART 下载** → 只能 JTAG 或恢复流程
7. 最后才怀疑芯片本身

### 12.6 与前面章节的衔接

- 第 11.2 的“进下载模式”就是本章时序的自动版本
- 第 5 章「无 factory 首次烧录」依赖这套时序把固件写进 ota_0
- 换分区表后 `erase-flash` 走同一条 UART 通道，同样需要进下载模式

---

## 10. 常见坑与决策口诀

### 坑
1. 改 Flash size / 分区表 / target 后必须 `fullclean`，必要时 `erase-flash`
2. otadata 固定 0x2000，别改；nvs 建议 ≥ 0x3000
3. app 分区起始地址须 0x10000 对齐（Offset 留空自动排最稳）
4. 所有分区总和 ≤ Flash size，超了编译报错
5. 量产定下分区表后，OTA 不能改分区表，前期就要留够
6. 无 factory 时两槽都坏只能串口重烧，没有「原厂兜底」

### 口诀
- **app**：factory / ota_x 固定枚举，按「要不要兜底、要不要 OTA」挑组合
- **data**：nvs 存键值、otadata 做 OTA 指针、phy 射频参数、FS 存文件、coredump 抓崩溃
- **初始化**：`set-target` 一次 + `menuconfig` 少量 + 分区表定方案，之后就是 `build && flash monitor`

---

## 13. IDF 代码结构与组件化

IDF 的代码结构围绕一个核心概念：**组件（Component）**。整个项目 = 若干组件 + 一份顶层 CMakeLists + 一份配置。

### 13.1 最小项目骨架（hello_world 级）

```
my_project/
├── CMakeLists.txt          # 顶层：声明项目名
├── sdkconfig               # menuconfig 生成
├── sdkconfig.defaults      # 可选：把 menuconfig 结果固化进仓库
├── partitions.csv          # 可选：自定义分区表（第 9 章）
└── main/                   # 特殊组件名，自动被编译链接
    ├── CMakeLists.txt
    └── app_main.c          # 入口（不是 main，是 app_main）
```

顶层 `CMakeLists.txt`（顺序不能乱）：

```cmake
cmake_minimum_required(VERSION 3.16)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(my_project)          # 项目名 = 最终 bin 名
```

`main/CMakeLists.txt`：

```cmake
idf_component_register(
    SRCS "app_main.c"        # 本组件的源文件
    INCLUDE_DIRS "."         # 对外暴露的头文件目录
)
```

`app_main.c`：

```c
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

static const char *TAG = "app";

void app_main(void)
{
    ESP_LOGI(TAG, "Hello ESP-IDF");
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
```

> 没有 `main()`，入口是 `app_main()`，由 IDF 启动代码在 FreeRTOS 调度器起来后调用。

### 13.2 组件化：项目长大后的标准结构

文件超过 3~5 个就该拆组件：

```
my_project/
├── CMakeLists.txt
├── partitions.csv
├── sdkconfig.defaults
├── main/
│   ├── CMakeLists.txt
│   └── app_main.c
└── components/                 # 项目私有组件目录（名字固定）
    ├── buzzer/
    │   ├── CMakeLists.txt
    │   ├── include/buzzer.h    # 对外公开头文件
    │   └── buzzer.c
    └── sensor/
        ├── CMakeLists.txt
        ├── Kconfig             # 可选：给 menuconfig 加本组件开关
        ├── include/sensor.h
        └── src/
            ├── sensor.c
            └── sensor_i2c.c
```

`components/buzzer/CMakeLists.txt`：

```cmake
idf_component_register(
    SRCS "buzzer.c"
    INCLUDE_DIRS "include"       # 公开：别人 #include "buzzer.h" 能找到
    REQUIRES driver              # 公开依赖（会传递给上游）
)
```

`components/sensor/CMakeLists.txt`：

```cmake
idf_component_register(
    SRCS "src/sensor.c" "src/sensor_i2c.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "src"      # 私有：内部头文件不暴露
    PRIV_REQUIRES driver i2cdev  # 私有依赖，不传递
    REQUIRES buzzer              # 公开依赖
)
```

### 13.3 三个必须分清的关键点

1. **`SRCS` 没列到的 .c 不会被编译**——文件放对目录还不够，必须登记。
2. **`REQUIRES` vs `PRIV_REQUIRES`**：`REQUIRES` 会向上传递（用于“我的公开头文件里 include 了别人”），`PRIV_REQUIRES` 只在本组件内部用、不传递。`freertos` / `log` / `heap` 等常用组件已自动加入，不必写。
3. **`INCLUDE_DIRS` vs `PRIV_INCLUDE_DIRS`**：前者对外可 `#include`，后者只有本组件源码能引。

> 忘记写依赖时的典型报错：`fatal error: driver/gpio.h: No such file or directory` —— 把 `driver` 加进 `PRIV_REQUIRES`。

### 13.4 Kconfig：让本组件的配置进 menuconfig

组件目录下放 `Kconfig`：

```
menu "Sensor Configuration"
    config SENSOR_I2C_ADDR
        hex "I2C address"
        default 0x68
    config SENSOR_ENABLE_LOG
        bool "Enable verbose log"
        default n
endmenu
```

保存后 `idf.py menuconfig` 里出现 **Component config → Sensor Configuration**，代码里用 `CONFIG_SENSOR_I2C_ADDR` 读取（自动生成到 `sdkconfig.h`）。

### 13.5 app_main 的固定套路

```c
void app_main(void)
{
    // 1. 初始化 NVS（Wi-Fi/BLE 依赖它；见第 6 章 nvs 分区）
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    // 2. 按需初始化 NETIF / 事件循环 / 外设
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    // 3. 启动业务：创建任务 / 起 Wi-Fi / 挂载 littlefs
    xTaskCreate(&my_task, "my_task", 4096, NULL, 5, NULL);

    // 4. app_main 返回后任务继续跑，别在这里 while(1) 阻塞
}
```

### 13.6 三种组件来源

- **`main/`**：项目必有的特殊组件，入口所在。
- **`components/`**：项目私有可复用组件，构建系统自动扫描。
- **`managed_components/`**：`idf.py add-dependency "espressif/xxx^1.2.3"` 从 ESP Component Registry 拉取的第三方组件，由组件管理器维护，不建议手改。

### 13.7 与前面章节的接口点

- `partitions.csv` 放项目根目录，menuconfig 里选 Custom 并指过去（第 4~6 章）
- `sdkconfig.defaults` 把 menuconfig 结果写成文件进仓库（第 3.7 节）
- NVS、littlefs 挂载、OTA 初始化都在 `app_main` 里做（第 6、11 章）

### 13.8 演进建议

- 原型期（≤5 个源文件）：全塞 `main/`，跑通再说
- 进入产品期：按“驱动 / 业务 / 通信 / 存储”拆 `components/`，`main/app_main.c` 只做初始化和任务编排

---

## 14. 真实项目架构与组件分层

教程里的目录是按“官方推荐”长出来的，真实公司项目的结构是被**多型号复用、交付节奏、产线烧录、OTA 回滚**等现实问题逼出来的。

### 14.1 依赖总图（依赖只允许向下）

```
                    ┌─────────────────────────┐
                    │  main/  (组装，不写业务)  │
                    └───────────┬─────────────┘
                                │
        ┌───────────────┬───────┴───────┬───────────────┐
        ▼               ▼               ▼               ▼
   ┌─────────┐   ┌──────────┐   ┌──────────┐   ┌──────────┐
   │  app    │   │  cloud   │   │   ota    │   │  diag    │
   │ 业务/FSM │   │ MQTT/云  │   │ 升级/回滚 │   │ 日志/自检 │
   └────┬────┘   └────┬─────┘   └────┬─────┘   └────┬─────┘
        │              │              │              │
        └──────────────┴──────┬───────┴──────────────┘
                               ▼
                    ┌──────────────────────┐
                    │ netmgr │ storage     │
                    │ 网络管理 │ NVS/FS/OTA态 │
                    └───────┬──────────────┘
                            │
                    ┌───────▼──────────────┐
                    │   bsp  (板级支撑/装配)  │
                    └───────┬──────────────┘
                            │
        ┌───────────────────┴───────────────────┐
        ▼                                       ▼
   ┌─────────────┐                      ┌────────────────┐
   │    hal      │───── 调用 ──────────▶│    drivers     │
   │ 板级抽象/接线 │                      │ 器件驱动(可复用) │
   └──────┬──────┘                      └────────┬───────┘
          │                                      │
          └──────────────┬───────────────────────┘
                         ▼
              ┌──────────────────────────┐
              │ IDF 内置：freertos/log/   │
              │ driver/nvs_flash/esp_…    │
              └──────────────────────────┘

   utils  ──── 横切层，任何层可依赖它，它不依赖项目内任何组件
```

**唯一一条硬规则**：箭头只能向下。`utils` 是唯一例外（横切、无依赖）。任何一次 `#include` 出现反向箭头，就是分层塌了。

### 14.2 仓库目录总览

```
acme_device_fw/
├── CMakeLists.txt              # 顶层：project()，只声明项目名
├── dependencies.lock           # 组件版本锁，进仓库
├── version.txt                 # 固件版本，CI 打 tag 写入
├── sdkconfig.defaults          # 基线配置（不区分芯片）
├── sdkconfig.defaults.esp32    # 型号差异（menuconfig 结果固化）
├── sdkconfig.defaults.esp32s3
├── partitions.csv              # 分区表（第 9 章产品级那份）
│
├── main/                       # 【组装层】入口 + 初始化编排
├── components/                 # 【项目私有组件】按域 / 按层分
│   ├── hal/                    # L1 板级抽象
│   ├── drivers/                # L1 器件驱动
│   ├── bsp/                    # L2 板级装配
│   ├── storage/                # L2 存储与 OTA 状态
│   ├── netmgr/                 # L2 网络管理
│   ├── cloud/                  # L3 云端协议
│   ├── ota/                    # L3 升级/回滚
│   ├── app/                    # L4 业务
│   ├── diag/                   # L4 诊断/自检
│   └── utils/                  # L0 横切工具
├── test/                       # 宿主端单测（Unity，不烧板）
├── tools/                      # 产线/CI 脚本，不进固件
├── docs/                       # 设计文档 / 分区表 / 烧录流程
└── .github/workflows/          # CI 矩阵编译 + 单测 + 打包
```

### 14.3 逐层职责 / 边界 / 接口 / 依赖

#### L0 `utils` — 横切工具

- **管**：CRC、base64、ringbuf、时间/心跳封装、日志宏、断言包装
- **不管**：任何业务概念、任何硬件、任何 IDF 组件之上的策略
- **接口**：`uint16_t acme_crc16(const uint8_t *d, size_t n);`
- **依赖**：只允许 IDF 的 `log` / `heap` / `freertos`，**禁止依赖项目内任何组件**

#### L1 `drivers` — 器件驱动（可复用）

- **管**：某一颗具体器件的寄存器、通信协议、上电时序、数据解析
- **不管**：这颗器件在哪个引脚、哪根 I2C、哪块板子上
- **接口**：只接**总线句柄 + 配置结构体**，不接 GPIO 编号

```c
// components/drivers/bme280/include/bme280.h
typedef struct { i2c_master_bus_handle_t bus; uint8_t addr; } bme280_cfg_t;
esp_err_t bme280_init(const bme280_cfg_t *cfg);
esp_err_t bme280_read(float *temp_c, float *hum_rh);
```

- **依赖**：IDF `driver` / `log` / `freertos`，**禁止依赖 hal / bsp / app**
- **复用判据**：这个目录能不能整个拷到下一个项目直接用？不能 → 混进了板级知识，该挪到 hal

#### L1 `hal` — 板级抽象（不可复用，知原理图）

- **管**：这块板子的接线事实：引脚分配、总线归属、供电使能、有效电平、默认状态、v1/v2 差异
- **不管**：器件寄存器、器件协议、业务语义
- **接口**：只暴露“板子能做什么”，不暴露“哪根脚”

```c
// components/hal/include/board.h
esp_err_t board_led_set(bool on);
esp_err_t board_relay_set(bool on);
esp_err_t board_sensor_power_enable(bool en);
i2c_master_bus_handle_t board_i2c_bus_get(void);   // 把“接线”交给 driver
```

- **差异实现**：`board_v1.c` / `board_v2.c` 共用同一份头文件，Kconfig `CONFIG_ACME_BOARD_V1=y` 决定编哪个
- **依赖**：IDF `driver` + `drivers`（hal 负责把总线塞给 driver 并调用它的 init），**禁止依赖 bsp / storage / app**

> **hal 与 drivers 的边界一句话**：代码里出现**寄存器名 / 器件命令字** → 属于 drivers；出现 **GPIO 编号 / 电源电压 / 板子版本 / 有效电平** → 属于 hal。

hal 把“接线”与“驱动”缝起来的例子：

```c
esp_err_t board_sensor_init(void)
{
    board_sensor_power_enable(true);                     // hal 的活：开电源
    i2c_master_bus_handle_t bus = board_i2c_bus_get();  // hal 的活：哪根 I2C
    bme280_config_t cfg = { .bus = bus, .addr = 0x76 };
    return bme280_init(&cfg);                            // drivers 的活：跟器件说话
}
```

#### L2 `bsp` — 板级装配（顺序收敛）

- **管**：把 hal + drivers 的**初始化顺序、上电时序、失败重试**收敛成一次 `bsp_init()`
- **不管**：器件内部逻辑、业务规则
- **接口**：`esp_err_t bsp_init(void);`
- **依赖**：hal + drivers，**业务只调 bsp，不直接调 hal/drivers 的 init**

#### L2 `storage` — 存储与 OTA 状态（封装第 4~9 章）

- **管**：NVS 读写、littlefs 挂载（失败自动格式化重试）、coredump 读取、OTA 槽切换与回滚确认、factory 回退；上层不认识 `nvs_open` / `esp_ota_set_boot_partition`
- **不管**：数据“含义”（SSID 是否合法、阈值是否合理由 app 判）

```c
esp_err_t acme_kv_set_str(const char *key, const char *v);
esp_err_t acme_kv_get_str(const char *key, char *buf, size_t n);
esp_err_t acme_fs_mount(void);
esp_err_t acme_ota_begin(void);
esp_err_t acme_ota_commit_and_reboot(void);  // 含 mark_app_valid_cancel_rollback
esp_err_t acme_factory_reset(void);          // 清 NVS + 切回 factory（第 5 章）
```

- **依赖**：`nvs_flash` / `littlefs` / `esp_ota_ops` / `esp_partition`，**禁止依赖 app / cloud / netmgr**

> 前面讲过的分区表、otadata 为什么 8KB、无 factory 首次烧哪、烧完怎么复位，在真实项目里就是被这一层封起来。业务同事调 `acme_ota_commit_and_reboot()`，不用知道 otadata 长什么样。

#### L2 `netmgr` — 网络管理

- **管**：Wi-Fi 配网（SoftAP / 蓝牙配网）、断线重连、IP 事件、事件组同步“网络就绪”
- **不管**：MQTT 报文、业务心跳

```c
esp_err_t netmgr_start(void);
bool      netmgr_is_connected(void);
EventGroupHandle_t netmgr_event_group(void);   // 暴露 NET_CONNECTED bit
```

- **依赖**：`esp_wifi` / `esp_netif` / `esp_event` / storage

#### L3 `cloud` — 云端协议

- **管**：MQTT/TLS 连接、证书、上下行 topic、协议 buffer（nanopb / protobuf）、上行数据封装
- **不管**：OTA 落盘细节（交给 ota 层）、网络是否连通（等 netmgr 事件）

```c
esp_err_t cloud_start(void);
esp_err_t cloud_publish_telemetry(const acme_telemetry_t *t);
```

- **依赖**：netmgr + storage + utils，**禁止依赖 app / ota**

#### L3 `ota` — 升级与回滚决策

- **管**：从 cloud 拿固件 URL → 下载 → 校验 → 写 ota_x → 回滚确认；与 cloud 分开放，换云厂商不动 OTA 逻辑
- **接口**：`esp_err_t ota_check_and_apply(void);`（内部调 storage 的 `acme_ota_*`）
- **依赖**：cloud + storage + utils

#### L4 `app` — 业务层

- **管**：状态机 + 业务规则：采集周期、告警阈值、联动策略、上报节拍
- **不管**：引脚、寄存器、分区、MQTT 报文格式
- **接口**：只有启动入口 `void app_fsm_start(void);`
- **依赖**：hal/bsp + storage + netmgr + cloud + ota + utils
- **可单测铁律**：app 层禁止直接调 `gpio_set_level` / `i2c_*` / `nvs_*`，必须经 hal / storage，这样单测里把 hal 打桩即可在宿主端跑

#### L4 `diag` — 诊断与自检

- **管**：产线自检、coredump 读取上传、远程日志、版本信息
- **依赖**：storage + cloud + hal

#### `main` — 组装层（不写业务）

只干三件事，真实项目里 **≤ 50 行、没有 `while(1)`**：

```c
void app_main(void)
{
    ESP_LOGI(TAG, "ACME FW %s board=%s", ACME_FW_VERSION, CONFIG_ACME_BOARD_NAME);
    ESP_ERROR_CHECK(bsp_init());
    ESP_ERROR_CHECK(acme_storage_init());
    ESP_ERROR_CHECK(netmgr_start());
    app_fsm_start();
}
```

### 14.4 依赖矩阵（✅ 允许向下 / ❌ 禁止）

| 组件 | 可依赖（下向） | 禁止依赖 |
|---|---|---|
| main | bsp / storage / netmgr / cloud / ota / app / diag | 无（最上层） |
| app | hal,bsp,storage,netmgr,cloud,ota,utils | 直接调 drivers |
| cloud | netmgr, storage, utils | app / ota |
| ota | cloud, storage, utils | app |
| netmgr | storage, utils | app / cloud |
| storage | nvs_flash, littlefs, esp_ota_ops, utils | app / cloud / netmgr |
| bsp | hal, drivers, utils | storage 及以上 |
| hal | drivers, IDF driver, utils | bsp / storage / app |
| drivers | IDF driver/log/freertos | hal / 项目内任何组件 |
| utils | IDF log/heap/freertos | 项目内任何组件 |

循环依赖三个常见来源：① driver 里 include 了 hal；② storage 里 include 了 app（为了拿个枚举）；③ cloud 和 ota 互相 include。解法都是把公共定义下沉到 utils 或独立的 `xxx_proto` 组件。

### 14.5 组件目录模板

```
components/<name>/
├── CMakeLists.txt
├── Kconfig                 # 本组件功能开关，进 menuconfig
├── include/<name>.h        # 唯一对外头文件目录
├── src/
│   ├── <name>.c
│   └── <name>_internal.h   # 私有头文件
└── test/
```

```cmake
idf_component_register(
    SRCS "src/foo.c" "src/foo_bar.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "src"
    PRIV_REQUIRES driver nvs_flash
    REQUIRES utils
)
```

### 14.6 “这行代码该放哪层”判据清单

> **三句话总纲（先背这个再看清单）：**
>
> - **drivers**：这颗**芯片**怎么说话（真值表、协议）——换板子不换
> - **hal**：这块**板子**有什么、怎么用（引脚、电平）——换板子就换
> - **bsp**：这台**设备**怎么开机（顺序、等待、失败策略）——换开机流程才换
>
> 另一个运行时判据：hal 的函数在运行期间被反复调用（`board_led_set` 随时有人调）；bsp 只有 `bsp_init()`，开机调一次之后再没人碰——**hal 是资产清单，bsp 是开机流程单**，时序 delay 只会出现在后者。小项目可以先不建 bsp（main 直调 `board_init()`），等 board_init 里开始堆 delay / 重试 / 多种开机模式时再拆。


- 出现**器件寄存器名 / 命令字 / 协议时序** → `drivers`
- 出现 **GPIO 编号 / 电压 / 有效电平 / 板子版本 / 原理图事实** → `hal`
- 出现**初始化顺序 / 上电时序编排** → `bsp`
- 出现 `nvs_open` / `esp_ota_*` / `littlefs` / 分区名 → `storage`
- 出现 `esp_wifi_*` / 配网 / 重连 / 网络事件组 → `netmgr`
- 出现 MQTT topic / TLS / 协议字段 → `cloud`
- 出现 OTA 下载 / 校验 / 回滚策略 → `ota`
- 出现 **阈值 / 周期 / 状态机 / 业务联动** → `app`
- 出现 crc / base64 / ringbuf 等无状态工具 → `utils`
- **`app_main` 里超过 50 行或出现 `while(1)`** → 结构错了，业务漏到 main 了

### 14.7 多型号 / 多客户如何在同一个 repo 共存

- **芯片差异**：`sdkconfig.defaults.esp32` / `.esp32s3`，CI 里 `set-target` 后拷对应文件
- **板级差异**：Kconfig 选 `CONFIG_ACME_BOARD_V1/V2` → hal 编对应 `board_v*.c`
- **客户定制**：建 `components/cloud_customer_a/`，Kconfig 选 cloud backend，主流程不动
- **版本与产线**：`version.txt` 进固件；`tools/merge_factory.py` 出整片镜像（第 11.5 节）；`tools/burn_sn.py` 把序列号写进 NVS

### 14.8 演进节奏（别一次性铺开）

| 阶段 | 结构 |
|---|---|
| 原型（≤5 文件） | 全塞 `main/`，别拆 |
| 双板 / 换器件 | 先拆 `hal` + `storage`（最值回票价） |
| 上产线 / 多人 | 补齐 `netmgr` `cloud` `ota` `app` `diag` + `test/` `tools/` `docs/` `CI` |

### 14.9 与前面章节的闭环

- 分区表 & sdkconfig → 仓库根目录文件，进 git（第 2、4~9 章）
- otadata / OTA 回滚 / factory 回退 → `storage` 层封装（第 5、7 章）
- 烧录方式与时序 → `tools/` 脚本 + `docs/`（第 11、12 章）
- menuconfig 配置 → `sdkconfig.defaults*` 固化（第 3 章）
- 启动流程 → `main/acme_main.c` 里那几行初始化（第 8 章）

业务同事调 `board_led_set()` 和 `acme_kv_get()` 就行，不用知道 EN 上升沿在采哪个脚。
