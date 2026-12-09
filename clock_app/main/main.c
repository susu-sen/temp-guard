#include "board_pins.h"
#include "sd_music.h"
#include "mp3_player.h"

#include <stdio.h>
#include <string.h>
#include <time.h>
#include <sys/time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"

#include "esp_log.h"
#include "esp_err.h"
#include "esp_system.h"
#include "nvs_flash.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_wifi.h"
#include "esp_sntp.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_vendor.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_lvgl_port.h"
#include "lvgl.h"
#include "esp_ota_ops.h"

#define TAG "clock"

// ---------- Wi-Fi（SNTP 需要联网）----------
#ifndef WIFI_SSID
#define WIFI_SSID ""
#endif
#ifndef WIFI_PASS
#define WIFI_PASS ""
#endif

static bool s_wifi_connected = false;

static void wifi_event_handler(void* arg, esp_event_base_t base, int32_t id, void* data) {
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        s_wifi_connected = false;
        vTaskDelay(2000 / portTICK_PERIOD_MS);
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        s_wifi_connected = true;
        ESP_LOGI(TAG, "WiFi got IP");
    }
}

static void wifi_init(void) {
    if (strlen(WIFI_SSID) == 0) {
        ESP_LOGW(TAG, "WiFi SSID empty, SNTP disabled (time from NVS/manual)");
        return;
    }
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    esp_event_handler_instance_t i1, i2;
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL, &i1));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL, &i2));

    wifi_config_t wifi_cfg = {0};
    strncpy((char*)wifi_cfg.sta.ssid, WIFI_SSID, sizeof(wifi_cfg.sta.ssid) - 1);
    strncpy((char*)wifi_cfg.sta.password, WIFI_PASS, sizeof(wifi_cfg.sta.password) - 1);
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_cfg));
    ESP_ERROR_CHECK(esp_wifi_start());
}

static void sntp_init_time(void) {
    if (!s_wifi_connected) return;
    esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, "ntp.aliyun.com");
    esp_sntp_setservername(1, "pool.ntp.org");
    esp_sntp_init();
    ESP_LOGI(TAG, "SNTP started");
}

// ---------- LVGL UI ----------
static lv_disp_t* s_disp;
static lv_obj_t* s_label_time;
static lv_obj_t* s_label_date;
static lv_obj_t* s_label_song;
static lv_obj_t* s_label_status;

static void ui_build(void) {
    lvgl_port_lock(0);
    lv_obj_t* scr = lv_disp_get_scr_act(s_disp);
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x101820), 0);

    // 上半区：时间（大字）
    s_label_time = lv_label_create(scr);
    lv_label_set_text(s_label_time, "--:--:--");
    lv_obj_set_style_text_font(s_label_time, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_label_time, lv_color_hex(0x00E5FF), 0);
    lv_obj_align(s_label_time, LV_ALIGN_TOP_MID, 0, 30);

    s_label_date = lv_label_create(scr);
    lv_label_set_text(s_label_date, "----/--/--  ---");
    lv_obj_set_style_text_font(s_label_date, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_label_date, lv_color_hex(0xB0C4DE), 0);
    lv_obj_align(s_label_date, LV_ALIGN_TOP_MID, 0, 95);

    // 分隔线
    lv_obj_t* line = lv_obj_create(scr);
    lv_obj_set_size(line, 200, 2);
    lv_obj_set_style_bg_color(line, lv_color_hex(0x304050), 0);
    lv_obj_set_style_border_width(line, 0, 0);
    lv_obj_align(line, LV_ALIGN_TOP_MID, 0, 130);

    // 下半区：播放器
    lv_obj_t* card = lv_obj_create(scr);
    lv_obj_set_size(card, 216, 150);
    lv_obj_align(card, LV_ALIGN_BOTTOM_MID, 0, -30);
    lv_obj_set_style_bg_color(card, lv_color_hex(0x1C2833), 0);
    lv_obj_set_style_border_color(card, lv_color_hex(0x304050), 0);
    lv_obj_set_style_radius(card, 8, 0);

    lv_obj_t* title = lv_label_create(card);
    lv_label_set_text(title, "MP3 PLAYER");
    lv_obj_set_style_text_color(title, lv_color_hex(0xFFB300), 0);
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, 8, 4);

    s_label_song = lv_label_create(card);
    lv_label_set_text(s_label_song, "(no mp3)");
    lv_obj_set_width(s_label_song, 190);
    lv_obj_set_style_text_font(s_label_song, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_label_song, lv_color_hex(0xFFFFFF), 0);
    lv_obj_align(s_label_song, LV_ALIGN_TOP_LEFT, 8, 30);

    s_label_status = lv_label_create(card);
    lv_label_set_text(s_label_status, "STOP");
    lv_obj_set_style_text_color(s_label_status, lv_color_hex(0x00FF7F), 0);
    lv_obj_align(s_label_status, LV_ALIGN_BOTTOM_LEFT, 8, -8);
    lvgl_port_unlock();
}

