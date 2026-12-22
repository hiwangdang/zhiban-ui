/* 唐诗三百首：体裁筛选列表 + 全文阅读 + 朗读
 * 数据来源：chinese-poetry 开源项目《唐诗三百首》320 首（繁转简），内嵌于 tangshi_data.h */
#include "apps.h"
#include "sound_fx.h"
#include "tangshi_data.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TS_PER_PAGE 6
#define TS_MAX_PGS   12

static const char *g_ts_types[7] = {
    "五言绝句", "七言绝句", "五言律诗", "七言律诗", "五言古诗", "七言古诗", "乐府"
};
#define TS_TYPE_CNT 7

static int g_ts_type = -1;          /* -1=全部, 0..6=按体裁 */
static int g_ts_page = 0;           /* 列表当前页 */
static int g_ts_view[TANG_POEM_COUNT];
static int g_ts_view_cnt = 0;

static int g_ts_detail = 0;         /* 0=列表 1=详情 */
static int g_ts_cur = 0;            /* 当前诗在 g_ts_view 中的下标 */
static int g_ts_pg = 0, g_ts_pg_cnt = 1;
static int g_ts_offs[TS_MAX_PGS];
static int g_ts_paginated = -1;
static int g_ts_spoke = 0;
static char g_ts_studio[160] = "";

static unsigned int ts_hash(const char *s) {
    unsigned int h = 2166136261u;
    for (; s && *s; s++) { h ^= (unsigned char)*s; h *= 16777619u; }
    return h;
}

static void ts_load_studio(void) {
    g_ts_studio[0] = '\0';
    FILE *f = fopen("/mnt/udisk/studio.conf", "r");
    if (!f) return;
    char line[192];
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "STUDIO_URL=", 11) != 0) continue;
        char *v = line + 11, *nl = strpbrk(v, "\r\n \t");
        if (nl) *nl = '\0';
        if (strncmp(v, "http://", 7) == 0) {
            size_t l = strlen(v);
            while (l > 0 && v[l - 1] == '/') v[--l] = '\0';
            snprintf(g_ts_studio, sizeof(g_ts_studio), "%s", v);
        }
    }
    fclose(f);
}

/* 朗读一段文本（优先 Studio 整句 TTS，失败回退有道词典朗读） */
static void ts_speak(const char *text, int max_bytes) {
    if (!text || !text[0]) return;
    sound_fx_stop();
    char clipped[320];
    const char *p = text, *end = text + strlen(text);
    size_t lim = (size_t)(max_bytes < (int)sizeof(clipped) - 4 ? max_bytes : (int)sizeof(clipped) - 4);
    while (p < end) {
        const char *prev = p;
        utf8_next(&p, end);
        if ((size_t)(p - text) > lim) { p = prev; break; }
    }
    size_t clen = (size_t)(p - text);
    memcpy(clipped, text, clen);
    clipped[clen] = '\0';

    static const char hex[] = "0123456789ABCDEF";
    char enc[480], url[620], cache[160];
    size_t j = 0;
    for (size_t i = 0; clipped[i] && j + 4 < sizeof(enc); i++) {
        unsigned char c = (unsigned char)clipped[i];
        if (isalnum(c) || c == '-' || c == '_' || c == '.') enc[j++] = (char)c;
        else { enc[j++] = '%'; enc[j++] = hex[(c >> 4) & 0xF]; enc[j++] = hex[c & 0xF]; }
    }
    enc[j] = '\0';
    unsigned int h = ts_hash(clipped);
    char fb_url[620];
    snprintf(fb_url, sizeof(fb_url), "http://dict.youdao.com/dictvoice?audio=%s&le=zh", enc);
    if (g_ts_studio[0]) {
        snprintf(url, sizeof(url), "%s/api/tts?text=%s&lang=zh&rate=slow", g_ts_studio, enc);
        snprintf(cache, sizeof(cache), "/mnt/udisk/tts_cache/ts_s_%08x.mp3", h);
        g_ts_spoke = 1;
        sound_fx_play_mp3_url_fb(url, fb_url, cache);
    } else {
        snprintf(cache, sizeof(cache), "/mnt/udisk/tts_cache/tsy_%08x.mp3", h);
        g_ts_spoke = 1;
        sound_fx_play_mp3_url(fb_url, cache);
    }
}

