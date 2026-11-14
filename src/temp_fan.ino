/*
 * temp_fan.ino —— 智能风扇哨兵 v4.1 + 实验台模式  (2026-11-11)
 * ─────────────────────────────────────────────────────────────────────
 * 场景: SHT30 测进风温湿度, >26℃ 开 / <24℃ 关 (2℃ 滞回), 本地闭环;
 *       小智云端通过 MCP / HTTP 查询与语音开关。
 *
 * ★★ v4.1 两项新增 (2026-11-11)
 *   ① WiFi 扫描配网: 上电自动连 NVS 里已保存的网络; 连不上或没配过就开热点
 *      TempGuard-Setup, 手机连上开 192.168.4.1 自动跳配网页 -> 扫描附近
 *      2.4GHz 网络列表 -> 点选填密码 -> 存 NVS -> 连上后屏上/网页/串口
 *      明确提示「联网成功 OK」。换路由器不用重烧。
 *      ★ 铁律: 全程非阻塞。没有任何 while/delay 等网, 测温/按键/继电器/
 *        刷屏在任何网络状态下都照常跑 (旧 v4 的 20 秒阻塞已彻底删除)。
 *      重新配网入口: 网页「重新选网」/ 串口发 WIFIRESET / 按住 GPIO17 上电。
 *   ② 中文显示: 固定中文标签用离线生成的 16x16 点阵位图, 内嵌本文件;
 *      零新库、零 UTF-8 运行时解析、零字体表查表。数字/IP/时间仍用内置字体。
 *
 * 硬件 v4 引脚 (禁用: 0/3/45/46 strapping, 19/20 USB, 26~37 Flash/PSRAM):
 *   彩屏 SCL12 SDA11 CS10 DC9 RST8 BL->GPIO7(板载驱动, 直连) VCC5V
 *   SHT30 SDA4 SCL5 VCC3V3
 *   继电器 IN16 (跳线设 H / 高电平触发)   按键17 -> GND
 *   GPIO15 对照 LED / GPIO14 短鸣蜂鸣器 (均可选, 本阶段未接)
 *
 * 库: TFT_eSPI、Adafruit SHT31、DNSServer(板包自带)。
 *   TFT_eSPI 本机已用 User_Setups/Setup301_TempGuard_ST7789_240x320.h 配好,
 *   ★ 不要再改库根 User_Setup.h, 程序只用 setTextSize() + drawBitmap()。
 *
 * ★ 阶段性接线范围: 本轮只验到「继电器能动作」
 *   限流电阻未齐 -> 触点侧 COM/NO 空载, 不接外接 LED / 蜂鸣器
 *   线圈动作由模块自带状态灯 + 万用表 Ω 档量 COM<->NO 通断验证
 *   烧录与验收见 `烧录准备与阶段4验收卡_2026-11-11.md`
 * ─────────────────────────────────────────────────────────────────────
 */

#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>   // ESP32 板包自带: 配网热点自动弹窗
#include <Wire.h>
#include <SPI.h>
#include <Preferences.h>
#include <time.h>
#include <TFT_eSPI.h>
#include <Adafruit_SHT31.h>

// ==================== ⓪ MCP 客户端开关（桥搬进哨兵）====================
// 1 = 固件自己连 wss://api.xiaozhi.me/mcp/ ，电脑那台桥可以关掉。
// 0 = 老办法：电脑跑 讲古MCP\启动小智桥.bat。
// 关掉的最快方式：把 src\mcp_secret.h 删掉（无 endpoint 即不启动任务），不用改本宏。
#define MCP_ENABLE 1
#if MCP_ENABLE
  #include <WebSocketsClient.h>   // 2.7.2：空 fingerprint 时库内部自动 setInsecure()
  #include <ArduinoJson.h>        // 7.4.3
#endif

// ==================== ① WiFi 配网 (v4.1) ====================
// 本版源码里【不存密码】: 凭据由配网页写入 ESP32 的 NVS, 换路由器不用重烧。
// 下面两行是可选的「出厂预置」: 留空 = 首次开机直接进配网热点。
// ⚠ 若填了就会原样编译进 .bin (strings 一搜就有); 只在批量烧录/免配网时才用。
#define WIFI_SSID       ""
#define WIFI_PASSWORD   ""

#define WIFI_AP_NAME             "TempGuard-Setup"  // 配网热点名 (开放, 只开几分钟)
#define WIFI_CONNECT_TIMEOUT_MS  12000             // 连网超时 -> 自动退回配网热点, 非阻塞
#define WIFI_RETRY_MS            30000             // 运行中掉线的重试间隔
#define WIFI_OK_BANNER_MS         8000             // 连上后屏上「联网成功」横幅时长
#define WIFI_APPLY_DELAY_MS        900             // 保存凭据后延迟切网, 让网页先收到 OK 页

// 实物 2026-11-10 核: D0-R-10A-1NOC-B-1 V2.0「支持高/低电平触发」, 有 HCOM + 跳线帽
// 本版把跳线拨到 H (高电平触发), 配 ESP32-S3 的 3.3V GPIO 最稳:
//   低电平触发时 GPIO HIGH=3.3V 与模块 5V 之间仍有 1.7V 压差, 光耦可能关不断
// 若实测相反 (IN 接 GND 才吸合), 把跳线拨 L 并把本宏改回 0
// ⚠ relayActiveHigh 从 NVS 读 prefs.getInt("relayHi", 本宏); 改宏后若行为不变要擦一次 NVS
#define RELAY_ACTIVE_HIGH  1

// ==================== ② 实验台模式开关 ====================
#define DEMO_MODE           1   // 1 = LED+蜂鸣器代替风扇 (实验期); 0 = 正式接风扇
#define RELAY_ENABLE        1   // 继电器还没到货就设 0, GPIO16 完全不动作

#define LED_PIN             15  // v4 特意空出来的脚, 零冲突
#define LED_ACTIVE_HIGH     1   // LED 正极接 GPIO: 高电平亮
#define BUZZER_PIN          14  // 普通 IO, 不在禁用区
#define BUZZER_ACTIVE_HIGH  1   // 套件 TMB12A05 裸件 + 2N2222 低侧开关: GPIO 高电平才响
#define BUZZER_BEEP_MS      110 // 单声"嘀"时长 ms
#define BEEP_ON_PULSES      1   // 开机: 嘀
#define BEEP_OFF_PULSES     2   // 关机: 嘀嘀
// ⚠ 蜂鸣器只在状态翻转时短鸣, 绝不长鸣。~25mA 电流, 禁止裸蜂鸣器直驱 GPIO
//   (ESP32-S3 GPIO 额定 12mA)。用套件里的 2N2222 + 1kΩ 搭低侧开关, 别裸驱。
// ⚠ LED 必须串 220~330Ω 限流电阻 (第一单第 7 项就有), 禁止直连 GPIO。

// ==================== ③ v4 固定引脚 ====================
#define BL_PIN        7
#define RELAY_PIN     16
#define BTN_PIN       17
#define SHT_SDA       4
#define SHT_SCL       5

// ==================== ④ 控制参数 ====================
#define FAN_ON_ABOVE   26.0f   // 高于此值开风扇
#define FAN_OFF_BELOW  24.0f   // 低于此值关风扇 (2℃ 滞回, 防反复启停)
#define TEMP_HYST      0.5f
#define SAMPLE_MS      2000
#define WEB_PORT       80

// 后期要 MQTT 再改成 1 并装 PubSubClient 库 (本版默认不依赖它, 开箱即编译)
#define ENABLE_MQTT    0

// ====================================================
TFT_eSPI tft = TFT_eSPI();
Adafruit_SHT31 sht31 = Adafruit_SHT31();
Preferences prefs;
WebServer server(WEB_PORT);
DNSServer dnsServer;

enum FanMode { MODE_AUTO, MODE_FORCE_ON, MODE_FORCE_OFF };
FanMode mode = MODE_AUTO;

// WiFi 状态机: 任何状态都不允许阻塞 loop
enum WifiPhase { WF_CONNECTING, WF_CONNECTED, WF_PORTAL, WF_APPLYING };
WifiPhase wifiPhase = WF_CONNECTING;

float temp = 0.0f, tempFiltered = 0.0f, humidity = 0.0f;
bool tempValid = false, fanOn = false, wifiOk = false;
bool shtOk = false, tftOk = false, ntpOk = false;
float cfgOn = FAN_ON_ABOVE, cfgOff = FAN_OFF_BELOW;
int  relayActiveHigh = RELAY_ACTIVE_HIGH;
int  selfTestPass = 0;
bool wifiScored = false, httpScored = false, ntpScored = false;  // 自检分项只记一次, 防止重连重复累加
unsigned long uptimeStart = 0, lastBtnMs = 0;
bool bootBtnHeld = false;             // 上电按住 GPIO17 时置位: 这次长按只用于清凭据, 不算「单击切三档」
unsigned long wifiPhaseMs = 0, lastRetryMs = 0, wifiOkBannerMs = 0;
String pendingSsid, pendingPass;       // 当前/待用的 WiFi 凭据 (只在 RAM, 不落源码)
String portalMsg;                      // 配网页上显示的提示
bool dnsActive = false, serverHandlersAdded = false, serverStarted = false;
#if MCP_ENABLE
// MCP 连接状态提前定义: 屏上要画「MCP」三字(在 drawScreen 里), 而 MCP 模块在文件更后面,
// 否则会「未声明的标识符」。全局(非 static)只为让绘制处可见, 本 .ino 单文件无符号冲突。
bool mcpTaskStarted = false;      // 任务是否已创建(只创建一次)
volatile bool mcpUp = false;      // 云端是否在线: 绿=在线 橙=重连中 灰=未启动
#endif
bool portalPending = false;            // 网页点了「清除」后延迟切热点
String portalPendingMsg;

#if DEMO_MODE
bool  simActive = false;
float simTemp = 26.0f;
#endif

// ---- 蜂鸣器非阻塞状态机 ----
uint8_t       beepPulsesLeft = 0;
unsigned long beepEnd = 0, beepNext = 0;

// 前置声明 (定义在文件后半部分, 避免 Arduino 自动原型生成的偶发问题)
void saveMode();
void loadMode();
void showUI();
void drawDateTimeRow();
void enterPortal(const char* why);
void startSta(const String& ss, const String& pw);
void saveWifiCreds(const String& ss, const String& pw);
void clearWifiCreds();
void startServer();

// ================= 底层输出 =================
inline void ledWrite(bool on) {
  digitalWrite(LED_PIN, (LED_ACTIVE_HIGH ? (on ? HIGH : LOW)
                                         : (on ? LOW : HIGH)));
}
inline void buzzerWrite(bool on) {
  digitalWrite(BUZZER_PIN, (BUZZER_ACTIVE_HIGH ? (on ? HIGH : LOW)
                                               : (on ? LOW : HIGH)));
}
inline void relayWrite(bool on) {
#if RELAY_ENABLE
  digitalWrite(RELAY_PIN, (relayActiveHigh ? (on ? HIGH : LOW)
                                           : (on ? LOW : HIGH)));
#else
  (void)on;
#endif
}

void beep(uint8_t times) {
  beepPulsesLeft = times;
  beepNext = millis();
  beepEnd = 0;
}

// 每轮 loop 调一次; 不用 delay(), 否则会卡住 WebServer / MCP
void updateBuzzer() {
  if (beepPulsesLeft == 0) return;
  unsigned long now = millis();
  if (beepEnd) {
    if (now >= beepEnd) { buzzerWrite(false); beepEnd = 0; beepNext = now + 100; }
    return;
  }
  if (now >= beepNext) {
    beepPulsesLeft--;
    buzzerWrite(true);
    beepEnd = now + BUZZER_BEEP_MS;
  }
}

// ★ 唯一的执行器出口: 三路同步, 上层逻辑完全不知道负载是 LED 还是风扇
void setFan(bool on) {
  bool changed = (on != fanOn);
  fanOn = on;
  relayWrite(on);
  ledWrite(on);
  if (changed) {
#if DEMO_MODE
    beep(on ? BEEP_ON_PULSES : BEEP_OFF_PULSES);
#endif
    Serial.printf("[FAN] %s  (relay=%s led=%s temp=%.1fC)\n",
                  on ? "ON " : "OFF", on ? "ON" : "OFF", on ? "ON" : "OFF",
                  tempFiltered);
  }
}

// ================= 传感器 =================
void readTemperature() {
#if DEMO_MODE
  if (simActive) {                 // 模拟温度: 不滤波, 立刻到位, 方便录视频复现
    temp = tempFiltered = simTemp;
    tempValid = true;
    float h = shtOk ? sht31.readHumidity() : 0.0f;
    if (!isnan(h)) humidity = h;
    return;
  }
#endif
  if (!shtOk) return;
  float t = sht31.readTemperature();
  float h = sht31.readHumidity();
  if (isnan(t) || t > 125.0f || t < -60.0f) return;   // 读失败保持上次值
  if (!isnan(h)) humidity = h;

  if (!tempValid) { tempFiltered = t; tempValid = true; }
  else tempFiltered = tempFiltered + (t - tempFiltered) * 0.3f;  // 一阶低通
  temp = t;
}

// ================= 滞回判断 (本地闭环, 断网也生效) =================
void updateFanState() {
  if (!tempValid) return;
  bool shouldOn;
  if      (mode == MODE_FORCE_ON)  shouldOn = true;
  else if (mode == MODE_FORCE_OFF) shouldOn = false;
  else {
    if (fanOn) shouldOn = (tempFiltered > cfgOff);   // 已开: 掉到 24 以下才关
    else       shouldOn = (tempFiltered > cfgOn);    // 未开: 超过 26 才开
  }
  if (shouldOn != fanOn) setFan(shouldOn);
}