static void ui_update_task(void* arg) {
    static int tick = 0;
    while (1) {
        vTaskDelay(1000 / portTICK_PERIOD_MS);
        if (!s_disp) continue;

        char tbuf[32], dbuf[64], sbuf[64], nbuf[MAX_NAME_LEN];
        time_t now = time(NULL);
        struct tm ti;
        localtime_r(&now, &ti);
        if (ti.tm_year < 120) {
            snprintf(tbuf, sizeof(tbuf), "--:--:--");
            snprintf(dbuf, sizeof(dbuf), "waiting for SNTP...");
        } else {
            snprintf(tbuf, sizeof(tbuf), "%02d:%02d:%02d", ti.tm_hour, ti.tm_min, ti.tm_sec);
            static const char* wd[] = {"Sun","Mon","Tue","Wed","Thu","Fri","Sat"};
            snprintf(dbuf, sizeof(dbuf), "%04d/%02d/%02d  %s", ti.tm_year + 1900,
                     ti.tm_mon + 1, ti.tm_mday, wd[ti.tm_wday]);
        }
        snprintf(nbuf, sizeof(nbuf), "%s", mp3_player_current_name());
        mp3_state_t st = mp3_player_state();
        snprintf(sbuf, sizeof(sbuf), "%s  VOL:%d  %s",
                 st == MP3_PLAYING ? "PLAY" : (st == MP3_PAUSED ? "PAUSE" : "STOP"),
                 mp3_player_get_volume(),
                 s_wifi_connected ? "WiFi OK" : "WiFi --");

        // esp_lvgl_port 1.4 要求所有 LVGL 调用必须加锁
        lvgl_port_lock(0);
        lv_label_set_text(s_label_time, tbuf);
        lv_label_set_text(s_label_date, dbuf);
        lv_label_set_text(s_label_song, nbuf);
        lv_label_set_text(s_label_status, sbuf);
        lvgl_port_unlock();

        // 每 10 秒保存续播位置
        if (++tick % 10 == 0) mp3_player_save_position();
    }
}

// ---------- 三键 ----------
// BOOT: 短按=播放/暂停, 长按2s=切态（松手后重启）
// VOL+: 短按=音量+, 长按=下一首
// VOL-: 短按=音量-, 长按=上一首
typedef enum { KEY_BOOT = 0, KEY_VOLUP, KEY_VOLDN } key_id_t;
typedef struct { key_id_t id; bool pressed; uint32_t t_ms; } key_evt_t;
static QueueHandle_t s_key_queue;

static void key_isr_task(void* arg) {
    // 用轮询方式读 GPIO（简单可靠，避免 ISR 里做复杂逻辑）
    const struct { gpio_num_t pin; key_id_t id; } keys[] = {
        { KEY_BOOT_PIN, KEY_BOOT },
        { KEY_VOLUP_PIN, KEY_VOLUP },
        { KEY_VOLDN_PIN, KEY_VOLDN },
    };
    bool last[3] = { true, true, true };  // 内部上拉，默认高
    uint32_t down_t[3] = {0, 0, 0};
    const uint32_t LONG_MS = 2000;

    while (1) {
        for (int i = 0; i < 3; i++) {
            bool level = gpio_get_level(keys[i].pin);
            if (last[i] && !level) {           // 下降沿：按下
                down_t[i] = xTaskGetTickCount() * portTICK_PERIOD_MS;
            } else if (!last[i] && level) {    // 上升沿：松开
                // 长按触发时 down_t 已清零；此时松手不能再发短按事件，
                // 否则「长按下一首」会连带把音量也 +1。
                if (down_t[i] > 0) {
                    key_evt_t ev = { .id = keys[i].id, .pressed = false, .t_ms = 0 };
                    xQueueSend(s_key_queue, &ev, 0);
                }
                down_t[i] = 0;
            }
            last[i] = level;
        }
        // 长按检测（BOOT 长按要等松手才动作，避免拉低GPIO0进下载）
        for (int i = 0; i < 3; i++) {
            if (!last[i] && down_t[i] > 0) {
                uint32_t held = xTaskGetTickCount() * portTICK_PERIOD_MS - down_t[i];
                if (held >= LONG_MS) {
                    down_t[i] = 0;  // 只触发一次
                    key_evt_t ev = { .id = keys[i].id, .pressed = true, .t_ms = held };
                    xQueueSend(s_key_queue, &ev, 0);
                }
            }
        }
        vTaskDelay(20 / portTICK_PERIOD_MS);
    }
}

static void switch_to_xiaozhi(void) {
    ESP_LOGI(TAG, "switching to Xiaozhi (OTA slot %d)", XIAOZHI_OTA_SLOT);
    mp3_player_save_position();
    mp3_player_stop_and_release_i2s();

    const esp_partition_t* target = esp_partition_find_first(
        ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0 + XIAOZHI_OTA_SLOT, NULL);
    if (target && esp_ota_set_boot_partition(target) == ESP_OK) {
        ESP_LOGI(TAG, "set boot partition to ota_%d, rebooting", XIAOZHI_OTA_SLOT);
        esp_restart();
    } else {
        ESP_LOGE(TAG, "set boot partition failed");
    }
}

