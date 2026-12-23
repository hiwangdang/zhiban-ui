/* 小学课程：独立课程页，资料来自 SD 卡 /mnt/card/courses（兼容 /mnt/udisk/courses）
 * 资料格式（UTF-8 纯文本，行首标记）：
 *   index.txt  每行  学科名|统计|简介|文件名
 *   *.txt      # 章节名 / @ 知识点名 / 其余为正文
 *   progress.txt 每行  学科序号 知识点全局序号
 * 数据参考：JeetChan/mini-classroom（MIT），人教版一年级下册。
 */
#include "apps.h"
#include "home_assets.h"
#include "sound_fx.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define COURSE_SUBJ_MAX  3
#define COURSE_CHAP_MAX  40
#define COURSE_LESS_MAX  180
#define COURSE_BODY_CAP  8192
#define COURSE_CHAP_PAGE 5
#define COURSE_PAGE_MAX  40

#define CX(v) ((int)((v) * gfx_width() / 800))
#define CY(v) ((int)((v) * gfx_height() / 480))

typedef struct {
    char title[80];
    long body_off;
    int  body_len;
} CourseLesson;

typedef struct {
    char title[80];
    int  lesson_start;
    int  lesson_cnt;
    int  done_cnt;
} CourseChapter;

typedef struct {
    char name[40];
    char meta[64];
    char brief[96];
    char file[64];
    CourseChapter chapters[COURSE_CHAP_MAX];
    int chapter_cnt;
    int lesson_cnt;
    int done_cnt;
    int valid;
} CourseSubject;

typedef struct {
    Rect back, title, badge, main;
} CourseTop;

static CourseSubject g_subj[COURSE_SUBJ_MAX];
static CourseLesson  g_lessons[COURSE_SUBJ_MAX][COURSE_LESS_MAX];
static unsigned char g_done[COURSE_SUBJ_MAX][COURSE_LESS_MAX];
static int g_lesson_idx[COURSE_SUBJ_MAX];   /* 全局知识点序号池 */

static int g_view = 0;          /* 0=学科首页 1=章节 2=知识点 */
static int g_sub = 0;           /* 当前学科 0..2 */
static int g_chap = 0;          /* 当前章节下标 */
static int g_chap_page = 0;     /* 章节列表翻页 */
static int g_less = 0;          /* 当前章节内知识点下标 */
static int g_body_page = 0;
static int g_body_offs[COURSE_PAGE_MAX];
static int g_body_pg_cnt = 1;
static char g_body[COURSE_BODY_CAP];
static int g_body_len = 0;
static char g_data_dir[160] = "/mnt/card/courses";
static char g_studio[160] = "";
static int g_spoke = 0;
static int g_loaded = 0;

static const uint16_t g_card_bg[3] = {
    rgb565(222, 240, 255), rgb565(255, 244, 210), rgb565(255, 226, 235)
};
static const uint16_t g_row_bg[5] = {
    rgb565(224, 242, 255), rgb565(255, 243, 213), rgb565(255, 229, 235),
    rgb565(237, 230, 255), rgb565(226, 248, 236)
};
static const uint16_t g_ink = rgb565(38, 58, 78);
static const uint16_t g_muted = rgb565(105, 130, 150);
static const uint16_t g_white = rgb565(255, 255, 255);
static const uint16_t g_green = rgb565(0, 185, 160);
static const uint16_t g_white_soft = rgb565(240, 246, 252);

static void course_utf8_trunc(char *dst, size_t cap, const char *src, int max_chars) {
    const char *p = src, *end = src + strlen(src);
    int n = 0;
    while (p < end && n < max_chars) {
        const char *prev = p;
        if (!utf8_next(&p, end)) { p = prev; break; }
        if ((size_t)(p - src) + 4 >= cap) { p = prev; break; }
        n++;
    }
    size_t b = (size_t)(p - src);
    memcpy(dst, src, b);
    if (p < end && b + 3 < cap) memcpy(dst + b, "..", 3);
    else dst[b] = '\0';
}

