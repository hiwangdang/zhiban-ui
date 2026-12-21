#include "apps.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_vol = 28;
static int g_autostart = 1;
static int g_tab = 0;         /* 0=外观与显示, 1=系统与电源 */
static int g_confirm_act = 0; /* 0=无, 1=确认重启, 2=确认关机 */

static const int g_sleep_presets[5] = {0, 1, 3, 5, 10};

static int read_vol(void) {
    FILE *fp = popen("/var/upgrade/mp_cli vol", "r");
    if (!fp) return g_vol;
    char buf[64] = {0};
    if (fgets(buf, sizeof(buf), fp)) {
        char *p = strstr(buf, "VOL:");
        if (p) {
            int v = atoi(p + 4);
            if (v >= 0 && v <= 40) g_vol = v;
        }
    }
    pclose(fp);
    return g_vol;
}

static void set_vol(int v) {
    if (v < 0) v = 0;
    if (v > 40) v = 40;
    char cmd[64];
    snprintf(cmd, sizeof(cmd), "/var/upgrade/mp_cli vol %d", v);
    FILE *fp = popen(cmd, "r");
    if (fp) {
        char buf[64] = {0};
        if (fgets(buf, sizeof(buf), fp)) {
            char *p = strstr(buf, "VOL:");
            if (p) {
                int nv = atoi(p + 4);
                if (nv >= 0 && nv <= 40) g_vol = nv;
            }
        }
        pclose(fp);
    }
}

static int check_autostart(void) {
    FILE *f = fopen("/var/upgrade/test.sh", "r");
    if (!f) return 0;
    char line[256];
    int found = 0;
    while (fgets(line, sizeof(line), f)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#') continue;
        if (strstr(p, "boot_ui.sh")) {
            found = 1;
            break;
        }
    }
    fclose(f);
    return found;
}

static void toggle_autostart(int enable) {
    FILE *f = fopen("/var/upgrade/test.sh", "r");
    FILE *out = fopen("/var/upgrade/test.sh.tmp", "w");
    if (!out) {
        if (f) fclose(f);
        return;
    }
    if (f) {
        char line[512];
        int skip_block = 0;
        while (fgets(line, sizeof(line), f)) {
            if (strstr(line, "# 自定义桌面开机自启")) {
                skip_block = 1;
                continue;
            }
            if (skip_block) {
                if (strstr(line, "fi") && strlen(line) < 10) {
                    skip_block = 0;
                }
                continue;
            }
            if (strstr(line, "boot_ui.sh")) continue;
            fputs(line, out);
        }
        fclose(f);
    }
    if (enable) {
        fprintf(out, "\n# 自定义桌面开机自启\n");
        fprintf(out, "if [ -x /var/upgrade/boot_ui.sh ]; then\n");
        fprintf(out, "    /var/upgrade/boot_ui.sh </dev/null >/dev/null 2>&1 &\n");
        fprintf(out, "fi\n");
    }
    fclose(out);
    rename("/var/upgrade/test.sh.tmp", "/var/upgrade/test.sh");
    system("chmod 755 /var/upgrade/test.sh; sync");
    g_autostart = check_autostart();
}

void settings_init(void) {
    read_vol();
    g_autostart = check_autostart();
}

void settings_shutdown(void) {
}

int settings_get_vol(void) { return read_vol(); }
void settings_set_vol(int v) { set_vol(v); }
int settings_get_autostart(void) { return g_autostart; }
void settings_set_autostart(int enable) { toggle_autostart(enable ? 1 : 0); }

static void get_tab_bar(Rect *bar, Rect *t0, Rect *t1) {
    int w = gfx_width();
    int bw = 420;
    *bar = (Rect){(w - bw) / 2, TOPBAR_H + 8, bw, 44};
    *t0  = (Rect){bar->x, bar->y, bw / 2, bar->h};
    *t1  = (Rect){bar->x + bw / 2, bar->y, bw - bw / 2, bar->h};
}

