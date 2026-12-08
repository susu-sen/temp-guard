#ifndef BOARD_PINS_H_
#define BOARD_PINS_H_

// 小智 CAM 两态板 - 态1 时钟/MP3 播放器 引脚定义
// 与小智态(xiaozhi-handled-sd)共用同一块底板，脚位完全一致
// 主控：鹿小班 ESP32-S3-CAM-U2 / ESP32-S3-WROOM-1-N16R8 (16MB Flash + 8MB Octal PSRAM)
// 最后更新：2026-12-08

#include <driver/gpio.h>

// ===== ST7789 彩屏 GMT024 240x320 (8针SPI) =====
#define LCD_SCLK_PIN   GPIO_NUM_19   // 屏 3 SCL（占用原生USB D-，下载走CH340K）
#define LCD_MOSI_PIN   GPIO_NUM_20   // 屏 4 SDA（占用原生USB D+）
#define LCD_DC_PIN     GPIO_NUM_47   // 屏 6 DC
#define LCD_CS_PIN     GPIO_NUM_42   // 屏 7 CS
#define LCD_BLK_PIN    GPIO_NUM_45   // 屏 8 BL（上电低=灭屏，匹配strapping）
#define LCD_RST_PIN    GPIO_NUM_NC   // 屏 5 RST 并到 EN（硬件接线，固件不控）
#define LCD_WIDTH      240
#define LCD_HEIGHT     320

// ===== microSD (板载 1-bit SDIO) =====
#define SD_CLK_PIN     GPIO_NUM_39
#define SD_CMD_PIN     GPIO_NUM_38
#define SD_D0_PIN      GPIO_NUM_40
#define SD_MOUNT_POINT "/sdcard"

// ===== I2S 音频 → MAX98357A 功放 =====
#define I2S_BCLK_PIN   GPIO_NUM_21
#define I2S_LRCK_PIN   GPIO_NUM_14
#define I2S_DIN_PIN    GPIO_NUM_41
#define I2S_SAMPLE_RATE 44100        // MP3 常用 44.1k；功放宽压板不挑采样率

// ===== 三键（低有效，内部上拉，一端接GPIO一端接GND）=====
#define KEY_BOOT_PIN   GPIO_NUM_0    // 短按=播放/暂停；长按2s=切到小智态
#define KEY_VOLUP_PIN  GPIO_NUM_2    // 短按=音量+；长按=下一首（占板载LED_ON网）
#define KEY_VOLDN_PIN  GPIO_NUM_48   // 短按=音量-；长按=上一首（占板载WS2812线）

// ===== 切态：OTA 分区 =====
// 时钟固件烧 ota_0 (0x20000)，小智固件烧 ota_1 (0x410000)
// 长按 BOOT → esp_ota_set_boot_partition(ota_1) → 重启
#define XIAOZHI_OTA_SLOT 1

// 电量显示本版删除（GPIO1 已给小智态 MIC WS；两态共用底板，不占脚做不到 ADC）

#endif // BOARD_PINS_H_