static void ts_utf8_trunc(char *dst, size_t cap, const char *src, int max_chars) {
    const char *p = src, *end = src + strlen(src);
    int n = 0;
    while (p < end && n < max_chars) {
        const char *prev = p;
        utf8_next(&p, end);
        if ((size_t)(p - src) + 4 >= cap) { p = prev; break; }
        n++;
    }
    size_t b = (size_t)(p - src);
    memcpy(dst, src, b);
    if (p < end && b + 3 < cap) memcpy(dst + b, "..", 3);
    else dst[b] = '\0';
}

static int ts_paginate_buf(const char *text, Rect area, int px, int spacing, int *offs, int max_pgs) {
    int len = (int)strlen(text);
    if (len <= 0) { offs[0] = 0; return 1; }
    int scaled = (px <= 17) ? (px + 5) : (px <= 20 ? px + 4 : px * 6 / 5);
    int line_h = scaled + spacing;
    int max_lines = area.h / line_h;
    if (max_lines < 1) max_lines = 1;
    int cnt = 0, off = 0;
    while (off < len && cnt < max_pgs) {
        offs[cnt++] = off;
        const char *p = text + off, *end = text + len;
        int line = 0, cx = 0;
        while (p < end && line < max_lines) {
            const char *cur = p;
            uint32_t cp = utf8_next(&p, end);
            if (!cp) break;
            if (cp == '\r') continue;
            if (cp == '\n') { line++; cx = 0; continue; }
            int adv = (cp < 0x80) ? (scaled / 2 + 1) : scaled;
            if (cx + adv > area.w && cx > 0) {
                p = cur; line++; cx = 0; continue;
            }
            cx += adv;
        }
        int next = (int)(p - text);
        if (next <= off) next = off + 1;
        off = next;
    }
    return cnt > 0 ? cnt : 1;
}

static void ts_rebuild_view(void) {
    g_ts_view_cnt = 0;
    for (int i = 0; i < TANG_POEM_COUNT; i++) {
        if (g_ts_type < 0 || strcmp(g_tang_poems[i].type, g_ts_types[g_ts_type]) == 0)
            g_ts_view[g_ts_view_cnt++] = i;
    }
    if (g_ts_page * TS_PER_PAGE >= g_ts_view_cnt) g_ts_page = 0;
    g_ts_paginated = -1;
}

static int ts_list_pages(void) {
    int mp = (g_ts_view_cnt + TS_PER_PAGE - 1) / TS_PER_PAGE;
    return mp > 0 ? mp : 1;
}

typedef struct {
    Rect btn_type;
    Rect card;
    Rect cells[TS_PER_PAGE];
    Rect bot4[4];
    Rect head;
    Rect text_area;
} TsLayout;

static void get_ts_layout(TsLayout *L) {
    int w = gfx_width(), h = gfx_height();
    int y1 = TOPBAR_H + 8;
    L->btn_type = (Rect){18, y1, 300, 42};
    L->card = (Rect){18, y1 + 50, w - 36, h - (y1 + 50) - 64};
    int cw = (L->card.w - 42) / 2, ch = (L->card.h - 44) / 3;
    for (int i = 0; i < TS_PER_PAGE; i++) {
        L->cells[i] = (Rect){L->card.x + 14 + (i % 2) * (cw + 14),
                             L->card.y + 12 + (i / 2) * (ch + 10), cw, ch};
    }
    L->head = (Rect){18, y1, w - 36, 58};
    L->text_area = (Rect){18, y1 + 66, w - 36, h - (y1 + 66) - 64};
    int by = h - 56, bw4 = (w - 36 - 36) / 4;
    for (int i = 0; i < 4; i++) L->bot4[i] = (Rect){18 + i * (bw4 + 12), by, bw4, 46};
}

static void ts_select(int view_idx) {
    if (g_ts_view_cnt <= 0) return;
    g_ts_cur = (view_idx % g_ts_view_cnt + g_ts_view_cnt) % g_ts_view_cnt;
    g_ts_detail = 1;
    g_ts_pg = 0;
    g_ts_paginated = -1;
}

void tangshi_init(void) { ts_load_studio(); ts_rebuild_view(); }
void tangshi_reload(void) { ts_load_studio(); ts_rebuild_view(); }
void tangshi_shutdown(void) { if (g_ts_spoke) { g_ts_spoke = 0; sound_fx_stop(); } }
void tangshi_stop_audio(void) { if (g_ts_spoke) { g_ts_spoke = 0; sound_fx_stop(); } }
void tangshi_tick(AppState *st) { (void)st; }