static void course_trim(char *s) {
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '\r' || s[n - 1] == '\n' || s[n - 1] == ' ' || s[n - 1] == '\t'))
        s[--n] = '\0';
    char *p = s;
    while (*p == ' ' || *p == '\t') p++;
    if (p != s) memmove(s, p, strlen(p) + 1);
}

static void course_split_pipe(char *line, char **f1, char **f2, char **f3, char **f4) {
    *f1 = *f2 = *f3 = *f4 = NULL;
    char *p = line;
    *f1 = p;
    for (int i = 0; i < 3 && p; i++) {
        char *q = strchr(p, '|');
        if (!q) break;
        *q = '\0';
        p = q + 1;
        if (i == 0) *f2 = p;
        else if (i == 1) *f3 = p;
        else *f4 = p;
    }
}

static void course_load_studio(void) {
    g_studio[0] = '\0';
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
            snprintf(g_studio, sizeof(g_studio), "%s", v);
        }
    }
    fclose(f);
}

static unsigned int course_hash(const char *s) {
    unsigned int h = 2166136261u;
    for (; s && *s; s++) { h ^= (unsigned char)*s; h *= 16777619u; }
    return h;
}

static void course_speak(const char *text, int max_chars) {
    if (!text || !text[0]) return;
    sound_fx_stop();
    const char *p = text, *end = text + strlen(text);
    int n = 0;
    char clipped[320];
    while (p < end && n < max_chars) {
        const char *prev = p;
        if (!utf8_next(&p, end)) break;
        if ((size_t)(p - text) >= sizeof(clipped) - 4) { p = prev; break; }
        n++;
    }
    size_t clen = (size_t)(p - text);
    memcpy(clipped, text, clen);
    clipped[clen] = '\0';

    static const char hex[] = "0123456789ABCDEF";
    char enc[480], url[620], cache[160], fb_url[620];
    size_t j = 0;
    for (size_t i = 0; clipped[i] && j + 4 < sizeof(enc); i++) {
        unsigned char c = (unsigned char)clipped[i];
        if (isalnum(c) || c == '-' || c == '_' || c == '.') enc[j++] = (char)c;
        else { enc[j++] = '%'; enc[j++] = hex[(c >> 4) & 0xF]; enc[j++] = hex[c & 0xF]; }
    }
    enc[j] = '\0';
    unsigned int h = course_hash(clipped);
    snprintf(fb_url, sizeof(fb_url), "http://dict.youdao.com/dictvoice?audio=%s&le=zh", enc);
    if (g_studio[0]) {
        snprintf(url, sizeof(url), "%s/api/tts?text=%s&lang=zh&rate=slow", g_studio, enc);
        snprintf(cache, sizeof(cache), "/mnt/udisk/tts_cache/course_%08x.mp3", h);
        g_spoke = 1;
        sound_fx_play_mp3_url_fb(url, fb_url, cache);
    } else {
        snprintf(cache, sizeof(cache), "/mnt/udisk/tts_cache/coursey_%08x.mp3", h);
        g_spoke = 1;
        sound_fx_play_mp3_url(fb_url, cache);
    }
}

void course_stop_audio(void) {
    if (g_spoke) { g_spoke = 0; sound_fx_stop(); }
}

static char *course_data_path(const char *name, char *out, size_t cap) {
    snprintf(out, cap, "%s/%s", g_data_dir, name);
    return out;
}