// ===== 中文点阵字模 (离线生成, 16x16, 1bpp MSB-first) =====
// 来源: 本机 simhei.ttf 离线取模, 仅生成像素数据, 不分发字体文件
// 生成脚本: D:\WorkBuddy\ArduinoEnv\scripts\make_cn_font.py
// 用法: drawCN(x, y, CN_XXX, fg, bg) -> tft.drawBitmap()

static const uint8_t cn_0[] PROGMEM = {
  0x00, 0x00, 0x00, 0x00, 0x00, 0x20, 0x00, 0x08,
  0x33, 0xF8, 0x00, 0x80, 0x03, 0x26, 0x0F, 0xF8,
  0x12, 0x08, 0x01, 0xC0, 0x7B, 0x24, 0x0C, 0x00,
  0x03, 0xF8, 0x3F, 0xFC, 0x49, 0x24, 0x08, 0x00,
  0x42, 0x08, 0x32, 0x10, 0x48, 0x20, 0x0F, 0xFC,
  0x32, 0x08, 0x33, 0x30, 0x4B, 0xFE, 0x0F, 0xFC,
  0x03, 0xF8, 0x3F, 0xFC, 0x4B, 0x02, 0x08, 0x20,
  0x00, 0x00, 0x32, 0x10, 0x4B, 0xFE, 0x08, 0x20,
  0x37, 0xFC, 0x23, 0xF0, 0x4B, 0x06, 0x18, 0x60,
  0x37, 0xB4, 0x20, 0x00, 0x7B, 0x06, 0x7F, 0xFE,
  0x24, 0xA4, 0x2F, 0xF8, 0x6B, 0xFE, 0x0C, 0x30,
  0x64, 0xA4, 0x23, 0x30, 0x43, 0x06, 0x1C, 0x18,
  0x64, 0xA4, 0x61, 0xE0, 0x03, 0x06, 0x38, 0x0C,
  0x5F, 0xFE, 0x60, 0xE0, 0x03, 0x0E, 0x60, 0x0C,
  0x00, 0x00, 0x4F, 0xFE, 0x00, 0x00, 0x00, 0x00,
  0x00, 0x00, 0x08, 0x06, 0x00, 0x00, 0x00, 0x00
};

static const uint8_t cn_1[] PROGMEM = {
  0x00, 0x00, 0x00, 0x00,
  0x33, 0xFC, 0x00, 0x80,
  0x1A, 0x04, 0x01, 0xC0,
  0x03, 0xFC, 0x3F, 0xFC,
  0x02, 0x04, 0x32, 0x10,
  0x62, 0x04, 0x33, 0x30,
  0x33, 0xFC, 0x3F, 0xFC,
  0x00, 0x10, 0x32, 0x10,
  0x04, 0x92, 0x23, 0xF0,
  0x36, 0x96, 0x20, 0x00,
  0x26, 0x94, 0x2F, 0xF8,
  0x22, 0x9C, 0x23, 0x30,
  0x60, 0x90, 0x61, 0xE0,
  0x4F, 0xFE, 0x60, 0xE0,
  0x00, 0x00, 0x4F, 0xFE,
  0x00, 0x00, 0x08, 0x06
};

static const uint8_t cn_2[] PROGMEM = {
  0x00, 0x00, 0x00, 0x18,
  0x08, 0x00, 0x23, 0xF8,
  0x1C, 0xFC, 0x30, 0x40,
  0x13, 0x0C, 0x10, 0x40,
  0x21, 0x38, 0x07, 0xFE,
  0x7E, 0x30, 0x00, 0x40,
  0x08, 0x10, 0x70, 0x60,
  0x3E, 0xFE, 0x13, 0xFC,
  0x3E, 0x12, 0x12, 0x0C,
  0x08, 0x16, 0x12, 0x0C,
  0x3F, 0x10, 0x13, 0xFC,
  0x23, 0x10, 0x12, 0x0C,
  0x23, 0x10, 0x3E, 0x00,
  0x3F, 0x10, 0x67, 0xFE,
  0x23, 0x70, 0x00, 0x00,
  0x20, 0x60, 0x00, 0x00
};

static const uint8_t cn_3[] PROGMEM = {
  0x00, 0x00, 0x00, 0x0C, 0x00, 0x00, 0x08, 0x60,
  0x10, 0x60, 0x31, 0xFC, 0x30, 0x00, 0x18, 0x60,
  0x11, 0xFE, 0x19, 0x80, 0x1B, 0xFE, 0x1F, 0xFE,
  0x13, 0xFE, 0x09, 0x00, 0x00, 0xB2, 0x10, 0x40,
  0x7C, 0x88, 0x01, 0x00, 0x20, 0xD2, 0x33, 0xF8,
  0x10, 0x98, 0x71, 0xFE, 0x7F, 0xFA, 0x73, 0x0C,
  0x12, 0xDA, 0x71, 0x10, 0x60, 0xC2, 0x73, 0xFC,
  0x13, 0xFE, 0x11, 0x10, 0x6F, 0xF2, 0x13, 0x0C,
  0x1C, 0x40, 0x13, 0x10, 0x6B, 0xF2, 0x13, 0xFC,
  0x73, 0xFE, 0x13, 0x10, 0x6B, 0x62, 0x13, 0x0C,
  0x50, 0xD8, 0x16, 0x10, 0x6E, 0x62, 0x13, 0xFC,
  0x11, 0x98, 0x16, 0x10, 0x63, 0x6A, 0x13, 0xFC,
  0x10, 0xF0, 0x3E, 0x00, 0x7F, 0xFA, 0x17, 0x0E,
  0x10, 0x78, 0x63, 0xFE, 0x61, 0x96, 0x17, 0xFE,
  0x73, 0xCE, 0x00, 0x00, 0x60, 0x0E, 0x00, 0x00,
  0x22, 0x00, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00
};

static const uint8_t cn_4[] PROGMEM = {
  0x00, 0x00, 0x00, 0x00, 0x01, 0x80,
  0x33, 0xFC, 0x18, 0x00, 0x01, 0x80,
  0x18, 0x00, 0x11, 0xFC, 0x01, 0x80,
  0x00, 0x00, 0x30, 0x00, 0x3F, 0xFC,
  0x06, 0x04, 0x60, 0x00, 0x31, 0x8C,
  0x77, 0xFE, 0x48, 0x00, 0x21, 0x84,
  0x78, 0xC0, 0x1B, 0xFE, 0x21, 0x84,
  0x18, 0x90, 0x31, 0x1A, 0x21, 0x84,
  0x19, 0x98, 0x30, 0x18, 0x3F, 0xFC,
  0x1B, 0x3C, 0x70, 0x18, 0x21, 0x84,
  0x1B, 0xFC, 0x50, 0x18, 0x01, 0x80,
  0x18, 0x00, 0x10, 0x18, 0x01, 0x80,
  0x7E, 0x00, 0x10, 0x18, 0x01, 0x80,
  0x63, 0xFE, 0x10, 0x18, 0x01, 0x80,
  0x00, 0x00, 0x10, 0x70, 0x01, 0x00,
  0x00, 0x00, 0x10, 0x20, 0x00, 0x00
};

static const uint8_t cn_5[] PROGMEM = {
  0x1F, 0xF8, 0x00, 0x00, 0x00, 0x00, 0x3E, 0x78,
  0x03, 0x00, 0x08, 0x40, 0x00, 0x50, 0x32, 0xCC,
  0x01, 0x00, 0x18, 0x40, 0x00, 0x48, 0x22, 0xCC,
  0x01, 0x00, 0x1B, 0xFC, 0x3F, 0xFE, 0x3E, 0xFC,
  0x01, 0x00, 0x13, 0xFC, 0x20, 0x40, 0x01, 0x30,
  0x7F, 0xFE, 0x30, 0x80, 0x2F, 0x48, 0x3F, 0xFC,
  0x03, 0x40, 0x77, 0xFE, 0x20, 0x68, 0x3F, 0xFC,
  0x02, 0x40, 0x55, 0x82, 0x2F, 0x38, 0x06, 0x70,
  0x02, 0x40, 0x51, 0x80, 0x29, 0x30, 0x78, 0x3E,
  0x06, 0x40, 0x11, 0xFC, 0x6F, 0x3A, 0x3E, 0x7C,
  0x0C, 0x42, 0x10, 0x18, 0x40, 0x4E, 0x32, 0xCC,
  0x18, 0x46, 0x10, 0x18, 0x01, 0x00, 0x22, 0xCC,
  0x70, 0x7C, 0x10, 0xF0, 0x34, 0x84, 0x3E, 0xFC,
  0x00, 0x00, 0x10, 0x70, 0x24, 0x16, 0x32, 0xCC,
  0x00, 0x00, 0x10, 0x18, 0x67, 0xF2, 0x00, 0x00,
  0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x00
};

static const uint8_t cn_6[] PROGMEM = {
  0x7F, 0x7C, 0x00, 0x00, 0x01, 0x80,
  0x7F, 0x7E, 0x7F, 0xFE, 0x01, 0x80,
  0x14, 0x04, 0x60, 0x06, 0x01, 0x80,
  0x7F, 0x04, 0x61, 0x1E, 0x3F, 0xFC,
  0x7D, 0x04, 0x7B, 0x96, 0x31, 0x8C,
  0x55, 0x06, 0x6E, 0xD6, 0x21, 0x84,
  0x55, 0x7C, 0x66, 0x76, 0x21, 0x84,
  0x77, 0x60, 0x66, 0x26, 0x21, 0x84,
  0x73, 0x60, 0x66, 0x76, 0x3F, 0xFC,
  0x41, 0x60, 0x6F, 0x76, 0x21, 0x84,
  0x7F, 0x60, 0x68, 0xDE, 0x01, 0x80,
  0x41, 0x62, 0x79, 0x86, 0x01, 0x80,
  0x7F, 0x62, 0x60, 0x06, 0x01, 0x80,
  0x41, 0x7E, 0x60, 0x0E, 0x01, 0x80,
  0x40, 0x00, 0x00, 0x08, 0x01, 0x00,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};

static const uint8_t cn_7[] PROGMEM = {
  0x00, 0xC0, 0x00, 0x00, 0x01, 0x80,
  0x20, 0xC0, 0x10, 0x60, 0x01, 0x80,
  0x37, 0xFE, 0x11, 0xFE, 0x01, 0x80,
  0x11, 0xA0, 0x13, 0xFE, 0x3F, 0xFC,
  0x01, 0x20, 0x7C, 0x88, 0x31, 0x8C,
  0x03, 0x60, 0x10, 0x98, 0x21, 0x84,
  0x73, 0xFC, 0x12, 0xDA, 0x21, 0x84,
  0x10, 0x20, 0x13, 0xFE, 0x21, 0x84,
  0x10, 0x60, 0x1C, 0x40, 0x3F, 0xFC,
  0x17, 0xFE, 0x73, 0xFE, 0x21, 0x84,
  0x10, 0x20, 0x50, 0xD8, 0x01, 0x80,
  0x10, 0x20, 0x11, 0x98, 0x01, 0x80,
  0x3C, 0x20, 0x10, 0xF0, 0x01, 0x80,
  0x67, 0xFE, 0x10, 0x78, 0x01, 0x80,
  0x00, 0x00, 0x73, 0xCE, 0x01, 0x00,
  0x00, 0x00, 0x22, 0x00, 0x00, 0x00
};

static const uint8_t cn_8[] PROGMEM = {
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x60,
  0x00, 0x88, 0x7F, 0xFE, 0x00, 0x58, 0x00, 0x60,
  0x7E, 0xC8, 0x60, 0x06, 0x00, 0x4C, 0x7E, 0x60,
  0x24, 0x58, 0x61, 0x1E, 0x00, 0x44, 0x18, 0x60,
  0x25, 0xFE, 0x7B, 0x96, 0x3F, 0xFE, 0x19, 0xFE,
  0x3C, 0x30, 0x6E, 0xD6, 0x30, 0x40, 0x18, 0x66,
  0x24, 0x20, 0x66, 0x76, 0x30, 0x44, 0x18, 0x66,
  0x24, 0x20, 0x66, 0x26, 0x3F, 0x4C, 0x18, 0x46,
  0x3D, 0xFE, 0x66, 0x76, 0x33, 0x68, 0x18, 0x46,
  0x3D, 0xFE, 0x6F, 0x76, 0x32, 0x78, 0x1A, 0x44,
  0x24, 0x30, 0x68, 0xDE, 0x32, 0x30, 0x3E, 0xC4,
  0x3E, 0x70, 0x79, 0x86, 0x22, 0x30, 0x71, 0x84,
  0x7C, 0x48, 0x60, 0x06, 0x2E, 0x72, 0x01, 0x0C,
  0x44, 0xCC, 0x60, 0x0E, 0x6E, 0xDA, 0x07, 0x1C,
  0x05, 0x86, 0x00, 0x08, 0x43, 0x8E, 0x00, 0x00,
  0x04, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00
};

static const uint8_t cn_9[] PROGMEM = {
  0x00, 0x00, 0x00, 0x00, 0x01, 0x80, 0x00, 0x20,
  0x00, 0x88, 0x7F, 0xFE, 0x01, 0x80, 0x3F, 0x20,
  0x7E, 0xC8, 0x60, 0x06, 0x19, 0x80, 0x63, 0x20,
  0x24, 0x58, 0x61, 0x1E, 0x19, 0x88, 0x21, 0x7E,
  0x25, 0xFE, 0x7B, 0x96, 0x3F, 0xFC, 0x29, 0x4C,
  0x3C, 0x30, 0x6E, 0xD6, 0x21, 0x80, 0x29, 0xCC,
  0x24, 0x20, 0x66, 0x76, 0x21, 0x80, 0x29, 0xCC,
  0x24, 0x20, 0x66, 0x26, 0x7F, 0xFC, 0x29, 0x68,
  0x3D, 0xFE, 0x66, 0x76, 0x7F, 0xFE, 0x69, 0x28,
  0x3D, 0xFE, 0x6F, 0x76, 0x03, 0xC0, 0x69, 0x38,
  0x24, 0x30, 0x68, 0xDE, 0x02, 0x60, 0x1C, 0x38,
  0x3E, 0x70, 0x79, 0x86, 0x06, 0x30, 0x16, 0x30,
  0x7C, 0x48, 0x60, 0x06, 0x1C, 0x1E, 0x33, 0x7C,
  0x44, 0xCC, 0x60, 0x0E, 0x70, 0x0E, 0x61, 0xC6,
  0x05, 0x86, 0x00, 0x08, 0x00, 0x00, 0x00, 0x00,
  0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};