void tangshi_handle_event(AppState *st, const TouchEvent *ev) {
    TsLayout L;
    get_ts_layout(&L);

    if (ev->type == TOUCH_SWIPE_LEFT) {
        if (g_ts_detail) { ts_select(g_ts_cur + 1); }
        else { g_ts_page = (g_ts_page + 1) % ts_list_pages(); }
        st->need_redraw = 1;
        return;
    }
    if (ev->type == TOUCH_SWIPE_RIGHT) {
        if (g_ts_detail) { ts_select(g_ts_cur - 1); }
        else { g_ts_page = (g_ts_page + ts_list_pages() - 1) % ts_list_pages(); }
        st->need_redraw = 1;
        return;
    }
    if (ev->type != TOUCH_TAP) return;

    /* 详情页左上角返回：回列表；其余走顶栏逻辑 */
    if (g_ts_detail && ev->y < TOPBAR_H && ev->x < 80) {
        g_ts_detail = 0;
        g_ts_paginated = -1;
        st->need_redraw = 1;
        return;
    }
    if (app_handle_topbar_tap(st, ev->x, ev->y, 1)) return;

    if (!g_ts_detail) {
        if (rect_contains(L.btn_type, ev->x, ev->y)) {
            g_ts_type = (g_ts_type + 2) % (TS_TYPE_CNT + 1) - 1; /* -1,0..6 循环 */
            g_ts_page = 0;
            ts_rebuild_view();
            st->need_redraw = 1;
            return;
        }
        for (int i = 0; i < TS_PER_PAGE; i++) {
            int idx = g_ts_page * TS_PER_PAGE + i;
            if (idx < g_ts_view_cnt && rect_contains(L.cells[i], ev->x, ev->y)) {
                ts_select(idx);
                st->need_redraw = 1;
                return;
            }
        }
        if (rect_contains(L.bot4[0], ev->x, ev->y)) {
            g_ts_page = (g_ts_page + ts_list_pages() - 1) % ts_list_pages();
        } else if (rect_contains(L.bot4[2], ev->x, ev->y)) {
            g_ts_page = (g_ts_page + 1) % ts_list_pages();
        } else if (rect_contains(L.bot4[3], ev->x, ev->y)) {
            g_ts_type = (g_ts_type + 2) % (TS_TYPE_CNT + 1) - 1;
            g_ts_page = 0;
            ts_rebuild_view();
        }
        st->need_redraw = 1;
        return;
    }

    /* 详情页底部按钮 */
    if (rect_contains(L.bot4[0], ev->x, ev->y)) {
        ts_select(g_ts_cur - 1);
    } else if (rect_contains(L.bot4[1], ev->x, ev->y)) {
        if (g_ts_view_cnt > 0) {
            const TangPoem *p = &g_tang_poems[g_ts_view[g_ts_cur]];
            ts_speak(p->text + g_ts_offs[g_ts_pg], 260);
        }
    } else if (rect_contains(L.bot4[2], ev->x, ev->y)) {
        g_ts_detail = 0;
        g_ts_paginated = -1;
    } else if (rect_contains(L.bot4[3], ev->x, ev->y)) {
        ts_select(g_ts_cur + 1);
    }
    st->need_redraw = 1;
}