static void course_parse_subject(int si, const char *filename) {
    char path[220];
    snprintf(path, sizeof(path), "%s/%s", g_data_dir, filename);
    FILE *f = fopen(path, "rb");
    if (!f) return;
    CourseSubject *s = &g_subj[si];
    s->chapter_cnt = 0;
    s->lesson_cnt = 0;
    int gidx = 0;
    char line[1024];
    int cur_chap = -1;
    int cur_less = -1;
    long next_off = ftell(f);
    while (fgets(line, sizeof(line), f)) {
        long line_off = ftell(f);
        course_trim(line);
        if (line[0] == '#') {
            if (s->chapter_cnt >= COURSE_CHAP_MAX) break;
            cur_chap = s->chapter_cnt++;
            CourseChapter *c = &s->chapters[cur_chap];
            memset(c, 0, sizeof(*c));
            snprintf(c->title, sizeof(c->title), "%s", line + 1);
            course_trim(c->title);
            c->lesson_start = gidx;
            cur_less = -1;
        } else if (line[0] == '@') {
            if (cur_chap < 0 || gidx >= COURSE_LESS_MAX) continue;
            CourseChapter *c = &s->chapters[cur_chap];
            if (c->lesson_cnt >= 64) continue;
            cur_less = c->lesson_cnt++;
            CourseLesson *l = &g_lessons[si][gidx];
            memset(l, 0, sizeof(*l));
            snprintf(l->title, sizeof(l->title), "%s", line + 1);
            course_trim(l->title);
            l->body_off = line_off;
            l->body_len = 0;
            g_lesson_idx[gidx] = gidx;
            gidx++;
            s->lesson_cnt = gidx;
        } else if (cur_less >= 0) {
            CourseChapter *c = &s->chapters[cur_chap];
            CourseLesson *l = &g_lessons[si][c->lesson_start + cur_less];
            l->body_len = (int)(line_off - l->body_off);
            if (l->body_len > COURSE_BODY_CAP) l->body_len = COURSE_BODY_CAP;
        }
        next_off = line_off;
    }
    (void)next_off;
    for (int ci = 0; ci < s->chapter_cnt; ci++) {
        CourseChapter *c = &s->chapters[ci];
        c->done_cnt = 0;
        for (int li = 0; li < c->lesson_cnt; li++) {
            int gi = c->lesson_start + li;
            if (g_done[si][gi]) c->done_cnt++;
        }
        s->done_cnt += c->done_cnt;
    }
    s->valid = (s->chapter_cnt > 0);
    fclose(f);
}

static void course_load_progress(void) {
    char path[220];
    FILE *f = fopen(course_data_path("progress.txt", path, sizeof(path)), "r");
    if (!f) {
        snprintf(path, sizeof(path), "/mnt/udisk/courses/progress.txt");
        f = fopen(path, "r");
    }
    if (!f) return;
    char line[64];
    while (fgets(line, sizeof(line), f)) {
        int s = -1, l = -1;
        if (sscanf(line, "%d %d", &s, &l) != 2) continue;
        if (s >= 0 && s < COURSE_SUBJ_MAX && l >= 0 && l < COURSE_LESS_MAX)
            g_done[s][l] = 1;
    }
    fclose(f);
}

static void course_save_progress(void) {
    char path[220];
    FILE *f = fopen(course_data_path("progress.txt", path, sizeof(path)), "w");
    if (!f) {
        snprintf(path, sizeof(path), "/mnt/udisk/courses/progress.txt");
        f = fopen(path, "w");
    }
    if (!f) return;
    for (int s = 0; s < COURSE_SUBJ_MAX; s++) {
        for (int l = 0; l < g_subj[s].lesson_cnt; l++) {
            if (g_done[s][l]) fprintf(f, "%d %d\n", s, l);
        }
    }
    fclose(f);
}

static void course_load_all(void) {
    memset(g_subj, 0, sizeof(g_subj));
    memset(g_done, 0, sizeof(g_done));
    memset(g_lessons, 0, sizeof(g_lessons));
    course_load_studio();
    snprintf(g_data_dir, sizeof(g_data_dir), "/mnt/card/courses");
    char path[220];
    FILE *f = fopen(course_data_path("index.txt", path, sizeof(path)), "r");
    if (!f) {
        snprintf(g_data_dir, sizeof(g_data_dir), "/mnt/udisk/courses");
        f = fopen(course_data_path("index.txt", path, sizeof(path)), "r");
    }
    if (!f) { g_loaded = 1; return; }
    course_load_progress();
    char line[300];
    int si = 0;
    while (f && fgets(line, sizeof(line), f) && si < COURSE_SUBJ_MAX) {
        course_trim(line);
        if (line[0] == '\0' || line[0] == '#') continue;
        char *a = NULL, *b = NULL, *c = NULL, *d = NULL;
        course_split_pipe(line, &a, &b, &c, &d);
        if (!a || !d || !b || !c) continue;
        CourseSubject *s = &g_subj[si];
        snprintf(s->name, sizeof(s->name), "%s", a);
        snprintf(s->meta, sizeof(s->meta), "%s", b);
        snprintf(s->brief, sizeof(s->brief), "%s", c);
        snprintf(s->file, sizeof(s->file), "%s", d);
        course_parse_subject(si, s->file);
        si++;
    }
    if (f) fclose(f);
    g_loaded = 1;
}

