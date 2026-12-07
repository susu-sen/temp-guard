// 小智掌机开发板 - A态时钟 引脚定义
// 依据: 完整方案_v2.0 GPIO网络表(23项), 与 retro-go target 完全一致
#ifndef BOARD_PINS_H
#define BOARD_PINS_H

// ST7796S 3.5寸 480x320 SPI屏 (9针座)
#define PIN_LCD_SCL     12
#define PIN_LCD_MOSI    11
#define PIN_LCD_RES     13
#define PIN_LCD_DC      14
#define PIN_LCD_CS      10
#define PIN_LCD_BLK     9       // 经Q1 8050驱动, 高电平亮

#define LCD_WIDTH       480
#define LCD_HEIGHT      320

// 电池分压检测 (R7/R8 100k+100k, 满电4.2V->2.1V)
#define PIN_BAT_ADC     1
#define BAT_DIV_RATIO   2.0f

// WiFi 配置 (sdkconfig 提供, 首次可改这里烧录验证)
#ifndef WIFI_SSID
#define WIFI_SSID       "your-ssid"
#endif
#ifndef WIFI_PASSWORD
#define WIFI_PASSWORD   "your-password"
#endif

#endif
