#include "apps.h"
#include "elder_common.h"
#include "net_http.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define MEMOIR_LOCAL "/mnt/udisk/elder_memoirs.txt"
#define MAX_MEMOIRS  20

static const char *g_prompts[16] = {
    "您童年记忆最深的一件趣事是什么？",
    "您年轻时第一份工作是怎么开始的？",
    "您和老伴是怎么认识的？还记得第一次见面吗？",
    "您最拿手的一道家常菜是什么？怎么做的？",
    "小时候过年家里最开心、最热闹的是什么事？",
    "您走过最远的地方是哪里？那里的风景怎么样？",
    "工作几十年里，最有成就感的一件事是什么？",
    "父母曾经教给您印象最深的一句话是什么？",
    "孩子小时候做过最让您感动的一件事是什么？",
    "年轻时有没有一首最喜欢的老歌或戏曲？",
    "老家门口的街巷或村子，以前是什么样子？",
    "您这辈子遇到过最热心、最感谢的一位贵人是谁？",
    "您平时的长寿养生和好心态秘诀是什么？",
    "孙辈出生那天，您当时是什么心情？",
    "如果给十年后的家人留几句话，您最想说什么？",
    "聊聊您退休后每天最喜欢做的事吧！"
};

typedef struct {
    char ts[24];
    char title[48];
    char story[260];
} MemoirItem;

static MemoirItem g_items[MAX_MEMOIRS];
static int g_item_count = 0;
static int g_item_sel = 0;
static int g_prompt_idx = 0;
static int g_tab = 0; /* 0=开始口述故事, 1=已录回忆故事 */
static volatile int g_uploading = 0;
static int g_dirty = 0;
static char g_status[160] = "选一个话题，点下方大按钮就像聊天一样讲故事，系统自动保存文字和原声";
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;

static void memoirs_load_local(void) {
    g_item_count = 0;
    FILE *f = fopen(MEMOIR_LOCAL, "r");
    if (!f) return;
    char line[380];
    while (fgets(line, sizeof(line), f) && g_item_count < MAX_MEMOIRS) {
        char *nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        char *p1 = strchr(line, '|');
        char *p2 = p1 ? strchr(p1 + 1, '|') : NULL;
        if (!p1 || !p2) continue;
        *p1 = *p2 = '\0';
        snprintf(g_items[g_item_count].ts, 24, "%s", line);
        snprintf(g_items[g_item_count].title, 48, "%s", p1 + 1);
        snprintf(g_items[g_item_count].story, 260, "%s", p2 + 1);
        g_item_count++;
    }
    fclose(f);
    if (g_item_sel >= g_item_count) g_item_sel = 0;
}

static void memoirs_save_local(void) {
    FILE *f = fopen(MEMOIR_LOCAL, "w");
    if (!f) return;
    for (int i = 0; i < g_item_count; i++) {
        fprintf(f, "%s|%s|%s\n", g_items[i].ts, g_items[i].title, g_items[i].story);
    }
    fclose(f);
}

static void url_enc_simple(const char *s, char *out, size_t cap) {
    static const char hx[] = "0123456789ABCDEF";
    size_t j = 0;
    for (size_t i = 0; s[i] && j + 4 < cap; i++) {
        unsigned char c = (unsigned char)s[i];
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
            out[j++] = (char)c;
        } else {
            out[j++] = '%';
            out[j++] = hx[(c >> 4) & 0xF];
            out[j++] = hx[c & 0xF];
        }
    }
    out[j] = '\0';
}