static const uint8_t cn_10[] PROGMEM = {
  0x00, 0x00, 0x00, 0x30,
  0x01, 0x80, 0x00, 0x30,
  0x00, 0xC0, 0x7E, 0x30,
  0x1F, 0xFC, 0x00, 0xB0,
  0x10, 0x0C, 0x00, 0xFE,
  0x10, 0x0C, 0x7F, 0x32,
  0x1F, 0xFC, 0x7F, 0x32,
  0x1F, 0xF8, 0x10, 0x22,
  0x10, 0x00, 0x12, 0x22,
  0x17, 0xFC, 0x32, 0x26,
  0x3C, 0x0C, 0x67, 0x66,
  0x34, 0x0C, 0x7F, 0x46,
  0x24, 0x0C, 0x00, 0xC6,
  0x67, 0xFC, 0x01, 0x9C,
  0x4C, 0x0C, 0x00, 0x00,
  0x04, 0x04, 0x00, 0x00
};

static const uint8_t cn_11[] PROGMEM = {
  0x00, 0x00, 0x00, 0x80,
  0x18, 0x60, 0x00, 0x80,
  0x17, 0xFE, 0x00, 0x80,
  0x30, 0x00, 0x00, 0x80,
  0x33, 0xF8, 0x18, 0x80,
  0x73, 0x0C, 0x18, 0xFC,
  0x73, 0xFC, 0x18, 0x80,
  0x50, 0x00, 0x18, 0x80,
  0x17, 0xFE, 0x18, 0x80,
  0x14, 0x02, 0x18, 0x80,
  0x13, 0xFC, 0x18, 0x80,
  0x10, 0x60, 0x18, 0x80,
  0x10, 0x20, 0x7F, 0xFE,
  0x10, 0x60, 0x7F, 0xFE,
  0x10, 0xE0, 0x00, 0x00,
  0x00, 0x00, 0x00, 0x00
};

static const uint8_t cn_12[] PROGMEM = {
  0x00, 0x00, 0x00, 0x00,
  0x10, 0xD8, 0x00, 0xD0,
  0x13, 0xFE, 0x00, 0xD8,
  0x10, 0xD8, 0x00, 0xC8,
  0x7C, 0x10, 0x7F, 0xFE,
  0x7D, 0xFC, 0x40, 0xC4,
  0x11, 0x04, 0x00, 0xC0,
  0x39, 0xFC, 0x3F, 0x40,
  0x3D, 0x04, 0x3F, 0x40,
  0x75, 0xFC, 0x0C, 0x60,
  0x50, 0x20, 0x0C, 0x60,
  0x13, 0xFE, 0x0C, 0x20,
  0x10, 0x50, 0x0F, 0xB2,
  0x10, 0xCC, 0x7C, 0x1E,
  0x13, 0x06, 0x60, 0x0E,
  0x02, 0x00, 0x00, 0x00
};

static const uint8_t cn_13[] PROGMEM = {
  0x00, 0x00, 0x00, 0x30,
  0x03, 0x00, 0x00, 0x30,
  0x03, 0x00, 0x7E, 0x30,
  0x1F, 0xF8, 0x00, 0xB0,
  0x1F, 0xFC, 0x00, 0xFE,
  0x10, 0x0C, 0x7F, 0x32,
  0x1F, 0xFC, 0x7F, 0x32,
  0x1F, 0xFC, 0x10, 0x22,
  0x10, 0x0C, 0x12, 0x22,
  0x1F, 0xFC, 0x32, 0x26,
  0x1F, 0xFC, 0x67, 0x66,
  0x10, 0x0C, 0x7F, 0x46,
  0x10, 0x0C, 0x00, 0xC6,
  0x1F, 0xFC, 0x01, 0x9C,
  0x10, 0x0C, 0x00, 0x00,
  0x00, 0x00, 0x00, 0x00
};

static const uint8_t cn_14[] PROGMEM = {
  0x01, 0xFC, 0x0C, 0x06, 0x00, 0x00,
  0x7D, 0x8C, 0x2C, 0x06, 0x3F, 0xFC,
  0x0D, 0x04, 0x6D, 0xB6, 0x06, 0x20,
  0x0D, 0xFC, 0x7F, 0xB6, 0x06, 0x20,
  0x7C, 0x20, 0x4C, 0x36, 0x06, 0x20,
  0x60, 0x20, 0x7F, 0xB6, 0x06, 0x20,
  0x61, 0xFC, 0x7F, 0xB6, 0x7F, 0xFE,
  0x79, 0x24, 0x0C, 0x36, 0x7F, 0xFE,
  0x09, 0x24, 0x7F, 0xB6, 0x06, 0x20,
  0x0B, 0xFC, 0x6C, 0xB6, 0x04, 0x20,
  0x09, 0x20, 0x6C, 0xB6, 0x0C, 0x20,
  0x08, 0x24, 0x6D, 0x86, 0x0C, 0x20,
  0x08, 0x7E, 0x6D, 0x86, 0x18, 0x20,
  0x3B, 0xC2, 0x0C, 0x0E, 0x30, 0x20,
  0x20, 0x00, 0x00, 0x00, 0x00, 0x20,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};

static const uint8_t cn_15[] PROGMEM = {
  0x01, 0xFC, 0x0C, 0x06, 0x04, 0x20,
  0x7D, 0x8C, 0x2C, 0x06, 0x04, 0x20,
  0x0D, 0x04, 0x6D, 0xB6, 0x06, 0x60,
  0x0D, 0xFC, 0x7F, 0xB6, 0x3F, 0xFC,
  0x7C, 0x20, 0x4C, 0x36, 0x3F, 0xFC,
  0x60, 0x20, 0x7F, 0xB6, 0x01, 0x80,
  0x61, 0xFC, 0x7F, 0xB6, 0x01, 0x80,
  0x79, 0x24, 0x0C, 0x36, 0x01, 0x84,
  0x09, 0x24, 0x7F, 0xB6, 0x3F, 0xFE,
  0x0B, 0xFC, 0x6C, 0xB6, 0x01, 0x80,
  0x09, 0x20, 0x6C, 0xB6, 0x03, 0x40,
  0x08, 0x24, 0x6D, 0x86, 0x06, 0x70,
  0x08, 0x7E, 0x6D, 0x86, 0x1C, 0x3C,
  0x3B, 0xC2, 0x0C, 0x0E, 0x30, 0x0E,
  0x20, 0x00, 0x00, 0x00, 0x00, 0x00,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};

static const uint8_t cn_16[] PROGMEM = {
  0x00, 0x00, 0x01, 0x80,
  0x10, 0x60, 0x01, 0x80,
  0x30, 0xE0, 0x31, 0x8C,
  0x7C, 0x98, 0x31, 0x8C,
  0x79, 0x9C, 0x31, 0x8C,
  0x23, 0xF6, 0x31, 0x8C,
  0x76, 0x00, 0x3F, 0xF8,
  0x53, 0xD6, 0x01, 0x80,
  0x7B, 0x5C, 0x21, 0x84,
  0x13, 0xD4, 0x21, 0x84,
  0x13, 0x54, 0x21, 0x84,
  0x3F, 0xD4, 0x21, 0x84,
  0x7B, 0x54, 0x3F, 0xFC,
  0x13, 0x54, 0x3F, 0xFC,
  0x13, 0xCC, 0x00, 0x04,
  0x10, 0x0C, 0x00, 0x00
};

static const uint8_t cn_17[] PROGMEM = {
  0x00, 0x00,
  0x3F, 0xFC,
  0x06, 0x20,
  0x06, 0x20,
  0x06, 0x20,
  0x06, 0x20,
  0x7F, 0xFE,
  0x7F, 0xFE,
  0x06, 0x20,
  0x04, 0x20,
  0x0C, 0x20,
  0x0C, 0x20,
  0x18, 0x20,
  0x30, 0x20,
  0x00, 0x20,
  0x00, 0x00
};

static const uint8_t cn_18[] PROGMEM = {
  0x04, 0x20,
  0x04, 0x20,
  0x06, 0x60,
  0x3F, 0xFC,
  0x3F, 0xFC,
  0x01, 0x80,
  0x01, 0x80,
  0x01, 0x84,
  0x3F, 0xFE,
  0x01, 0x80,
  0x03, 0x40,
  0x06, 0x70,
  0x1C, 0x3C,
  0x30, 0x0E,
  0x00, 0x00,
  0x00, 0x00
};

static const uint8_t cn_19[] PROGMEM = {
  0x00, 0x00, 0x00, 0xC0,
  0x7F, 0xFE, 0x10, 0xC0,
  0x60, 0x06, 0x30, 0xFC,
  0x61, 0x1E, 0x25, 0xCC,
  0x7B, 0x96, 0x6F, 0x58,
  0x6E, 0xD6, 0x7A, 0x70,
  0x66, 0x76, 0x58, 0x70,
  0x66, 0x26, 0x11, 0xDE,
  0x66, 0x76, 0x33, 0x8E,
  0x6F, 0x76, 0x7D, 0xFC,
  0x68, 0xDE, 0x20, 0x8C,
  0x79, 0x86, 0x04, 0x8C,
  0x60, 0x06, 0x7C, 0xFC,
  0x60, 0x0E, 0x61, 0xFC,
  0x00, 0x08, 0x00, 0x84,
  0x00, 0x00, 0x00, 0x00
};

static const uint8_t cn_20[] PROGMEM = {
  0x3F, 0xF8, 0x00, 0xC0, 0x00, 0x00,
  0x00, 0x18, 0x20, 0xC0, 0x10, 0x60,
  0x00, 0x08, 0x37, 0xFE, 0x11, 0xFE,
  0x20, 0x08, 0x11, 0xA0, 0x13, 0xFE,
  0x30, 0x08, 0x01, 0x20, 0x7C, 0x88,
  0x3F, 0xF8, 0x03, 0x60, 0x10, 0x98,
  0x30, 0x18, 0x73, 0xFC, 0x12, 0xDA,
  0x30, 0x00, 0x10, 0x20, 0x13, 0xFE,
  0x30, 0x00, 0x10, 0x60, 0x1C, 0x40,
  0x30, 0x00, 0x17, 0xFE, 0x73, 0xFE,
  0x30, 0x06, 0x10, 0x20, 0x50, 0xD8,
  0x30, 0x06, 0x10, 0x20, 0x11, 0x98,
  0x1F, 0xFC, 0x3C, 0x20, 0x10, 0xF0,
  0x00, 0x00, 0x67, 0xFE, 0x10, 0x78,
  0x00, 0x00, 0x00, 0x00, 0x73, 0xCE,
  0x00, 0x00, 0x00, 0x00, 0x22, 0x00
};

static const uint8_t cn_21[] PROGMEM = {
  0x00, 0x00, 0x00, 0xC0, 0x00, 0x00,
  0x01, 0x80, 0x20, 0xC0, 0x10, 0x60,
  0x01, 0x80, 0x37, 0xFE, 0x11, 0xFE,
  0x01, 0x88, 0x11, 0xA0, 0x13, 0xFE,
  0x3F, 0xF8, 0x01, 0x20, 0x7C, 0x88,
  0x01, 0x80, 0x03, 0x60, 0x10, 0x98,
  0x01, 0x80, 0x73, 0xFC, 0x12, 0xDA,
  0x7F, 0xFE, 0x10, 0x20, 0x13, 0xFE,
  0x03, 0xC0, 0x10, 0x60, 0x1C, 0x40,
  0x07, 0xC0, 0x17, 0xFE, 0x73, 0xFE,
  0x0D, 0xE0, 0x10, 0x20, 0x50, 0xD8,
  0x19, 0xB0, 0x10, 0x20, 0x11, 0x98,
  0x31, 0x9C, 0x3C, 0x20, 0x10, 0xF0,
  0x61, 0x86, 0x67, 0xFE, 0x10, 0x78,
  0x01, 0x80, 0x00, 0x00, 0x73, 0xCE,
  0x01, 0x00, 0x00, 0x00, 0x22, 0x00
};

static const uint8_t cn_22[] PROGMEM = {
  0x7F, 0x7C, 0x00, 0x00,
  0x7F, 0x7E, 0x7F, 0xFE,
  0x14, 0x04, 0x60, 0x06,
  0x7F, 0x04, 0x61, 0x1E,
  0x7D, 0x04, 0x7B, 0x96,
  0x55, 0x06, 0x6E, 0xD6,
  0x55, 0x7C, 0x66, 0x76,
  0x77, 0x60, 0x66, 0x26,
  0x73, 0x60, 0x66, 0x76,
  0x41, 0x60, 0x6F, 0x76,
  0x7F, 0x60, 0x68, 0xDE,
  0x41, 0x62, 0x79, 0x86,
  0x7F, 0x62, 0x60, 0x06,
  0x41, 0x7E, 0x60, 0x0E,
  0x40, 0x00, 0x00, 0x08,
  0x00, 0x00, 0x00, 0x00
};

