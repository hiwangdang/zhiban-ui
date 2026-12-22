/* 桌面预览宿主：把 zhiban_ui 的界面渲染到本地 PPM，用于在没有机器人的情况下校验布局。
 * 构建：见 tools/build_preview.sh。不属于设备固件，不进 ARM 构建。 */
#include "apps.h"
#include "fb_gfx.h"
#include "touch_input.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* ---- touch_input.c 的替身（桌面无 evdev） ---- */
int  touch_init(void) { return 0; }
void touch_shutdown(void) {}
void touch_set_rotation(int rot) { (void)rot; }
int  touch_poll(TouchEvent *out, int max) { (void)out; (void)max; return 0; }
void touch_get_state(int *d, int *x, int *y) { *d = 0; *x = 0; *y = 0; }
void touch_get_info(char *p, int plen, int *a, int *b, int *c, int *d) {
    snprintf(p, (size_t)plen, "preview");
    *a = 0; *b = 800; *c = 0; *d = 480;
}

static int g_w = 800, g_h = 480;

extern const uint16_t *zb_preview_phys(void);
extern void zb_preview_home(AppState *st, int page, int theme);

static void dump_ppm(const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", g_w, g_h);
    /* fb_present(rot=1) 把 shadow(y,x) 写到 phys[x][479-y]，这里按同样布局取回 */
    const uint16_t *phys = zb_preview_phys();
    for (int y = 0; y < g_h; y++) {
        int col = 479 - y;
        for (int x = 0; x < g_w; x++) {
            uint16_t c = phys[(size_t)x * 480 + (size_t)col];
            unsigned char rgb[3];
            rgb[0] = (unsigned char)(((c >> 11) & 0x1F) * 255 / 31);
            rgb[1] = (unsigned char)(((c >> 5) & 0x3F) * 255 / 63);
            rgb[2] = (unsigned char)((c & 0x1F) * 255 / 31);
            fwrite(rgb, 1, 3, f);
        }
    }
    fclose(f);
}

static void render_screen_by_id(AppState *st, ScreenId id) {
    switch (id) {
        case SCREEN_HOME: zb_preview_home(st, st->home_page, st->wallpaper_theme); break;
        case SCREEN_CLOCK: clock_app_render(st); break;
        case SCREEN_WEATHER: weather_render(st); break;
        case SCREEN_FM: fm_render(st); break;
        case SCREEN_AUDIO_ZEN: zen_render(st); break;
        case SCREEN_EBOOK: ebook_render(st); break;
        case SCREEN_FILES: files_render(st); break;
        case SCREEN_TRANSLATE: translate_render(st); break;
        case SCREEN_AI_HUB: aihub_render(st); break;
        case SCREEN_TODO_CAL: todo_render(st); break;
        case SCREEN_SMARTHOME: smarthome_render(st); break;
        case SCREEN_NOTIFY: notify_render(st); break;
        case SCREEN_SYSMON: sysmon_render(st); break;
        case SCREEN_TANGSHI: tangshi_render(st); break;
        case SCREEN_ERGE: erge_render(st); break;
        case SCREEN_FLASHCARD: flashcard_render(st); break;
        case SCREEN_ENGLISH_STUDY: english_study_render(st); break;
        case SCREEN_CLASSICAL_STUDY: classical_study_render(st); break;
        case SCREEN_STORYBOOK: storybook_render(st); break;
        case SCREEN_PHOTOS: photos_render(st); break;
        case SCREEN_VIDEO: video_render(st); break;
        case SCREEN_MOTION_GAME: motion_render(st); break;
        case SCREEN_GAME: game_render(st); break;
        case SCREEN_SETTINGS: settings_render(st); break;
        default: break;
    }
}

static void finish(const char *path) {
    fb_present();
    dump_ppm(path);
    printf("wrote %s\n", path);
}

static void tap(AppState *st, int x, int y) {
    TouchEvent ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = TOUCH_TAP;
    ev.x = x; ev.y = y; ev.start_x = x; ev.start_y = y;
    switch (st->screen) {
    case SCREEN_CLOCK: clock_app_handle_event(st, &ev); break;
    case SCREEN_WEATHER: weather_handle_event(st, &ev); break;
    case SCREEN_FM: fm_handle_event(st, &ev); break;
    case SCREEN_AUDIO_ZEN: zen_handle_event(st, &ev); break;
    case SCREEN_EBOOK: ebook_handle_event(st, &ev); break;
    case SCREEN_TRANSLATE: translate_handle_event(st, &ev); break;
    case SCREEN_ENGLISH_STUDY: english_study_handle_event(st, &ev); break;
    case SCREEN_CLASSICAL_STUDY: classical_study_handle_event(st, &ev); break;
    case SCREEN_STORYBOOK: storybook_handle_event(st, &ev); break;
    case SCREEN_SETTINGS: settings_handle_event(st, &ev); break;
    case SCREEN_TANGSHI: tangshi_handle_event(st, &ev); break;
    case SCREEN_ERGE: erge_handle_event(st, &ev); break;
    default: break;
    }
}

