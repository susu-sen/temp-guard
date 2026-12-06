// ============================================================
// 小智掌机开发板 - retro-go target 配置
// ESP32-S3 N16R8 (16MB Flash + 8MB Octal PSRAM) + ST7796S 480x320
// 板载: MAX98357A(功放) + SD卡 + 8按键 + 三档切换开关
// 依据: 小智掌机开发板_完整方案_v2.0 GPIO网络表(23项)
// ============================================================

// Target definition
#define RG_TARGET_NAME             "XIAOZHI-HANDHELD"

// Storage —— SD卡用独立SPI, CS=GPIO8
#define RG_STORAGE_ROOT             "/sd"
#define RG_STORAGE_SDSPI_HOST       SPI3_HOST
#define RG_STORAGE_SDSPI_SPEED      SDMMC_FREQ_DEFAULT

// Audio —— MAX98357A, I2S BCK=4 WS=5 DATA=7 (掌机只用功放放音,麦克风不用)
#define RG_AUDIO_USE_INT_DAC        0
#define RG_AUDIO_USE_EXT_DAC        1

// Video —— ST7796S 480x320 RGB565, 驱动沿用 ili9341.h(命令集兼容)
#define RG_SCREEN_DRIVER            0   // 0 = ILI9341/ST7789 (ST7796S兼容)
#define RG_SCREEN_HOST              SPI2_HOST
#define RG_SCREEN_SPEED             SPI_MASTER_FREQ_40M
#define RG_SCREEN_BACKLIGHT         1
#define RG_SCREEN_WIDTH             480
#define RG_SCREEN_HEIGHT            320
// RG_SCREEN_ROTATION/RGB_BGR 在 rg_display.c 中控制 MADCTL(0x36)低3位;
// 这里保留 INVERT 与 OFFSET 便于到货实测微调
#define RG_SCREEN_ROTATION          0   // 0~7 到货实测调,横屏正常为0或4
#define RG_SCREEN_RGB_BGR           1   // ST7796S 默认BGR
#define RG_SCREEN_VISIBLE_AREA      {0, 0, 0, 0}
#define RG_SCREEN_SAFE_AREA         {0, 0, 0, 0}

// ST7796S 初始化序列 —— 基于 ILI9488/ST7796S 通用序列(4线SPI, RGB565)
// 注意: ili9341.h 的 lcd_init() 已经发过 0x01(reset) 和 0x3A(0x55=RGB565),
//       并在最后发 0x11(sleep out) 和 0x29(display on),这里只补 ST7796S 特有配置
#define RG_SCREEN_INIT()                                                      \
    ILI9341_CMD(0xC0, 0x19, 0x1A);        /* Power Control 1 */              \
    ILI9341_CMD(0xC1, 0x10);              /* Power Control 2 */              \
    ILI9341_CMD(0xC5, 0x00, 0x19, 0x80);  /* VCOM Control */                 \
    ILI9341_CMD(0x36, 0x08);              /* MADCTL: BGR, 横屏 */            \
    ILI9341_CMD(0xB1, 0x00, 0x10);        /* Frame Rate 60Hz */              \
    ILI9341_CMD(0xB4, 0x00);              /* Display Inversion Control */    \
    ILI9341_CMD(0xB6, 0x02, 0x22);        /* Display Function Control */     \
    ILI9341_CMD(0xE0, 0x0F,0x10,0x0B,0x0A,0x04,0x07,0x28,0x53,0x0C,0x05,0x2A,0x00,0x00,0x00,0x00); \
    ILI9341_CMD(0xE1, 0x00,0x0F,0x04,0x05,0x0B,0x08,0x27,0x2C,0x03,0x0A,0x05,0x0D,0x00,0x00,0x00);

// Input —— 8按键直连GPIO, 全部内部上拉、低电平有效
// 网络表: KEY_UP=2 DOWN=38 LEFT=39 RIGHT=40 A=41 B=42 SEL=47 START=48
#define RG_GAMEPAD_GPIO_MAP {\
    {RG_KEY_UP,     .num = GPIO_NUM_2,  .pullup = 1, .level = 0},\
    {RG_KEY_DOWN,   .num = GPIO_NUM_38, .pullup = 1, .level = 0},\
    {RG_KEY_LEFT,   .num = GPIO_NUM_39, .pullup = 1, .level = 0},\
    {RG_KEY_RIGHT,  .num = GPIO_NUM_40, .pullup = 1, .level = 0},\
    {RG_KEY_A,      .num = GPIO_NUM_41, .pullup = 1, .level = 0},\
    {RG_KEY_B,      .num = GPIO_NUM_42, .pullup = 1, .level = 0},\
    {RG_KEY_SELECT, .num = GPIO_NUM_47, .pullup = 1, .level = 0},\
    {RG_KEY_START,  .num = GPIO_NUM_48, .pullup = 1, .level = 0},\
}

// Battery —— 分压检测 GPIO1 (R7/R8 100k+100k, 满电4.2V->2.1V)
#define RG_BATTERY_DRIVER           1
#define RG_BATTERY_ADC_UNIT         ADC_UNIT_1
#define RG_BATTERY_ADC_CHANNEL      ADC_CHANNEL_0   // GPIO1 = ADC1_CH0
// 分压比1/2: raw(mV)*2 = 电池电压; 3.7V->3700, 4.2V->4200
#define RG_BATTERY_CALC_PERCENT(raw) (((raw) * 2.f - 3500.f) / (4200.f - 3500.f) * 100.f)
#define RG_BATTERY_CALC_VOLTAGE(raw) ((raw) * 2.f * 0.001f)

// Status LED —— 板上无专用LED,禁用(设NC)
// #define RG_GPIO_LED               GPIO_NUM_NC

// SPI Display —— 网络表: SCL=12 MOSI=11 RES=13 DC=14 CS=10 BLK=9
#define RG_GPIO_LCD_MISO            GPIO_NUM_NC     // 屏不回读,9针座第9脚SDA0不接
#define RG_GPIO_LCD_MOSI            GPIO_NUM_11
#define RG_GPIO_LCD_CLK             GPIO_NUM_12
#define RG_GPIO_LCD_CS              GPIO_NUM_10
#define RG_GPIO_LCD_DC              GPIO_NUM_14
#define RG_GPIO_LCD_BCKL            GPIO_NUM_9      // 经Q1 8050驱动,高电平亮
#define RG_GPIO_LCD_RST             GPIO_NUM_13

// SD Card —— 独立SPI3, CS=GPIO8
#define RG_GPIO_SDSPI_MISO          GPIO_NUM_NC
#define RG_GPIO_SDSPI_MOSI          GPIO_NUM_11
#define RG_GPIO_SDSPI_CLK           GPIO_NUM_12
#define RG_GPIO_SDSPI_CS            GPIO_NUM_8

// External I2S DAC (MAX98357A) —— BCK=4 WS=5 DATA=7
#define RG_GPIO_SND_I2S_BCK         4
#define RG_GPIO_SND_I2S_WS          5
#define RG_GPIO_SND_I2S_DATA        7