static void get_display_rects(Rect themes[4], Rect *b_bri_m, Rect *b_bri_p,
                              Rect *b_vol_m, Rect *b_vol_p,
                              Rect *b_rot, Rect *b_elder) {
    int w = gfx_width();
    int y0 = TOPBAR_H + 62;
    int sw = (w - 40 - 36) / 4;
    for (int i = 0; i < 4; i++) {
        themes[i] = (Rect){20 + i * (sw + 12), y0 + 24, sw, 68};
    }

    int y1 = y0 + 104;
    int col_w = (w - 54) / 2;
    int x2 = 20 + col_w + 14;
    *b_bri_m = (Rect){20 + 14, y1 + 42, 76, 52};
    *b_bri_p = (Rect){20 + col_w - 90, y1 + 42, 76, 52};
    *b_vol_m = (Rect){x2 + 14, y1 + 42, 76, 52};
    *b_vol_p = (Rect){x2 + col_w - 90, y1 + 42, 76, 52};

    int y2 = y1 + 116;
    *b_rot   = (Rect){20 + col_w - 142, y2 + 26, 128, 52};
    *b_elder = (Rect){x2 + col_w - 118, y2 + 26, 104, 52};
}

static void get_power_rects(Rect *b_sleep, Rect *b_reboot, Rect *b_poweroff,
                            Rect *b_autosleep, Rect *b_auto, Rect *b_standby) {
    int w = gfx_width();
    int y0 = TOPBAR_H + 62;
    int pw = (w - 40 - 28 - 28) / 3;
    *b_sleep    = (Rect){34, y0 + 48, pw, 54};
    *b_reboot   = (Rect){34 + pw + 14, y0 + 48, pw, 54};
    *b_poweroff = (Rect){34 + (pw + 14) * 2, y0 + 48, pw, 54};

    int y1 = y0 + 126;
    int col_w = (w - 54) / 2;
    int x2 = 20 + col_w + 14;
    *b_autosleep = (Rect){20 + col_w - 134, y1 + 22, 120, 52};
    *b_auto      = (Rect){x2 + col_w - 118, y1 + 22, 104, 52};

    int y2 = y1 + 108;
    *b_standby   = (Rect){20 + col_w - 118, y2 + 22, 104, 52};
}

static void get_confirm_rects(Rect *modal, Rect *b_cancel, Rect *b_ok) {
    int w = gfx_width(), h = gfx_height();
    *modal    = (Rect){(w - 480) / 2, (h - 216) / 2, 480, 216};
    *b_cancel = (Rect){modal->x + 28, modal->y + modal->h - 74, 200, 54};
    *b_ok     = (Rect){modal->x + modal->w - 228, modal->y + modal->h - 74, 200, 54};
}

