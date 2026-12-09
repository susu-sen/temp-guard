#include "mp3_player.h"
#include "board_pins.h"
#include "sd_music.h"
// minimp3 是 header-only：整个工程只能在这一个 TU 里定义实现宏，
// 否则 mp3dec_init / mp3dec_decode_frame 链接时报 undefined reference。
#define MINIMP3_IMPLEMENTATION
#include "minimp3/minimp3_ex.h"

#include <stdio.h>
#include <string.h>
#include <math.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/event_groups.h>
#include <esp_log.h>
#include <esp_err.h>
#include <nvs_flash.h>
#include <nvs.h>
#include <driver/i2s_std.h>

#define TAG "mp3"

#define NVS_NAMESPACE "clock_state"
#define NVS_KEY_TRACK "track"
#define NVS_KEY_POS   "bytepos"
#define NVS_KEY_VOL   "volume"

#define MP3_FRAME_SAMPLES 1152
#define DMA_BUF_SAMPLES   1024

static mp3_state_t s_state = MP3_STOPPED;
static int s_track = 0;
static int s_volume = 60;              // 0~100
static int s_bytepos = 0;              // 当前曲目续播字节偏移（NVS）
static TaskHandle_t s_task = NULL;
static EventGroupHandle_t s_evt;
#define EVT_PLAY   (1 << 0)
#define EVT_STOP   (1 << 1)
#define EVT_NEXT   (1 << 2)
#define EVT_PREV   (1 << 3)

static i2s_chan_handle_t s_tx_chan = NULL;

// ---------- NVS ----------
static void nvs_save(void) {
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_i32(h, NVS_KEY_TRACK, s_track);
    nvs_set_i32(h, NVS_KEY_VOL, s_volume);
    nvs_set_i32(h, NVS_KEY_POS, s_bytepos);
    nvs_commit(h);
    nvs_close(h);
}

static void nvs_load(int* track, int* vol) {
    *track = 0; *vol = 60; s_bytepos = 0;
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) != ESP_OK) return;
    int32_t v = 0;
    if (nvs_get_i32(h, NVS_KEY_TRACK, &v) == ESP_OK) *track = (int)v;
    if (nvs_get_i32(h, NVS_KEY_VOL, &v) == ESP_OK) *vol = (int)v;
    if (nvs_get_i32(h, NVS_KEY_POS, &v) == ESP_OK) s_bytepos = (v > 0) ? (int)v : 0;
    nvs_close(h);
    if (*vol < 0) *vol = 0;
    if (*vol > 100) *vol = 100;
}

// ---------- I2S ----------
static void i2s_init(void) {
    if (s_tx_chan) return;
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan_cfg.dma_desc_num = 4;
    chan_cfg.dma_frame_num = DMA_BUF_SAMPLES;
    chan_cfg.auto_clear = true;
    ESP_ERROR_CHECK(i2s_new_channel(&chan_cfg, &s_tx_chan, NULL));

    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(I2S_SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = I2S_BCLK_PIN,
            .ws   = I2S_LRCK_PIN,
            .dout = I2S_DIN_PIN,
            .din  = I2S_GPIO_UNUSED,
            .invert_flags = { .mclk_inv = false, .bclk_inv = false, .ws_inv = false },
        },
    };
    ESP_ERROR_CHECK(i2s_channel_init_std_mode(s_tx_chan, &std_cfg));
    ESP_ERROR_CHECK(i2s_channel_enable(s_tx_chan));
    ESP_LOGI(TAG, "I2S TX initialized");
}

void mp3_player_stop_and_release_i2s(void) {
    xEventGroupSetBits(s_evt, EVT_STOP);
    if (s_task) {
        xTaskNotifyWait(0, 0, NULL, 2000 / portTICK_PERIOD_MS);
        vTaskDelete(s_task);
        s_task = NULL;
    }
    if (s_tx_chan) {
        i2s_channel_disable(s_tx_chan);
        i2s_del_channel(s_tx_chan);
        s_tx_chan = NULL;
    }
    s_state = MP3_STOPPED;
}

// ---------- 解码播放任务 ----------
static void apply_volume(int16_t* buf, size_t samples) {
    // 软件增益：0~100 -> 0.0~1.0 的平方曲线，听感更线性
    float g = (float)s_volume / 100.0f;
    g = g * g;
    for (size_t i = 0; i < samples; i++) {
        buf[i] = (int16_t)(buf[i] * g);
    }
}

