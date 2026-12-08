#ifndef MP3_PLAYER_H_
#define MP3_PLAYER_H_

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    MP3_STOPPED = 0,
    MP3_PLAYING,
    MP3_PAUSED,
} mp3_state_t;

void mp3_player_init(void);
void mp3_player_play(int track_index);   // 从歌单第 index 首开始
void mp3_player_toggle_pause(void);
void mp3_player_next(void);
void mp3_player_prev(void);
void mp3_player_volume_up(void);
void mp3_player_volume_down(void);
int  mp3_player_get_volume(void);
mp3_state_t mp3_player_state(void);
int  mp3_player_current_track(void);
const char* mp3_player_current_name(void);
void mp3_player_save_position(void);     // 写 NVS：曲目+字节偏移+音量
void mp3_player_stop_and_release_i2s(void); // 切态前调用

#endif // MP3_PLAYER_H_