void course_init(void)      { course_load_all(); }
void course_reload(void)    { course_load_all(); g_view = 0; g_chap = 0; g_chap_page = 0; }
void course_shutdown(void)  { course_stop_audio(); }

/* 知识点页返回上级：1=已处理返回 */
int course_back(AppState *st) {
    course_stop_audio();
    if (g_view == 2) g_view = 1;
    else if (g_view == 1) g_view = 0;
    else return 0;
    st->need_redraw = 1;
    return 1;
}

static const CourseLesson *course_cur_lesson(void) {
    if (g_sub < 0 || g_sub >= COURSE_SUBJ_MAX) return NULL;
    CourseSubject *s = &g_subj[g_sub];
    if (g_chap < 0 || g_chap >= s->chapter_cnt) return NULL;
    CourseChapter *c = &s->chapters[g_chap];
    if (g_less < 0 || g_less >= c->lesson_cnt) return NULL;
    return &g_lessons[g_sub][c->lesson_start + g_less];
}

static void course_load_body(void) {
    const CourseLesson *l = course_cur_lesson();
    g_body[0] = '\0';
    g_body_len = 0;
    g_body_pg_cnt = 1;
    g_body_page = 0;
    if (!l || l->body_len <= 0) return;
    char path[220];
    FILE *f = fopen(course_data_path(g_subj[g_sub].file, path, sizeof(path)), "rb");
    if (!f) return;
    fseek(f, l->body_off, SEEK_SET);
    int want = l->body_len;
    if (want > COURSE_BODY_CAP - 1) want = COURSE_BODY_CAP - 1;
    size_t got = fread(g_body, 1, (size_t)want, f);
    g_body[got] = '\0';
    g_body_len = (int)got;
    fclose(f);

    Rect area = {CX(44), CY(134), CX(712), CY(200)};
    int px = 18, spacing = 8;
    int off = 0, cnt = 0;
    while (off < g_body_len && cnt < COURSE_PAGE_MAX) {
        g_body_offs[cnt++] = off;
        int next = gfx_draw_text_page(area, g_body, g_body_len, off, px, spacing, g_ink);
        if (next <= off) next = off + 1;
        off = next;
    }
    g_body_pg_cnt = cnt > 0 ? cnt : 1;
}

static void course_mark_done(void) {
    const CourseLesson *l = course_cur_lesson();
    if (!l) return;
    int gi = g_subj[g_sub].chapters[g_chap].lesson_start + g_less;
    if (!g_done[g_sub][gi]) {
        g_done[g_sub][gi] = 1;
        g_subj[g_sub].chapters[g_chap].done_cnt++;
        g_subj[g_sub].done_cnt++;
        course_save_progress();
    }
}

static void course_draw_bg(void) {
    const uint16_t *bg = home_assets_get(0);
    if (bg) gfx_blit_rgb565(0, 0, gfx_width(), gfx_height(), bg, 400, 240);
    else gfx_clear_wallpaper(0);
}

static void course_get_top(CourseTop *t) {
    int w = gfx_width();
    t->main = (Rect){CX(18), CY(14), w - CX(36), CY(52)};
    t->back = (Rect){t->main.x + CX(8), t->main.y + CY(5), CX(108), CY(42)};
    t->title = (Rect){t->main.x + CX(124), t->main.y, t->main.w - CX(124) - CX(160), CY(52)};
    t->badge = (Rect){t->main.x + t->main.w - CX(150), t->main.y + CY(9), CX(140), CY(34)};
}