void settings_handle_event(AppState *st, const TouchEvent *ev) {
    if (ev->type != TOUCH_TAP) return;

    if (g_confirm_act != 0) {
        Rect modal, b_cancel, b_ok;
        get_confirm_rects(&modal, &b_cancel, &b_ok);
        if (rect_contains(b_ok, ev->x, ev->y)) {
            int act = g_confirm_act;
            g_confirm_act = 0;
            if (act == 1) app_system_reboot(st);
            else if (act == 2) app_system_poweroff(st);
            return;
        }
        g_confirm_act = 0;
        st->need_redraw = 1;
        return;
    }

    if (app_handle_topbar_tap(st, ev->x, ev->y, 1)) return;

    Rect tbar, t0, t1;
    get_tab_bar(&tbar, &t0, &t1);
    if (rect_contains(t0, ev->x, ev->y)) { g_tab = 0; st->need_redraw = 1; return; }
    if (rect_contains(t1, ev->x, ev->y)) { g_tab = 1; st->need_redraw = 1; return; }

    if (g_tab == 0) {
        Rect themes[4], b_bm, b_bp, b_vm, b_vp, b_rot, b_elder;
        get_display_rects(themes, &b_bm, &b_bp, &b_vm, &b_vp, &b_rot, &b_elder);

        for (int i = 0; i < 4; i++) {
            if (rect_contains(themes[i], ev->x, ev->y)) {
                st->wallpaper_theme = i;
                ui_theme_init(i);
                gfx_build_wallpaper(i);
                app_save_config(st);
                st->need_redraw = 1;
                return;
            }
        }
        if (rect_contains(b_bm, ev->x, ev->y)) {
            app_set_brightness(st, st->brightness - 100);
            st->need_redraw = 1;
        } else if (rect_contains(b_bp, ev->x, ev->y)) {
            app_set_brightness(st, st->brightness + 100);
            st->need_redraw = 1;
        } else if (rect_contains(b_vm, ev->x, ev->y)) {
            set_vol(g_vol - 4);
            st->need_redraw = 1;
        } else if (rect_contains(b_vp, ev->x, ev->y)) {
            set_vol(g_vol + 4);
            st->need_redraw = 1;
        } else if (rect_contains(b_rot, ev->x, ev->y)) {
            st->rot = (st->rot == 1) ? 3 : 1;
            fb_set_rotation(st->rot);
            touch_set_rotation(st->rot);
            app_save_config(st);
            st->need_redraw = 1;
        } else if (rect_contains(b_elder, ev->x, ev->y)) {
            st->elder_mode = !st->elder_mode;
            st->elder_page = 0;
            app_save_config(st);
            st->need_redraw = 1;
        }
        return;
    }

    Rect b_sleep, b_reboot, b_poweroff, b_autosleep, b_auto, b_standby;
    get_power_rects(&b_sleep, &b_reboot, &b_poweroff, &b_autosleep, &b_auto, &b_standby);

    if (rect_contains(b_sleep, ev->x, ev->y)) {
        app_enter_sleep(st);
    } else if (rect_contains(b_reboot, ev->x, ev->y)) {
        g_confirm_act = 1;
        st->need_redraw = 1;
    } else if (rect_contains(b_poweroff, ev->x, ev->y)) {
        g_confirm_act = 2;
        st->need_redraw = 1;
    } else if (rect_contains(b_autosleep, ev->x, ev->y)) {
        int next = 0;
        for (int i = 0; i < 5; i++) {
            if (g_sleep_presets[i] == st->sleep_timeout_min) { next = (i + 1) % 5; break; }
        }
        st->sleep_timeout_min = g_sleep_presets[next];
        app_save_config(st);
        st->need_redraw = 1;
    } else if (rect_contains(b_auto, ev->x, ev->y)) {
        toggle_autostart(!g_autostart);
        st->need_redraw = 1;
    } else if (rect_contains(b_standby, ev->x, ev->y)) {
        app_enter_standby(st);
    }
}