static void on_memoir_done(const uint8_t *pcm, size_t len, void *ud) {
    int p_idx = *(int *)ud;
    free(ud);
    if (!pcm || len < 3200) {
        pthread_mutex_lock(&g_mu);
        snprintf(g_status, sizeof(g_status), "录制时间太短了，请慢慢多讲几句");
        g_uploading = 0;
        g_dirty = 1;
        pthread_mutex_unlock(&g_mu);
        return;
    }

    char studio[128];
    elder_get_studio_url(studio, sizeof(studio));
    if (!studio[0]) {
        pthread_mutex_lock(&g_mu);
        snprintf(g_status, sizeof(g_status), "未连接电脑端 Studio，无法保存录音档案");
        g_uploading = 0;
        g_dirty = 1;
        pthread_mutex_unlock(&g_mu);
        return;
    }

    char qprompt[256];
    url_enc_simple(g_prompts[p_idx % 16], qprompt, sizeof(qprompt));
    char url[512], resp[2048];
    snprintf(url, sizeof(url), "%s/api/elder/memoir_audio?prompt=%s", studio, qprompt);
    int code = http_post_raw(url, "application/octet-stream", pcm, len, resp, sizeof(resp));

    char title[48] = "", story[260] = "";
    int ok = (code == 200 && (strstr(resp, "\"ok\":true") || strstr(resp, "\"ok\": true")));
    if (ok) {
        elder_json_str(resp, "title", title, sizeof(title));
        elder_json_str(resp, "story_text", story, sizeof(story));
        elder_record_activity("录制口述回忆");
    }

    pthread_mutex_lock(&g_mu);
    if (ok) {
        if (g_item_count == MAX_MEMOIRS) {
            memmove(&g_items[1], &g_items[0], sizeof(MemoirItem) * (MAX_MEMOIRS - 1));
        } else {
            memmove(&g_items[1], &g_items[0], sizeof(MemoirItem) * (size_t)g_item_count);
            g_item_count++;
        }
        time_t now = time(NULL);
        struct tm tmv;
        localtime_r(&now, &tmv);
        snprintf(g_items[0].ts, 24, "%04d-%02d-%02d", tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday);
        snprintf(g_items[0].title, 48, "%s", title[0] ? title : g_prompts[p_idx % 16]);
        snprintf(g_items[0].story, 260, "%s", story[0] ? story : "原声回忆已永久保存");
        memoirs_save_local();
        g_item_sel = 0;
        snprintf(g_status, sizeof(g_status), "这段回忆已经珍藏好啦！可以在「已录人生故事」里查看或回听");
    } else {
        snprintf(g_status, sizeof(g_status), "上传保存失败 (HTTP %d)", code);
    }
    g_uploading = 0;
    g_dirty = 1;
    pthread_mutex_unlock(&g_mu);

    if (ok) elder_speak_text("谢谢您讲这么珍贵的故事，已经帮您记下来存好了！");
}

void elder_memoir_init(void) {
    memoirs_load_local();
}

void elder_memoir_shutdown(void) {
    if (elder_rec_is_active()) elder_rec_stop(1);
}

void elder_memoir_reload(void) {
    memoirs_load_local();
}

void elder_memoir_tick(AppState *st) {
    int need = 0;
    pthread_mutex_lock(&g_mu);
    if (g_dirty) { g_dirty = 0; need = 1; }
    pthread_mutex_unlock(&g_mu);
    if (elder_rec_is_active()) need = 1;
    if (need) st->need_redraw = 1;
}

void elder_memoir_handle_event(AppState *st, const TouchEvent *ev) {
    if (ev->type != TOUCH_TAP) return;
    if (app_handle_topbar_tap(st, ev->x, ev->y, 1)) return;

    int w = gfx_width(), h = gfx_height();
    Rect t0 = {20, TOPBAR_H + 8, (w - 52) / 2, 48};
    Rect t1 = {20 + (w - 52) / 2 + 12, TOPBAR_H + 8, (w - 52) / 2, 48};
    if (rect_contains(t0, ev->x, ev->y)) { g_tab = 0; st->need_redraw = 1; return; }
    if (rect_contains(t1, ev->x, ev->y)) { g_tab = 1; st->need_redraw = 1; return; }

    int y0 = TOPBAR_H + 68;
    if (g_tab == 0) {
        Rect b_next = {20, y0 + 130, 220, 52};
        Rect b_read = {256, y0 + 130, 220, 52};
        Rect b_rec  = {20, h - 84, w - 40, 68};

        if (rect_contains(b_next, ev->x, ev->y)) {
            g_prompt_idx = (g_prompt_idx + 1) % 16;
            st->need_redraw = 1;
            return;
        }
        if (rect_contains(b_read, ev->x, ev->y)) {
            elder_speak_text(g_prompts[g_prompt_idx]);
            return;
        }
        if (rect_contains(b_rec, ev->x, ev->y)) {
            if (elder_rec_is_active()) {
                elder_rec_stop(0);
                pthread_mutex_lock(&g_mu);
                g_uploading = 1;
                snprintf(g_status, sizeof(g_status), "正在把您的故事整理并归档...");
                pthread_mutex_unlock(&g_mu);
            } else if (!g_uploading) {
                int *pi = (int *)malloc(sizeof(int));
                if (pi) {
                    *pi = g_prompt_idx;
                    if (elder_rec_start(15, on_memoir_done, pi) == 0) {
                        pthread_mutex_lock(&g_mu);
                        snprintf(g_status, sizeof(g_status), "正在记录您的原声故事... 讲完后点按钮保存");
                        pthread_mutex_unlock(&g_mu);
                    } else {
                        free(pi);
                    }
                }
            }
            st->need_redraw = 1;
            return;
        }
    } else {
        Rect b_prev = {20, y0, 120, 48};
        Rect b_next = {152, y0, 120, 48};
        Rect b_say  = {w - 220, y0, 200, 48};
        if (rect_contains(b_prev, ev->x, ev->y) && g_item_count > 0) {
            g_item_sel = (g_item_sel - 1 + g_item_count) % g_item_count;
            st->need_redraw = 1;
            return;
        }
        if (rect_contains(b_next, ev->x, ev->y) && g_item_count > 0) {
            g_item_sel = (g_item_sel + 1) % g_item_count;
            st->need_redraw = 1;
            return;
        }
        if (rect_contains(b_say, ev->x, ev->y) && g_item_count > 0) {
            elder_speak_text(g_items[g_item_sel].story);
            return;
        }
    }
}