static void render_ts_list(const TsLayout *L) {
    char tbtn[64];
    if (g_ts_type < 0) snprintf(tbtn, sizeof(tbtn), "体裁：全部（%d 首）", g_ts_view_cnt);
    else snprintf(tbtn, sizeof(tbtn), "体裁：%s（%d 首）", g_ts_types[g_ts_type], g_ts_view_cnt);
    ui_btn(L->btn_type, tbtn, UI_BTN_GHOST, 0, 15);

    char pg[40];
    snprintf(pg, sizeof(pg), "第 %d / %d 页 · 共 %d 首", g_ts_page + 1, ts_list_pages(), g_ts_view_cnt);
    gfx_draw_text(gfx_width() - 300, TOPBAR_H + 22, pg, 14, UI->muted);

    ui_card(L->card, 0);
    if (g_ts_view_cnt <= 0) {
        gfx_draw_text_centered(L->card, "该体裁暂无内容", 16, UI->muted);
    }
    for (int i = 0; i < TS_PER_PAGE; i++) {
        int idx = g_ts_page * TS_PER_PAGE + i;
        if (idx >= g_ts_view_cnt) break;
        const TangPoem *p = &g_tang_poems[g_ts_view[idx]];
        Rect r = L->cells[i];
        gfx_fill_round_rect(r.x, r.y, r.w, r.h, 12, UI->surface_alt);
        gfx_stroke_round_rect(r.x, r.y, r.w, r.h, 12, 1, UI->hairline);

        char top[72], sub[72], ts[48];
        ts_utf8_trunc(ts, sizeof(ts), p->title, 10);
        snprintf(top, sizeof(top), "%d. 《%s》", idx + 1, ts);
        gfx_draw_text_bold(r.x + 12, r.y + 10, top, 17, UI->ink);
        snprintf(sub, sizeof(sub), "%s · %s", p->author, p->type);
        gfx_draw_text(r.x + 12, r.y + 38, sub, 13, UI->muted);
    }
}

static void render_ts_detail(const TsLayout *L) {
    if (g_ts_view_cnt <= 0) return;
    const TangPoem *p = &g_tang_poems[g_ts_view[g_ts_cur]];

    /* 标题卡 */
    gfx_fill_round_rect(L->head.x, L->head.y, L->head.w, L->head.h, 12, UI->surface_alt);
    gfx_stroke_round_rect(L->head.x, L->head.y, L->head.w, L->head.h, 12, 1, UI->hairline);
    char title[96], meta[96];
    ts_utf8_trunc(title, sizeof(title), p->title, 22);
    gfx_draw_text_bold(L->head.x + 16, L->head.y + 8, title, 21, UI->ink);
    snprintf(meta, sizeof(meta), "%s · %s", p->author, p->type);
    gfx_draw_text(L->head.x + 16, L->head.y + 34, meta, 14, UI->muted);
    char cnt[40];
    snprintf(cnt, sizeof(cnt), "%d/%d 首 · 第 %d/%d 页", g_ts_cur + 1, g_ts_view_cnt, g_ts_pg + 1, g_ts_pg_cnt);
    gfx_draw_text(L->head.x + L->head.w - 170, L->head.y + 36, cnt, 12, UI->muted);

    /* 正文 */
    ui_card(L->text_area, 0);
    Rect ta = {L->text_area.x + 24, L->text_area.y + 18, L->text_area.w - 48, L->text_area.h - 30};
    if (g_ts_paginated != g_ts_view[g_ts_cur]) {
        g_ts_paginated = g_ts_view[g_ts_cur];
        g_ts_pg = 0;
        g_ts_pg_cnt = ts_paginate_buf(p->text, ta, 20, 10, g_ts_offs, TS_MAX_PGS);
    }
    gfx_draw_text_page(ta, p->text, (int)strlen(p->text), g_ts_offs[g_ts_pg], 20, 10, UI->ink);

    ui_btn(L->bot4[0], "上一篇", UI_BTN_GHOST, 0, 14);
    ui_btn(L->bot4[1], "朗读", UI_BTN_PRIMARY, 0, 14);
    ui_btn(L->bot4[2], "返回列表", UI_BTN_QUIET, 0, 14);
    ui_btn(L->bot4[3], "下一篇", UI_BTN_GHOST, 0, 14);
}

void tangshi_render(AppState *st) {
    gfx_clear_wallpaper(st->wallpaper_theme);
    app_draw_topbar(st, g_ts_detail ? "唐诗三百首 · 阅读" : "唐诗三百首", 1);

    TsLayout L;
    get_ts_layout(&L);

    if (!g_ts_detail) {
        render_ts_list(&L);
        ui_btn(L.bot4[0], "上一页", UI_BTN_GHOST, 0, 14);
        char pg[24];
        snprintf(pg, sizeof(pg), "%d / %d", g_ts_page + 1, ts_list_pages());
        ui_btn(L.bot4[1], pg, UI_BTN_QUIET, 0, 14);
        ui_btn(L.bot4[2], "下一页", UI_BTN_GHOST, 0, 14);
        ui_btn(L.bot4[3], "切换体裁", UI_BTN_PRIMARY, 0, 14);
    } else {
        render_ts_detail(&L);
    }
}
