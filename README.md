# 温度哨兵 TempGuard

一块 ESP32-S3 做的温控开关：本地闭环控温 + 手机网页调参 + **小智语音直连**（固件内置 MCP 客户端，不需要电脑当中转）。

不是空调控制器，是「智能钥匙」——套在风机、排风扇、加热器、压缩机保护回路前面，按温度决定通断。

```
SHT30 测温 → 滞回判断 → 继电器通断 → 屏幕显示
                    ↘ WiFi 网页 / 小智语音
```

---

## 特性

- **本地闭环，断网照跑**：温度采样、滞回判断、继电器动作全在板内，WiFi 断了不影响控温
- **2℃ 滞回**（可调 0.5~10℃）：避免继电器在阈值附近反复吸合
- **手机网页调参**：连上同一 WiFi，浏览器开设备 IP 即可看实时值、改阈值、强制开/关/自动，断电不丢
- **扫码式配网**：连不上就自己开热点 `TempGuard-Setup`，手机连上自动弹配网页，扫附近 2.4G 网络，换路由器不用重烧
- **中文彩屏**：16×16 点阵中文内嵌，零额外字库、零运行时解析
- **语音控制**：固件自己连小智云端 MCP（JSON-RPC over WebSocket over TLS），电脑可以关机
- **断电自愈**：上电自动重连 WiFi + MCP，实测重启后 14 分钟内恢复

---

## 硬件

| 部件 | 型号 / 规格 | 备注 |
|---|---|---|
| 主控 | ESP32-S3 DevKit N16R8 | 16MB Flash / 8MB OPI PSRAM |
| 屏幕 | ST7789 240×320 SPI，8 针 | 常见 2.0~2.4 寸 IPS，GMT024 类 |
| 温湿度 | SHT30（I²C，0x44） | 精度 ±0.3℃，比 DHT 系列稳得多 |
| 继电器 | 1 路 5V 光耦隔离模块 | 10A 触点，跳线选**高电平触发** |
| 按键 | 4 脚轻触 ×1 | 手动切换 自动/强制开/强制关 |
| 电源 | 5V/1A 以上适配器 | 板子 USB 口或 5V 引脚 |

> 成本约 40~60 元（不含外壳）。

### 接线

| 屏（8 针） | ESP32-S3 | 说明 |
|---|---|---|
| 1 GND | GND | |
| 2 VCC | **3V3** | 见下方「5V 引脚陷阱」 |
| 3 SCL | GPIO12 | SPI 时钟 |
| 4 SDA | GPIO11 | SPI MOSI，**不是 I²C** |
| 5 RES | GPIO8 | |
| 6 DC | GPIO9 | |
| 7 CS | GPIO10 | |
| 8 BL | GPIO7 | 高电平点亮 |

| 其它 | ESP32-S3 |
|---|---|
| SHT30 SDA | GPIO4 |
| SHT30 SCL | GPIO5 |
| SHT30 VCC | 3V3 |
| 继电器 IN | GPIO16 |
| 按键 | GPIO17 → GND（内部上拉，低有效） |
| 继电器 DC- | GND（**必须共地**） |

**⚠ 两个非踩不可的坑：**

1. **板上 `5V` / `VIN` 引脚只进不出**。很多 ESP32-S3 开发板有防反灌二极管，实测这两个脚对外输出接近 0V，只有 `3V3` 有电。屏的 VCC 走 3V3 亮度完全够。
2. **继电器 5V 线圈必须独立 5V 供电**，别从板子取。且两路 5V 绝不能并联，GND 必须共地。

**禁止使用的引脚**：GPIO0/3/45/46（strapping）、GPIO19/20（USB）、GPIO26~37（Flash/PSRAM 占用）。

---

## 编译与烧录

### 1. 开发板配置（FQBN）

```
esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,PartitionScheme=huge_app,UploadSpeed=921600
```

Arduino IDE 里对应：`ESP32S3 Dev Module` + `OPI PSRAM` + `16MB Flash` + `Huge APP (3MB No OTA/1MB SPIFFS)`。

> 必须选 **Huge APP**。默认分区只有 1.2MB，这个固件 1.24MB 直接装不下。