static void play_task(void* arg) {
    const playlist_t* pl = sd_music_scan();
    if (pl->count <= 0) {
        ESP_LOGW(TAG, "no mp3 in /sdcard/music");
        s_state = MP3_STOPPED;
        vTaskDelete(NULL);
        return;
    }
    if (s_track >= pl->count) s_track = 0;
    i2s_init();

    mp3dec_t dec;
    mp3dec_init(&dec);

    while (1) {
        EventBits_t bits = xEventGroupWaitBits(s_evt, EVT_PLAY | EVT_STOP | EVT_NEXT | EVT_PREV,
                                               pdTRUE, pdFALSE, 0);
        if (bits & EVT_STOP) break;
        if (bits & EVT_NEXT) { s_track = (s_track + 1) % pl->count; s_bytepos = 0; nvs_save(); }
        if (bits & EVT_PREV) { s_track = (s_track - 1 + pl->count) % pl->count; s_bytepos = 0; nvs_save(); }

        const track_t* t = &pl->items[s_track];
        FILE* f = fopen(t->path, "rb");
        if (!f) {
            ESP_LOGW(TAG, "open %s failed", t->path);
            s_track = (s_track + 1) % pl->count;
            s_bytepos = 0;
            vTaskDelay(500 / portTICK_PERIOD_MS);
            continue;
        }
        // 断点续播：从 NVS 保存的字节偏移继续；超过文件大小则从头播放
        fseek(f, 0, SEEK_END);
        long file_size = ftell(f);
        if (s_bytepos > 0 && (long)s_bytepos < file_size) fseek(f, s_bytepos, SEEK_SET);
        else { s_bytepos = 0; rewind(f); }
        ESP_LOGI(TAG, "playing [%d/%d] %s from byte %d/%ld",
                 s_track + 1, pl->count, t->name, s_bytepos, file_size);
        s_state = MP3_PLAYING;

        // 从当前偏移起读取（限制到 8MB，避免超大文件吃满 PSRAM）
        static const size_t MAX_MP3_BYTES = 8 * 1024 * 1024;
        size_t cap = MAX_MP3_BYTES;
        uint8_t* mp3 = (uint8_t*)heap_caps_malloc(cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!mp3) mp3 = (uint8_t*)malloc(cap);
        if (!mp3) { fclose(f); ESP_LOGE(TAG, "no mem for mp3 buffer"); break; }
        size_t total = fread(mp3, 1, cap, f);
        fclose(f);
        ESP_LOGI(TAG, "read %d bytes", (int)total);

        mp3dec_frame_info_t info;
        size_t offset = 0;
        size_t base_pos = (size_t)s_bytepos;   // 本次解码对应的文件绝对偏移
        int16_t pcm[MP3_FRAME_SAMPLES * 2];  // 立体声
        while (offset < total) {
            if (xEventGroupGetBits(s_evt) & (EVT_STOP | EVT_NEXT | EVT_PREV)) break;
            if (s_state == MP3_PAUSED) {
                vTaskDelay(50 / portTICK_PERIOD_MS);
                continue;
            }
            int samples = mp3dec_decode_frame(&dec, mp3 + offset, total - offset, pcm, &info);
            if (info.frame_bytes <= 0) break;
            offset += info.frame_bytes;
            s_bytepos = (int)(base_pos + offset);   // 供 main.c 定时 write-back 到 NVS
            if (samples > 0) {
                apply_volume(pcm, samples * info.channels);
                size_t bytes = samples * info.channels * sizeof(int16_t);
                size_t written = 0;
                i2s_channel_write(s_tx_chan, pcm, bytes, &written, 1000 / portTICK_PERIOD_MS);
            }
        }
        free(mp3);
        if (s_track >= pl->count) s_track = 0;
        s_track = (s_track + 1) % pl->count;  // 整首播完→下一首
        s_bytepos = 0;                        // 下一首从头开始
        nvs_save();
    }
    vTaskDelete(NULL);
}

// ---------- 公共 API ----------
void mp3_player_init(void) {
    s_evt = xEventGroupCreate();
    int vol;
    nvs_load(&s_track, &vol);
    s_volume = vol;
    ESP_LOGI(TAG, "restored track=%d vol=%d", s_track, s_volume);
}

void mp3_player_play(int track_index) {
    const playlist_t* pl = sd_music_scan();
    if (pl->count <= 0) return;
    if (track_index >= 0) s_track = track_index % pl->count;
    if (s_task) { xEventGroupSetBits(s_evt, EVT_STOP); vTaskDelay(100 / portTICK_PERIOD_MS); vTaskDelete(s_task); s_task = NULL; }
    xEventGroupClearBits(s_evt, EVT_STOP | EVT_NEXT | EVT_PREV);
    xEventGroupSetBits(s_evt, EVT_PLAY);
    xTaskCreate(play_task, "mp3_play", 8192, NULL, 5, &s_task);
}

void mp3_player_toggle_pause(void) {
    if (s_state == MP3_PLAYING) s_state = MP3_PAUSED;
    else if (s_state == MP3_PAUSED) s_state = MP3_PLAYING;
    else mp3_player_play(s_track);
}
void mp3_player_next(void) {
    const playlist_t* pl = sd_music_scan();
    if (pl->count <= 0) return;
    s_track = (s_track + 1) % pl->count;
    s_bytepos = 0;
    xEventGroupSetBits(s_evt, EVT_NEXT);
}
void mp3_player_prev(void) {
    const playlist_t* pl = sd_music_scan();
    if (pl->count <= 0) return;
    s_track = (s_track - 1 + pl->count) % pl->count;
    s_bytepos = 0;
    xEventGroupSetBits(s_evt, EVT_PREV);
}
void mp3_player_volume_up(void) {
    s_volume += 10; if (s_volume > 100) s_volume = 100; nvs_save();
}
void mp3_player_volume_down(void) {
    s_volume -= 10; if (s_volume < 0) s_volume = 0; nvs_save();
}
int mp3_player_get_volume(void) { return s_volume; }
mp3_state_t mp3_player_state(void) { return s_state; }
int mp3_player_current_track(void) { return s_track; }
const char* mp3_player_current_name(void) {
    const playlist_t* pl = sd_music_scan();
    if (pl->count <= 0 || s_track >= pl->count) return "(no mp3)";
    return pl->items[s_track].name;
}
void mp3_player_save_position(void) { nvs_save(); }