static void course_draw_top(const CourseTop *t, const char *title, const char *badge) {
    gfx_fill_round_rect(t->main.x, t->main.y, t->main.w, t->main.h, 26, g_white);
    gfx_stroke_round_rect(t->main.x, t->main.y, t->main.w, t->main.h, 26, 2, g_white_soft);
    gfx_fill_round_rect(t->back.x, t->back.y, t->back.w, t->back.h, 21, rgb565(238, 244, 250));
    gfx_draw_text_bold(t->back.x + CX(14), t->back.y + CY(8), "< 返回", 19, g_ink);
    gfx_draw_text_centered(t->title, title, 21, g_ink);
    if (badge && badge[0]) {
        gfx_fill_round_rect(t->badge.x, t->badge.y, t->badge.w, t->badge.h, 17, g_green);
        gfx_draw_text_centered(t->badge, badge, 15, g_white);
    }
}

static void course_draw_progress(Rect r, int done, int total, uint16_t bar_col) {
    int pct = (total > 0) ? (done * 100 / total) : 0;
    gfx_fill_round_rect(r.x, r.y, r.w, r.h, r.h / 2, g_white_soft);
    if (pct > 0) {
        int fw = r.w * pct / 100;
        if (fw < r.h) fw = r.h;
        gfx_fill_round_rect(r.x, r.y, fw, r.h, r.h / 2, bar_col);
    }
    char s[24];
    snprintf(s, sizeof(s), "已学 %d%%", pct);
    gfx_draw_text(r.x, r.y + r.h + CY(4), s, 13, g_muted);
}

static void course_draw_home(void) {
    course_draw_bg();
    CourseTop t;
    course_get_top(&t);
    course_draw_top(&t, "小学课程", "1年级下册");
    gfx_draw_text(CX(34), CY(80), "人教版 · 一年级下册 ｜ 资料来自 SD 卡", 17, rgb565(40, 84, 120));

    int w = gfx_width();
    int gap = CX(18), pad = CX(24);
    int cw = (w - pad * 2 - gap * 2) / 3;
    int top = CY(126), ch = CY(320);
    int down = 0, tx = 0, ty = 0;
    touch_get_state(&down, &tx, &ty);
    for (int i = 0; i < COURSE_SUBJ_MAX; i++) {
        int x = pad + i * (cw + gap);
        int pressed = (down && rect_contains((Rect){x, top, cw, ch}, tx, ty));
        int y = top + (pressed ? 2 : 0);
        gfx_fill_round_rect(x, y, cw, ch, 26, g_card_bg[i]);
        gfx_stroke_round_rect(x, y, cw, ch, 26, 3, g_white);
        gfx_fill_circle(x + CX(18), y + CY(18), 5, g_white);
        const uint16_t *ic = home_assets_get(1 + i);
        if (ic) gfx_blit_rgb565(x + (cw - CX(72)) / 2, y + CY(42), CX(72), CY(72), ic, 48, 48);
        gfx_draw_text_centered((Rect){x, y + CY(130), cw, CY(36)},
                               g_subj[i].name[0] ? g_subj[i].name : "（空）", 27, g_ink);
        gfx_draw_text_centered((Rect){x, y + CY(176), cw, CY(28)},
                               g_subj[i].meta[0] ? g_subj[i].meta : "未检测到资料", 17, g_ink);
        char br[96];
        course_utf8_trunc(br, sizeof(br), g_subj[i].brief, 22);
        gfx_draw_text_centered((Rect){x + CX(10), y + CY(216), cw - CX(20), CY(26)},
                               br, 13, g_muted);
        course_draw_progress((Rect){x + CX(20), y + CY(268), cw - CX(40), CY(10)},
                             g_subj[i].done_cnt, g_subj[i].lesson_cnt, g_green);
    }
    gfx_draw_text(CX(24), CY(456), "点击学科开始学习 ｜ 资料目录：/mnt/card/courses", 13, rgb565(40, 84, 120));
}

