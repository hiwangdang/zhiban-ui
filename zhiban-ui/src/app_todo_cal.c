#include "apps.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define TODOS_PATH "/mnt/udisk/todos.txt"
#define MAX_TODOS 12

typedef struct {
    int done;
    char text[96];
} TodoItem;

static int g_tab = 0; /* 0=Todos, 1=Calendar */
static TodoItem g_todos[MAX_TODOS];
static int g_todo_count = 0;
static int g_quick_idx = 0;

static const char *g_quick_presets[6] = {
    "喝一杯温水 (补充水分)",
    "活动肩颈拉伸 5 分钟",
    "阅读电子书 20 分钟",
    "背诵 10 个英语单词",
    "整理今日待办与复盘",
    "按时休息保护眼睛"
};

static void save_todos(void) {
    FILE *f = fopen(TODOS_PATH, "w");
    if (!f) return;
    for (int i = 0; i < g_todo_count; i++) {
        fprintf(f, "%d|%s\n", g_todos[i].done, g_todos[i].text);
    }
    fclose(f);
}

static void load_todos(void) {
    g_todo_count = 0;
    FILE *f = fopen(TODOS_PATH, "r");
    if (f) {
        char line[128];
        while (fgets(line, sizeof(line), f) && g_todo_count < MAX_TODOS) {
            char *nl = strpbrk(line, "\r\n");
            if (nl) *nl = '\0';
            if (strlen(line) >= 3 && line[1] == '|') {
                g_todos[g_todo_count].done = (line[0] == '1') ? 1 : 0;
                snprintf(g_todos[g_todo_count].text, 96, "%s", line + 2);
                g_todo_count++;
            }
        }
        fclose(f);
    }
    if (g_todo_count == 0) {
        g_todos[0] = (TodoItem){0, "体验 ZhibanOS 2.0 双排新桌面"};
        g_todos[1] = (TodoItem){0, "用网络 FM 听一首喜欢的歌"};
        g_todos[2] = (TodoItem){0, "每日喝水 8 杯保持健康"};
        g_todo_count = 3;
        save_todos();
    }
}

void todo_init(void) { load_todos(); }
void todo_reload(void) { load_todos(); }
void todo_shutdown(void) {}

void todo_handle_event(AppState *st, const TouchEvent *ev) {
    if (ev->type != TOUCH_TAP) return;
    if (app_handle_topbar_tap(st, ev->x, ev->y, 1)) return;

    int w = gfx_width(), h = gfx_height();
    int y = TOPBAR_H + 10;
    Rect t0 = {20, y, 180, 46};
    Rect t1 = {200, y, 180, 46};
    if (rect_contains(t0, ev->x, ev->y)) { g_tab = 0; st->need_redraw = 1; return; }
    if (rect_contains(t1, ev->x, ev->y)) { g_tab = 1; st->need_redraw = 1; return; }

    if (g_tab == 0) {
        int list_y = y + 62;
        for (int i = 0; i < g_todo_count && i < 4; i++) {
            Rect row = {20, list_y + i * 68, w - 40, 58};
            if (rect_contains(row, ev->x, ev->y)) {
                g_todos[i].done = !g_todos[i].done;
                save_todos();
                st->need_redraw = 1;
                return;
            }
        }
        Rect b_add = {20, h - 68, 240, 54};
        Rect b_clr = {w - 240, h - 68, 220, 54};
        if (rect_contains(b_add, ev->x, ev->y)) {
            if (g_todo_count < MAX_TODOS) {
                g_todos[g_todo_count].done = 0;
                snprintf(g_todos[g_todo_count].text, 96, "%s", g_quick_presets[g_quick_idx % 6]);
                g_todo_count++;
                g_quick_idx++;
                save_todos();
            }
            st->need_redraw = 1;
        } else if (rect_contains(b_clr, ev->x, ev->y)) {
            int k = 0;
            for (int i = 0; i < g_todo_count; i++) {
                if (!g_todos[i].done) g_todos[k++] = g_todos[i];
            }
            g_todo_count = k;
            save_todos();
            st->need_redraw = 1;
        }
    }
}

static int days_in_month(int y, int m) {
    static const int md[12] = {31,28,31,30,31,30,31,31,30,31,30,31};
    int d = md[m];
    if (m == 1 && ((y % 4 == 0 && y % 100 != 0) || (y % 400 == 0))) d = 29;
    return d;
}

static int days_until(int target_year, int target_mon, int target_day, time_t now) {
    struct tm t = {0};
    t.tm_year = target_year - 1900;
    t.tm_mon = target_mon - 1;
    t.tm_mday = target_day;
    time_t tt = mktime(&t);
    double diff = difftime(tt, now);
    int d = (int)(diff / 86400.0);
    return d >= 0 ? d + 1 : 0;
}

