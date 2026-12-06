# 小智掌机开发板 — retro-go 固件（云端编译）

用 GitHub Actions 编译 retro-go 掌机固件，适配小智掌机开发板（ESP32-S3 N16R8 + ST7796S 480×320）。

## 为什么云端编译

本机访问 GitHub 大文件极慢（工具链 100MB+ 要数小时），改用 GitHub Actions 的 Docker 环境，云端网速快、约 20~40 分钟出固件。

## 板级配置

- **芯片**：ESP32-S3 N16R8（16MB Flash + 8MB Octal PSRAM）
- **屏**：3.5 寸 ST7796S，480×320，RGB565，4 线 SPI，驱动沿用官方 `ili9341.h`（命令集兼容）
- **音频**：MAX98357A（I2S BCK=4 / WS=5 / DATA=7）
- **SD 卡**：独立 SPI3，CS=GPIO8
- **按键**：8 个直连 GPIO（2/38/39/40/41/42/47/48），内部上拉低有效
- **电池检测**：GPIO1（ADC1_CH0，分压 1/2）

详细 GPIO 表见 `D:\WorkBuddy\小智掌机开发板_方案\小智掌机开发板_完整方案_v2.0_定稿_20261206.md` §4。

## 目录结构

```
.github/workflows/build.yml        # Actions 编译流程
targets/xiaozhi-handheld/
  config.h                         # 屏/按键/音频/SD 全部引脚与 ST7796S 初始化序列
  env.py                           # IDF_TARGET=esp32s3, 默认编译 launcher+retro-core
  sdkconfig                        # 16MB Flash + Octal PSRAM
```

## 编译

推送到 main 分支即自动触发，也可在 Actions 页面手动点 "Run workflow"。编译完在 Artifacts 下载 `xiaozhi-handheld-firmware`。

## 到货实测后要微调的点

屏的这几个参数没有实物测不了，编译能过但可能白屏/反色/方向不对，到货后改 `config.h` 重编（增量编译几分钟）：

1. `RG_SCREEN_ROTATION`（0~7）：横屏方向
2. `RG_SCREEN_RGB_BGR`（0/1）：颜色红蓝颠倒就切
3. `RG_SCREEN_INIT()` 里的 `0x36` MADCTL 值：与 ROTATION 配合
4. `RG_GPIO_LCD_BCKL`：背光极性（我们板经 Q1 驱动，高电平亮）；若反了加 `RG_GPIO_LCD_BCKL_INVERT`
5. 按键 GPIO：对照实物丝印逐脚核

## 烧录

`.fw` 用 odroid-go-firmware 从 SD 卡安装，或 `.img` 用 esptool 直接烧：

```
esptool.py write_flash --flash_size 16MB 0x0 retro-go_*.img
```

⚠️ 烧录前先核实芯片身份（按项目硬规矩）。