static const uint8_t cn_23[] PROGMEM = {
  0x00, 0x00, 0x7F, 0xFE,
  0x3F, 0xFC, 0x7F, 0xFE,
  0x31, 0x84, 0x00, 0x00,
  0x37, 0xE4, 0x00, 0x00,
  0x37, 0xE4, 0x00, 0x00,
  0x31, 0x84, 0x00, 0x00,
  0x3F, 0xF4, 0x00, 0x00,
  0x30, 0x04, 0x00, 0x00,
  0x37, 0xE4, 0x00, 0x00,
  0x36, 0x64, 0x00, 0x00,
  0x24, 0x24, 0x00, 0x00,
  0x27, 0xE4, 0x00, 0x00,
  0x60, 0x04, 0x00, 0x00,
  0x60, 0x3C, 0x00, 0x00,
  0x00, 0x10, 0x00, 0x00,
  0x00, 0x00, 0x00, 0x00
};

static const uint8_t cn_24[] PROGMEM = {
  0x00, 0x00, 0x10, 0x18,
  0x3F, 0xFC, 0x3F, 0xF8,
  0x31, 0x84, 0x00, 0x00,
  0x37, 0xE4, 0x00, 0x00,
  0x37, 0xE4, 0x00, 0x00,
  0x31, 0x84, 0x00, 0x00,
  0x3F, 0xF4, 0x00, 0x00,
  0x30, 0x04, 0x00, 0x00,
  0x37, 0xE4, 0x00, 0x00,
  0x36, 0x64, 0x7F, 0xFE,
  0x24, 0x24, 0x7F, 0xFE,
  0x27, 0xE4, 0x00, 0x00,
  0x60, 0x04, 0x00, 0x00,
  0x60, 0x3C, 0x00, 0x00,
  0x00, 0x10, 0x00, 0x00,
  0x00, 0x00, 0x00, 0x00
};

static const uint8_t cn_25[] PROGMEM = {
  0x00, 0x00, 0x1F, 0xF8,
  0x3F, 0xFC, 0x3F, 0xFC,
  0x31, 0x84, 0x00, 0x00,
  0x37, 0xE4, 0x00, 0x00,
  0x37, 0xE4, 0x00, 0x00,
  0x31, 0x84, 0x1F, 0xF0,
  0x3F, 0xF4, 0x1F, 0xF8,
  0x30, 0x04, 0x00, 0x00,
  0x37, 0xE4, 0x00, 0x00,
  0x36, 0x64, 0x00, 0x00,
  0x24, 0x24, 0x00, 0x00,
  0x27, 0xE4, 0x7F, 0xFE,
  0x60, 0x04, 0x7F, 0xFE,
  0x60, 0x3C, 0x00, 0x00,
  0x00, 0x10, 0x00, 0x00,
  0x00, 0x00, 0x00, 0x00
};

static const uint8_t cn_26[] PROGMEM = {
  0x00, 0x00, 0x3F, 0xFC,
  0x3F, 0xFC, 0x62, 0x44,
  0x31, 0x84, 0x62, 0x44,
  0x37, 0xE4, 0x22, 0x44,
  0x37, 0xE4, 0x22, 0x44,
  0x31, 0x84, 0x26, 0x44,
  0x3F, 0xF4, 0x24, 0x44,
  0x30, 0x04, 0x2C, 0x74,
  0x37, 0xE4, 0x28, 0x04,
  0x36, 0x64, 0x20, 0x04,
  0x24, 0x24, 0x60, 0x04,
  0x27, 0xE4, 0x7F, 0xFC,
  0x60, 0x04, 0x60, 0x04,
  0x60, 0x3C, 0x00, 0x00,
  0x00, 0x10, 0x00, 0x00,
  0x00, 0x00, 0x00, 0x00
};

static const uint8_t cn_27[] PROGMEM = {
  0x00, 0x00, 0x3F, 0xFC,
  0x3F, 0xFC, 0x3F, 0xFC,
  0x31, 0x84, 0x03, 0x00,
  0x37, 0xE4, 0x03, 0x00,
  0x37, 0xE4, 0x03, 0x00,
  0x31, 0x84, 0x1F, 0xF0,
  0x3F, 0xF4, 0x02, 0x10,
  0x30, 0x04, 0x02, 0x10,
  0x37, 0xE4, 0x02, 0x10,
  0x36, 0x64, 0x02, 0x10,
  0x24, 0x24, 0x06, 0x10,
  0x27, 0xE4, 0x7F, 0xFE,
  0x60, 0x04, 0x7F, 0xFE,
  0x60, 0x3C, 0x00, 0x00,
  0x00, 0x10, 0x00, 0x00,
  0x00, 0x00, 0x00, 0x00
};

static const uint8_t cn_28[] PROGMEM = {
  0x00, 0x00, 0x00, 0x00,
  0x3F, 0xFC, 0x03, 0x00,
  0x31, 0x84, 0x01, 0x80,
  0x37, 0xE4, 0x00, 0x80,
  0x37, 0xE4, 0x7F, 0xFE,
  0x31, 0x84, 0x7F, 0xFE,
  0x3F, 0xF4, 0x00, 0x00,
  0x30, 0x04, 0x04, 0x20,
  0x37, 0xE4, 0x06, 0x30,
  0x36, 0x64, 0x0C, 0x30,
  0x24, 0x24, 0x18, 0x18,
  0x27, 0xE4, 0x18, 0x0C,
  0x60, 0x04, 0x30, 0x0C,
  0x60, 0x3C, 0x60, 0x04,
  0x00, 0x10, 0x00, 0x00,
  0x00, 0x00, 0x00, 0x00
};

static const uint8_t cn_29[] PROGMEM = {
  0x00, 0x00, 0x1F, 0xF8,
  0x3F, 0xFC, 0x1F, 0xFC,
  0x31, 0x84, 0x18, 0x0C,
  0x37, 0xE4, 0x18, 0x0C,
  0x37, 0xE4, 0x18, 0x08,
  0x31, 0x84, 0x18, 0x08,
  0x3F, 0xF4, 0x1F, 0xF8,
  0x30, 0x04, 0x18, 0x08,
  0x37, 0xE4, 0x18, 0x08,
  0x36, 0x64, 0x18, 0x08,
  0x24, 0x24, 0x18, 0x08,
  0x27, 0xE4, 0x1F, 0xFC,
  0x60, 0x04, 0x1F, 0xFC,
  0x60, 0x3C, 0x18, 0x0C,
  0x00, 0x10, 0x00, 0x00,
  0x00, 0x00, 0x00, 0x00
};

static const uint8_t cn_30[] PROGMEM = {
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
  0x01, 0x00, 0x00, 0x60, 0x03, 0x00,
  0x01, 0x80, 0x7C, 0x60, 0x06, 0x00,
  0x3F, 0xFC, 0x0C, 0xD0, 0x06, 0x30,
  0x20, 0x04, 0x0C, 0x98, 0x0C, 0x18,
  0x24, 0x44, 0x6D, 0x8E, 0x18, 0x18,
  0x06, 0x40, 0x6B, 0xFE, 0x3F, 0xFC,
  0x13, 0x40, 0x68, 0x00, 0x38, 0x06,
  0x18, 0x40, 0x6C, 0x24, 0x00, 0x00,
  0x08, 0xC0, 0x7D, 0x6C, 0x1F, 0xF8,
  0x7F, 0xFE, 0x05, 0xA8, 0x10, 0x08,
  0x01, 0x80, 0x74, 0xA8, 0x10, 0x08,
  0x01, 0xE0, 0x74, 0x98, 0x10, 0x08,
  0x07, 0x38, 0x04, 0x18, 0x1F, 0xF8,
  0x3C, 0x0E, 0x1D, 0xFE, 0x1F, 0xF8,
  0x20, 0x00, 0x18, 0x00, 0x10, 0x00
};

static const uint8_t cn_31[] PROGMEM = {
  0x3F, 0xFC, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
  0x3F, 0xFC, 0x00, 0xD0, 0x33, 0xFC, 0x18, 0x00,
  0x00, 0x80, 0x00, 0xD8, 0x18, 0x00, 0x11, 0xFC,
  0x00, 0x80, 0x00, 0xC8, 0x00, 0x00, 0x30, 0x00,
  0x18, 0x80, 0x7F, 0xFE, 0x06, 0x04, 0x60, 0x00,
  0x18, 0xFC, 0x40, 0xC4, 0x77, 0xFE, 0x48, 0x00,
  0x18, 0xFC, 0x00, 0xC0, 0x78, 0xC0, 0x1B, 0xFE,
  0x18, 0x80, 0x3F, 0x40, 0x18, 0x90, 0x31, 0x1A,
  0x18, 0x80, 0x3F, 0x40, 0x19, 0x98, 0x30, 0x18,
  0x18, 0x80, 0x0C, 0x60, 0x1B, 0x3C, 0x70, 0x18,
  0x18, 0x80, 0x0C, 0x60, 0x1B, 0xFC, 0x50, 0x18,
  0x59, 0x84, 0x0C, 0x20, 0x18, 0x00, 0x10, 0x18,
  0x7F, 0xFE, 0x0F, 0xB2, 0x7E, 0x00, 0x10, 0x18,
  0x00, 0x00, 0x7C, 0x1E, 0x63, 0xFE, 0x10, 0x18,
  0x00, 0x00, 0x60, 0x0E, 0x00, 0x00, 0x10, 0x70,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x20
};

static const uint8_t cn_32[] PROGMEM = {
  0x20, 0x00,
  0x50, 0x00,
  0x50, 0xF8,
  0x23, 0x9C,
  0x02, 0x04,
  0x06, 0x00,
  0x04, 0x00,
  0x04, 0x00,
  0x04, 0x00,
  0x06, 0x04,
  0x06, 0x04,
  0x03, 0x0C,
  0x01, 0xF8,
  0x00, 0x00,
  0x00, 0x00,
  0x00, 0x00
};

static const uint8_t cn_33[] PROGMEM = {
  0x00, 0x20, 0x00, 0xC0, 0x18, 0x40, 0x01, 0x00,
  0x33, 0xFE, 0x20, 0xC0, 0x18, 0x40, 0x01, 0x00,
  0x18, 0x60, 0x37, 0xFE, 0x18, 0x78, 0x01, 0xFC,
  0x03, 0xFC, 0x11, 0xA0, 0x7D, 0xF8, 0x01, 0x00,
  0x00, 0x20, 0x01, 0x20, 0x18, 0x58, 0x01, 0x00,
  0x77, 0xFE, 0x03, 0x60, 0x1F, 0xD8, 0x1F, 0xF8,
  0x30, 0x00, 0x73, 0xFC, 0x78, 0xD8, 0x10, 0x08,
  0x11, 0xFC, 0x10, 0x20, 0x18, 0xFA, 0x10, 0x08,
  0x11, 0x0C, 0x10, 0x60, 0x19, 0xAA, 0x10, 0x08,
  0x11, 0xFC, 0x17, 0xFE, 0x3B, 0x0E, 0x1F, 0xF8,
  0x15, 0x0C, 0x10, 0x20, 0x02, 0x00, 0x00, 0x00,
  0x39, 0xFC, 0x10, 0x20, 0x24, 0x4C, 0x34, 0x4C,
  0x31, 0x04, 0x3C, 0x20, 0x26, 0x44, 0x26, 0x64,
  0x01, 0x0C, 0x67, 0xFE, 0x62, 0x66, 0x62, 0x66,
  0x00, 0x08, 0x00, 0x00, 0x40, 0x00, 0x00, 0x00,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};

static const uint8_t cn_34[] PROGMEM = {
  0x3F, 0xF8, 0x00, 0x00, 0x00, 0x00,
  0x00, 0x18, 0x08, 0x00, 0x03, 0x00,
  0x00, 0x08, 0x1B, 0xFC, 0x03, 0x00,
  0x20, 0x08, 0x13, 0x0C, 0x3F, 0xFE,
  0x30, 0x08, 0x13, 0x0C, 0x06, 0x00,
  0x3F, 0xF8, 0x33, 0xFC, 0x04, 0x00,
  0x30, 0x18, 0x70, 0x60, 0x0D, 0xFC,
  0x30, 0x00, 0x50, 0x60, 0x18, 0x1C,
  0x30, 0x00, 0x57, 0xFE, 0x38, 0x30,
  0x30, 0x00, 0x17, 0xFE, 0x78, 0x20,
  0x30, 0x06, 0x11, 0xF0, 0x1B, 0xFE,
  0x30, 0x06, 0x11, 0x78, 0x18, 0x20,
  0x1F, 0xFC, 0x13, 0x6C, 0x18, 0x20,
  0x00, 0x00, 0x16, 0x66, 0x18, 0x20,
  0x00, 0x00, 0x10, 0x60, 0x18, 0xE0,
  0x00, 0x00, 0x10, 0x00, 0x00, 0x40
};

static const uint8_t cn_35[] PROGMEM = {
  0x00, 0x20, 0x00, 0x10, 0x00, 0x00,
  0x33, 0xFE, 0x3F, 0xF8, 0x00, 0x28,
  0x18, 0x60, 0x01, 0x80, 0x20, 0x2C,
  0x03, 0xFC, 0x7F, 0xFE, 0x30, 0x24,
  0x00, 0x20, 0x01, 0x80, 0x07, 0xFE,
  0x77, 0xFE, 0x1F, 0xF8, 0x07, 0xFC,
  0x30, 0x00, 0x19, 0x98, 0x70, 0x20,
  0x11, 0xFC, 0x1F, 0xF8, 0x33, 0xA0,
  0x11, 0x0C, 0x19, 0x98, 0x33, 0xB0,
  0x11, 0xFC, 0x1F, 0xF8, 0x31, 0x30,
  0x15, 0x0C, 0x01, 0x80, 0x31, 0x10,
  0x39, 0xFC, 0x3F, 0xFC, 0x35, 0x10,
  0x31, 0x04, 0x01, 0x80, 0x39, 0xDA,
  0x01, 0x0C, 0x7F, 0xFE, 0x37, 0x8E,
  0x00, 0x08, 0x00, 0x00, 0x20, 0x0E,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x04
};

