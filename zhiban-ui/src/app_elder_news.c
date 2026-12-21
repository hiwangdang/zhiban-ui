#include "apps.h"
#include "elder_common.h"
#include "net_http.h"
#include "sound_fx.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BRIEF_CACHE "/mnt/udisk/elder_brief_cache.txt"

typedef struct {
    const char *title;
    const char *body;
} ScamTip;

static const ScamTip g_scam_tips[5] = {
    {
        "1. 社保卡冻结 / 公检法安全账户",
        "凡是电话自称公安局、社保局说您涉案或卡被冻结，让您转账到安全账户或报验证码的，百分之百是诈骗！立刻挂电话。"
    },
    {
        "2. 神药 / 保健品包治百病",
        "高血压、糖尿病需要遵医嘱长期调理。凡是吹嘘一根治、祖传秘方、免费领鸡蛋后卖高价保健品的，千万别信也别买！"
    },
    {
        "3. 中奖 / 退费 / 快递理赔",
        "让您扫码领奖、先交手续费解冻奖金、或假冒客服双倍理赔的，全都是骗子想套取您银行卡和密码。"
    },
    {
        "4. AI 换脸 / 冒充子女借钱",
        "遇到微信语音或视频突然说出了急事让您马上打钱的，先直接拨打子女常用手机号码核实本人！"
    },
    {
        "5. 高利息养老理财 / 原始股",
        "承诺年收益超过百分之八、保本高息养老项目的，往往是专盯老年人养老钱的非法集资，本金有去无回！"
    }
};

static int g_tab = 0; /* 0=每日晨报, 1=防诈骗照妖镜 */
static int g_scam_idx = 0;

static char g_weather[128] = "正在获取今日天气与节气...";
static char g_headlines[5][140];
static int  g_hl_count = 0;
static char g_speech[640] = "";
static char g_brief_time[32] = "未刷新";
static volatile int g_fetching = 0;

/* Voice scam check result */
static char g_scam_risk[16] = "";
static char g_scam_verdict[80] = "点击下方按钮，把可疑电话或短信内容说给我听";
static char g_scam_advice[260] = "比如：有人打电话说我社保卡异常要我转账，真的假的？";
static volatile int g_checking = 0;
static int g_dirty = 0;
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;

static void load_brief_defaults(void) {
    if (g_hl_count > 0) return;
    snprintf(g_headlines[0], 140, "早起在床边静坐一分钟再起身，防头晕摔倒");
    snprintf(g_headlines[1], 140, "凡是电话索要短信验证码和转账的，一律是诈骗");
    snprintf(g_headlines[2], 140, "多喝温开水，适当出门散步晒太阳有助夜间睡眠");
    snprintf(g_headlines[3], 140, "点击右上角「刷新」可从电脑/网络拉取今日实时新闻");
    g_hl_count = 4;
    snprintf(g_speech, sizeof(g_speech),
             "早上好！今天出门注意保暖，多喝温水。记住陌生来电要转账千万别轻信！");
}

static void parse_brief_json(const char *json) {
    char w[128] = "", upd[32] = "", sp[640] = "";
    elder_json_str(json, "weather", w, sizeof(w));
    elder_json_str(json, "updated_at", upd, sizeof(upd));
    elder_json_str(json, "speech_text", sp, sizeof(sp));

    const char *arr = strstr(json, "\"headlines\"");
    char items[5][140];
    int cnt = 0;
    if (arr) {
        const char *p = strchr(arr, '[');
        const char *end = p ? strchr(p, ']') : NULL;
        while (p && end && p < end && cnt < 5) {
            const char *q1 = strchr(p, '"');
            if (!q1 || q1 >= end) break;
            if (q1 > p && q1[-1] == '\\') { p = q1 + 1; continue; }
            q1++;
            const char *q2 = q1;
            while (*q2 && q2 < end) {
                if (*q2 == '"' && q2[-1] != '\\') break;
                q2++;
            }
            if (q2 <= q1 || q2 >= end) break;
            size_t len = (size_t)(q2 - q1);
            if (len >= 139) len = 139;
            memcpy(items[cnt], q1, len);
            items[cnt][len] = '\0';
            cnt++;
            p = q2 + 1;
        }
    }

    pthread_mutex_lock(&g_mu);
    if (w[0]) snprintf(g_weather, sizeof(g_weather), "%s", w);
    if (upd[0]) snprintf(g_brief_time, sizeof(g_brief_time), "更新 %s", upd);
    if (sp[0]) snprintf(g_speech, sizeof(g_speech), "%s", sp);
    if (cnt > 0) {
        for (int i = 0; i < cnt; i++) {
            snprintf(g_headlines[i], 140, "%s", items[i]);
        }
        g_hl_count = cnt;
    }
    g_dirty = 1;
    pthread_mutex_unlock(&g_mu);

    FILE *f = fopen(BRIEF_CACHE, "w");
    if (f) {
        fprintf(f, "%s\n", json);
        fclose(f);
    }
}