### 2. 依赖库

| 库 | 版本 | 用途 |
|---|---|---|
| TFT_eSPI | 2.5.43 | 屏幕驱动 |
| Adafruit SHT31 | 最新 | 温湿度 |
| WebSockets | 2.7.2 | MCP 的 WebSocket 层 |
| ArduinoJson | 7.4.3 | MCP 的 JSON 解析 |

`DNSServer` / `WiFi` / `WebServer` / `Preferences` 是 ESP32 板包自带的，不用装。

### 3. TFT_eSPI 必须改三处

不要改库根的 `User_Setup.h`，而是在 `User_Setups/` 下新建一个 setup 文件，用 `User_Setup_Select.h` 引用它。三处配置少一个都出问题：

**① 必须开 `USE_FSPI_PORT`**

```c
#define USE_FSPI_PORT
```

不开的话，ESP32-S3 的 `FSPI` 宏等于 0，库会走到错误的 SPI 通道，表现为**上电无限重启**，串口报 `StoreProhibited` / `EXCVADDR 0x10`。

**② `TFT_MISO` 不能填 `-1`**

```c
#define TFT_MISO 13
```

S3 的芯片头文件里 `-1` 会被换算成 MOSI 同一个脚，导致屏幕初始化卡在第一步。给一个真实存在但悬空的脚（本机用 13）。

**③ 颜色顺序必须显式写 `TFT_BGR`**

```c
#define TFT_RGB_ORDER TFT_BGR
```

`ST7789_Defines.h` 的逻辑是：**没定义这个宏、又没定义 `CGRAM_OFFSET` 时，默认走 RGB**——不是很多人以为的 BGR。本项目的屏正好是 BGR，所以必须显式写。不写的话表现为红蓝互换：红色显示成蓝色、黄色显示成青色。

### 4. 反色要在代码里关

`Setup` 文件里的 `#define TFT_INVERSION_ON` / `TFT_INVERSION_OFF` 对这个驱动**不起作用**——`ST7789_Init.h` 初始化时无条件发了一条 `ST7789_INVON`（开反色），不读那个宏。如果屏是「黑底显示成白底、白字变黑字」，在 `tft.init()` 后面加一句：

```c
tft.init();
tft.invertDisplay(false);   // 内部连发两次 INVOFF，库注释自认单发不可靠
```

### 5. 配置 MCP 接入点

复制模板并填入自己的地址：

```bash
cp src/mcp_secret.h.example src/mcp_secret.h
```

```c
#define MCP_ENDPOINT "wss://api.xiaozhi.me/mcp/?token=<你的token>"
```

`src/mcp_secret.h` **已被 `.gitignore` 排除，永远不会被提交**。删掉这个文件，固件自动退化为「不启用 MCP」，照样能编译、能控温——`temp_fan.ino` 里用的是 `#if __has_include` 加 `#ifndef MCP_ENDPOINT` 兜底。

不想用语音？把 `temp_fan.ino` 顶部的 `#define MCP_ENABLE 1` 改成 `0` 即可。

---

## 网页接口

设备连上 WiFi 后，屏幕和串口都会打印 IP，浏览器直接访问：

| 路径 | 作用 |
|---|---|
| `/` | 主页面：实时温度、阈值、三个控制按钮 |
| `/api/state` | JSON 状态（供脚本或 MCP 调用） |
| `/api/status` | 同上，精简版 |
| `/api/mcp` | MCP 连接状态：`up` / `up_s` / `rx` / `tx` / `calls` / `heap` |
| `/fan/on` `/fan/off` `/fan/auto` | 强制开 / 强制关 / 恢复自动 |
| `/thresholds?on=26&off=24` | 改阈值（写入 NVS，断电不丢） |
| `/api/simulate?temp=31` | 注入模拟温度（仅 `DEMO_MODE 1`），`?off=1` 恢复真实传感器 |
| `/wifi` | 重新配网页 |

### 滞回逻辑（容易误判成 bug）

```c
if (fanOn) shouldOn = (temp > cfgOff);   // 已开：只看停止值
else       shouldOn = (temp > cfgOn);    // 未开：只看启动值
```