static void new_state(AppState *st, ScreenId screen) {
    memset(st, 0, sizeof(*st));
    st->screen = screen;
    {   const char *th = getenv("ZB_THEME");
        st->wallpaper_theme = th ? (atoi(th) & 3) : 0;
    }
    st->rot = 1;
    st->brightness = 200;
    st->battery_pct = 76;
    st->battery_charging = 0;
    st->running = 1;
    st->need_redraw = 1;
    st->now_ms = 123456;
    snprintf(st->ip_addr, sizeof(st->ip_addr), "192.168.31.33");
}

int main(int argc, char **argv) {
    const char *what = argc > 1 ? argv[1] : "all";
    const char *outdir = argc > 2 ? argv[2] : "/tmp/pv";
    const char *font = argc > 3 ? argv[3] : "/System/Library/Fonts/Supplemental/Arial Unicode.ttf";
    {   const char *th0 = getenv("ZB_THEME");
        int theme0 = th0 ? atoi(th0) : 0;
        if (theme0) { ui_theme_init(theme0); gfx_build_wallpaper(theme0); }
    }

    if (fb_init(1) != 0) { fprintf(stderr, "fb_init failed\n"); return 1; }
    if (font_init(font) != 0) { fprintf(stderr, "font_init failed: %s\n", font); return 1; }
    {   const char *th1 = getenv("ZB_THEME");
        int t1 = th1 ? atoi(th1) : 0;
        ui_theme_init(t1);
        gfx_build_wallpaper(t1);
    }

    char path[512];
    AppState st;

    weather_init();
    /* 等网络数据回填 */
    for (int i = 0; i < 60; i++) {
        char brief[64];
        weather_get_brief(brief, sizeof(brief));
        if (brief[0]) break;
        usleep(200 * 1000);
    }
    clock_app_init();
    ebook_init();
    english_study_init();
    classical_study_init();
    storybook_init();
    tangshi_init();
    erge_init();
    fm_init();
    zen_init();
    if (!strcmp(what, "screens")) {
        static const char *names[19] = {"home", "clock", "weather", "fm", "zen", "ebook", "files",
                                       "translate", "aihub", "todo", "smarthome", "notify", "sysmon",
                                       "flashcard", "photos", "video", "motion", "game", "settings"};
        for (int i = 0; i < 19; i++) {
            new_state(&st, (ScreenId)i);
            st.home_page = 0;
            render_screen_by_id(&st, (ScreenId)i);
            snprintf(path, sizeof(path), "%s/screen_%s.ppm", outdir, names[i]);
            finish(path);
        }
        if (!strcmp(what, "all") || !strcmp(what, "settings")) {
        new_state(&st, SCREEN_SETTINGS);
        settings_render(&st);
        snprintf(path, sizeof(path), "%s/settings0.ppm", outdir);
        finish(path);
        tap(&st, 500, TOPBAR_H + 30);
        settings_render(&st);
        snprintf(path, sizeof(path), "%s/settings1.ppm", outdir);
        finish(path);
        tap(&st, 660, TOPBAR_H + 135);
        settings_render(&st);
        snprintf(path, sizeof(path), "%s/settings_confirm.ppm", outdir);
        finish(path);
    }
    if (!strcmp(what, "all") || !strcmp(what, "newstudy")) {
        new_state(&st, SCREEN_HOME);
        zb_preview_home(&st, 2, 0);
        snprintf(path, sizeof(path), "%s/home_p2.ppm", outdir); finish(path);

        new_state(&st, SCREEN_ENGLISH_STUDY);
        english_study_render(&st);
        snprintf(path, sizeof(path), "%s/en_learn.ppm", outdir); finish(path);
        tap(&st, 720, TOPBAR_H + 108); /* 拓展详情 */
        english_study_render(&st);
        snprintf(path, sizeof(path), "%s/en_detail.ppm", outdir); finish(path);
        tap(&st, 595, TOPBAR_H + 24);  /* 词表目录 */
        english_study_render(&st);
        snprintf(path, sizeof(path), "%s/en_list.ppm", outdir); finish(path);

        new_state(&st, SCREEN_CLASSICAL_STUDY);
        classical_study_render(&st);
        snprintf(path, sizeof(path), "%s/cl_orig.ppm", outdir); finish(path);
        tap(&st, 300, TOPBAR_H + 64); /* 译文赏析 */
        classical_study_render(&st);
        snprintf(path, sizeof(path), "%s/cl_trans.ppm", outdir); finish(path);
        tap(&st, 500, TOPBAR_H + 64); /* 知识点详拆 */
        classical_study_render(&st);
        snprintf(path, sizeof(path), "%s/cl_kps.ppm", outdir); finish(path);
        tap(&st, 700, TOPBAR_H + 64); /* 考点闯关 */
        classical_study_render(&st);
        snprintf(path, sizeof(path), "%s/cl_quiz.ppm", outdir); finish(path);
    }
    return 0;
    }
    if (!strcmp(what, "wall")) {
        extern void zb_preview_home(AppState *st, int page, int theme);
        new_state(&st, SCREEN_HOME);
        ui_theme_init(0);
        gfx_build_wallpaper(0);
        gfx_clear_wallpaper(0);
        snprintf(path, sizeof(path), "%s/wall.ppm", outdir);
        finish(path);
    }
    if (!strcmp(what, "home")) {
        extern void zb_preview_home(AppState *st, int page, int theme);
        const char *th = getenv("ZB_THEME");
        int theme = th ? atoi(th) : 0;
        for (int pg = 0; pg < 4; pg++) {
            new_state(&st, SCREEN_HOME);
            zb_preview_home(&st, pg, theme);
            snprintf(path, sizeof(path), "%s/home_t%d_p%d.ppm", outdir, theme, pg);
            finish(path);
        }
    }
    if (!strcmp(what, "all") || !strcmp(what, "clock")) {
        extern void zb_preview_alarm_demo(void);
        zb_preview_alarm_demo();
        for (int tab = 0; tab < 4; tab++) {
            new_state(&st, SCREEN_CLOCK);
            int tx = 20 + tab * 140 + 64;
            tap(&st, tx, TOPBAR_H + 10 + 26);
            clock_app_tick(&st);
            clock_app_render(&st);
            snprintf(path, sizeof(path), "%s/clock%d.ppm", outdir, tab);
            finish(path);
        }
        /* 闹钟编辑弹窗 */
        new_state(&st, SCREEN_CLOCK);
        tap(&st, 20 + 3 * 140 + 64, TOPBAR_H + 10 + 26);
        tap(&st, g_w - 172 + 70, TOPBAR_H + 10 + 26);
        clock_app_render(&st);
        snprintf(path, sizeof(path), "%s/clock_alarm_edit.ppm", outdir);
        finish(path);
    }
    if (!strcmp(what, "tr")) {
        int tab = argc > 4 ? atoi(argv[4]) : 0;
        new_state(&st, SCREEN_TRANSLATE);
        translate_reload();
        for (int i = 0; i <= tab && i < 3; i++) {
            int tw = (gfx_width() - 40 - 24) / 3;
            tap(&st, 20 + i * (tw + 12) + tw / 2, TOPBAR_H + 10 + 24);
        }
        translate_render(&st);
        snprintf(path, sizeof(path), "%s/tr_%d.ppm", outdir, tab);
        finish(path);
    }
    if (!strcmp(what, "all") || !strcmp(what, "alarmring")) {
        extern void zb_preview_alarm_ring(void);
        new_state(&st, SCREEN_CLOCK);
        tap(&st, 20 + 3 * 140 + 64, TOPBAR_H + 10 + 26);
        clock_app_render(&st);
        zb_preview_alarm_ring();
        clock_alarm_render_overlay(&st);
        snprintf(path, sizeof(path), "%s/alarm_ring.ppm", outdir);
        finish(path);
    }
    if (!strcmp(what, "all") || !strcmp(what, "weather")) {
        for (int tab = 0; tab < 3; tab++) {
            new_state(&st, SCREEN_WEATHER);
            if (tab > 0) tap(&st, 300 + tab * 100 + 50, TOPBAR_H + 10 + 22);
            weather_render(&st);
            snprintf(path, sizeof(path), "%s/weather%d.ppm", outdir, tab);
            finish(path);
        }
    }
    if (!strcmp(what, "all") || !strcmp(what, "tangshi")) {
        new_state(&st, SCREEN_TANGSHI);
        tangshi_render(&st);
        snprintf(path, sizeof(path), "%s/tangshi_list.ppm", outdir); finish(path);
        tap(&st, 200, TOPBAR_H + 100);
        tangshi_render(&st);
        snprintf(path, sizeof(path), "%s/tangshi_detail.ppm", outdir); finish(path);
    }
    if (!strcmp(what, "all") || !strcmp(what, "erge")) {
        new_state(&st, SCREEN_ERGE);
        erge_render(&st);
        snprintf(path, sizeof(path), "%s/erge.ppm", outdir); finish(path);
    }
    if (!strcmp(what, "all") || !strcmp(what, "fm")) {
        new_state(&st, SCREEN_FM);
        fm_render(&st);
        snprintf(path, sizeof(path), "%s/fm.ppm", outdir);
        finish(path);
    }
    if (!strcmp(what, "all") || !strcmp(what, "ebook")) {
        new_state(&st, SCREEN_EBOOK);
        ebook_render(&st);
        snprintf(path, sizeof(path), "%s/ebook.ppm", outdir);
        finish(path);
    }
    if (!strcmp(what, "all") || !strcmp(what, "zenfs")) {
        extern void zb_preview_zen_state(int playing, int vis_mode, int fs);
        const char *names[4] = {"fs_vinyl", "fs_spectrum", "fs_wave", "fs_lyrics"};
        for (int m = 0; m < 4; m++) {
            new_state(&st, SCREEN_AUDIO_ZEN);
            zb_preview_zen_state(1, m, 1);
            zen_render(&st);
            snprintf(path, sizeof(path), "%s/%s.ppm", outdir, names[m]);
            finish(path);
        }
    }
    if (!strcmp(what, "all") || !strcmp(what, "zen")) {
        new_state(&st, SCREEN_AUDIO_ZEN);
        zen_render(&st);
        snprintf(path, sizeof(path), "%s/zen.ppm", outdir);
        finish(path);
    }
    if (!strcmp(what, "all") || !strcmp(what, "settings")) {
        new_state(&st, SCREEN_SETTINGS);
        settings_render(&st);
        snprintf(path, sizeof(path), "%s/settings0.ppm", outdir);
        finish(path);
        tap(&st, 500, TOPBAR_H + 30);
        settings_render(&st);
        snprintf(path, sizeof(path), "%s/settings1.ppm", outdir);
        finish(path);
        tap(&st, 660, TOPBAR_H + 135);
        settings_render(&st);
        snprintf(path, sizeof(path), "%s/settings_confirm.ppm", outdir);
        finish(path);
    }
    if (!strcmp(what, "all") || !strcmp(what, "newstudy")) {
        new_state(&st, SCREEN_HOME);
        zb_preview_home(&st, 2, 0);
        snprintf(path, sizeof(path), "%s/home_p2.ppm", outdir); finish(path);

        new_state(&st, SCREEN_ENGLISH_STUDY);
        english_study_render(&st);
        snprintf(path, sizeof(path), "%s/en_learn.ppm", outdir); finish(path);
        tap(&st, 720, TOPBAR_H + 108); /* 拓展详情 */
        english_study_render(&st);
        snprintf(path, sizeof(path), "%s/en_detail.ppm", outdir); finish(path);
        tap(&st, 595, TOPBAR_H + 24);  /* 词表目录 */
        english_study_render(&st);
        snprintf(path, sizeof(path), "%s/en_list.ppm", outdir); finish(path);

        new_state(&st, SCREEN_CLASSICAL_STUDY);
        classical_study_render(&st);
        snprintf(path, sizeof(path), "%s/cl_orig.ppm", outdir); finish(path);
        tap(&st, 300, TOPBAR_H + 64); /* 译文赏析 */
        classical_study_render(&st);
        snprintf(path, sizeof(path), "%s/cl_trans.ppm", outdir); finish(path);
        tap(&st, 500, TOPBAR_H + 64); /* 知识点详拆 */
        classical_study_render(&st);
        snprintf(path, sizeof(path), "%s/cl_kps.ppm", outdir); finish(path);
        tap(&st, 700, TOPBAR_H + 64); /* 考点闯关 */
        classical_study_render(&st);
        snprintf(path, sizeof(path), "%s/cl_quiz.ppm", outdir); finish(path);
    }
    return 0;
}