static void *brief_worker(void *arg) {
    int force = *(int *)arg;
    free(arg);

    char studio[128];
    elder_get_studio_url(studio, sizeof(studio));
    if (studio[0]) {
        char url[256];
        char *buf = (char *)malloc(8192);
        if (buf) {
            snprintf(url, sizeof(url), "%s/api/elder/morning_brief%s",
                     studio, force ? "?force=1" : "");
            if (http_get(url, buf, 8192) == 200) {
                parse_brief_json(buf);
            }
            free(buf);
        }
    }
    pthread_mutex_lock(&g_mu);
    g_fetching = 0;
    g_dirty = 1;
    pthread_mutex_unlock(&g_mu);
    return NULL;
}

static void start_brief_fetch(int force) {
    pthread_mutex_lock(&g_mu);
    if (g_fetching) {
        pthread_mutex_unlock(&g_mu);
        return;
    }
    g_fetching = 1;
    pthread_mutex_unlock(&g_mu);

    int *fp = (int *)malloc(sizeof(int));
    if (!fp) { g_fetching = 0; return; }
    *fp = force;
    pthread_t th;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&th, &attr, brief_worker, fp) != 0) {
        free(fp);
        g_fetching = 0;
    }
    pthread_attr_destroy(&attr);
}

static void on_scam_voice_done(const uint8_t *pcm, size_t len, void *ud) {
    (void)ud;
    if (!pcm || len < 3200) {
        pthread_mutex_lock(&g_mu);
        snprintf(g_scam_verdict, sizeof(g_scam_verdict), "声音太短没听清");
        snprintf(g_scam_advice, sizeof(g_scam_advice), "请再按一次按钮，把可疑的情况完整说给我听");
        g_checking = 0;
        g_dirty = 1;
        pthread_mutex_unlock(&g_mu);
        return;
    }

    char studio[128];
    elder_get_studio_url(studio, sizeof(studio));
    if (!studio[0]) {
        pthread_mutex_lock(&g_mu);
        snprintf(g_scam_verdict, sizeof(g_scam_verdict), "未连接电脑 Studio");
        snprintf(g_scam_advice, sizeof(g_scam_advice), "遇到陌生人索要钱财、验证码或推销神药，记住不听不信不转账！");
        g_checking = 0;
        g_dirty = 1;
        pthread_mutex_unlock(&g_mu);
        return;
    }

    char url[192], resp[2048];
    snprintf(url, sizeof(url), "%s/api/elder/scam_check_audio", studio);
    int code = http_post_raw(url, "application/octet-stream", pcm, len, resp, sizeof(resp));
    char tts_url[256] = "", risk[16] = "warn", verd[80] = "", adv[260] = "";
    if (code == 200 && (strstr(resp, "\"ok\":true") || strstr(resp, "\"ok\": true"))) {
        elder_json_str(resp, "risk", risk, sizeof(risk));
        elder_json_str(resp, "verdict", verd, sizeof(verd));
        elder_json_str(resp, "advice", adv, sizeof(adv));
        elder_json_str(resp, "tts_url", tts_url, sizeof(tts_url));
    } else {
        elder_json_str(resp, "error", adv, sizeof(adv));
        snprintf(verd, sizeof(verd), "识别出错 (HTTP %d)", code);
    }

    pthread_mutex_lock(&g_mu);
    snprintf(g_scam_risk, sizeof(g_scam_risk), "%s", risk);
    snprintf(g_scam_verdict, sizeof(g_scam_verdict), "%s", verd[0] ? verd : "分析完成");
    snprintf(g_scam_advice, sizeof(g_scam_advice), "%s", adv[0] ? adv : "请务必与家人核实。");
    g_checking = 0;
    g_dirty = 1;
    pthread_mutex_unlock(&g_mu);

    if (tts_url[0]) {
        sound_fx_play_mp3_url(tts_url, "/mnt/udisk/tts_cache/scam_reply.mp3");
    }
}

