// A态时钟日历 LVGL 界面 —— 翻页钟风格 (深蓝底 + 青色大数字)
// 参考 DD_Clock (ESP32-S3 N16R8 + LVGL 8.3) 的时钟页风格
// 布局: 顶部状态栏 / 中部左右双大数字块(时·分) / 底部信息条 / 档位提示
#include "clock_ui.h"
#include "board_pins.h"
#include "lvgl.h"

// 全汉字库 (覆盖3500常用字, LVGL8格式)
LV_FONT_DECLARE(lv_font_source_han_sans_bold_14);

#define FONT_CN      (&lv_font_source_han_sans_bold_14)
#define FONT_BIG     LV_FONT_DEFAULT   // 见 main.c: 全局默认字体设为 montserrat_48

// 配色: 深蓝底 + 青色数字
#define C_BG         lv_color_hex(0x0a1420)
#define C_PANEL      lv_color_hex(0x0e2033)
#define C_BORDER     lv_color_hex(0x1c3550)
#define C_CYAN       lv_color_hex(0x5fd0ff)
#define C_WHITE      lv_color_hex(0xdceaf5)
#define C_GRAY       lv_color_hex(0x8fa8bd)
#define C_GRAY_DIM   lv_color_hex(0x6f8aa3)
#define C_GREEN      lv_color_hex(0x4fd6a0)
#define C_TAG_BG     lv_color_hex(0x123a5c)

static lv_obj_t *label_hour;
static lv_obj_t *label_min;
static lv_obj_t *label_sec;
static lv_obj_t *label_date;
static lv_obj_t *label_weekday;
static lv_obj_t *label_batt;
static lv_obj_t *label_sntp;
static lv_obj_t *label_ampm;
static lv_obj_t *label_date_small;

static const char *weekday_cn[7] = {
    "星期日", "星期一", "星期二", "星期三", "星期四", "星期五", "星期六"
};

// 给对象设置本地样式: 文字色 + 字体
static void style_label(lv_obj_t *obj, lv_color_t color, const lv_font_t *font)
{
    lv_obj_set_style_text_color(obj, color, 0);
    lv_obj_set_style_text_font(obj, font, 0);
}

static lv_obj_t *create_label(lv_obj_t *parent, const char *txt,
                              lv_color_t color, const lv_font_t *font)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, txt);
    style_label(l, color, font);
    return l;
}

void clock_ui_init(void)
{
    lv_obj_t *scr = lv_scr_act();
    lv_obj_set_size(scr, LCD_WIDTH, LCD_HEIGHT);
    lv_obj_set_style_bg_color(scr, C_BG, 0);
    lv_obj_set_style_pad_all(scr, 0, 0);
    lv_obj_set_style_pad_row(scr, 0, 0);

    // ===== 顶部状态栏 =====
    lv_obj_t *bar = lv_obj_create(scr);
    lv_obj_set_size(bar, LCD_WIDTH - 32, 34);
    lv_obj_set_pos(bar, 16, 8);
    lv_obj_set_style_bg_opa(bar, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(bar, 0, 0);
    lv_obj_set_style_pad_all(bar, 0, 0);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    // 左: "A · 时钟" 标签
    lv_obj_t *tag = lv_obj_create(bar);
    lv_obj_set_size(tag, LV_SIZE_CONTENT, 24);
    lv_obj_set_style_bg_color(tag, C_TAG_BG, 0);
    lv_obj_set_style_bg_opa(tag, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(tag, 0, 0);
    lv_obj_set_style_pad_all(tag, 0, 0);
    lv_obj_set_style_pad_hor(tag, 8, 0);
    lv_obj_set_style_radius(tag, 4, 0);
    label_date_small = create_label(tag, "A 时钟", C_CYAN, FONT_CN);
    lv_obj_center(label_date_small);

    // 右: 电量
    label_batt = create_label(bar, "78%", C_GRAY, FONT_CN);

    // ===== 主体: 左右双数字块 =====
    lv_obj_t *body = lv_obj_create(scr);
    lv_obj_set_size(body, LCD_WIDTH - 32, 190);
    lv_obj_set_pos(body, 16, 46);
    lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(body, 0, 0);
    lv_obj_set_style_pad_all(body, 0, 0);
    lv_obj_set_style_pad_column(body, 16, 0);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(body, LV_FLEX_ALIGN_SPACE_EVENLY,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    // 时块
    lv_obj_t *hour_box = lv_obj_create(body);
    lv_obj_set_size(hour_box, 200, 180);
    lv_obj_set_style_bg_color(hour_box, C_PANEL, 0);
    lv_obj_set_style_bg_opa(hour_box, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(hour_box, C_BORDER, 0);
    lv_obj_set_style_border_width(hour_box, 1, 0);
    lv_obj_set_style_radius(hour_box, 8, 0);
    lv_obj_set_style_pad_all(hour_box, 0, 0);
    lv_obj_set_flex_flow(hour_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(hour_box, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    create_label(hour_box, "时 HOUR", C_GRAY_DIM, FONT_CN);
    label_hour = create_label(hour_box, "15", C_CYAN, FONT_BIG);
    label_ampm = create_label(hour_box, "上午", C_GRAY_DIM, FONT_CN);

    // 分块
    lv_obj_t *min_box = lv_obj_create(body);
    lv_obj_set_size(min_box, 200, 180);
    lv_obj_set_style_bg_color(min_box, C_PANEL, 0);
    lv_obj_set_style_bg_opa(min_box, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(min_box, C_BORDER, 0);
    lv_obj_set_style_border_width(min_box, 1, 0);
    lv_obj_set_style_radius(min_box, 8, 0);
    lv_obj_set_style_pad_all(min_box, 0, 0);
    lv_obj_set_flex_flow(min_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(min_box, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    create_label(min_box, "分 MIN", C_GRAY_DIM, FONT_CN);
    label_min = create_label(min_box, "51", C_CYAN, FONT_BIG);
    label_sec = create_label(min_box, "秒 07", C_GRAY_DIM, FONT_CN);

    // ===== 日期区: 放大显示 (2026 / 12月07日 星期一) =====
    label_date = create_label(scr, "2026/12/07", C_WHITE, FONT_BIG);
    lv_obj_set_pos(label_date, 20, 240);
    label_weekday = create_label(scr, "星期一", C_GRAY, FONT_CN);
    lv_obj_set_pos(label_weekday, 300, 258);

    // ===== 底部状态栏 =====
    label_sntp = create_label(scr, "SNTP", C_GREEN, FONT_CN);
    lv_obj_set_pos(label_sntp, 20, 296);
}

void clock_ui_update(const clock_data_t *d)
{
    char buf[32];

    lv_label_set_text_fmt(label_hour, "%02d", d->hour);
    lv_label_set_text_fmt(label_min,  "%02d", d->min);
    lv_label_set_text_fmt(label_sec,  "秒 %02d", d->sec);

    // 日期放大显示
    lv_label_set_text_fmt(label_date, "%04d/%02d月%02d日", d->year, d->mon, d->day);
    int wd = d->wday;
    if (wd < 0 || wd > 6) wd = 0;
    lv_label_set_text(label_weekday, weekday_cn[wd]);

    lv_label_set_text_fmt(label_batt, "%d%%", d->battery_pct);
    lv_label_set_text(label_ampm, d->hour < 12 ? "上午" : "下午");
    lv_label_set_text(label_sntp, d->sntp_synced ? "SNTP 已同步" : "SNTP 同步中");
}