struct CNLabel { const uint8_t* bits; uint8_t w; };
static const CNLabel CN_LABELS[] PROGMEM = {
  {cn_0, 64},
  {cn_1, 32},
  {cn_2, 32},
  {cn_3, 64},
  {cn_4, 48},
  {cn_5, 64},
  {cn_6, 48},
  {cn_7, 48},
  {cn_8, 64},
  {cn_9, 64},
  {cn_10, 32},
  {cn_11, 32},
  {cn_12, 32},
  {cn_13, 32},
  {cn_14, 48},
  {cn_15, 48},
  {cn_16, 32},
  {cn_17, 16},
  {cn_18, 16},
  {cn_19, 32},
  {cn_20, 48},
  {cn_21, 48},
  {cn_22, 32},
  {cn_23, 32},
  {cn_24, 32},
  {cn_25, 32},
  {cn_26, 32},
  {cn_27, 32},
  {cn_28, 32},
  {cn_29, 32},
  {cn_30, 48},
  {cn_31, 64},
  {cn_32, 16},
  {cn_33, 64},
  {cn_34, 48},
  {cn_35, 48}
};

#define CN_TITLE         0
#define CN_HUM           1
#define CN_COMFORT       2
#define CN_NEAR          3
#define CN_RUNNING       4
#define CN_NOSENSOR      5
#define CN_PORTAL        6
#define CN_CONNECTING    7
#define CN_WIFIOK        8
#define CN_WIFIFAIL      9
#define CN_ON_T          10
#define CN_OFF_T         11
#define CN_MODE          12
#define CN_AUTO          13
#define CN_FORCE_ON      14
#define CN_FORCE_OFF     15
#define CN_OUTPUT        16
#define CN_ON            17
#define CN_OFF           18
#define CN_NET           19
#define CN_CONNECTED     20
#define CN_OFFLINE       21
#define CN_SETUP         22
#define CN_MON           23
#define CN_TUE           24
#define CN_WED           25
#define CN_THU           26
#define CN_FRI           27
#define CN_SAT           28
#define CN_SUN           29
#define CN_DEMO          30
#define CN_LIVE          31
#define CN_CELSIUS       32
#define CN_HOTSPOT       33
#define CN_SAVED         34
#define CN_RETRY         35

#define CN_COUNT 36


// 中文标签绘制: drawBitmap 自带背景色, 直接擦旧写新, 不用额外 fillRect
inline void drawCN(int x, int y, uint8_t id, uint16_t fg, uint16_t bg) {
  if (id >= CN_COUNT) return;
  tft.drawBitmap(x, y, CN_LABELS[id].bits, CN_LABELS[id].w, 16, fg, bg);
}
inline void clearRow(int y, int h) { tft.fillRect(10, y, 220, h, TFT_BLACK); }

// 一行里顺序排「中文点阵 + ASCII」, 自动推进游标, 避免手算像素宽度出错
static int rowX;
inline void rowBegin(int x) { rowX = x; }
inline void rowCN(int y, uint8_t id, uint16_t fg) {
  drawCN(rowX, y, id, fg, TFT_BLACK);
  rowX += CN_LABELS[id].w + 4;
}
inline void rowText(int y, const String& s, int size, uint16_t fg) {
  tft.setTextSize(size);
  tft.setTextColor(fg, TFT_BLACK);
  tft.setCursor(rowX, y + (16 - 8 * size) / 2);
  tft.print(s);
  rowX += s.length() * 6 * size + 4;
}

String clockString() {
  struct tm ti;
  if (!getLocalTime(&ti, 50)) return "--:--:--";
  char b[32];
  snprintf(b, sizeof(b), "%02d:%02d:%02d", ti.tm_hour, ti.tm_min, ti.tm_sec);
  return String(b);
}

String dateTimeString() {                 // 备用: 纯 ASCII 日期时间串 (屏上已改中文星期版)
  struct tm ti;
  if (!getLocalTime(&ti, 50)) return "--:--:--";
  char b[64];
  snprintf(b, sizeof(b), "%04d-%02d-%02d %02d:%02d:%02d",
           ti.tm_year + 1900, ti.tm_mon + 1, ti.tm_mday,
           ti.tm_hour, ti.tm_min, ti.tm_sec);
  return String(b);
}

// 屏上日期行: 数字日期 + 中文星期 + 时间, 每秒单独重画这一行
void drawDateTimeRow() {
  if (!tftOk) return;
  struct tm ti;
  clearRow(252, 18);
  if (!getLocalTime(&ti, 50)) {
    tft.setTextSize(1); tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    tft.setCursor(10, 256); tft.print("--:--:--");
    return;
  }
  char d[48], t[48];  // 放宽缓冲: 消除 GCC -Wformat-truncation 对 %02d 最坏 11 字节的保守告警
  snprintf(d, sizeof(d), "%04d-%02d-%02d", ti.tm_year + 1900, ti.tm_mon + 1, ti.tm_mday);
  snprintf(t, sizeof(t), "%02d:%02d:%02d", ti.tm_hour, ti.tm_min, ti.tm_sec);
  int wd = ti.tm_wday;
  if (wd < 0 || wd > 6) wd = 0;
  uint8_t wid = (wd == 0) ? CN_SUN : (uint8_t)(CN_MON + wd - 1);   // tm_wday: 0=周日
  rowBegin(10);
  rowText(252, String(d), 1, TFT_LIGHTGREY);
  rowCN(252, wid, TFT_LIGHTGREY);
  rowText(252, String(t), 1, TFT_LIGHTGREY);
}

void drawFrame() {
  tft.fillScreen(TFT_BLACK);
  tft.drawRect(4, 4, 232, 312, TFT_DARKGREY);
  drawCN(10, 6, CN_TITLE, TFT_CYAN, TFT_BLACK);          // 温度哨兵 (64px)
  tft.setTextSize(1);
  tft.setTextColor(TFT_CYAN, TFT_BLACK);
  tft.setCursor(10 + CN_LABELS[CN_TITLE].w + 6, 10); tft.print("v4.1");
  tft.setTextColor(TFT_DARKGREY, TFT_BLACK);
  tft.setCursor(10, 23); tft.print("SHT30 / ST7789");
  tft.drawLine(8, 34, 232, 34, TFT_DARKGREY);
  tft.drawLine(8, 286, 232, 286, TFT_DARKGREY);
}

void showUI() {
  if (!tftOk) return;
  char b[64];

  // 大字温度: 数字用内置 5 号字, 单位 ℃ 用中文点阵
  if (tempValid) snprintf(b, sizeof(b), "%.1f", tempFiltered);
  else           snprintf(b, sizeof(b), "--.-");
  uint16_t tc = fanOn ? TFT_RED : (tempValid && tempFiltered > cfgOn - 2.0f ? TFT_ORANGE : TFT_GREEN);
  tft.fillRect(10, 44, 220, 52, TFT_BLACK);
  tft.setTextSize(5); tft.setTextColor(tc, TFT_BLACK);
  tft.setCursor(10, 44); tft.print(b);
  drawCN(10 + strlen(b) * 30 + 8, 56, CN_CELSIUS, tc, TFT_BLACK);

  // 湿度
  clearRow(108, 18); rowBegin(10);
  rowCN(108, CN_HUM, TFT_LIGHTGREY);
  snprintf(b, sizeof(b), "%.1f %%", humidity);
  rowText(108, String(b), 2, TFT_LIGHTGREY);

  // 状态条 / 联网成功横幅 (两者共用同一块, 不重叠)
  uint16_t sc; uint8_t sid;
  bool banner = (wifiOkBannerMs && (millis() - wifiOkBannerMs < WIFI_OK_BANNER_MS));
  if      (banner)                              { sc = TFT_GREEN;    sid = CN_WIFIOK;   }
  else if (!tempValid)                          { sc = TFT_DARKGREY; sid = CN_NOSENSOR; }
  else if (fanOn)                               { sc = TFT_RED;      sid = CN_RUNNING;  }
  else if (tempFiltered > cfgOn - 2.0f)         { sc = TFT_ORANGE;   sid = CN_NEAR;     }
  else                                          { sc = TFT_GREEN;    sid = CN_COMFORT;  }
  tft.fillRect(10, 142, 220, 26, sc);
  drawCN(16, 147, sid, TFT_BLACK, sc);
  if (banner) {
    tft.setTextSize(1); tft.setTextColor(TFT_BLACK, sc);
    tft.setCursor(16 + CN_LABELS[sid].w + 6, 152);
    tft.print(WiFi.localIP().toString());
  }

  // 阈值
  clearRow(180, 18); rowBegin(10);
  rowCN(180, CN_ON_T, TFT_YELLOW);  rowText(180, String(cfgOn, 0), 1, TFT_YELLOW);
  rowCN(180, CN_OFF_T, TFT_YELLOW); rowText(180, String(cfgOff, 0), 1, TFT_YELLOW);
  tft.setTextSize(1); tft.setTextColor(TFT_YELLOW, TFT_BLACK);
  tft.setCursor(rowX, 184); tft.print("C");

  // 模式 + 输出
  clearRow(204, 18); rowBegin(10);
  rowCN(204, CN_MODE, TFT_WHITE);
  rowCN(204, mode == MODE_AUTO ? CN_AUTO : (mode == MODE_FORCE_ON ? CN_FORCE_ON : CN_FORCE_OFF), TFT_WHITE);
  rowCN(204, CN_OUTPUT, TFT_WHITE);
  rowCN(204, fanOn ? CN_ON : CN_OFF, fanOn ? TFT_RED : TFT_WHITE);

  // 网络行
  clearRow(228, 18); rowBegin(10);
  rowCN(228, CN_NET, TFT_LIGHTGREY);
  if (wifiOk) {
    rowCN(228, CN_CONNECTED, TFT_GREEN);
    rowText(228, WiFi.localIP().toString(), 1, TFT_LIGHTGREY);
#if MCP_ENABLE
    // MCP 语音状态: 绿=在线 / 橙=断线重连中 / 灰=未启动。只占 22px, 不新增行。
    rowText(228, "MCP", 1, mcpUp ? TFT_GREEN : (mcpTaskStarted ? TFT_ORANGE : TFT_DARKGREY));
#endif
  } else if (wifiPhase == WF_PORTAL) {
    rowCN(228, CN_PORTAL, TFT_YELLOW);
    rowText(228, "192.168.4.1", 1, TFT_LIGHTGREY);
  } else if (wifiPhase == WF_CONNECTING || wifiPhase == WF_APPLYING) {
    rowCN(228, CN_CONNECTING, TFT_ORANGE);
    rowText(228, "...", 1, TFT_LIGHTGREY);
  } else {
    rowCN(228, CN_OFFLINE, TFT_LIGHTGREY);
  }

  drawDateTimeRow();

  // 底部: 正常显示实验台/正式运行; 配网中显示「请连热点 + 热点名」
  clearRow(292, 18); rowBegin(10);
  if (wifiPhase == WF_PORTAL) {
    rowCN(292, CN_HOTSPOT, TFT_MAGENTA);
    rowText(292, WIFI_AP_NAME, 1, TFT_MAGENTA);
  } else {
#if DEMO_MODE
    rowCN(292, CN_DEMO, TFT_MAGENTA);
    rowText(292, simActive ? "SIM TEMP" : "RELAY COM/NO", 1, TFT_MAGENTA);
#else
    rowCN(292, CN_LIVE, TFT_MAGENTA);
    rowText(292, "RELAY -> FAN", 1, TFT_MAGENTA);
#endif
  }
}

// ================= JSON 状态 (MCP self.fan.get_status 直接用它) =================
String modeName() {
  return mode == MODE_AUTO ? "auto" : (mode == MODE_FORCE_ON ? "on" : "off");
}

String statusJson() {
  String j = "{";
  j += "\"device\":\"temp-guard-v4\"";
  j += ",\"fan\":" + String(fanOn ? "true" : "false");
  j += ",\"mode\":\"" + modeName() + "\"";
  j += ",\"temp\":" + String(tempValid ? tempFiltered : -99.0f, 1);
  j += ",\"humidity\":" + String(humidity, 1);
  j += ",\"on_threshold\":" + String(cfgOn, 1);
  j += ",\"off_threshold\":" + String(cfgOff, 1);
  j += ",\"relay\":" + String(fanOn ? "true" : "false");
  j += ",\"led\":" + String(fanOn ? "true" : "false");
  j += ",\"demo_mode\":" + String(DEMO_MODE ? "true" : "false");
#if DEMO_MODE
  j += ",\"simulated\":" + String(simActive ? "true" : "false");
#else
  j += ",\"simulated\":false";
#endif
  j += ",\"wifi\":" + String(wifiOk ? "true" : "false");
  j += ",\"ip\":\"" + WiFi.localIP().toString() + "\"";
  j += ",\"time\":\"" + clockString() + "\"";
  j += ",\"uptime\":" + String((millis() - uptimeStart) / 1000);
  j += ",\"selftest\":\"" + String(selfTestPass) + "/6\"";
  j += "}";
  return j;
}