void elder_news_init(void) {
    load_brief_defaults();
    FILE *f = fopen(BRIEF_CACHE, "r");
    if (f) {
        char buf[8192];
        size_t n = fread(buf, 1, sizeof(buf) - 1, f);
        fclose(f);
        buf[n] = '\0';
        if (n > 20) parse_brief_json(buf);
    }
}

void elder_news_shutdown(void) {
    if (elder_rec_is_active()) elder_rec_stop(1);
}

void elder_news_reload(void) {
    start_brief_fetch(0);
}

void elder_news_tick(AppState *st) {
    int need = 0;
    pthread_mutex_lock(&g_mu);
    if (g_dirty) { g_dirty = 0; need = 1; }
    pthread_mutex_unlock(&g_mu);
    if (elder_rec_is_active()) need = 1;
    if (need) st->need_redraw = 1;
}

void elder_news_handle_event(AppState *st, const TouchEvent *ev) {
    if (ev->type != TOUCH_TAP) return;
    if (app_handle_topbar_tap(st, ev->x, ev->y, 1)) return;

    int w = gfx_width(), h = gfx_height();
    Rect t0 = {20, TOPBAR_H + 8, (w - 52) / 2, 48};
    Rect t1 = {20 + (w - 52) / 2 + 12, TOPBAR_H + 8, (w - 52) / 2, 48};
    if (rect_contains(t0, ev->x, ev->y)) { g_tab = 0; st->need_redraw = 1; return; }
    if (rect_contains(t1, ev->x, ev->y)) { g_tab = 1; st->need_redraw = 1; return; }

    if (g_tab == 0) {
        Rect b_say = {20, h - 76, 360, 58};
        Rect b_ref = {396, h - 76, w - 416, 58};
        if (rect_contains(b_say, ev->x, ev->y)) {
            pthread_mutex_lock(&g_mu);
            char sp[640];
            snprintf(sp, sizeof(sp), "%s", g_speech);
            pthread_mutex_unlock(&g_mu);
            elder_speak_text(sp);
            elder_record_activity("收听每日晨报");
            return;
        }
        if (rect_contains(b_ref, ev->x, ev->y)) {
            start_brief_fetch(1);
            st->need_redraw = 1;
            return;
        }
    } else {
        int y0 = TOPBAR_H + 68;
        Rect b_prev = {20, y0, 120, 48};
        Rect b_next = {152, y0, 120, 48};
        Rect b_read = {w - 220, y0, 200, 48};
        Rect b_chk  = {20, h - 78, w - 40, 62};
        if (rect_contains(b_prev, ev->x, ev->y)) {
            g_scam_idx = (g_scam_idx + 4) % 5;
            st->need_redraw = 1;
            return;
        }
        if (rect_contains(b_next, ev->x, ev->y)) {
            g_scam_idx = (g_scam_idx + 1) % 5;
            st->need_redraw = 1;
            return;
        }
        if (rect_contains(b_read, ev->x, ev->y)) {
            elder_speak_text(g_scam_tips[g_scam_idx].body);
            return;
        }
        if (rect_contains(b_chk, ev->x, ev->y)) {
            if (elder_rec_is_active()) {
                elder_rec_stop(0);
                pthread_mutex_lock(&g_mu);
                g_checking = 1;
                snprintf(g_scam_verdict, sizeof(g_scam_verdict), "正在帮您分析真假...");
                pthread_mutex_unlock(&g_mu);
            } else if (!g_checking) {
                if (elder_rec_start(10, on_scam_voice_done, NULL) == 0) {
                    pthread_mutex_lock(&g_mu);
                    snprintf(g_scam_verdict, sizeof(g_scam_verdict), "请说话，告诉我对方怎么说的...");
                    pthread_mutex_unlock(&g_mu);
                }
            }
            st->need_redraw = 1;
            return;
        }
    }
}