static void course_draw_chapters(void) {
    course_draw_bg();
    CourseTop t;
    course_get_top(&t);
    CourseSubject *s = &g_subj[g_sub];
    char title[100], badge[48];
    snprintf(title, sizeof(title), "%s · %s", s->name[0] ? s->name : "课程", "一年级下册");
    snprintf(badge, sizeof(badge), "%d章 %d点", s->chapter_cnt, s->lesson_cnt);
    course_draw_top(&t, title, badge);

    gfx_fill_round_rect(CX(18), CY(78), gfx_width() - CX(36), CY(384), 24, g_white);
    int rows = s->chapter_cnt - g_chap_page * COURSE_CHAP_PAGE;
    if (rows > COURSE_CHAP_PAGE) rows = COURSE_CHAP_PAGE;
    int down = 0, tx = 0, ty = 0;
    touch_get_state(&down, &tx, &ty);
    for (int i = 0; i < rows; i++) {
        int ci = g_chap_page * COURSE_CHAP_PAGE + i;
        CourseChapter *c = &s->chapters[ci];
        Rect r = {CX(34), CY(92) + i * CY(72), gfx_width() - CX(68), CY(62)};
        int pressed = (down && rect_contains(r, tx, ty));
        gfx_fill_round_rect(r.x, r.y + (pressed ? 2 : 0), r.w, r.h, 18, g_row_bg[ci % 5]);
        gfx_stroke_round_rect(r.x, r.y + (pressed ? 2 : 0), r.w, r.h, 18, 2, g_white);
        gfx_fill_circle(r.x + CX(28), r.y + CY(31), CY(17), g_white);
        char no[8];
        snprintf(no, sizeof(no), "%d", ci + 1);
        gfx_draw_text_centered((Rect){r.x + CX(10), r.y + CY(13), CX(36), CY(36)}, no, 18, g_ink);
        gfx_draw_text(r.x + CX(58), r.y + CY(9), c->title, 21, g_ink);
        char meta[48];
        snprintf(meta, sizeof(meta), "%d 个知识点", c->lesson_cnt);
        gfx_draw_text(r.x + CX(58), r.y + CY(37), meta, 14, g_muted);
        course_draw_progress((Rect){r.x + r.w - CX(192), r.y + CY(22), CX(168), CY(10)},
                             c->done_cnt, c->lesson_cnt, g_green);
    }
    int pages = (s->chapter_cnt + COURSE_CHAP_PAGE - 1) / COURSE_CHAP_PAGE;
    if (pages > 1) {
        char tip[64];
        snprintf(tip, sizeof(tip), "第 %d/%d 页 · 左右滑动翻页", g_chap_page + 1, pages);
        gfx_draw_text_centered((Rect){CX(34), CY(422), gfx_width() - CX(68), CY(28)}, tip, 15, g_muted);
    } else if (s->chapter_cnt == 0) {
        gfx_draw_text_centered((Rect){CX(34), CY(220), gfx_width() - CX(68), CY(40)},
                               "资料未找到，请放入 /mnt/card/courses", 20, g_muted);
    }
}

static void course_get_lesson_buttons(Rect b[4]) {
    int y = CY(366), h = CY(56), gap = CX(12);
    int x0 = CX(24), bw = (gfx_width() - CX(48) - gap * 3) / 4;
    for (int i = 0; i < 4; i++) b[i] = (Rect){x0 + i * (bw + gap), y, bw, h};
}

