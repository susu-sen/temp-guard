#ifndef SD_MUSIC_H_
#define SD_MUSIC_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MAX_TRACKS 64
#define MAX_NAME_LEN 128

typedef struct {
    char name[MAX_NAME_LEN];   // 中文文件名（UTF-8）
    char path[256];            // 绝对路径
} track_t;

typedef struct {
    track_t items[MAX_TRACKS];
    int count;
} playlist_t;

bool sd_music_init(void);
bool sd_music_mounted(void);
const playlist_t* sd_music_scan(void);   // 扫描 /sdcard/music 下 *.mp3
const char* sd_music_get_mount(void);

#endif // SD_MUSIC_H_
