#include "ui_theme.h"
#include <string.h>

/* ---------- 纸白：客厅日常 ---------- */
static const UiPalette P_PAPER = {
    "paper",
    rgb565(248, 244, 232), rgb565(237, 233, 221),
    rgb565(255, 255, 255), rgb565(244, 241, 234),
    rgb565(222, 216, 203), rgb565(199, 191, 176),
    rgb565(20, 22, 26), rgb565(69, 71, 77), rgb565(139, 133, 119),
    rgb565(192, 68, 42), rgb565(246, 232, 226), rgb565(255, 255, 255),
    rgb565(47, 125, 90), rgb565(169, 112, 28), rgb565(178, 58, 58),
    {
        rgb565(227, 234, 226), rgb565(238, 230, 214), rgb565(242, 223, 216),
        rgb565(221, 231, 238), rgb565(231, 227, 241), rgb565(232, 230, 225),
    },
    {
        rgb565(47, 74, 58), rgb565(107, 87, 50), rgb565(138, 67, 48),
        rgb565(51, 86, 110), rgb565(78, 68, 104), rgb565(64, 62, 56),
    },
};

/* ---------- 石墨：夜间与低光 ---------- */
static const UiPalette P_GRAPHITE = {
    "graphite",
    rgb565(16, 17, 20), rgb565(25, 26, 31),
    rgb565(28, 30, 35), rgb565(35, 38, 44),
    rgb565(46, 50, 58), rgb565(62, 67, 77),
    rgb565(243, 242, 238), rgb565(185, 182, 174), rgb565(126, 129, 137),
    rgb565(224, 138, 60), rgb565(56, 39, 26), rgb565(23, 19, 14),
    rgb565(85, 185, 138), rgb565(210, 160, 85), rgb565(224, 115, 110),
    {
        rgb565(38, 52, 44), rgb565(56, 47, 33), rgb565(58, 38, 33),
        rgb565(33, 46, 58), rgb565(44, 39, 58), rgb565(42, 41, 38),
    },
    {
        rgb565(150, 210, 178), rgb565(226, 196, 140), rgb565(232, 162, 146),
        rgb565(148, 190, 222), rgb565(184, 174, 224), rgb565(198, 194, 184),
    },
};

/* ---------- 陶土：暖色起居室 ---------- */
static const UiPalette P_CLAY = {
    "clay",
    rgb565(247, 238, 228), rgb565(236, 226, 212),
    rgb565(255, 252, 248), rgb565(244, 236, 226),
    rgb565(226, 214, 200), rgb565(203, 188, 170),
    rgb565(38, 28, 22), rgb565(84, 68, 58), rgb565(146, 128, 114),
    rgb565(176, 74, 40), rgb565(245, 227, 216), rgb565(255, 255, 255),
    rgb565(63, 122, 86), rgb565(166, 108, 32), rgb565(168, 62, 48),
    {
        rgb565(230, 232, 220), rgb565(240, 228, 210), rgb565(244, 220, 208),
        rgb565(220, 228, 232), rgb565(233, 224, 236), rgb565(234, 226, 216),
    },
    {
        rgb565(52, 74, 56), rgb565(110, 84, 44), rgb565(140, 62, 42),
        rgb565(50, 82, 100), rgb565(80, 64, 100), rgb565(70, 62, 52),
    },
};

/* ---------- 苔绿：安静的深色 ---------- */
static const UiPalette P_SAGE = {
    "sage",
    rgb565(18, 22, 20), rgb565(27, 33, 30),
    rgb565(31, 37, 33), rgb565(39, 46, 41),
    rgb565(52, 60, 54), rgb565(70, 80, 72),
    rgb565(240, 243, 238), rgb565(180, 189, 180), rgb565(122, 132, 123),
    rgb565(210, 178, 92), rgb565(52, 47, 30), rgb565(22, 20, 14),
    rgb565(104, 186, 140), rgb565(206, 172, 96), rgb565(214, 120, 104),
    {
        rgb565(40, 54, 45), rgb565(56, 52, 34), rgb565(58, 40, 34),
        rgb565(34, 48, 56), rgb565(44, 44, 58), rgb565(44, 44, 42),
    },
    {
        rgb565(152, 206, 172), rgb565(224, 200, 146), rgb565(230, 166, 150),
        rgb565(150, 190, 214), rgb565(182, 178, 216), rgb565(196, 196, 188),
    },
};

static const UiPalette *const P_TABLE[4] = {&P_PAPER, &P_GRAPHITE, &P_CLAY, &P_SAGE};

const UiPalette *UI = &P_PAPER;
int g_ui_dark = 0;
static int s_theme = 0;