void todo_render(AppState *st) {
    gfx_clear_wallpaper(st->wallpaper_theme);
    app_draw_topbar(st, "待办", 1);

    int w = gfx_width(), h = gfx_height();
    int y = TOPBAR_H + 10;
    static const char *todo_tabs[2] = {"每日待办", "日历倒数"};
    ui_segmented((Rect){20, y, 360, 46}, todo_tabs, 2, g_tab, 17);

    if (g_tab == 0) {
        int list_y = y + 60;
        for (int i = 0; i < g_todo_count && i < 4; i++) {
            Rect row = {20, list_y + i * 68, w - 40, 58};
            ui_card(row, 0);
            Rect chk = {row.x + 16, row.y + 15, 28, 28};
            gfx_stroke_round_rect(chk.x, chk.y, chk.w, chk.h, 8, 2, g_todos[i].done ? UI->accent : UI->hairline);
            if (g_todos[i].done) {
                gfx_draw_line(chk.x + 8, chk.y + 15, chk.x + 13, chk.y + 20, 2, UI->accent);
                gfx_draw_line(chk.x + 13, chk.y + 20, chk.x + 21, chk.y + 8, 2, UI->accent);
            }
            gfx_draw_text(row.x + 60, row.y + 17, g_todos[i].text, 19,
                          g_todos[i].done ? UI->muted : UI->ink);
        }
        if (g_todo_count == 0) {
            gfx_draw_text_centered((Rect){20, list_y + 90, w - 40, 40}, "今天没有待办", 22, UI->ink);
            gfx_draw_text_centered((Rect){20, list_y + 132, w - 40, 30}, "点下方「添加快捷待办」建一条", 14, UI->muted);
        }
        Rect b_add = {20, h - 68, 240, 54};
        Rect b_clr = {w - 240, h - 68, 220, 54};
        ui_btn(b_add, "添加快捷待办", UI_BTN_PRIMARY, 0, 17);
        ui_btn(b_clr, "清理已完成", UI_BTN_GHOST, 0, 17);
    } else {
        time_t now = time(NULL);
        struct tm tmv;
        localtime_r(&now, &tmv);
        int year = tmv.tm_year + 1900, mon = tmv.tm_mon;
        struct tm first = {0};
        first.tm_year = tmv.tm_year;
        first.tm_mon = mon;
        first.tm_mday = 1;
        mktime(&first);
        int start_wd = first.tm_wday;
        int dim = days_in_month(year, mon);

        Rect cal = {20, y + 62, 440, h - y - 76};
        ui_card(cal, 0);
        char mhdr[32];
        snprintf(mhdr, sizeof(mhdr), "%04d 年 %02d 月", year, mon + 1);
        gfx_draw_text_bold(cal.x + 20, cal.y + 14, mhdr, 20, UI->ink);

        const char *wd[7] = {"日","一","二","三","四","五","六"};
        int cw = (cal.w - 24) / 7;
        for (int c = 0; c < 7; c++) {
            gfx_draw_text_centered((Rect){cal.x + 12 + c * cw, cal.y + 50, cw, 28}, wd[c], 13, UI->muted);
        }
        for (int d = 1; d <= dim; d++) {
            int idx = start_wd + d - 1;
            int r = idx / 7, c = idx % 7;
            Rect cell = {cal.x + 12 + c * cw, cal.y + 82 + r * 40, cw - 4, 34};
            if (d == tmv.tm_mday) {
                gfx_fill_round_rect(cell.x, cell.y, cell.w, cell.h, 10, UI->accent);
            }
            char db[8];
            snprintf(db, sizeof(db), "%d", d);
            gfx_draw_text_centered(cell, db, 16, d == tmv.tm_mday ? UI->on_accent : UI->ink_soft);
        }

        int rx = cal.x + cal.w + 16;
        int rw = w - rx - 20;
        const char *ev_names[3] = {"元旦倒计时", "春节假期", "五一劳动节"};
        int ny = (mon == 11 && tmv.tm_mday > 1) ? year + 1 : year;
        int ev_days[3] = {
            days_until(year + 1, 1, 1, now),
            days_until(year + 1, 2, 6, now),
            days_until(ny, 5, 1, now)
        };
        const uint16_t ecols[3] = {UI->accent, UI->ink_soft, UI->ink_soft};
        for (int i = 0; i < 3; i++) {
            Rect ec = {rx, cal.y + i * 112, rw, 100};
            ui_card(ec, 0);
            gfx_fill_round_rect(ec.x + 16, ec.y + 18, 4, ec.h - 36, 2, ecols[i]);
            gfx_draw_text(ec.x + 32, ec.y + 18, ev_names[i], 17, UI->ink);
            char db[32];
            snprintf(db, sizeof(db), "还有 %d 天", ev_days[i]);
            gfx_draw_text_bold(ec.x + 32, ec.y + 48, db, 24, UI->ink);
        }
    }
}
