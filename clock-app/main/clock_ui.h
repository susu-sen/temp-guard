#ifndef CLOCK_UI_H
#define CLOCK_UI_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    int   hour;
    int   min;
    int   sec;
    int   year;
    int   mon;
    int   day;
    int   wday;       // 0=Sunday
    int   battery_pct;
    bool  sntp_synced;
} clock_data_t;

// 创建时钟界面 (LVGL 8)
void clock_ui_init(void);

// 更新界面数据 (每秒调用一次)
void clock_ui_update(const clock_data_t *data);

#endif