const UiPalette *ui_theme_palette(int theme_id) {
    return P_TABLE[theme_id & 3];
}

void ui_theme_init(int theme_id) {
    if (theme_id < 0 || theme_id > 3) theme_id = 0;
    s_theme = theme_id;
    UI = P_TABLE[theme_id];
    /* 石墨 / 苔绿 属于深色系 */
    g_ui_dark = (theme_id == 1 || theme_id == 3);
}

int ui_theme_id(void) { return s_theme; }
const char *ui_theme_name(void) { return UI->name; }

int ui_text_width(const char *utf8, int px) { return gfx_measure_text(utf8, px); }

void ui_hairline(int x, int y, int w) {
    gfx_fill_rect(x, y, w, 1, UI->hairline);
}

void ui_card(Rect r, int pressed) {
    uint16_t bg = pressed ? UI->surface_alt : UI->surface;
    if (g_ui_dark) {
        gfx_fill_round_rect(r.x, r.y, r.w, r.h, UI_R_CARD, bg);
        gfx_stroke_round_rect(r.x, r.y, r.w, r.h, UI_R_CARD, 1, UI->hairline);
    } else {
        /* 浅色底不投影：靠发丝线和留白分层，避免灰色脏边 */
        gfx_fill_round_rect(r.x, r.y, r.w, r.h, UI_R_CARD, bg);
        gfx_stroke_round_rect(r.x, r.y, r.w, r.h, UI_R_CARD, 1, pressed ? UI->line_strong : UI->hairline);
    }
}

void ui_card_alt(Rect r) {
    gfx_fill_round_rect(r.x, r.y, r.w, r.h, UI_R_CARD, UI->surface_alt);
    gfx_stroke_round_rect(r.x, r.y, r.w, r.h, UI_R_CARD, 1, UI->hairline);
}

void ui_icon_button(Rect r, int pressed) {
    int cx = r.x + r.w / 2, cy = r.y + r.h / 2, rad = (r.w < r.h ? r.w : r.h) / 2;
    gfx_fill_circle(cx, cy, rad, pressed ? UI->surface_alt : UI->surface);
    gfx_stroke_circle(cx, cy, rad, 1, UI->hairline);
}

void ui_pill(Rect r, uint16_t bg, uint16_t fg, const char *text, int px) {
    int rad = r.h / 2;
    gfx_fill_round_rect(r.x, r.y, r.w, r.h, rad, bg);
    gfx_draw_text_centered(r, text, px, fg);
}

void ui_section_label(int x, int y, const char *text) {
    gfx_draw_text(x, y, text, UI_T_LABEL, UI->muted);
}

void ui_segmented(Rect r, const char **labels, int n, int active, int px) {
    if (n <= 0) return;
    gfx_fill_round_rect(r.x, r.y, r.w, r.h, r.h / 2, UI->surface_alt);
    int seg = (r.w - 8) / n;
    for (int i = 0; i < n; i++) {
        Rect s = {r.x + 4 + i * seg, r.y + 4, seg - 4, r.h - 8};
        int on = (i == active);
        if (on) gfx_fill_round_rect(s.x, s.y, s.w, s.h, (r.h - 8) / 2, UI->surface);
        gfx_draw_text_centered(s, labels[i], px, on ? UI->ink : UI->muted);
    }
}

void ui_switch(int x, int y, int on) {
    int w = 44, h = 24;
    gfx_fill_round_rect(x, y, w, h, h / 2, on ? UI->accent : UI->hairline);
    int knob = 18;
    int kx = on ? x + w - knob - 3 : x + 3;
    gfx_fill_circle(kx + knob / 2, y + h / 2, knob / 2, on ? UI->on_accent : UI->surface);
}

void ui_btn(Rect r, const char *label, int kind, int pressed, int px) {
    uint16_t fill = UI->surface, text = UI->ink, line = UI->hairline;
    int stroke = 1;
    if (kind == UI_BTN_PRIMARY) { fill = UI->accent; text = UI->on_accent; stroke = 0; }
    else if (kind == UI_BTN_DANGER) { fill = UI->danger; text = rgb565(255, 255, 255); stroke = 0; }
    else if (kind == UI_BTN_QUIET) { fill = UI->surface_alt; stroke = 0; }
    if (pressed && kind != UI_BTN_PRIMARY && kind != UI_BTN_DANGER) fill = UI->surface_alt;
    gfx_fill_round_rect(r.x, r.y, r.w, r.h, r.h / 2, fill);
    if (stroke) gfx_stroke_round_rect(r.x, r.y, r.w, r.h, r.h / 2, 1, line);
    gfx_draw_text_centered(r, label, px, text);
}