static void render_display_tab(AppState *st) {
    int w = gfx_width();
    int y0 = TOPBAR_H + 60;
    gfx_draw_text(26, y0, "配色主题", UI_T_LABEL, UI->muted);

    Rect themes[4], b_bm, b_bp, b_vm, b_vp, b_rot, b_elder;
    get_display_rects(themes, &b_bm, &b_bp, &b_vm, &b_vp, &b_rot, &b_elder);

    static const char *tnames[4] = {"纸白", "石墨", "陶土", "苔绿"};
    for (int i = 0; i < 4; i++) {
        const UiPalette *p = ui_theme_palette(i);
        const Rect *r = &themes[i];
        gfx_fill_round_rect_grad(r->x, r->y, r->w, r->h, UI_R_CTRL, p->bg_top, p->bg_bot);
        gfx_fill_round_rect(r->x + 14, r->y + 14, r->w - 28, 18, 6, p->surface);
        gfx_fill_circle(r->x + 24, r->y + 23, 5, p->accent);
        gfx_draw_text_centered((Rect){r->x, r->y + r->h - 30, r->w, 24}, tnames[i], 15, p->ink);
        gfx_stroke_round_rect(r->x, r->y, r->w, r->h, UI_R_CTRL,
                              st->wallpaper_theme == i ? 2 : 1,
                              st->wallpaper_theme == i ? UI->accent : UI->hairline);
    }

    int y1 = y0 + 106;
    int col_w = (w - 54) / 2;
    int x2 = 20 + col_w + 14;

    ui_card((Rect){20, y1, col_w, 102}, 0);
    gfx_draw_text(34, y1 + 14, "屏幕亮度", 15, UI->muted);
    char bp2[16];
    snprintf(bp2, sizeof(bp2), "%d%%", (st->brightness * 100) / 900);
    gfx_draw_text(34 + gfx_measure_text("屏幕亮度", 15) + 10, y1 + 14, bp2, 15, UI->ink);
    ui_btn(b_bm, "－", UI_BTN_QUIET, 0, 18);
    ui_btn(b_bp, "＋", UI_BTN_QUIET, 0, 18);
    int bbx = b_bm.x + b_bm.w + 14, bbw = b_bp.x - bbx - 14;
    gfx_fill_round_rect(bbx, y1 + 64, bbw, 6, 3, UI->surface_alt);
    gfx_fill_round_rect(bbx, y1 + 64, (bbw * st->brightness) / 900, 6, 3, UI->accent);

    ui_card((Rect){x2, y1, col_w, 102}, 0);
    gfx_draw_text(x2 + 14, y1 + 14, "系统音量", 15, UI->muted);
    char vs2[16];
    snprintf(vs2, sizeof(vs2), "%d%%", (g_vol * 100) / 40);
    gfx_draw_text(x2 + 14 + gfx_measure_text("系统音量", 15) + 10, y1 + 14, vs2, 15, UI->ink);
    ui_btn(b_vm, "－", UI_BTN_QUIET, 0, 18);
    ui_btn(b_vp, "＋", UI_BTN_QUIET, 0, 18);
    int vbx = b_vm.x + b_vm.w + 14, vbw = b_vp.x - vbx - 14;
    gfx_fill_round_rect(vbx, y1 + 64, vbw, 6, 3, UI->surface_alt);
    gfx_fill_round_rect(vbx, y1 + 64, (vbw * g_vol) / 40, 6, 3, UI->ink_soft);

    int y2 = y1 + 116;
    ui_card((Rect){20, y2, col_w, 102}, 0);
    gfx_draw_text(34, y2 + 18, "显示方向", 17, UI->ink);
    gfx_draw_text(34, y2 + 52, (st->rot == 3) ? "倒横屏 (270°)" : "正横屏 (90°)", 13, UI->muted);
    ui_btn(b_rot, "翻转 180°", UI_BTN_GHOST, 0, 15);

    ui_card((Rect){x2, y2, col_w, 102}, 0);
    gfx_draw_text_bold(x2 + 14, y2 + 18, "长辈陪伴模式", 17, UI->ink);
    gfx_draw_text(x2 + 14, y2 + 52, st->elder_mode ? "已开启 · 大字银发桌面" : "一键切换适老化大字桌面", 13, UI->muted);
    ui_switch(b_elder.x + b_elder.w - 60, b_elder.y + 14, st->elder_mode);
}