void elder_news_render(AppState *st) {
    gfx_clear_wallpaper(st->wallpaper_theme);
    app_draw_topbar(st, "每日晨报与防诈照妖镜", 1);

    int w = gfx_width(), h = gfx_height();
    Rect t0 = {20, TOPBAR_H + 8, (w - 52) / 2, 48};
    Rect t1 = {20 + (w - 52) / 2 + 12, TOPBAR_H + 8, (w - 52) / 2, 48};
    ui_btn(t0, "每日民生晨报", g_tab == 0 ? UI_BTN_PRIMARY : UI_BTN_GHOST, 0, 20);
    ui_btn(t1, "防诈骗 / 谣言照妖镜", g_tab == 1 ? UI_BTN_DANGER : UI_BTN_GHOST, 0, 20);

    int y0 = TOPBAR_H + 68;
    if (g_tab == 0) {
        pthread_mutex_lock(&g_mu);
        char wtxt[128], btime[32], hl[5][140];
        int cnt = g_hl_count;
        snprintf(wtxt, sizeof(wtxt), "%s", g_weather);
        snprintf(btime, sizeof(btime), "%s", g_brief_time);
        for (int i = 0; i < cnt && i < 5; i++) snprintf(hl[i], 140, "%s", g_headlines[i]);
        pthread_mutex_unlock(&g_mu);

        Rect wbox = {20, y0, w - 40, 56};
        ui_card(wbox, 0);
        gfx_draw_text_bold(wbox.x + 16, wbox.y + 16, wtxt, 20, UI->accent);
        gfx_draw_text(w - 150, wbox.y + 18, btime, 16, UI->muted);

        Rect nbox = {20, y0 + 66, w - 40, h - (y0 + 66) - 90};
        ui_card(nbox, 0);
        int show = cnt > 4 ? 4 : cnt;
        for (int i = 0; i < show; i++) {
            char row[160];
            snprintf(row, sizeof(row), "%d. %s", i + 1, hl[i]);
            gfx_draw_text(nbox.x + 18, nbox.y + 16 + i * 54, row, 21, UI->ink);
            if (i + 1 < show) ui_hairline(nbox.x + 18, nbox.y + 56 + i * 54, nbox.w - 36);
        }

        ui_btn((Rect){20, h - 76, 360, 58}, "一键语音播报今日晨报", UI_BTN_PRIMARY, 0, 22);
        ui_btn((Rect){396, h - 76, w - 416, 58}, g_fetching ? "获取中..." : "刷新最新新闻", UI_BTN_GHOST, 0, 20);
    } else {
        ui_btn((Rect){20, y0, 120, 48}, "上一条", UI_BTN_GHOST, 0, 18);
        ui_btn((Rect){152, y0, 120, 48}, "下一条", UI_BTN_GHOST, 0, 18);
        gfx_draw_text_bold(292, y0 + 12, g_scam_tips[g_scam_idx].title, 19, UI->ink);
        ui_btn((Rect){w - 220, y0, 200, 48}, "语音读防骗提醒", UI_BTN_GHOST, 0, 18);

        /* Voice scam result / tip card */
        Rect tip_c = {20, y0 + 58, w - 40, 118};
        ui_card(tip_c, 0);
        gfx_draw_text_page((Rect){tip_c.x + 16, tip_c.y + 14, tip_c.w - 32, tip_c.h - 28},
                           g_scam_tips[g_scam_idx].body,
                           (int)strlen(g_scam_tips[g_scam_idx].body), 0, 20, 7, UI->ink);

        Rect res_c = {20, y0 + 186, w - 40, h - (y0 + 186) - 90};
        ui_card(res_c, 0);
        pthread_mutex_lock(&g_mu);
        char risk[16], verd[80], adv[260];
        snprintf(risk, sizeof(risk), "%s", g_scam_risk);
        snprintf(verd, sizeof(verd), "%s", g_scam_verdict);
        snprintf(adv, sizeof(adv), "%s", g_scam_advice);
        pthread_mutex_unlock(&g_mu);

        uint16_t vc = (strcmp(risk, "high") == 0) ? UI->danger :
                      ((strcmp(risk, "safe") == 0) ? UI->ok : UI->accent);
        gfx_stroke_round_rect(res_c.x, res_c.y, res_c.w, res_c.h, UI_R_CARD, 2, vc);
        gfx_draw_text_bold(res_c.x + 16, res_c.y + 12, verd, 22, vc);
        gfx_draw_text_page((Rect){res_c.x + 16, res_c.y + 44, res_c.w - 32, res_c.h - 52},
                           adv, (int)strlen(adv), 0, 18, 6, UI->ink);

        Rect b_chk = {20, h - 78, w - 40, 62};
        if (elder_rec_is_active()) {
            char rb[64];
            snprintf(rb, sizeof(rb), "正在听您描述 (%d秒)... 说完点我辨真假", elder_rec_elapsed_ms() / 1000 + 1);
            ui_btn(b_chk, rb, UI_BTN_DANGER, 0, 22);
        } else {
            ui_btn(b_chk, g_checking ? "正在智能核查中..." : "按我语音问真假（陌生电话 / 保健品 / 链接）",
                   UI_BTN_PRIMARY, 0, 21);
        }
    }
}