void sendJson(int code, const String& json) {
  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.send(code, "application/json; charset=utf-8", json);
}
// 浏览器点按钮/提交表单 -> 303 跳回首页 (否则整页只剩一串 JSON, 看着像"网页挂了")
// curl / MCP 后台 / 小程序不带 Accept: text/html, 照旧拿到 JSON, 行为不变
void sendJsonOrBack(uint16_t code, const String& json) {
  if (server.header("Accept").indexOf("text/html") >= 0) {
    server.sendHeader("Location", "/", true);
    server.send(303, "text/plain; charset=utf-8", "303 See /");
  } else {
    sendJson(code, json);
  }
}
void handleState()  {
  // NTP 对表成功才算第 6 项 (只记一次): 时间戳 > 2023-11-14 说明 SNTP 已同步
  if (!ntpScored && wifiOk && time(nullptr) > 1700000000) {
    ntpScored = true;
    if (selfTestPass < 6) selfTestPass++;
  }
  sendJson(200, statusJson());
}
void handleFanOn()  { mode = MODE_FORCE_ON;  setFan(true);  saveMode(); sendJsonOrBack(200, statusJson()); }
void handleFanOff() { mode = MODE_FORCE_OFF; setFan(false); saveMode(); sendJsonOrBack(200, statusJson()); }
void handleFanAuto(){ mode = MODE_AUTO;      saveMode(); updateFanState(); sendJsonOrBack(200, statusJson()); }

void handleThresholds() {
  if (server.hasArg("on"))  { cfgOn  = server.arg("on").toFloat();  prefs.putFloat("cfgOn", cfgOn); }
  if (server.hasArg("off")) { cfgOff = server.arg("off").toFloat(); prefs.putFloat("cfgOff", cfgOff); }
  if (cfgOff >= cfgOn) cfgOff = cfgOn - 1.0f;      // 强制留至少 1℃ 滞回
  sendJsonOrBack(200, statusJson());
}

#if DEMO_MODE
// 实验专用: /api/simulate?temp=28 注入温度, /api/simulate?off=1 恢复真实传感器
void handleSimulate() {
  if (server.hasArg("off")) {
    simActive = false;
    if (!shtOk) tempValid = false;   // 没接 SHT30 时回到"无传感器", 别停在最后一个模拟值上
  }
  else if (server.hasArg("temp")) { simTemp = server.arg("temp").toFloat(); simActive = true; }
  updateFanState();
  sendJsonOrBack(200, statusJson());
}
#endif

// =====================================================================
//  MCP 客户端（阶段 1）—— 把电脑上的 sentinel_mcp_bridge.py 搬进固件
//  协议按 2026-11-14 09:23 实测报文实现（讲古MCP\mcp_trace.log）：
//    云端 -> initialize(protocolVersion 2024-11-05)
//         -> notifications/initialized（无 id，不回）
//         -> tools/list（回 MCP_TOOLS_JSON）
//         -> ping（回 {}） / tools/call（回 content + structuredContent）
//  ★ 铁律：工具回调直接调 setFan()/saveMode() 等内部函数，
//    绝不 HTTP 回环打 127.0.0.1:80 —— WebServer 单线程且 handleClient()
//    在 loop 里跑，MCP 任务那样请求会等不到响应，严重时双方互锁。
//  ★ TLS 握手 2~5 秒，全部放在独立任务里，不阻塞 2 秒采样与屏刷新。
// =====================================================================
#if MCP_ENABLE
#if __has_include("mcp_secret.h")
  #include "mcp_secret.h"          // 临时方案：里面只有一行 MCP_ENDPOINT（含 token）
#endif
#include "mcp_tools.h"             // MCP_TOOLS_JSON，从实测报文抄的 5 个工具定义

#ifndef MCP_ENDPOINT
  #define MCP_ENDPOINT ""          // 没有 secret 头文件 = 不启用
#endif

#define MCP_TLS_PORT      443
#define MCP_RECONNECT_MS  5000
#define MCP_TASK_STACK    16384        // TLS 握手吃栈，给足
#define MCP_TASK_CORE     0
#define MCP_TASK_PRIO     1

static WebSocketsClient mcpWs;
static String   mcpHost, mcpPath;
// mcpTaskStarted / mcpUp 已在文件头部定义(屏上要画), 这里不再重复定义
static unsigned long mcpUpMs = 0;
static uint32_t mcpRxCount = 0, mcpTxCount = 0, mcpToolCount = 0;
static portMUX_TYPE mcpMux = portMUX_INITIALIZER_UNLOCKED;

static String mcpModeTextCN() {
  if (mode == MODE_AUTO)     return "自动（按阈值启停）";
  if (mode == MODE_FORCE_ON) return "强制开启";
  return "强制关闭";
}

// 与电脑桥 get_status 的话术逐行对齐，小智念出来才一致
static String mcpStatusText() {
  String s = "温度哨兵当前状态：\n";
  s += "温度：";
  if (tempValid) s += String(tempFiltered, 1) + "℃";
  else           s += "传感器未就绪";
  s += "\n湿度：" + String(humidity, 1) + "%";
  s += "\n风扇/继电器："; s += (fanOn ? "已开启" : "已关闭");
  s += "\n工作模式：" + mcpModeTextCN();
  s += "\n阈值：高于 " + String(cfgOn, 1) + "℃ 开，低于 " + String(cfgOff, 1) + "℃ 关";
  return s;
}

static void mcpSendRaw(const String& s) {
  if (!mcpUp || !s.length()) return;
  // 用 const char* 重载：sendTXT(String&) 是非 const 引用，接不了 const String&
  mcpWs.sendTXT(s.c_str(), s.length());
  mcpTxCount++;
}

static void mcpSendResult(int id, const char* resultJson) {
  String s = "{\"jsonrpc\":\"2.0\",\"id\":";
  s += String(id);
  s += ",\"result\":";
  s += resultJson;
  s += "}";
  mcpSendRaw(s);
}

static void mcpSendError(int id, int code, const char* msg) {
  String s = "{\"jsonrpc\":\"2.0\",\"id\":";
  s += String(id);
  s += ",\"error\":{\"code\":";
  s += String(code);
  s += ",\"message\":\"";
  s += msg;
  s += "\"}}";
  mcpSendRaw(s);
}

// 工具结果：content[] + structuredContent + isError，与实测报文同构
static void mcpSendToolText(int id, const String& text, bool isError = false) {
  JsonDocument out;
  out["jsonrpc"] = "2.0";
  out["id"] = id;
  JsonObject r  = out["result"].to<JsonObject>();
  JsonArray  arr = r["content"].to<JsonArray>();
  JsonObject c0  = arr.add<JsonObject>();
  c0["type"] = "text";
  c0["text"] = text;
  r["structuredContent"]["result"] = text;
  r["isError"] = isError;
  String s;
  serializeJson(out, s);
  mcpSendRaw(s);
}

// 5 个工具的实现：全部直接操作内部状态，不走网络
static void mcpCallTool(int id, const char* name, JsonVariant args) {
  mcpToolCount++;
  String text;
  bool  isError = false;

  if (!strcmp(name, "get_status")) {
    text = mcpStatusText();

  } else if (!strcmp(name, "force_on")) {
    portENTER_CRITICAL(&mcpMux);
    mode = MODE_FORCE_ON;
    portEXIT_CRITICAL(&mcpMux);
    setFan(true);
    saveMode();
    text = "已强制开启风扇/继电器。当前 ";
    text += (fanOn ? "开启" : "未确认");
    text += "，温度 " + String(tempFiltered, 1) + "℃。";

  } else if (!strcmp(name, "force_off")) {
    portENTER_CRITICAL(&mcpMux);
    mode = MODE_FORCE_OFF;
    portEXIT_CRITICAL(&mcpMux);
    setFan(false);
    saveMode();
    text = "已强制关闭风扇/继电器。当前 ";
    text += (fanOn ? "开启" : "关闭");
    text += "。";

  } else if (!strcmp(name, "set_auto")) {
    portENTER_CRITICAL(&mcpMux);
    mode = MODE_AUTO;
    portEXIT_CRITICAL(&mcpMux);
    saveMode();
    updateFanState();          // 立刻按当前温度重算（保留滞回闩锁语义）
    text = "已切回自动模式：温度高于 " + String(cfgOn, 0) + "℃ 自动开，低于 "
           + String(cfgOff, 0) + "℃ 自动关。";

#if DEMO_MODE
  } else if (!strcmp(name, "inject_temp")) {
    float t = args["temp"] | 26.0f;
    simTemp = t;
    simActive = true;          // readTemperature() 里会直接用 simTemp
    updateFanState();
    text = "已向温度哨兵注入模拟温度 " + String(t, 1) + "℃（仅演示模式生效，用于测试 "
           + String(cfgOn, 0) + " 开 / " + String(cfgOff, 0) + " 关 的滞回逻辑）。";
#endif

  } else {
    text = String("未知工具：") + name;
    isError = true;
  }

  mcpSendToolText(id, text, isError);
}

// JSON-RPC 2.0 分发
static void mcpHandleText(uint8_t* payload, size_t len) {
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, payload, len);
  if (err) {
    Serial.printf("[MCP] JSON 解析失败: %s\n", err.c_str());
    return;
  }

  const char* method = doc["method"] | "";
  if (!method[0]) return;                       // 不是请求，忽略
  bool hasId = !doc["id"].isNull();
  int  id    = doc["id"] | -1;

  if (!strcmp(method, "initialize")) {
    mcpSendResult(id, "{\"protocolVersion\":\"2024-11-05\","
                      "\"capabilities\":{\"tools\":{\"listChanged\":false}},"
                      "\"serverInfo\":{\"name\":\"temp-guard-v4\",\"version\":\"4.1.0\"}}");
    Serial.println("[MCP] initialize -> ok (2024-11-05)");

  } else if (!strcmp(method, "notifications/initialized")) {
    // 通知，无 id，不需要回包

  } else if (!strcmp(method, "ping")) {
    mcpSendResult(id, "{}");

  } else if (!strcmp(method, "tools/list")) {
    String s = "{\"jsonrpc\":\"2.0\",\"id\":";
    s += String(id);
    s += ",\"result\":";
    s += MCP_TOOLS_JSON;
    s += "}";
    mcpSendRaw(s);
    Serial.println("[MCP] tools/list -> 5 tools");

  } else if (!strcmp(method, "tools/call")) {
    const char*  name = doc["params"]["name"] | "";
    JsonVariant  args = doc["params"]["arguments"];
    Serial.printf("[MCP] call %s\n", name);
    mcpCallTool(id, name, args);

  } else {
    if (hasId) mcpSendError(id, -32601, "Method not found");
  }
}

static void mcpOnEvent(WStype_t type, uint8_t* payload, size_t len) {
  switch (type) {
    case WStype_CONNECTED:
      mcpUp = true;
      mcpUpMs = millis();
      Serial.printf("[MCP] connected  heap=%u\n", (unsigned)ESP.getFreeHeap());
      break;
    case WStype_DISCONNECTED:
      if (mcpUp) Serial.println("[MCP] disconnected");
      mcpUp = false;
      break;
    case WStype_TEXT:
      mcpRxCount++;
      mcpHandleText(payload, len);
      break;
    case WStype_ERROR:
      Serial.println("[MCP] ws error");
      break;
    default:
      break;
  }
}