static void key_handle_task(void* arg) {
    key_evt_t ev;
    while (1) {
        if (xQueueReceive(s_key_queue, &ev, portMAX_DELAY) != pdTRUE) continue;
        if (ev.pressed) {
            // 长按
            if (ev.id == KEY_BOOT) switch_to_xiaozhi();
            else if (ev.id == KEY_VOLUP) mp3_player_next();
            else if (ev.id == KEY_VOLDN) mp3_player_prev();
        } else {
            // 短按
            if (ev.id == KEY_BOOT) mp3_player_toggle_pause();
            else if (ev.id == KEY_VOLUP) mp3_player_volume_up();
            else if (ev.id == KEY_VOLDN) mp3_player_volume_down();
        }
    }
}

static void keys_init(void) {
    s_key_queue = xQueueCreate(16, sizeof(key_evt_t));
    gpio_config_t cfg = {
        .pin_bit_mask = (1ULL << KEY_BOOT_PIN) | (1ULL << KEY_VOLUP_PIN) | (1ULL << KEY_VOLDN_PIN),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&cfg));
    xTaskCreate(key_isr_task, "key_poll", 2048, NULL, 10, NULL);
    xTaskCreate(key_handle_task, "key_handle", 2048, NULL, 5, NULL);
}

// ---------- 屏初始化 ----------
static void lcd_init(void) {
    spi_bus_config_t buscfg = {
        .mosi_io_num = LCD_MOSI_PIN,
        .miso_io_num = -1,
        .sclk_io_num = LCD_SCLK_PIN,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = LCD_WIDTH * LCD_HEIGHT * sizeof(uint16_t),
    };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI3_HOST, &buscfg, SPI_DMA_CH_AUTO));

    esp_lcd_panel_io_handle_t io = NULL;
    esp_lcd_panel_io_spi_config_t io_cfg = {
        .dc_gpio_num = LCD_DC_PIN,
        .cs_gpio_num = LCD_CS_PIN,
        .spi_mode = 0,
        .pclk_hz = 40 * 1000 * 1000,
        .trans_queue_depth = 10,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(SPI3_HOST, &io_cfg, &io));

    esp_lcd_panel_handle_t panel = NULL;
    esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = LCD_RST_PIN,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,  // 到货实测：偏红蓝就换 BGR
        .bits_per_pixel = 16,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io, &panel_cfg, &panel));
    esp_lcd_panel_reset(panel);
    esp_lcd_panel_init(panel);
    esp_lcd_panel_invert_color(panel, true);         // 到货实测：黑白反就改 false
    esp_lcd_panel_mirror(panel, false, false);
    esp_lcd_panel_disp_on_off(panel, true);

    // 背光
    gpio_config_t bl = {
        .pin_bit_mask = (1ULL << LCD_BLK_PIN),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&bl);
    gpio_set_level(LCD_BLK_PIN, 1);  // 到货实测：若上电不亮改 0

    lvgl_port_cfg_t lvgl_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    lvgl_cfg.task_priority = 3;
    lvgl_cfg.task_stack = 8192;
    ESP_ERROR_CHECK(lvgl_port_init(&lvgl_cfg));

    lvgl_port_display_cfg_t disp_cfg = {
        .io_handle = io,
        .panel_handle = panel,
        .buffer_size = LCD_WIDTH * 16,
        .double_buffer = true,
        .hres = LCD_WIDTH,
        .vres = LCD_HEIGHT,
        .monochrome = false,
        .rotation = { .swap_xy = false, .mirror_x = false, .mirror_y = false },
        .flags = { .buff_dma = true },
    };
    s_disp = lvgl_port_add_disp(&disp_cfg);
    ESP_ERROR_CHECK(s_disp ? ESP_OK : ESP_FAIL);
}

void app_main(void) {
    ESP_LOGI(TAG, "Clock+MP3 app starting (IDF 6.1)");

    // NVS（mmap 用于 OTA，stores 用于我们的状态）
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    // 打印当前启动分区（调试用）
    const esp_partition_t* running = esp_ota_get_running_partition();
    ESP_LOGI(TAG, "running partition: %s @ 0x%x", running->label, running->address);

    lcd_init();
    ui_build();

    sd_music_init();
    mp3_player_init();
    keys_init();

    wifi_init();
    // SNTP 在拿到 IP 后由事件触发更稳，这里简单延时启动
    vTaskDelay(2000 / portTICK_PERIOD_MS);
    sntp_init_time();

    xTaskCreate(ui_update_task, "ui_update", 4096, NULL, 4, NULL);

    // 自动从保存的曲目开始播放
    mp3_player_play(mp3_player_current_track());
}
