#include "sd_music.h"
#include "board_pins.h"

#include <stdio.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>

#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#include "driver/sdmmc_host.h"
#include "driver/gpio.h"

#define TAG "sd_music"

static bool s_mounted = false;
static sdmmc_card_t* s_card = NULL;
static playlist_t s_playlist;

bool sd_music_init(void) {
    if (s_mounted) return true;

    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.slot = SDMMC_HOST_SLOT_0;
    host.flags = (host.flags & ~(SDMMC_HOST_FLAG_4BIT | SDMMC_HOST_FLAG_8BIT)) | SDMMC_HOST_FLAG_1BIT;
    host.max_freq_khz = SDMMC_FREQ_PROBING;

    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 1;
    slot.clk = SD_CLK_PIN;
    slot.cmd = SD_CMD_PIN;
    slot.d0  = SD_D0_PIN;
    slot.d1 = slot.d2 = slot.d3 = GPIO_NUM_NC;
    slot.cd = SDMMC_SLOT_NO_CD;
    slot.wp = SDMMC_SLOT_NO_WP;

    esp_vfs_fat_sdmmc_mount_config_t mount_cfg = {
        .format_if_mount_failed = false,
        .max_files = 8,
        .allocation_unit_size = 16 * 1024,
    };

    esp_err_t ret = esp_vfs_fat_sdmmc_mount(SD_MOUNT_POINT, &host, &slot, &mount_cfg, &s_card);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "SD mount failed: %s", esp_err_to_name(ret));
        s_mounted = false;
        return false;
    }
    s_mounted = true;
    sdmmc_card_print_info(stdout, s_card);
    ESP_LOGI(TAG, "SD mounted at %s", SD_MOUNT_POINT);
    return true;
}

bool sd_music_mounted(void) { return s_mounted; }
const char* sd_music_get_mount(void) { return SD_MOUNT_POINT; }

static bool ends_with_mp3(const char* name) {
    size_t n = strlen(name);
    if (n < 4) return false;
    return strcasecmp(name + n - 4, ".mp3") == 0;
}

const playlist_t* sd_music_scan(void) {
    memset(&s_playlist, 0, sizeof(s_playlist));
    if (!s_mounted) return &s_playlist;

    const char* dirs[] = { SD_MOUNT_POINT "/music", SD_MOUNT_POINT };
    for (int d = 0; d < 2 && s_playlist.count < MAX_TRACKS; d++) {
        DIR* dir = opendir(dirs[d]);
        if (!dir) continue;
        struct dirent* e;
        while ((e = readdir(dir)) != NULL && s_playlist.count < MAX_TRACKS) {
            if (!ends_with_mp3(e->d_name)) continue;
            track_t* t = &s_playlist.items[s_playlist.count];
            snprintf(t->name, sizeof(t->name), "%.127s", e->d_name);
            // 手动拼接路径，避免 -Werror=format-truncation 对双 %s 的保守报警
            size_t dlen = strlen(dirs[d]);
            if (dlen > sizeof(t->path) - 2) dlen = sizeof(t->path) - 2;
            memcpy(t->path, dirs[d], dlen);
            t->path[dlen] = '/';
            size_t nlen = strlen(e->d_name);
            size_t room = sizeof(t->path) - dlen - 2;
            if (nlen > room) nlen = room;
            memcpy(t->path + dlen + 1, e->d_name, nlen);
            t->path[dlen + 1 + nlen] = '\0';
            s_playlist.count++;
        }
        closedir(dir);
        if (s_playlist.count > 0) break;  // /music 有歌就不再扫根目录
    }
    ESP_LOGI(TAG, "playlist: %d mp3 files", s_playlist.count);
    return &s_playlist;
}