static void mcpTask(void*) {
  Serial.printf("[MCP] task start on core %d, free heap=%u\n",
                xPortGetCoreID(), (unsigned)ESP.getFreeHeap());
  mcpWs.beginSSL(mcpHost.c_str(), MCP_TLS_PORT, mcpPath.c_str());
  mcpWs.setReconnectInterval(MCP_RECONNECT_MS);
  mcpWs.enableHeartbeat(15000, 3000, 2);
  mcpWs.onEvent(mcpOnEvent);

  unsigned long lastReport = 0;
  for (;;) {
    mcpWs.loop();
    if (millis() - lastReport > 60000) {      // 每 60 秒一行，方便挂 4 小时观察
      lastReport = millis();
      Serial.printf("[MCP] up=%d rx=%lu tx=%lu calls=%lu heap=%u\n",
                    mcpUp ? 1 : 0, (unsigned long)mcpRxCount, (unsigned long)mcpTxCount,
                    (unsigned long)mcpToolCount, (unsigned)ESP.getFreeHeap());
    }
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}

static void mcpParseEndpoint(const String& url) {
  int p = url.indexOf("://");
  String rest = (p >= 0) ? url.substring(p + 3) : url;
  int s = rest.indexOf('/');
  if (s < 0) { mcpHost = rest; mcpPath = "/"; }
  else       { mcpHost = rest.substring(0, s); mcpPath = rest.substring(s); }
}

// loop() 里每圈调一次：WiFi 拿到 IP 后才起任务（没 IP 时 TLS 必失败）
void mcpTick() {
  if (mcpTaskStarted || !wifiOk) return;
  static const char* EP = MCP_ENDPOINT;
  if (!EP || !EP[0]) return;                  // 没配 endpoint 就静默不启用

  mcpParseEndpoint(String(EP));
  if (!mcpHost.length()) {
    Serial.println("[MCP] endpoint 解析失败，不启动");
    mcpTaskStarted = true;                    // 避免每圈刷屏
    return;
  }

  Serial.printf("[MCP] endpoint host=%s pathLen=%d\n", mcpHost.c_str(), mcpPath.length());
  BaseType_t ok = xTaskCreatePinnedToCore(mcpTask, "mcp", MCP_TASK_STACK, NULL,
                                          MCP_TASK_PRIO, NULL, MCP_TASK_CORE);
  if (ok == pdPASS) {
    mcpTaskStarted = true;
    Serial.println("[MCP] task created (stack=16KB, core=0)");
  } else {
    Serial.printf("[MCP] !! 任务创建失败 heap=%u，下圈重试\n",
                  (unsigned)ESP.getFreeHeap());
  }
}

// 本地查看 MCP 状态：http://哨兵IP/api/mcp
static void handleMcpState() {
  String j = "{\"enabled\":true";
  j += ",\"configured\":"; j += (mcpHost.length() ? "true" : "false");
  j += ",\"task\":";       j += (mcpTaskStarted ? "true" : "false");
  j += ",\"up\":";         j += (mcpUp ? "true" : "false");
  j += ",\"up_s\":";       j += (mcpUp ? String((millis() - mcpUpMs) / 1000) : String(0));
  j += ",\"rx\":";         j += String(mcpRxCount);
  j += ",\"tx\":";         j += String(mcpTxCount);
  j += ",\"calls\":";      j += String(mcpToolCount);
  j += ",\"heap\":";       j += String((unsigned)ESP.getFreeHeap());
  j += ",\"host\":\"";     j += mcpHost; j += "\"}";
  sendJson(200, j);
}

#else   // MCP_ENABLE == 0：保留空实现，loop 里那句调用不用改

void mcpTick() {}

#endif  // MCP_ENABLE

void handleRoot() {
  String s = "<!DOCTYPE html><html lang='zh'><head><meta charset='utf-8'>";
  s += "<meta name='viewport' content='width=device-width,initial-scale=1'><title>温度哨兵 v4</title>";
  s += "<style>body{font-family:sans-serif;background:#0d1117;color:#e6edf3;padding:18px;max-width:520px;margin:auto}";
  s += "h1{font-size:20px}.big{font-size:46px}.b{padding:12px 18px;background:#238636;color:#fff;border:none;border-radius:8px;font-size:16px;margin:6px 4px 6px 0;cursor:pointer}";
  s += ".b2{background:#6e40c9}.b3{background:#424a53}.box{background:#161b22;border:1px solid #30363d;border-radius:10px;padding:14px;margin:12px 0}";
  s += "input{width:90px;padding:6px;margin:4px}</style></head><body>";
  s += "<h1>温度哨兵 v4</h1>";
  s += "<div class='box'>进风温度 <span class='big'>" + String(tempValid ? tempFiltered : -99.0, 1) + " ℃</span>";
  s += "<br>湿度 " + String(humidity, 1) + "% ｜ 输出 <b>" + String(fanOn ? "ON" : "OFF") + "</b>";
  s += " ｜ 模式 " + modeName() + "</div>";
#if DEMO_MODE
  s += "<div class='box' style='border-color:#bc8cff'><b>实验台模式</b>：继电器动作 = 风扇开关。";
  s += "触点侧可空载验线圈，也可挂 5V 低压 LED 验触点回路；严禁 220V。<br>自检 " + String(selfTestPass) + "/6 ｜ 时间 " + clockString() + "</div>";
#endif
  s += "<div class='box'>";
  s += "<button class='b' onclick=\"fetch('/fan/on').then(()=>location.reload())\">强制开</button>";
  s += "<button class='b b2' onclick=\"fetch('/fan/auto').then(()=>location.reload())\">自动模式</button>";
  s += "<button class='b b3' onclick=\"fetch('/fan/off').then(()=>location.reload())\">强制关</button></div>";
#if DEMO_MODE
  s += "<div class='box'>模拟温度℃";
  s += "<input id='simT' type='number' step='0.5' value='" + String(tempValid ? tempFiltered : 26.0, 1) + "'>";
  s += "<button class='b' onclick=\"var v=document.getElementById('simT').value;fetch('/api/simulate?temp='+v).then(()=>location.reload())\">注入</button>";
  s += "<a href='#' onclick=\"fetch('/api/simulate?off=1').then(()=>location.reload());return false\" style='color:#58a6ff'>← 恢复真实传感器</a>";
  s += "<br><small>试试 28 → 输出 ON → 再输 23 → 输出 OFF，这就是 26/24 滞回</small></div>";
#endif
  s += "<div class='box'>";
  s += "启动℃<input id='thOn' type='number' step='0.5' value='" + String(cfgOn, 1) + "'>";
  s += " 停止℃<input id='thOff' type='number' step='0.5' value='" + String(cfgOff, 1) + "'>";
  s += "<br><button class='b' onclick=\"var a=document.getElementById('thOn').value,b=document.getElementById('thOff').value;fetch('/thresholds?on='+a+'&amp;off='+b).then(()=>location.reload())\">保存阈值</button></div>";
  s += "<p><a href='/wifi' style='color:#58a6ff'>WiFi 配网 / 重新选网</a> ｜ "
       "<a href='/wifi/reset' style='color:#f0883e'>清除已保存的 WiFi</a></p>";
  s += "<p><small>API: /api/state ｜ /fan/on ｜ /fan/off ｜ /fan/auto ｜ /thresholds</small></p>";
  s += "</body></html>";
  server.send(200, "text/html; charset=utf-8", s);
}


// ================= 配网网页 (扫描列表 -> 选网 -> 填密码 -> 保存) =================
String htmlEsc(const String& in) {
  String o; o.reserve(in.length() + 8);
  for (unsigned int i = 0; i < in.length(); i++) {
    char c = in[i];
    if      (c == '&') o += "&amp;";
    else if (c == '<') o += "&lt;";
    else if (c == '>') o += "&gt;";
    else if (c == '"') o += "&quot;";
    else if (c == '\'') o += "&#39;";
    else o += c;
  }
  return o;
}
String jsEsc(const String& in) {
  String o; o.reserve(in.length() + 8);
  for (unsigned int i = 0; i < in.length(); i++) {
    unsigned char c = (unsigned char)in[i];
    if (c == '\\' || c == '\'') { o += '\\'; o += (char)c; }
    else if (c < 0x20) { char q[8]; snprintf(q, sizeof(q), "\\x%02X", c); o += q; }
    else o += (char)c;                       // UTF-8 中文字节原样保留
  }
  return o;
}
const char* encName(int e) {
  switch (e) {
    case 0: return "OPEN";  case 1: return "WEP";   case 2: return "WPA";
    case 3: return "WPA2";  case 4: return "WPA/2"; case 5: return "ENTERPRISE";
    case 6: return "WPA3";  case 7: return "WPA2/3";
    default: return "?";
  }
}

static const char* PAGE_HEAD =
  "<!DOCTYPE html><html lang='zh'><head><meta charset='utf-8'>"
  "<meta name='viewport' content='width=device-width,initial-scale=1'>"
  "<title>温度哨兵 · WiFi 配网</title><style>"
  "body{font-family:sans-serif;background:#0d1117;color:#e6edf3;padding:16px;max-width:520px;margin:auto}"
  "h1{font-size:19px;margin:0 0 6px}.ok{font-size:44px;color:#3fb950;font-weight:700}"
  ".box{background:#161b22;border:1px solid #30363d;border-radius:10px;padding:12px;margin:12px 0}"
  ".net{display:flex;justify-content:space-between;align-items:center;padding:10px 8px;"
  "border-bottom:1px solid #30363d;cursor:pointer}.net:active{background:#238636}"
  ".net span{color:#8b949e;font-size:12px}"
  "input{width:100%;box-sizing:border-box;padding:10px;margin:6px 0;font-size:16px;"
  "background:#0d1117;color:#e6edf3;border:1px solid #30363d;border-radius:8px}"
  ".btn{width:100%;padding:12px;background:#238636;color:#fff;border:none;border-radius:8px;"
  "font-size:17px;font-weight:700;cursor:pointer}"
  "a{color:#58a6ff}small{color:#8b949e}"
  "</style></head><body>";

void handleWifiPage() {
  int n = WiFi.scanComplete();                 // -1 进行中 / -2 未开始或失败 / >=0 结果数
  if (server.hasArg("rescan") || n == -2) {
    if (n >= 0) WiFi.scanDelete();
    WiFi.scanNetworks(true);                 // ★ 异步扫描, 不阻塞 loop
    n = -1;
  }
  String s = PAGE_HEAD;
  s += "<h1>温度哨兵 · WiFi 配网</h1>";
  if (portalMsg.length()) s += "<div class='box'>" + htmlEsc(portalMsg) + "</div>";
  s += "<div class='box'><small>只列出 2.4GHz 网络 (ESP32-S3 不支持 5GHz)。"
       "WPA2-PSK/AES 最稳; 混合 WPA2/WPA3 偶尔握手超时。</small></div>";

  if (n < 0) {
    s += "<meta http-equiv='refresh' content='2;url=/wifi'>";
    s += "<div class='box'>正在扫描附近 WiFi… 2 秒后自动刷新</div>";
  } else {
    // 去重 (同名保留信号最强) + 按 RSSI 排序, 最多 24 条
    String names[24]; int rssis[24], chans[24], encs[24], cnt = 0;
    for (int i = 0; i < n && cnt < 24; i++) {
      String ss = WiFi.SSID(i);
      if (!ss.length()) continue;             // 隐藏网络不列
      int r = WiFi.RSSI(i);
      int dup = -1;
      for (int j = 0; j < cnt; j++) if (names[j] == ss) { dup = j; break; }
      if (dup >= 0) { if (r > rssis[dup]) rssis[dup] = r; continue; }
      names[cnt] = ss; rssis[cnt] = r; chans[cnt] = WiFi.channel(i);
      encs[cnt] = (int)WiFi.encryptionType(i); cnt++;
    }
    for (int a = 0; a < cnt; a++)
      for (int b = a + 1; b < cnt; b++)
        if (rssis[b] > rssis[a]) {
          String ts = names[a]; names[a] = names[b]; names[b] = ts;
          int ti = rssis[a]; rssis[a] = rssis[b]; rssis[b] = ti;
          ti = chans[a]; chans[a] = chans[b]; chans[b] = ti;
          ti = encs[a];  encs[a]  = encs[b];  encs[b]  = ti;
        }

    s += "<div class='box'>";
    if (!cnt) s += "没扫到网络。<a href='/wifi?rescan=1'>重新扫描</a>";
    for (int i = 0; i < cnt; i++) {
      s += "<div class='net' onclick=\"pick('" + jsEsc(names[i]) + "')\">";
      s += "<b>" + htmlEsc(names[i]) + "</b><span>" + String(rssis[i]) + "dBm · CH" +
           String(chans[i]) + " · " + encName(encs[i]) + "</span></div>";
    }
    s += "</div><div class='box'><a href='/wifi?rescan=1'>↻ 重新扫描</a></div>";

    s += "<form action='/wifi/save' method='post'><div class='box'>";
    s += "<small>点上面的网络名自动填入；隐藏网络请手输</small>";
    s += "<input id='ss' name='ssid' placeholder='WiFi 名称' required>";
    s += "<input id='pw' name='pass' type='password' placeholder='密码 (开放网络留空)'>";
    s += "<button class='btn' type='submit'>保存并连接</button>";
    s += "</div></form>";
    s += "<script>function pick(v){document.getElementById('ss').value=v;"
         "document.getElementById('pw').focus();}</script>";
  }
  s += "<p><small><a href='/'>← 返回控制页</a> ｜ 串口发 WIFIRESET 可清除凭据</small></p>";
  s += "</body></html>";
  server.send(200, "text/html; charset=utf-8", s);
}

void handleWifiSave() {
  String ss = server.arg("ssid"); ss.trim();
  String pw = server.arg("pass");
  String err;
  if      (!ss.length())        err = "网络名不能为空";
  else if (ss.length() > 32)    err = "网络名太长 (最多 32 字节)";
  else if (pw.length() > 63)    err = "密码太长 (最多 63 位)";
  else if (pw.length() && pw.length() < 8) err = "WPA 密码至少 8 位；开放网络请留空";

  String s = PAGE_HEAD;
  if (err.length()) {
    s += "<h1>配网</h1><div class='box'>" + htmlEsc(err) +
         "</div><p><a href='/wifi'>← 返回重新填写</a></p></body></html>";
    server.send(200, "text/html; charset=utf-8", s);
    return;
  }
  saveWifiCreds(ss, pw);                      // ★ 只写 NVS, 不进固件源码
  pendingSsid = ss; pendingPass = pw;
  wifiPhase = WF_APPLYING;                   // 延迟切网, 先让本页发完
  wifiPhaseMs = millis();

  s += "<h1>配网</h1><div class='box'><div class='ok'>OK ✔</div>";
  s += "<p><b>已保存，正在连接…</b></p>";
  s += "<p>请看设备屏：出现绿色「联网成功」和 IP 就算连上了；"
       "若十几秒后屏仍显示「配网中」，说明密码或频段不对，"
       "<a href='/wifi'>点这里重新选网</a>。</p>";
  s += "<p><small>连上后请让手机切回自家 WiFi，再用屏上的 IP 打开控制页。</small></p>";
  s += "</div></body></html>";
  server.send(200, "text/html; charset=utf-8", s);
  Serial.printf("[WIFI] 已保存凭据, SSID=%s (密码不打印)\n", ss.c_str());
}

void handleWifiReset() {
  clearWifiCreds();
  portalPending = true;
  portalPendingMsg = "已清除旧的 WiFi 凭据，请重新选网";
  wifiPhaseMs = millis();
  String s = PAGE_HEAD;
  s += "<h1>配网</h1><div class='box'><div class='ok'>OK ✔</div>"
       "<p>已清除保存的 WiFi，正在重新打开配网热点…</p>"
       "<meta http-equiv='refresh' content='3;url=http://192.168.4.1/wifi'>"
       "<p><a href='/wifi'>手动进入配网页</a></p></div></body></html>";
  server.send(200, "text/html; charset=utf-8", s);
}

void handleNotFound() {
  if (wifiPhase == WF_PORTAL) {              // Captive Portal: 任意域名都跳到配网页
    server.sendHeader("Location", "http://192.168.4.1/wifi", true);
    server.send(302, "text/plain", "");
  } else {
    server.send(404, "text/plain", "404");
  }
}

// ================= 持久化 =================
void saveMode() { prefs.putInt("mode", (int)mode); }
void loadMode() { mode = (FanMode)prefs.getInt("mode", (int)MODE_AUTO); }

// WiFi 凭据与 mode/cfgOn/relayHi 共用 NVS 命名空间 fanctrl; 只在配网/清凭据时写
void saveWifiCreds(const String& ss, const String& pw) {
  prefs.putString("wifiSsid", ss);
  prefs.putString("wifiPass", pw);
}
void clearWifiCreds() {
  prefs.remove("wifiSsid");
  prefs.remove("wifiPass");
}

// ================= WebServer (handler 只注册一次, begin 只调一次) =================
void startServer() {
  if (!serverHandlersAdded) {
    server.on("/",             handleRoot);
    server.on("/api/state",    handleState);   // ★ MCP self.fan.get_status 的数据源
    server.on("/api/status",   handleState);   // 旧网页兼容
    server.on("/fan/on",       handleFanOn);
    server.on("/fan/off",      handleFanOff);
    server.on("/fan/auto",     handleFanAuto);
    server.on("/thresholds",   handleThresholds);
#if DEMO_MODE
    server.on("/api/simulate", handleSimulate);
#endif
#if MCP_ENABLE
    server.on("/api/mcp",      handleMcpState);  // 本地看 MCP 连没连上：/api/mcp
#endif
    server.on("/wifi",         handleWifiPage);
    server.on("/wifi/save", HTTP_POST, handleWifiSave);
    server.on("/wifi/save", HTTP_GET,  handleWifiSave);
    server.on("/wifi/reset",   handleWifiReset);
    server.onNotFound(handleNotFound);
    serverHandlersAdded = true;
  }
  if (!serverStarted) { server.begin(); serverStarted = true; }
}

// ================= WiFi 非阻塞状态机 =================
void startSta(const String& ss, const String& pw) {
  if (dnsActive) { dnsServer.stop(); dnsActive = false; }
  WiFi.mode(WIFI_STA);
  WiFi.begin(ss.c_str(), pw.c_str());         // 非阻塞: 结果由 wifiTick() 轮询
  pendingSsid = ss; pendingPass = pw;
  wifiOk = false;
  wifiPhase = WF_CONNECTING;
  wifiPhaseMs = millis();
  lastRetryMs = millis();
  Serial.printf("[WIFI] 连接中: %s\n", ss.c_str());
  if (tftOk) showUI();
}

void enterPortal(const char* why) {
  portalMsg = why ? String(why) : String("");
  WiFi.mode(WIFI_AP_STA);                     // ★ 必须含 STA, 否则 scanNetworks 失败
  WiFi.softAP(WIFI_AP_NAME);
  delay(120);                                // 仅此一处短等待, 且不在 loop 里
  if (!dnsActive) { dnsServer.start(53, "*", WiFi.softAPIP()); dnsActive = true; }
  wifiOk = false;
  wifiPhase = WF_PORTAL;
  wifiPhaseMs = millis();
  startServer();                             // 配网页必须可用
  Serial.println("[WIFI] ===== SETUP PORTAL =====");
  Serial.printf("[WIFI] %s\n", portalMsg.c_str());
  Serial.printf("[WIFI] 手机连热点 %s -> 浏览器开 http://192.168.4.1/wifi\n", WIFI_AP_NAME);
  if (tftOk) showUI();
}

void onWifiConnected() {
  wifiOk = true;
  wifiPhase = WF_CONNECTED;
  wifiOkBannerMs = millis();
  // 自检不再凑数: WiFi 连上=第 4 项, 网页/API 起来=第 5 项, NTP 对表在 handleState 里记第 6 项
  if (!wifiScored) { wifiScored = true; if (selfTestPass < 6) selfTestPass++; }
  if (dnsActive) { dnsServer.stop(); dnsActive = false; }
  configTime(8 * 3600, 0, "ntp.aliyun.com", "ntp1.aliyun.com");
  ntpOk = false;                             // SNTP 后台对表, 不等待
  startServer();
  if (!httpScored) { httpScored = true; if (selfTestPass < 6) selfTestPass++; }
  Serial.println("[WIFI] ===== OK  联网成功 =====");
  Serial.printf("[WIFI] IP %s ｜ 屏上显示绿色「联网成功」\n", WiFi.localIP().toString().c_str());
#if DEMO_MODE
  beep(3);                                  // 三短鸣 (接了蜂鸣器才听得到)
#endif
  if (tftOk) showUI();
}

// ★ 每轮 loop 调一次。绝不 while / 绝不 delay 等网, 本地闭环永远全速跑。
void wifiTick() {
  if (dnsActive) dnsServer.processNextRequest();
  unsigned long now = millis();

  if (portalPending && now - wifiPhaseMs > WIFI_APPLY_DELAY_MS) {
    portalPending = false;
    enterPortal(portalPendingMsg.c_str());
    return;
  }

  if (wifiPhase == WF_CONNECTING) {
    if (WiFi.status() == WL_CONNECTED) onWifiConnected();
    else if (now - wifiPhaseMs > WIFI_CONNECT_TIMEOUT_MS)
      enterPortal("连不上已保存的 WiFi，请重新选网填密码");
  } else if (wifiPhase == WF_CONNECTED) {
    if (WiFi.status() != WL_CONNECTED) {
      if (wifiOk) { wifiOk = false; Serial.println("[WARN] WiFi 掉线，本地控温不受影响"); }
      if (now - lastRetryMs > WIFI_RETRY_MS) {     // 30 秒才重试一次, 不进配网、不阻塞
        lastRetryMs = now;
        WiFi.begin(pendingSsid.c_str(), pendingPass.c_str());
        Serial.println("[WIFI] 非阻塞重试连接");
      }
    } else if (!wifiOk) {
      onWifiConnected();
    }
  } else if (wifiPhase == WF_APPLYING) {
    if (now - wifiPhaseMs > WIFI_APPLY_DELAY_MS) startSta(pendingSsid, pendingPass);
  }
  // WF_PORTAL: 保持热点, 本地测温/按键/继电器/刷屏照常跑
}

// 串口命令: WIFIRESET 清凭据重配网 / WIFISTATUS 看状态 (无需额外硬件)
void checkSerialCmd() {
  static String buf;
  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == '\n' || c == '\r') {
      buf.trim(); buf.toUpperCase();
      if (buf == "WIFIRESET") {
        clearWifiCreds();
        enterPortal("串口命令已清除凭据，请重新选网");
      } else if (buf == "WIFISTATUS") {
        Serial.printf("[WIFI] phase=%d ok=%d ip=%s ssid=%s\n",
                      (int)wifiPhase, wifiOk, WiFi.localIP().toString().c_str(),
                      pendingSsid.c_str());
      }
      buf = "";
    } else if (buf.length() < 32) buf += c;
  }
}

