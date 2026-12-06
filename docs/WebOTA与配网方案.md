# iAir 固件方案：双 OTA 分区 + 网页升级 + 配网状态机

> 结论先行：**iAir 要做浏览器上传固件的 Web OTA**（解决 HomeKit 无 OTA 的问题），因此分区表从"单 factory"改为**双 OTA 槽**；配网（SoftAP 劫持）与 OTA 上传页分属设备两个 Wi-Fi 状态，由 `netmgr` 状态机统一管理，互不冲突。

---

## 1. 需求与决策

| 需求 | 决策 |
|---|---|
| HomeKit 无 OTA 通道 | 自建 Web OTA：电脑/手机浏览器选本地固件上传，设备写入另一 OTA 槽后重启 |
| 浏览器上传需要网页 | 网页放 LittleFS（改页面不用重编固件；也可先嵌入固件二进制起步） |
| OTA 写入侧不变的要求 | 必须有 `ota_0 + ota_1 + otadata` 三分区（Web 上传只换下载通道，写入逻辑同 HTTP OTA） |
| 配网与 OTA 是否冲突 | 不冲突：配网在 SoftAP 状态，OTA 在 STA 局域网状态（见第 3 节） |

**开发节奏**：分区表现在就定双 OTA 版（改表 = 全片重擦，越晚越疼）；Web OTA 功能本身排在 HAP 跑通之后做。

---

## 2. 分区表（4MB，双 OTA 定稿）

```
0x9000   nvs       0x10000 (64K)      → 0x19000    Wi-Fi凭据 + HAP密钥 + 红外码索引
0x19000  otadata   0x2000  (8K)       → 0x1B000    OTA 启动指针（双扇区备份，勿改小）
0x1B000  phy_init  0x1000  (4K)       → 0x1C000    射频校准
0x20000  ota_0     1.75M   (0x1C0000) → 0x1E0000   ← 0x1C0000 对齐 pad 到 0x20000
0x1E0000 ota_1     1.75M              → 0x3A0000
0x3A0000 littlefs  0x60000 (384K)     → 0x400000    ← 正好顶满 4MB
```

`partitions.csv`：

```csv
# Name,    Type, SubType, Offset,  Size
nvs,       data, nvs,     0x9000,  0x10000,
otadata,   data, ota,     ,        0x2000,
phy_init,  data, phy,     ,        0x1000,
ota_0,     app,  ota_0,   ,        1.75M,
ota_1,     app,  ota_1,   ,        1.75M,
littlefs,  data, littlefs, ,       0x60000,
```

- 槽 1.75M：HAP 固件预计 1.5~1.8MB，有余量但不奢侈；**第一个固件编出来后跑 `idf.py size` 复核**，超了砍 littlefs
- 无 factory：首次 `idf.py flash` 落 ota_0，otadata 全 0xFF 时 bootloader 自动启 ota_0
- 顶部正好用满：这次每个成员都是真实需求（OTA×2、网页+码库 FS），不是为满而满

---

## 3. Wi-Fi 两状态模型（配网 vs OTA 不冲突的原理）

```
┌──────────────────────────────────────────────┐
│ 状态一：未配网（首次开机 / 恢复出厂后）         │
│ 设备自己当热点（SoftAP："iAir-XXXX"）          │
│ 手机连热点 → 假DNS劫持任意域名 → 配网页         │
│ 选家里 WiFi 输密码 → 存 NVS → 重启进状态二      │
└──────────────────────────────────────────────┘
                     ▼
┌──────────────────────────────────────────────┐
│ 状态二：已配网（日常运行）                      │
│ 设备 STA 连家里路由器，拿局域网 IP              │
│ 同一路由器下的电脑/手机访问 http://设备IP/       │
│ → OTA 上传页                                  │
└──────────────────────────────────────────────┘
```

| | 配网页 | OTA 页 |
|---|---|---|
| 设备状态 | SoftAP（未配网） | STA（已配网） |
| 客户端怎么到达 | 连设备热点，被 captive portal 劫持 | 同一路由器下直接访问设备 IP |
| 可否同一 HTTP server | 可以：按当前状态决定给哪个页面 | |

**边界情况（硬件已预留）**：
- 已配网但连不上路由器（改密码/换环境）→ **GPIO9 按键长按**清 NVS 凭据，回状态一重新配网
- 开发时想强制进配网模式 → 按键短按或调试命令手动切状态

---

## 4. netmgr 状态机（架构落点）

按《ESP-IDF开发流程与分区表详解》第 14 章，两状态收敛在 `netmgr` 组件，上层只问不断：

```c
esp_err_t netmgr_start(void);          // 内部判断：NVS 有凭据→STA；没有→SoftAP配网
bool      netmgr_is_connected(void);
// 状态迁移：配网成功→存NVS→重启 | GPIO9长按→清NVS→回配网
```

- 上层（OTA 页、HomeKit）不关心当前模式，仅在 `netmgr_is_connected() == true` 时干活
- 依赖：`esp_wifi` / `esp_netif` / `esp_event` / storage（读写凭据）

---

## 5. Web OTA 实现要点（做到时再看）

1. **流程**（= 文档 11.6 加一个 HTTP upload handler）：
   收到上传 → `esp_ota_begin()` → 分块 `esp_ota_write()` → `esp_ota_end()` 校验 → `esp_ota_set_boot_partition()` 改 otadata 指针 → `esp_restart()`
2. **重启后必须 `esp_ota_mark_app_valid_cancel_rollback()`**，否则开了回滚的 bootloader 判新固件失败，切回旧槽（"升级了又弹回去"的灵异现象）
3. **上传页加最简鉴权**（固定 token/密码）——否则局域网内任何人都能刷你的设备
4. 上传大小要校验 ≤ 槽容量，且校验固件 magic/芯片型号，防止刷错 bin
5. 设备 IP 不好找的话用 **mDNS**（`iair.local`）

---

## 6. 与其他文档的衔接

- 分区表依据：《ESP-IDF开发流程与分区表详解》第 5、6、9、11.6 节（otadata 为何 8KB、无 factory 首次烧哪、OTA 只能动 ota_x）
- 硬件依据：《红外遥控接入homekit方案》GPIO9 按键（长按恢复出厂）、ESP32-C3-WROOM-02-N4（4MB Flash、USB Serial/JTAG 烧录）
- 开发顺序：blink/串口 → ADC电量+LED → RMT红外 → netmgr配网 → HAP → **Web OTA（本文档）** → 红外码库落 LittleFS