static void render_power_tab(AppState *st) {
    int w = gfx_width();
    int y0 = TOPBAR_H + 62;
    int col_w = (w - 54) / 2;
    int x2 = 20 + col_w + 14;

    Rect b_sleep, b_reboot, b_poweroff, b_autosleep, b_auto, b_standby;
    get_power_rects(&b_sleep, &b_reboot, &b_poweroff, &b_autosleep, &b_auto, &b_standby);

    ui_card((Rect){20, y0, w - 40, 114}, 0);
    gfx_draw_text_bold(34, y0 + 14, "电源与休眠控制", 17, UI->ink);
    gfx_draw_text(34 + gfx_measure_text("电源与休眠控制", 17) + 14, y0 + 17,
                  "息屏后轻触屏幕或按侧键立即唤醒", 13, UI->muted);
    ui_btn(b_sleep, "立即休眠", UI_BTN_PRIMARY, 0, 18);
    ui_btn(b_reboot, "重启设备", UI_BTN_GHOST, 0, 18);
    ui_btn(b_poweroff, "安全关机", UI_BTN_DANGER, 0, 18);

    int y1 = y0 + 126;
    ui_card((Rect){20, y1, col_w, 96}, 0);
    gfx_draw_text(34, y1 + 16, "自动休眠定时", 17, UI->ink);
    char sl_sub[48];
    if (st->sleep_timeout_min <= 0) snprintf(sl_sub, sizeof(sl_sub), "当前：永不自动息屏");
    else snprintf(sl_sub, sizeof(sl_sub), "无操作 %d 分钟后息屏", st->sleep_timeout_min);
    gfx_draw_text(34, y1 + 48, sl_sub, 13, UI->muted);
    char sl_btn[24];
    if (st->sleep_timeout_min <= 0) snprintf(sl_btn, sizeof(sl_btn), "永不");
    else snprintf(sl_btn, sizeof(sl_btn), "%d 分钟", st->sleep_timeout_min);
    ui_btn(b_autosleep, sl_btn, UI_BTN_GHOST, 0, 16);

    ui_card((Rect){x2, y1, col_w, 96}, 0);
    gfx_draw_text(x2 + 14, y1 + 16, "开机自动启动", 17, UI->ink);
    gfx_draw_text(x2 + 14, y1 + 48, g_autostart ? "已写入 test.sh" : "未开启", 13, UI->muted);
    ui_switch(b_auto.x + b_auto.w - 60, b_auto.y + 14, g_autostart);

    int y2 = y1 + 108;
    ui_card((Rect){20, y2, col_w, 96}, 0);
    gfx_draw_text(34, y2 + 16, "回到原厂桌面", 17, UI->ink);
    gfx_draw_text(34, y2 + 48, "连点左上角 3 次可切回", 13, UI->muted);
    ui_btn(b_standby, "切换", UI_BTN_GHOST, 0, 17);

    ui_card((Rect){x2, y2, col_w, 96}, 0);
    gfx_draw_text_bold(x2 + 14, y2 + 16, "手机 App 免电脑直连", 17, UI->ink);
    char url[64];
    snprintf(url, sizeof(url), "http://%s:9002", st->ip_addr[0] ? st->ip_addr : "设备IP");
    gfx_draw_text(x2 + 14, y2 + 48, url, 15, UI->accent);
}

void settings_render(AppState *st) {
    gfx_clear_wallpaper(st->wallpaper_theme);
    app_draw_topbar(st, "外观与系统设置", 1);

    Rect tbar, t0, t1;
    get_tab_bar(&tbar, &t0, &t1);
    static const char *tabs[2] = {"外观与显示", "系统与电源"};
    ui_segmented(tbar, tabs, 2, g_tab, 16);

    if (g_tab == 0) render_display_tab(st);
    else render_power_tab(st);

    if (g_confirm_act != 0) {
        int w = gfx_width(), h = gfx_height();
        gfx_fill_rect_alpha(0, 0, w, h, rgb565(0, 0, 0), 145);
        Rect modal, b_cancel, b_ok;
        get_confirm_rects(&modal, &b_cancel, &b_ok);
        ui_card(modal, 0);
        gfx_stroke_round_rect(modal.x, modal.y, modal.w, modal.h, UI_R_CARD, 2,
                              g_confirm_act == 2 ? UI->danger : UI->accent);
        gfx_draw_text_centered((Rect){modal.x, modal.y + 24, modal.w, 42},
                               g_confirm_act == 2 ? "确认安全关机？" : "确认重启设备？",
                               24, UI->ink);
        gfx_draw_text_centered((Rect){modal.x + 24, modal.y + 78, modal.w - 48, 36},
                               g_confirm_act == 2 ? "将保存配置并关闭电源，之后可按电源键开机"
                                                  : "将保存配置并重新启动机器人系统",
                               15, UI->muted);
        ui_btn(b_cancel, "取消", UI_BTN_GHOST, 0, 18);
        ui_btn(b_ok, g_confirm_act == 2 ? "立即关机" : "立即重启",
               g_confirm_act == 2 ? UI_BTN_DANGER : UI_BTN_PRIMARY, 0, 18);
    }
}