void logStep(int n, const char* name, bool ok, const String& extra) {
  Serial.printf("[%d/6] %-16s %s  %s\n", n, name, ok ? "OK  " : "FAIL", extra.c_str());
  if (ok) selfTestPass++;
}

// ================= setup =================
// ================= setup =================
void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("\n===== TempGuard v4.1  SELF TEST =====");
#if DEMO_MODE
  Serial.println("MODE: DEMO - relay test (COM/NO load optional, NEVER 220V!)");
#else
  Serial.println("MODE: LIVE (relay -> fan)");
#endif

  // ★ prefs 必须最先 begin: 网络状态机要读 NVS 里的 WiFi 凭据
  prefs.begin("fanctrl", false);
  cfgOn  = prefs.getFloat("cfgOn", FAN_ON_ABOVE);
  cfgOff = prefs.getFloat("cfgOff", FAN_OFF_BELOW);
  relayActiveHigh = prefs.getInt("relayHi", RELAY_ACTIVE_HIGH);
  loadMode();
  if (cfgOff >= cfgOn) cfgOff = cfgOn - 1.0f;   // 防抖底线

  // --- [1/6] 输出通道 ---
  pinMode(LED_PIN, OUTPUT);    ledWrite(false);
  pinMode(BUZZER_PIN, OUTPUT); buzzerWrite(false);
#if RELAY_ENABLE
  pinMode(RELAY_PIN, OUTPUT);
#endif
  pinMode(BTN_PIN, INPUT_PULLUP);
  relayWrite(false);                       // 上电默认必须关
  fanOn = false;
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcAttach(BL_PIN, 5000, 8);
  ledcWrite(BL_PIN, 200);
#else
  ledcSetup(0, 5000, 8);
  ledcAttachPin(BL_PIN, 0);
  ledcWrite(0, 200);
#endif
  ledWrite(true);  delay(150); ledWrite(false);
  buzzerWrite(true); delay(80); buzzerWrite(false);
  logStep(1, "GPIO / outputs", true, "LED15 BZ14 RELAY16 BTN17 BL7");

  // --- [2/6] 彩屏 ---
  Serial.println("[2/6] 彩屏 init 开始 ...");  // 现场排障: 停在这行 = TFT_eSPI 卡在 SPI
  tft.init();
  // 2026-11-14 10:05 实拍诊断：TFT_eSPI 的 ST7789 驱动在 init 里无条件发送 INVON
  // （ST7789_Init.h:102），导致本屏呈"底片"状态——背景白、白字黑、整屏发亮。
  // 这里主动关掉反色。invertDisplay() 内部连发两次 INVOFF，库注释承认单发不可靠。
  tft.invertDisplay(false);
  Serial.println("[2/6] 彩屏 init 完成");
  tft.setRotation(0);
  tftOk = true;
  drawFrame();
  showUI();
  logStep(2, "ST7789 240x320", tftOk, "SPI 12/11/10/9/8 + 中文点阵");

  // --- [3/6] SHT30 ---
  Wire.begin(SHT_SDA, SHT_SCL);
  shtOk = sht31.begin(0x44);
  if (!shtOk) shtOk = sht31.begin(0x45);
  if (shtOk) {
    float t = sht31.readTemperature();
    float h = sht31.readHumidity();
    logStep(3, "SHT30 I2C", !isnan(t), String("T=") + String(t, 1) + "C H=" + String(h, 1) + "%");
  } else {
    logStep(3, "SHT30 I2C", false, "check 4/5 + Adafruit SHT31 library");
  }

  // --- [4/6] WiFi: 只发起, 不等待 ---
  bool forcePortal = (digitalRead(BTN_PIN) == LOW);   // 按住 GPIO17 上电 = 强制重新配网
  bootBtnHeld = forcePortal;   // 这次长按不参与切档; loop 里等松手再放行
  String ss = prefs.getString("wifiSsid", "");
  String pw = prefs.getString("wifiPass", "");
  pendingSsid = ss; pendingPass = pw;
  if (forcePortal) {
    clearWifiCreds(); ss = ""; pw = "";
    Serial.println("[WIFI] 开机按住按键 -> 强制重新配网 (松手后按键恢复切档)");
  }
  // 可选的出厂预置: 只有 NVS 为空、且源码两行填了东西、且没强制清凭据时才用
  if (!forcePortal && !ss.length() && String(WIFI_SSID).length()) {
    ss = WIFI_SSID; pw = WIFI_PASSWORD;
  }
  if (ss.length()) startSta(ss, pw);
  else             enterPortal("首次使用：请扫描并连接 WiFi");

  Serial.println("[4/6] WiFi           ASYNC  连接/配网在 loop 里跑，绝不阻塞本地控温");
  Serial.println("[5/6] NTP UTC+8      ASYNC  连上后自动对表");
  Serial.println("[6/6] HTTP :80       READY  配网页 /wifi ｜ API /api/state");
  Serial.printf("===== RESULT %d/6 PASS (本地 3 项) ; 网络异步 =====\n", selfTestPass);
  Serial.println("配网: 手机连热点 TempGuard-Setup -> http://192.168.4.1/wifi");
  Serial.println("串口命令: WIFIRESET 清除凭据 ｜ WIFISTATUS 查看状态");
  Serial.println("接线核对: 屏12/11/10/9/8/7  SHT30(4,5)  继电器16  按键17");
  uptimeStart = millis();
  showUI();
}

// ================= loop =================
void loop() {
  updateBuzzer();
  checkSerialCmd();

  // 按键: 自动 -> 强制开 -> 强制关 (本地闭环, 与网络无关)
  // 开机若按住 GPIO17 清凭据, 这次长按不能被当成每 400ms 一次的连击; 松手(变 HIGH)后才恢复正常单击
  if (bootBtnHeld) {
    if (digitalRead(BTN_PIN) == HIGH) bootBtnHeld = false;
  } else if (digitalRead(BTN_PIN) == LOW && millis() - lastBtnMs > 400) {
    lastBtnMs = millis();
    if      (mode == MODE_AUTO)     { mode = MODE_FORCE_ON;  setFan(true); }
    else if (mode == MODE_FORCE_ON) { mode = MODE_FORCE_OFF; setFan(false); }
    else                            { mode = MODE_AUTO; }
    saveMode();
  }

  wifiTick();                       // ★ 取代旧版「每 5 秒阻塞 20 秒」的重连

  // 每 2 秒: 测温 -> 判断 -> 刷新
  static unsigned long lastSample = 0;
  if (millis() - lastSample > SAMPLE_MS) {
    lastSample = millis();
    readTemperature();
    updateFanState();
    showUI();
    if (tempValid) {
#if DEMO_MODE
      const char* simTag = simActive ? " [SIM]" : "";
#else
      const char* simTag = "";
#endif
      Serial.printf("[T] %.1fC H%.0f%% out=%s mode=%s%s\n", tempFiltered, humidity,
                    fanOn ? "ON " : "OFF", modeName().c_str(), simTag);
    }
  }

  // 日期时间行每秒单独刷 (只擦 y=252 那一小块, 不整屏重绘)
  static unsigned long lastClock = 0;
  if (tftOk && millis() - lastClock > 1000) {
    lastClock = millis();
    drawDateTimeRow();
  }

  if (serverStarted) server.handleClient();   // 配网热点模式下也要服务网页
  mcpTick();                                  // MCP：WiFi 就绪后起任务（只起一次）
  delay(20);
}