void elder_memoir_render(AppState *st) {
    gfx_clear_wallpaper(st->wallpaper_theme);
    app_draw_topbar(st, "口述人生回忆录", 1);

    int w = gfx_width(), h = gfx_height();
    Rect t0 = {20, TOPBAR_H + 8, (w - 52) / 2, 48};
    Rect t1 = {20 + (w - 52) / 2 + 12, TOPBAR_H + 8, (w - 52) / 2, 48};
    ui_btn(t0, "今天聊聊往事", g_tab == 0 ? UI_BTN_PRIMARY : UI_BTN_GHOST, 0, 20);
    ui_btn(t1, "已录人生故事", g_tab == 1 ? UI_BTN_PRIMARY : UI_BTN_GHOST, 0, 20);

    int y0 = TOPBAR_H + 68;
    if (g_tab == 0) {
        Rect pcard = {20, y0, w - 40, 118};
        ui_card(pcard, 0);
        gfx_draw_text(pcard.x + 18, pcard.y + 14, "今日回忆引导话题", 17, UI->accent);
        gfx_draw_text_page((Rect){pcard.x + 18, pcard.y + 44, pcard.w - 36, 66},
                           g_prompts[g_prompt_idx], (int)strlen(g_prompts[g_prompt_idx]),
                           0, 26, 8, UI->ink);

        ui_btn((Rect){20, y0 + 130, 220, 52}, "换一个话题", UI_BTN_GHOST, 0, 20);
        ui_btn((Rect){256, y0 + 130, 220, 52}, "读出这个话题", UI_BTN_GHOST, 0, 20);

        Rect scard = {20, y0 + 194, w - 40, h - (y0 + 194) - 96};
        ui_card(scard, 0);
        pthread_mutex_lock(&g_mu);
        char sline[160];
        snprintf(sline, sizeof(sline), "%s", g_status);
        pthread_mutex_unlock(&g_mu);
        gfx_draw_text_page((Rect){scard.x + 18, scard.y + 14, scard.w - 36, scard.h - 28},
                           sline, (int)strlen(sline), 0, 20, 8, UI->ink_soft);

        Rect b_rec = {20, h - 84, w - 40, 68};
        if (elder_rec_is_active()) {
            char rb[64];
            snprintf(rb, sizeof(rb), "正在录制 (%d / 15秒)... 讲完点我保存回忆", elder_rec_elapsed_ms() / 1000 + 1);
            ui_btn(b_rec, rb, UI_BTN_DANGER, 0, 22);
        } else {
            ui_btn(b_rec, g_uploading ? "正在归档保存..." : "按我开始讲一段故事 (最多15秒)",
                   UI_BTN_PRIMARY, 0, 22);
        }
    } else {
        ui_btn((Rect){20, y0, 120, 48}, "上一篇", UI_BTN_GHOST, 0, 18);
        ui_btn((Rect){152, y0, 120, 48}, "下一篇", UI_BTN_GHOST, 0, 18);
        char cnts[32];
        snprintf(cnts, sizeof(cnts), "共 %d 篇回忆", g_item_count);
        gfx_draw_text_bold(292, y0 + 12, cnts, 20, UI->muted);
        ui_btn((Rect){w - 220, y0, 200, 48}, "大声读给我听", UI_BTN_PRIMARY, 0, 20);

        Rect card = {20, y0 + 62, w - 40, h - (y0 + 62) - 20};
        ui_card(card, 0);
        if (g_item_count == 0) {
            gfx_draw_text_centered(card, "还没有录好的回忆，切换到左侧「今天聊聊往事」讲一段吧！", 22, UI->muted);
        } else {
            MemoirItem *m = &g_items[g_item_sel];
            char hdr[96];
            snprintf(hdr, sizeof(hdr), "%s · %s", m->ts, m->title);
            gfx_draw_text_bold(card.x + 20, card.y + 18, hdr, 21, UI->accent);
            gfx_draw_text_page((Rect){card.x + 20, card.y + 56, card.w - 40, card.h - 72},
                               m->story, (int)strlen(m->story), 0, 23, 8, UI->ink);
        }
    }
}