static void course_draw_lesson(void) {
    course_draw_bg();
    CourseTop t;
    course_get_top(&t);
    CourseSubject *s = &g_subj[g_sub];
    CourseChapter *c = &s->chapters[g_chap];
    const CourseLesson *l = course_cur_lesson();
    char title[140], badge[32];
    snprintf(title, sizeof(title), "%s · %s", s->name, c->title);
    snprintf(badge, sizeof(badge), "%d/%d", g_less + 1, c->lesson_cnt);
    course_draw_top(&t, title, badge);

    gfx_fill_round_rect(CX(24), CY(82), gfx_width() - CX(48), CY(268), 22, g_white);
    gfx_stroke_round_rect(CX(24), CY(82), gfx_width() - CX(48), CY(268), 22, 2, g_white_soft);
    gfx_draw_text(CX(44), CY(98), l ? l->title : "（无内容）", 23, g_ink);
    ui_hairline(CX(44), CY(128), gfx_width() - CX(88));
    Rect area = {CX(44), CY(138), CX(712), CY(196)};
    if (g_body_len > 0) {
        gfx_draw_text_page(area, g_body, g_body_len, g_body_offs[g_body_page], 18, 8, g_ink);
        char pg[32];
        snprintf(pg, sizeof(pg), "%d/%d", g_body_page + 1, g_body_pg_cnt);
        gfx_draw_text(CX(44) + area.w - CX(56), CY(324), pg, 13, g_muted);
    } else {
        gfx_draw_text(CX(44), CY(150), "此知识点暂无正文，可朗读标题。", 18, g_muted);
    }

    Rect b[4];
    course_get_lesson_buttons(b);
    int gi = c->lesson_start + g_less;
    int done = g_done[g_sub][gi];
    const char *labels[4] = {"朗读", "上一课", "下一课", done ? "已学 ✓" : "标记已学"};
    int down = 0, tx = 0, ty = 0;
    touch_get_state(&down, &tx, &ty);
    for (int i = 0; i < 4; i++) {
        uint16_t bg = (i == 3 && done) ? g_green : (i == 0 ? rgb565(0, 168, 190) : rgb565(235, 243, 250));
        uint16_t fg = (i == 0 || (i == 3 && done)) ? g_white : g_ink;
        if (down && rect_contains(b[i], tx, ty)) bg = rgb565(210, 226, 240);
        gfx_fill_round_rect(b[i].x, b[i].y, b[i].w, b[i].h, 18, bg);
        gfx_draw_text_centered(b[i], labels[i], 18, fg);
    }
}

static void course_select_lesson(int local_idx) {
    CourseChapter *c = &g_subj[g_sub].chapters[g_chap];
    if (c->lesson_cnt <= 0) return;
    g_less = (local_idx % c->lesson_cnt + c->lesson_cnt) % c->lesson_cnt;
    g_view = 2;
    course_load_body();
}

void course_render(AppState *st) {
    (void)st;
    if (!g_loaded) course_load_all();
    if (g_view == 0) course_draw_home();
    else if (g_view == 1) course_draw_chapters();
    else course_draw_lesson();
}

