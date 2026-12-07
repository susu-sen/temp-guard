#ifndef _BOARD_CONFIG_H_
#define _BOARD_CONFIG_H_

#include <driver/gpio.h>

// 小智掌机开发板 B 态：ESP32-S3 N16R8 + ST7796S 480x320 SPI
// 引脚以《小智掌机开发板_完整方案_v2.0》GPIO 网络表为准。

#define AUDIO_INPUT_SAMPLE_RATE  16000
#define AUDIO_OUTPUT_SAMPLE_RATE 24000

// INMP441 与 MAX98357A 共用 BCLK/LRCK， dac 与 mic 数据线分开
#define AUDIO_I2S_METHOD_SIMPLEX
#define AUDIO_I2S_MIC_GPIO_WS   GPIO_NUM_5
#define AUDIO_I2S_MIC_GPIO_SCK  GPIO_NUM_4
#define AUDIO_I2S_MIC_GPIO_DIN  GPIO_NUM_6
#define AUDIO_I2S_SPK_GPIO_DOUT GPIO_NUM_7
#define AUDIO_I2S_SPK_GPIO_BCLK GPIO_NUM_4
#define AUDIO_I2S_SPK_GPIO_LRCK GPIO_NUM_5

// 与方案一致：8 个功能键
#define KEY_UP_PIN     GPIO_NUM_2
#define KEY_DOWN_PIN   GPIO_NUM_38
#define KEY_LEFT_PIN   GPIO_NUM_39
#define KEY_RIGHT_PIN  GPIO_NUM_40
#define KEY_A_PIN      GPIO_NUM_41
#define KEY_B_PIN      GPIO_NUM_42
#define KEY_SEL_PIN    GPIO_NUM_47
#define KEY_START_PIN  GPIO_NUM_48

#define BUILTIN_LED_GPIO        GPIO_NUM_NC
#define BOOT_BUTTON_GPIO        KEY_A_PIN
#define TOUCH_BUTTON_GPIO       GPIO_NUM_NC
#define VOLUME_UP_BUTTON_GPIO   KEY_UP_PIN
#define VOLUME_DOWN_BUTTON_GPIO KEY_DOWN_PIN

// ST7796S 9 针 SPI 屏：SCL=12 MOSI=11 RES=13 DC=14 CS=10 BLK=9
#define DISPLAY_BACKLIGHT_PIN GPIO_NUM_9
#define DISPLAY_MOSI_PIN      GPIO_NUM_11
#define DISPLAY_CLK_PIN       GPIO_NUM_12
#define DISPLAY_RES_PIN       GPIO_NUM_13
#define DISPLAY_DC_PIN        GPIO_NUM_14
#define DISPLAY_CS_PIN        GPIO_NUM_10

// 复用小智官方 ST7789 驱动路径；ST7796S 基础命令集兼容。
// 实物若有初始化差异，后续只需在板级 .cc 增加 vendor init commands。
#define LCD_TYPE_ST7789_SERIAL
#define DISPLAY_WIDTH             480
#define DISPLAY_HEIGHT            320
#define DISPLAY_MIRROR_X          false
#define DISPLAY_MIRROR_Y          false
#define DISPLAY_SWAP_XY           true
#define DISPLAY_INVERT_COLOR      true
#define DISPLAY_RGB_ORDER         LCD_RGB_ELEMENT_ORDER_BGR
#define DISPLAY_OFFSET_X          0
#define DISPLAY_OFFSET_Y          0
#define DISPLAY_BACKLIGHT_OUTPUT_INVERT false
#define DISPLAY_SPI_MODE          0

#endif // _BOARD_CONFIG_H_