「输出 ON」表示**继电器当前是通的**，是一种状态，不是触发条件。所以温度回落到两个阈值之间时，它会**保持**原来的状态——这是滞回的本意。

例：阈值 30 / 24，当前 27℃ 且继电器已开 → 继续开（高于 24）。若此时把启动值改成 32，它也不会关，因为已经开着的情况下根本不看启动值。想让它立刻关，先「强制关」再点「自动」。

---

## 语音控制（MCP）

固件内置 MCP 客户端，上电 → 连 WiFi → 拿到 IP 后自动起一个独立 FreeRTOS 任务连云端，**不需要电脑、不需要树莓派**。

### 五个工具

| 工具 | 作用 |
|---|---|
| `get_status` | 读温度、湿度、输出状态、模式、阈值 |
| `force_on` | 强制开启 |
| `force_off` | 强制关闭 |
| `set_auto` | 恢复自动 |
| `inject_temp` | 注入模拟温度（演示用） |

### 协议要点（实测，不是照文档猜的）

- `protocolVersion` = **2024-11-05**
- 握手顺序：`initialize` → `notifications/initialized`（无 id，不用回）→ 云端**主动**发 `tools/list`
- 云端会发 `ping`，必须回 `{}`，不回会被踢
- `tools/call` 的响应必须是三件套：`content[{type:"text",text}]` + `structuredContent` + `isError`，少 `structuredContent` 有风险
- 工具定义（`src/mcp_tools.h`）直接从实测报文导出，不手写，保证和云端预期一致

### 三条硬约束

1. **工具回调绝不走 HTTP 回环**。`WebServer` 是单线程，`handleClient()` 在 `loop()` 里跑，MCP 任务去请求 `127.0.0.1` 会互相等死。必须直接调内部函数 `setFan()`、直接读 `tempFiltered`。
2. **TLS 握手放在独立任务**（16KB 栈，core 0），否则 2~5 秒的握手会卡住 2 秒采样和刷屏。
3. **同一个 token 只能有一个客户端**。切回电脑桥之前，必须先停掉固件侧的 MCP，否则两边互踢。

---

## 实测数据

| 项目 | 结果 |
|---|---|
| 固件体积 | 1,244,096 B / 39%（app 分区 3MB） |
| RAM 占用 | 47,788 B / 14% |
| TLS 常驻开销 | ≈46KB heap（连上就固定，不随时间增长） |
| 连续在线 | **2.41 小时零掉线**（`up_s` 517→8662 单调无归零） |
| 掉线 / 重连 / 重启 | **0 / 0 / 0** |
| heap 波动 | 202,380~202,640（幅度 **260 字节**，趋势 +0.08 B/分钟） |
| 语音调用 | 5 次 `tools/call` 全部成功 |

采样脚本见 `mcp_watch.py` 思路：每 60 秒轮询 `/api/mcp`，用 `up_s` 是否归零判断有无重连——比看 `up` 布尔值可靠得多（重连成功时 `up` 一直是 true，看不出断过）。

---

## 目录

```
温度哨兵/
├─ README.md
├─ LICENSE
├─ src/
│  ├─ temp_fan.ino            主固件（约 1700 行）
│  ├─ mcp_tools.h             MCP 工具定义（从实测报文导出）
│  └─ mcp_secret.h.example    token 模板（真文件不进仓库）
├─ docs/
│  ├─ 接线与引脚.md
│  └─ MCP协议实现.md
└─ 哨兵接线图.svg
```

---

## 已知限制

- **不是工业级**。单点开环测温、继电器通断无调功，关键工艺场合需要冗余或改用 PLC + 专业温控器。
- **单传感器**。SHT30 装在板上，测的是板子附近空气温度；测冷库/管道要另接探头或延长线。
- **无外壳**。目前是面包板 + 杜邦线状态，长期运行建议做外壳并焊死接线。
- **5V 与 3V3 混用需谨慎**。屏和传感器走 3V3，继电器线圈走独立 5V，两者 GND 必须共。
- 语音 token 有效期一年（`exp` 在 JWT 里写着），到期需要换新 token 重新烧录。后续版本应该改成网页配置 + NVS 存储。

---

## 许可

MIT，见 `LICENSE`。