void course_handle_event(AppState *st, const TouchEvent *ev) {
    if (!g_loaded) course_load_all();
    CourseTop t;
    course_get_top(&t);

    if (g_view == 0) {
        if (ev->type != TOUCH_TAP) {
            if (ev->y < TOPBAR_H) { st->need_redraw = 1; return; }
            return;
        }
        if (rect_contains(t.back, ev->x, ev->y)) {
            course_stop_audio();
            st->screen = SCREEN_HOME;
            st->need_redraw = 1;
            return;
        }
        if (ev->y < TOPBAR_H) { st->need_redraw = 1; return; }
        int w = gfx_width(), gap = CX(18), pad = CX(24);
        int cw = (w - pad * 2 - gap * 2) / 3;
        int top = CY(126), ch = CY(320);
        for (int i = 0; i < COURSE_SUBJ_MAX; i++) {
            Rect r = {pad + i * (cw + gap), top, cw, ch};
            if (rect_contains(r, ev->x, ev->y)) {
                if (!g_subj[i].valid) { st->need_redraw = 1; return; }
                course_stop_audio();
                g_sub = i; g_view = 1; g_chap = 0; g_chap_page = 0;
                st->need_redraw = 1;
                return;
            }
        }
        st->need_redraw = 1;
        return;
    }

    if (g_view == 1) {
        CourseSubject *s = &g_subj[g_sub];
        int pages = (s->chapter_cnt + COURSE_CHAP_PAGE - 1) / COURSE_CHAP_PAGE;
        if (pages < 1) pages = 1;
        if (ev->type == TOUCH_SWIPE_LEFT) {
            g_chap_page = (g_chap_page + 1) % pages;
            st->need_redraw = 1; return;
        }
        if (ev->type == TOUCH_SWIPE_RIGHT) {
            g_chap_page = (g_chap_page + pages - 1) % pages;
            st->need_redraw = 1; return;
        }
        if (ev->type != TOUCH_TAP) return;
        if (rect_contains(t.back, ev->x, ev->y) || ev->y < TOPBAR_H) {
            course_stop_audio();
            g_view = 0;
            st->need_redraw = 1;
            return;
        }
        if (pages > 1 && ev->y > CY(408)) {
            g_chap_page = (g_chap_page + 1) % pages;
            st->need_redraw = 1; return;
        }
        int rows = s->chapter_cnt - g_chap_page * COURSE_CHAP_PAGE;
        if (rows > COURSE_CHAP_PAGE) rows = COURSE_CHAP_PAGE;
        for (int i = 0; i < rows; i++) {
            Rect r = {CX(34), CY(92) + i * CY(72), gfx_width() - CX(68), CY(62)};
            if (rect_contains(r, ev->x, ev->y)) {
                course_stop_audio();
                g_chap = g_chap_page * COURSE_CHAP_PAGE + i;
                g_less = 0;
                course_select_lesson(0);
                st->need_redraw = 1;
                return;
            }
        }
        st->need_redraw = 1;
        return;
    }

    /* g_view == 2 知识点页 */
    CourseChapter *c = &g_subj[g_sub].chapters[g_chap];
    if (ev->type == TOUCH_SWIPE_LEFT) {
        if (g_body_page + 1 < g_body_pg_cnt) g_body_page++;
        else course_select_lesson(g_less + 1);
        st->need_redraw = 1; return;
    }
    if (ev->type == TOUCH_SWIPE_RIGHT) {
        if (g_body_page > 0) g_body_page--;
        else course_select_lesson(g_less - 1);
        st->need_redraw = 1; return;
    }
    if (ev->type != TOUCH_TAP) return;
    if (rect_contains(t.back, ev->x, ev->y) || ev->y < TOPBAR_H) {
        course_stop_audio();
        g_view = 1;
        st->need_redraw = 1;
        return;
    }
    Rect b[4];
    course_get_lesson_buttons(b);
    for (int i = 0; i < 4; i++) {
        if (!rect_contains(b[i], ev->x, ev->y)) continue;
        if (i == 0) {
            const CourseLesson *l = course_cur_lesson();
            char txt[300], lead[140];
            if (l) {
                snprintf(lead, sizeof(lead), "%s。", l->title);
                course_utf8_trunc(txt, sizeof(txt), g_body, 80);
                char joined[420];
                snprintf(joined, sizeof(joined), "%s%s", lead, txt);
                course_speak(joined, 90);
            }
        } else if (i == 1) {
            course_stop_audio();
            if (g_body_page > 0) g_body_page--;
            else course_select_lesson(g_less - 1);
        } else if (i == 2) {
            course_stop_audio();
            if (g_body_page + 1 < g_body_pg_cnt) g_body_page++;
            else course_select_lesson(g_less + 1);
        } else {
            course_mark_done();
        }
        st->need_redraw = 1;
        return;
    }
    if (rect_contains((Rect){CX(24), CY(82), gfx_width() - CX(48), CY(268)}, ev->x, ev->y)) {
        int half = gfx_width() / 2;
        if (ev->x < half && g_body_page > 0) g_body_page--;
        else if (ev->x >= half && g_body_page + 1 < g_body_pg_cnt) g_body_page++;
        else if (ev->x < half) course_select_lesson(g_less - 1);
        else course_select_lesson(g_less + 1);
        st->need_redraw = 1;
    }
}
