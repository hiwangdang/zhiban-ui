#include "apps.h"
#include "elder_common.h"
#include "net_http.h"
#include "sound_fx.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define MED_PATH    "/mnt/udisk/elder_meds.txt"
#define MED_MISSED_PATH "/mnt/udisk/elder_med_missed.txt"
#define HEALTH_PATH "/mnt/udisk/elder_health.txt"
#define MAX_MEDS    12
#define MAX_HEALTH  40

typedef struct {
    int id;
    char time_str[8]; /* HH:MM */
    char name[36];
    char dosage[36];
    int enabled;
    char last_taken[16]; /* YYYY-MM-DD */
    char last_ring_day[16];   /* 内存态：今天是否已经按点提醒过 */
    uint64_t next_remind_ms;  /* 内存态：小睡/30 分钟后再提醒 */
    int retry_count;          /* 内存态：今天已经自动追喊了几次 */
} MedItem;

typedef struct {
    char ts[24];
    int sys;
    int dia;
    int pulse;
    float sugar;
    char status[20];
    char note[64];
} HealthEntry;

static MedItem g_meds[MAX_MEDS];
static int g_med_count = 0;

static HealthEntry g_health[MAX_HEALTH];
static int g_health_count = 0;

static int g_tab = 0; /* 0=吃药提醒, 1=血压血糖日记 */
static int g_ring_idx = -1;
static uint64_t g_ring_start_ms = 0;
static uint64_t g_ring_beep_ms = 0;
static char g_med_day[16] = "";
static int g_missed_today = 0;
static uint64_t g_bg_check_ms = 0;
static int g_ring_redraws = 0;

/* 手动记录时选的测量时机：0=餐前，1=餐后 */
static int g_in_meal_after = 0;

/* Manual BP / Sugar steppers */
static int g_in_sys = 125;
static int g_in_dia = 80;
static int g_in_pul = 74;
static int g_in_sug10 = 58; /* 5.8 mmol/L */

static char g_med_tip[128] = "到点会自动语音播报并全屏提醒；也可点击「已吃药」提前打卡";
static char g_health_reply[160] = "点击「语音报血压」说：今天高压130低压80；或直接按加减号记录";
static volatile int g_uploading = 0;
static int g_dirty = 0;
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;

static void today_ymd(char *out, size_t cap) {
    time_t now = time(NULL);
    struct tm tmv;
    localtime_r(&now, &tmv);
    snprintf(out, cap, "%04d-%02d-%02d", tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday);
}

/* 漏服流水：每行 “YYYY-MM-DD HH:MM|药名”，只追加，文件很小 */
static void missed_count_load(const char *today) {
    g_missed_today = 0;
    FILE *f = fopen(MED_MISSED_PATH, "r");
    if (!f) return;
    char line[160];
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, today, 10) == 0) g_missed_today++;
    }
    fclose(f);
}

static void missed_record(int idx) {
    if (idx < 0 || idx >= g_med_count) return;
    time_t now = time(NULL);
    struct tm tmv;
    localtime_r(&now, &tmv);
    FILE *f = fopen(MED_MISSED_PATH, "a");
    if (f) {
        fprintf(f, "%04d-%02d-%02d %02d:%02d|%s\n",
                tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday,
                tmv.tm_hour, tmv.tm_min, g_meds[idx].name);
        fclose(f);
    }
    g_missed_today++;
}

/* 跨天时清掉内存态的重试计数，并重新统计今天的漏服 */
static void med_check_new_day(const char *today) {
    if (strcmp(g_med_day, today) == 0) return;
    snprintf(g_med_day, sizeof(g_med_day), "%s", today);
    for (int i = 0; i < g_med_count; i++) {
        g_meds[i].next_remind_ms = 0;
        g_meds[i].retry_count = 0;
    }
    missed_count_load(today);
}

static void meds_save_local(void) {
    FILE *f = fopen(MED_PATH, "w");
    if (!f) return;
    for (int i = 0; i < g_med_count; i++) {
        fprintf(f, "%d|%s|%s|%s|%d|%s\n",
                g_meds[i].id, g_meds[i].time_str, g_meds[i].name,
                g_meds[i].dosage, g_meds[i].enabled ? 1 : 0, g_meds[i].last_taken);
    }
    fclose(f);
}

static void meds_load_local(void) {
    g_med_count = 0;
    FILE *f = fopen(MED_PATH, "r");
    if (f) {
        char line[256];
        while (fgets(line, sizeof(line), f) && g_med_count < MAX_MEDS) {
            char *nl = strpbrk(line, "\r\n");
            if (nl) *nl = '\0';
            if (!line[0] || line[0] == '#') continue;
            MedItem m;
            memset(&m, 0, sizeof(m));
            char *p = line;
            char *f1 = strchr(p, '|');
            char *f2 = f1 ? strchr(f1 + 1, '|') : NULL;
            char *f3 = f2 ? strchr(f2 + 1, '|') : NULL;
            char *f4 = f3 ? strchr(f3 + 1, '|') : NULL;
            char *f5 = f4 ? strchr(f4 + 1, '|') : NULL;
            if (!f1 || !f2 || !f3 || !f4) continue;
            *f1 = *f2 = *f3 = *f4 = '\0';
            if (f5) *f5 = '\0';
            m.id = atoi(p);
            snprintf(m.time_str, sizeof(m.time_str), "%s", f1 + 1);
            snprintf(m.name, sizeof(m.name), "%s", f2 + 1);
            snprintf(m.dosage, sizeof(m.dosage), "%s", f3 + 1);
            m.enabled = atoi(f4 + 1) ? 1 : 0;
            if (f5) snprintf(m.last_taken, sizeof(m.last_taken), "%s", f5 + 1);
            g_meds[g_med_count++] = m;
        }
        fclose(f);
    }
    if (g_med_count == 0) {
        g_meds[0] = (MedItem){1, "08:00", "降压药", "1片(早饭后)", 1, "", "", 0, 0};
        g_meds[1] = (MedItem){2, "12:30", "钙片", "1粒(午饭后)", 1, "", "", 0, 0};
        g_meds[2] = (MedItem){3, "20:00", "维生素", "1粒(晚饭后)", 1, "", "", 0, 0};
        g_med_count = 3;
        meds_save_local();
    }
}

static void health_save_local(void) {
    FILE *f = fopen(HEALTH_PATH, "w");
    if (!f) return;
    for (int i = 0; i < g_health_count; i++) {
        fprintf(f, "%s|%d|%d|%d|%.1f|%s|%s\n",
                g_health[i].ts, g_health[i].sys, g_health[i].dia, g_health[i].pulse,
                g_health[i].sugar, g_health[i].status, g_health[i].note);
    }
    fclose(f);
}

static void health_load_local(void) {
    g_health_count = 0;
    FILE *f = fopen(HEALTH_PATH, "r");
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof(line), f) && g_health_count < MAX_HEALTH) {
        char *nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        HealthEntry e;
        memset(&e, 0, sizeof(e));
        char *p1 = strchr(line, '|');
        char *p2 = p1 ? strchr(p1 + 1, '|') : NULL;
        char *p3 = p2 ? strchr(p2 + 1, '|') : NULL;
        char *p4 = p3 ? strchr(p3 + 1, '|') : NULL;
        char *p5 = p4 ? strchr(p4 + 1, '|') : NULL;
        char *p6 = p5 ? strchr(p5 + 1, '|') : NULL;
        if (!p1 || !p2 || !p3 || !p4 || !p5) continue;
        *p1 = *p2 = *p3 = *p4 = *p5 = '\0';
        if (p6) *p6 = '\0';
        snprintf(e.ts, sizeof(e.ts), "%s", line);
        e.sys = atoi(p1 + 1);
        e.dia = atoi(p2 + 1);
        e.pulse = atoi(p3 + 1);
        e.sugar = (float)atof(p4 + 1);
        snprintf(e.status, sizeof(e.status), "%s", p5 + 1);
        if (p6) snprintf(e.note, sizeof(e.note), "%s", p6 + 1);
        g_health[g_health_count++] = e;
    }
    fclose(f);
}

static void health_prepend_local(int sys, int dia, int pulse, float sugar, const char *status, const char *note) {
    if (g_health_count == MAX_HEALTH) {
        memmove(&g_health[1], &g_health[0], sizeof(HealthEntry) * (MAX_HEALTH - 1));
    } else {
        memmove(&g_health[1], &g_health[0], sizeof(HealthEntry) * (size_t)g_health_count);
        g_health_count++;
    }
    time_t now = time(NULL);
    struct tm tmv;
    localtime_r(&now, &tmv);
    snprintf(g_health[0].ts, sizeof(g_health[0].ts), "%02d-%02d %02d:%02d",
             tmv.tm_mon + 1, tmv.tm_mday, tmv.tm_hour, tmv.tm_min);
    g_health[0].sys = sys;
    g_health[0].dia = dia;
    g_health[0].pulse = pulse;
    g_health[0].sugar = sugar;
    snprintf(g_health[0].status, sizeof(g_health[0].status), "%s", status ? status : "正常");
    snprintf(g_health[0].note, sizeof(g_health[0].note), "%s", note ? note : "");
    health_save_local();
}

static void *med_checkin_thread(void *arg) {
    char *body = (char *)arg;
    char studio[128];
    elder_get_studio_url(studio, sizeof(studio));
    if (studio[0] && body) {
        char url[192], resp[256];
        snprintf(url, sizeof(url), "%s/api/elder/med_taken", studio);
        http_post(url, NULL, body, resp, sizeof(resp));
    }
    free(body);
    return NULL;
}

static void mark_med_taken_idx(int idx) {
    if (idx < 0 || idx >= g_med_count) return;
    char today[16];
    today_ymd(today, sizeof(today));
    snprintf(g_meds[idx].last_taken, sizeof(g_meds[idx].last_taken), "%s", today);
    g_meds[idx].next_remind_ms = 0;
    g_meds[idx].retry_count = 0;
    meds_save_local();
    elder_record_activity("med_taken");

    snprintf(g_med_tip, sizeof(g_med_tip), "已打卡：%s，今天别忘了多喝温水", g_meds[idx].name);
    char body[160];
    snprintf(body, sizeof(body), "{\"id\":%d,\"name\":\"%s\"}", g_meds[idx].id, g_meds[idx].name);
    char *dup = strdup(body);
    if (dup) {
        pthread_t th;
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
        if (pthread_create(&th, &attr, med_checkin_thread, dup) != 0) free(dup);
        pthread_attr_destroy(&attr);
    }
}

static void *health_post_manual_thread(void *arg) {
    char *body = (char *)arg;
    char studio[128];
    elder_get_studio_url(studio, sizeof(studio));
    if (studio[0] && body) {
        char url[192], resp[256];
        snprintf(url, sizeof(url), "%s/api/elder/health", studio);
        http_post(url, NULL, body, resp, sizeof(resp));
    }
    free(body);
    return NULL;
}

static void on_health_voice_done(const uint8_t *pcm, size_t len, void *ud) {
    (void)ud;
    if (!pcm || len < 3200) {
        pthread_mutex_lock(&g_mu);
        snprintf(g_health_reply, sizeof(g_health_reply), "说话时间太短了，请再点一次大声说");
        g_uploading = 0;
        g_dirty = 1;
        pthread_mutex_unlock(&g_mu);
        return;
    }

    char studio[128];
    elder_get_studio_url(studio, sizeof(studio));
    if (!studio[0]) {
        pthread_mutex_lock(&g_mu);
        snprintf(g_health_reply, sizeof(g_health_reply), "未找到电脑端 Studio，请直接用右侧加减号记录");
        g_uploading = 0;
        g_dirty = 1;
        pthread_mutex_unlock(&g_mu);
        return;
    }

    char url[192], resp[2048];
    snprintf(url, sizeof(url), "%s/api/elder/health_audio", studio);
    int code = http_post_raw(url, "application/octet-stream", pcm, len, resp, sizeof(resp));

    char tts_url[256] = "";
    char reply[160] = "";
    char status[20] = "正常";
    char orig[80] = "";
    int sys = 0, dia = 0, pul = 0;
    float sug = 0.0f;

    if (code == 200) {
        if (strstr(resp, "\"ok\":true") || strstr(resp, "\"ok\": true")) {
            sys = elder_json_int(resp, "sys", 0);
            dia = elder_json_int(resp, "dia", 0);
            pul = elder_json_int(resp, "pulse", 0);
            sug = elder_json_float(resp, "sugar", 0.0f);
            elder_json_str(resp, "status", status, sizeof(status));
            elder_json_str(resp, "reply", reply, sizeof(reply));
            elder_json_str(resp, "orig", orig, sizeof(orig));
            elder_json_str(resp, "tts_url", tts_url, sizeof(tts_url));
        } else {
            elder_json_str(resp, "error", reply, sizeof(reply));
        }
    } else {
        snprintf(reply, sizeof(reply), "连接电脑后台失败 (HTTP %d)，请用右侧按钮直接保存", code);
    }

    pthread_mutex_lock(&g_mu);
    if (sys > 0 || dia > 0 || sug > 0.0f || pul > 0) {
        health_prepend_local(sys, dia, pul, sug, status, orig);
        elder_record_activity("语音记录健康指标");
    }
    snprintf(g_health_reply, sizeof(g_health_reply), "%s", reply[0] ? reply : "记录完成");
    g_uploading = 0;
    g_dirty = 1;
    pthread_mutex_unlock(&g_mu);

    if (tts_url[0]) {
        sound_fx_play_mp3_url(tts_url, "/mnt/udisk/tts_cache/health_reply.mp3");
    }
}

void elder_med_init(void) {
    meds_load_local();
    health_load_local();
}

void elder_med_shutdown(void) {
    if (elder_rec_is_active()) elder_rec_stop(1);
}

void elder_med_reload(void) {
    meds_load_local();
    health_load_local();
}

static int med_is_due_now(int i, const char *today, int now_min) {
    if (i < 0 || i >= g_med_count) return 0;
    if (!g_meds[i].enabled || strcmp(g_meds[i].last_taken, today) == 0) return 0;
    int mh = 0, mm = 0;
    if (sscanf(g_meds[i].time_str, "%d:%d", &mh, &mm) != 2) return 0;
    return mh * 60 + mm <= now_min;
}

int elder_med_pending_count(void) {
    char today[16];
    today_ymd(today, sizeof(today));
    time_t now = time(NULL);
    struct tm tmv;
    localtime_r(&now, &tmv);
    int now_min = tmv.tm_hour * 60 + tmv.tm_min;
    int pending = 0;
    for (int i = 0; i < g_med_count; i++) {
        if (med_is_due_now(i, today, now_min)) pending++;
    }
    return pending;
}

static void start_med_ring(AppState *st, int idx, int retry) {
    if (idx < 0 || idx >= g_med_count) return;
    char today[16];
    today_ymd(today, sizeof(today));
    snprintf(g_meds[idx].last_ring_day, sizeof(g_meds[idx].last_ring_day), "%s", today);
    g_meds[idx].next_remind_ms = 0;
    g_ring_idx = idx;
    g_ring_start_ms = st->now_ms;
    g_ring_beep_ms = st->now_ms + 4000ULL;
    g_ring_redraws = 3;
    fm_pause_if_playing();
    zen_pause_if_playing();
    char say[192];
    if (retry) {
        snprintf(say, sizeof(say),
                 "您还没确认吃药，我再提醒一次。请服用%s，%s。吃完请点屏幕上的我已吃药。",
                 g_meds[idx].name, g_meds[idx].dosage);
    } else {
        snprintf(say, sizeof(say), "到点吃药啦！请服用%s，%s。吃完记得点屏幕确认。",
                 g_meds[idx].name, g_meds[idx].dosage);
    }
    elder_speak_text(say);
    st->need_redraw = 1;
}

void elder_med_bg_tick(AppState *st) {
    if (g_ring_redraws > 0) {
        g_ring_redraws--;
        st->need_redraw = 1;
    }
    if (st->now_ms - g_bg_check_ms < 500) return;
    g_bg_check_ms = st->now_ms;

    time_t now = time(NULL);
    struct tm tmv;
    localtime_r(&now, &tmv);
    char today[16];
    snprintf(today, sizeof(today), "%04d-%02d-%02d",
             tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday);
    med_check_new_day(today);

    if (g_ring_idx >= 0) {
        if (g_ring_idx >= g_med_count) { g_ring_idx = -1; return; }
        if (st->now_ms - g_ring_start_ms >= 90000ULL) {
            int idx = g_ring_idx;
            g_ring_idx = -1;
            st->need_redraw = 1;
            if (!g_meds[idx].enabled || strcmp(g_meds[idx].last_taken, today) == 0) return;
            if (g_meds[idx].retry_count == 0) {
                missed_record(idx);
                snprintf(g_med_tip, sizeof(g_med_tip),
                         "%s这次没有确认，已记下漏服，30分钟后再提醒您", g_meds[idx].name);
            }
            if (g_meds[idx].retry_count < 2) {
                g_meds[idx].retry_count++;
                g_meds[idx].next_remind_ms = st->now_ms + 30ULL * 60ULL * 1000ULL;
            } else {
                snprintf(g_med_tip, sizeof(g_med_tip),
                         "%s已追喊2次仍未确认，记得问问老人的情况", g_meds[idx].name);
            }
            return;
        }
        if (st->now_ms >= g_ring_beep_ms) {
            sound_fx_play(SFX_ALARM);
            g_ring_beep_ms = st->now_ms + 3000ULL;
            st->need_redraw = 1;
        }
        return;
    }

    /* 小睡 10 分钟或漏服后 30 分钟的追喊到点 */
    for (int i = 0; i < g_med_count; i++) {
        if (!g_meds[i].enabled || strcmp(g_meds[i].last_taken, today) == 0) continue;
        if (g_meds[i].next_remind_ms > 0 && st->now_ms >= g_meds[i].next_remind_ms) {
            start_med_ring(st, i, g_meds[i].retry_count > 0);
            return;
        }
    }

    /* 到了计划时间：每天每顿只按计划响一次 */
    for (int i = 0; i < g_med_count; i++) {
        if (!g_meds[i].enabled) continue;
        if (strcmp(g_meds[i].last_taken, today) == 0) continue;
        if (strcmp(g_meds[i].last_ring_day, today) == 0) continue;
        int mh = 0, mm = 0;
        if (sscanf(g_meds[i].time_str, "%d:%d", &mh, &mm) == 2 &&
            mh == tmv.tm_hour && mm == tmv.tm_min) {
            start_med_ring(st, i, 0);
            return;
        }
    }
}

int elder_med_is_ringing(void) {
    return g_ring_idx >= 0;
}

static void get_med_overlay_rects(Rect *card, Rect *b_taken, Rect *b_later) {
    int w = gfx_width(), h = gfx_height();
    *card = (Rect){56, 56, w - 112, h - 112};
    int bw = (card->w - 60) / 2;
    *b_taken = (Rect){card->x + 20, card->y + card->h - 92, bw, 72};
    *b_later = (Rect){b_taken->x + bw + 20, b_taken->y, bw, 72};
}

int elder_med_handle_overlay(AppState *st, int x, int y) {
    if (g_ring_idx < 0) return 0;
    Rect card, b_taken, b_later;
    get_med_overlay_rects(&card, &b_taken, &b_later);
    if (x < 0 || rect_contains(b_taken, x, y)) {
        mark_med_taken_idx(g_ring_idx);
        g_ring_idx = -1;
        elder_speak_text("好的，已经帮您记下今天吃过药啦！");
        st->need_redraw = 1;
        return 1;
    }
    if (rect_contains(b_later, x, y)) {
        g_meds[g_ring_idx].next_remind_ms = st->now_ms + 10ULL * 60ULL * 1000ULL;
        g_ring_idx = -1;
        st->need_redraw = 1;
        return 1;
    }
    return 1;
}

void elder_med_render_overlay(AppState *st) {
    (void)st;
    if (g_ring_idx < 0 || g_ring_idx >= g_med_count) return;
    Rect card, b_taken, b_later;
    get_med_overlay_rects(&card, &b_taken, &b_later);

    gfx_fill_round_rect(card.x - 6, card.y - 6, card.w + 12, card.h + 12, 24, UI->ink);
    gfx_fill_round_rect(card.x, card.y, card.w, card.h, 20, UI->surface);
    gfx_stroke_round_rect(card.x, card.y, card.w, card.h, 20, 4, UI->warn);

    gfx_fill_round_rect(card.x + 16, card.y + 16, card.w - 32, 58, 12, UI->warn);
    gfx_draw_text_centered((Rect){card.x + 16, card.y + 16, card.w - 32, 58},
                           "到点吃药提醒", 30, UI->on_accent);

    char msg[128];
    snprintf(msg, sizeof(msg), "%s · %s", g_meds[g_ring_idx].time_str, g_meds[g_ring_idx].name);
    gfx_draw_text_centered((Rect){card.x + 20, card.y + 98, card.w - 40, 48}, msg, 36, UI->ink);
    gfx_draw_text_centered((Rect){card.x + 20, card.y + 158, card.w - 40, 38},
                           g_meds[g_ring_idx].dosage, 26, UI->accent);

    ui_btn(b_taken, "我已吃药 ✓", UI_BTN_PRIMARY, 0, 24);
    ui_btn(b_later, "10分钟后再喊我", UI_BTN_GHOST, 0, 22);
}

void elder_med_tick(AppState *st) {
    int need = 0;
    pthread_mutex_lock(&g_mu);
    if (g_dirty) { g_dirty = 0; need = 1; }
    pthread_mutex_unlock(&g_mu);
    if (elder_rec_is_active()) need = 1;
    if (need) st->need_redraw = 1;
}

static void get_tab_rects(Rect *t0, Rect *t1, Rect *t2) {
    int w = gfx_width();
    int tw = (w - 52) / 3;
    *t0 = (Rect){20, TOPBAR_H + 8, tw, 48};
    *t1 = (Rect){20 + tw + 6, TOPBAR_H + 8, tw, 48};
    *t2 = (Rect){20 + 2 * (tw + 6), TOPBAR_H + 8, tw, 48};
}

/* 根据这次手动记录的数值给一句简短、能立刻照做的提醒；正常时返回空串 */
static void health_advice(int sys, int dia, int pul, float sug, char *out, size_t cap) {
    out[0] = '\0';
    if (sys >= 160 || dia >= 100 || sug >= 11.1f) {
        snprintf(out, cap, "数值明显偏高。请先坐下休息，过五分钟再测一次；如果还是高，或者头晕胸闷，请马上联系家人。");
    } else if (sys >= 140 || dia >= 90 || sug >= 7.8f) {
        snprintf(out, cap, "数值偏高。请安静休息五分钟后再测一次，最近吃得清淡一点。");
    } else if (sug > 0.5f && sug < 3.9f) {
        snprintf(out, cap, "血糖偏低。请马上吃点糖块或饼干，过十五分钟再测一次。");
    } else if (pul > 100) {
        snprintf(out, cap, "心跳偏快。请安静休息五分钟后再测一次。");
    } else if (pul > 0 && pul < 50) {
        snprintf(out, cap, "心跳偏慢。如果觉得头晕乏力，请马上联系家人。");
    }
}

static void health_manual_save(AppState *st) {
    float sug = (float)g_in_sug10 / 10.0f;
    const char *st_s = (g_in_sys >= 160 || g_in_dia >= 100 || sug >= 11.1f) ? "偏高预警" :
                       ((g_in_sys >= 140 || g_in_dia >= 90 || sug >= 7.8f) ? "注意观察" : "正常");
    if (strcmp(st_s, "正常") == 0 &&
        (g_in_pul > 100 || (g_in_pul > 0 && g_in_pul < 50) || (sug > 0.5f && sug < 3.9f))) {
        st_s = "注意观察";
    }

    char note[64];
    snprintf(note, sizeof(note), "本机记录·%s", g_in_meal_after ? "餐后" : "餐前");
    health_prepend_local(g_in_sys, g_in_dia, g_in_pul, sug, st_s, note);
    elder_record_activity("手动记录血压血糖");

    char body[200];
    snprintf(body, sizeof(body),
             "{\"sys\":%d,\"dia\":%d,\"pulse\":%d,\"sugar\":%.1f,\"note\":\"%s\"}",
             g_in_sys, g_in_dia, g_in_pul, sug, note);
    char *dup = strdup(body);
    if (dup) {
        pthread_t th;
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
        if (pthread_create(&th, &attr, health_post_manual_thread, dup) != 0) free(dup);
        pthread_attr_destroy(&attr);
    }

    char adv[160];
    health_advice(g_in_sys, g_in_dia, g_in_pul, sug, adv, sizeof(adv));
    char say[320];
    snprintf(say, sizeof(say), "已记好：高压%d，低压%d，心率%d，血糖%.1f。%s",
             g_in_sys, g_in_dia, g_in_pul, sug, adv);
    if (adv[0]) snprintf(g_health_reply, sizeof(g_health_reply), "已记好。%s", adv);
    else {
        snprintf(g_health_reply, sizeof(g_health_reply),
                 "已记好：高压%d，低压%d，心率%d，血糖%.1f，状态%s。",
                 g_in_sys, g_in_dia, g_in_pul, sug, st_s);
    }
    elder_speak_text(say);
    st->need_redraw = 1;
}

void elder_med_handle_event(AppState *st, const TouchEvent *ev) {
    if (ev->type != TOUCH_TAP) return;
    if (app_handle_topbar_tap(st, ev->x, ev->y, 1)) return;

    Rect t0, t1, t2;
    get_tab_rects(&t0, &t1, &t2);
    if (rect_contains(t0, ev->x, ev->y)) { g_tab = 0; st->need_redraw = 1; return; }
    if (rect_contains(t1, ev->x, ev->y)) { g_tab = 1; st->need_redraw = 1; return; }
    if (rect_contains(t2, ev->x, ev->y)) { g_tab = 2; st->need_redraw = 1; return; }

    int w = gfx_width(), h = gfx_height();
    int y0 = TOPBAR_H + 68;

    if (g_tab == 0) {
        int show_n = g_med_count > 3 ? 3 : g_med_count;
        int row_h = 82, gap = 6;
        for (int i = 0; i < show_n; i++) {
            int ry = y0 + i * (row_h + gap);
            Rect b_tog   = {w - 306, ry + 16, 92, 50};
            Rect b_taken = {w - 202, ry + 16, 168, 50};
            if (rect_contains(b_tog, ev->x, ev->y)) {
                g_meds[i].enabled = !g_meds[i].enabled;
                g_meds[i].next_remind_ms = 0;
                g_meds[i].retry_count = 0;
                if (g_meds[i].enabled) memset(g_meds[i].last_ring_day, 0, sizeof(g_meds[i].last_ring_day));
                meds_save_local();
                st->need_redraw = 1;
                return;
            }
            if (rect_contains(b_taken, ev->x, ev->y)) {
                mark_med_taken_idx(i);
                elder_speak_text("已为您打好吃药卡，真棒！");
                st->need_redraw = 1;
                return;
            }
        }
        Rect b_read = {20, h - 68, 220, 52};
        Rect b_sync = {256, h - 68, 200, 52};
        if (rect_contains(b_read, ev->x, ev->y)) {
            char today[16], buf[320];
            today_ymd(today, sizeof(today));
            time_t now = time(NULL);
            struct tm tmv;
            localtime_r(&now, &tmv);
            int now_min = tmv.tm_hour * 60 + tmv.tm_min;
            int due = 0;
            for (int i = 0; i < g_med_count; i++)
                if (med_is_due_now(i, today, now_min)) due++;
            if (due == 0) {
                snprintf(buf, sizeof(buf), "现在没有到点该吃的药。今天的药我都记着，到点会再提醒您。");
            } else {
                snprintf(buf, sizeof(buf), "现在还有%d次药该吃没打卡，分别是：", due);
                for (int i = 0; i < g_med_count; i++) {
                    if (med_is_due_now(i, today, now_min)) {
                        strncat(buf, g_meds[i].time_str, sizeof(buf) - strlen(buf) - 1);
                        strncat(buf, g_meds[i].name, sizeof(buf) - strlen(buf) - 1);
                        strncat(buf, "，", sizeof(buf) - strlen(buf) - 1);
                    }
                }
            }
            elder_speak_text(buf);
            return;
        }
        if (rect_contains(b_sync, ev->x, ev->y)) {
            meds_load_local();
            snprintf(g_med_tip, sizeof(g_med_tip), "已重新读取本地同步的 %d 条服药计划", g_med_count);
            st->need_redraw = 1;
            return;
        }
    } else if (g_tab == 1) {
        /* Tab 1: Health Log (left: voice + recent, right: manual steppers) */
        int lw = 356;
        Rect b_voice = {20, y0, lw, 68};
        if (rect_contains(b_voice, ev->x, ev->y)) {
            if (elder_rec_is_active()) {
                elder_rec_stop(0);
                pthread_mutex_lock(&g_mu);
                g_uploading = 1;
                snprintf(g_health_reply, sizeof(g_health_reply), "正在识别您报的血压/血糖数值...");
                pthread_mutex_unlock(&g_mu);
            } else if (!g_uploading) {
                if (elder_rec_start(8, on_health_voice_done, NULL) == 0) {
                    pthread_mutex_lock(&g_mu);
                    snprintf(g_health_reply, sizeof(g_health_reply), "请说话，例如：今天高压132低压84心率75");
                    pthread_mutex_unlock(&g_mu);
                }
            }
            st->need_redraw = 1;
            return;
        }

        int rx = 392, rw = w - rx - 20;
        int ys[4] = {y0 + 34, y0 + 80, y0 + 126, y0 + 172};
        for (int i = 0; i < 4; i++) {
            Rect bm = {rx + 12, ys[i], 68, 44};
            Rect bp = {rx + rw - 80, ys[i], 68, 44};
            int minus = rect_contains(bm, ev->x, ev->y);
            int plus  = rect_contains(bp, ev->x, ev->y);
            if (!minus && !plus) continue;
            int d = plus ? 2 : -2;
            if (i == 0) { g_in_sys += d; if (g_in_sys < 70) g_in_sys = 70; if (g_in_sys > 220) g_in_sys = 220; }
            else if (i == 1) { g_in_dia += d; if (g_in_dia < 40) g_in_dia = 40; if (g_in_dia > 140) g_in_dia = 140; }
            else if (i == 2) { g_in_pul += d; if (g_in_pul < 40) g_in_pul = 40; if (g_in_pul > 150) g_in_pul = 150; }
            else { g_in_sug10 += d; if (g_in_sug10 < 25) g_in_sug10 = 25; if (g_in_sug10 > 250) g_in_sug10 = 250; }
            st->need_redraw = 1;
            return;
        }

        Rect b_save = {rx + 12, y0 + 224, rw - 24, 54};
        Rect b_meal = {rx + 12, y0 + 282, rw - 24, 44};
        if (rect_contains(b_save, ev->x, ev->y)) {
            health_manual_save(st);
            return;
        }
        if (rect_contains(b_meal, ev->x, ev->y)) {
            g_in_meal_after = !g_in_meal_after;
            st->need_redraw = 1;
            return;
        }
    }
}

static void trend_dash_line(int x0, int x1, int y, uint16_t col) {
    for (int x = x0; x < x1; x += 8) {
        int xa = x, xb = x + 4;
        if (xb > x1) xb = x1;
        gfx_draw_line(xa, y, xb, y, 1, col);
    }
}

static void draw_trend_empty(const Rect *p, const char *what) {
    gfx_draw_text(p->x + 16, p->y + 70, "还没有记录", 18, UI->muted);
    char tip[96];
    snprintf(tip, sizeof(tip), "先去「血压 / 血糖日记」记一次%s吧", what);
    gfx_draw_text(p->x + 16, p->y + 100, tip, 15, UI->muted);
}

static void render_trend_bp(const Rect *p) {
    gfx_draw_text_bold(p->x + 16, p->y + 10, "血压趋势 · 最近 7 次", 18, UI->ink);
    const HealthEntry *list[7];
    int n = 0;
    for (int i = 0; i < g_health_count && n < 7; i++) {
        if (g_health[i].sys > 0 && g_health[i].dia > 0) list[n++] = &g_health[i];
    }
    if (n == 0) { draw_trend_empty(p, "血压"); return; }

    char line[160];
    if (list[0]->pulse > 0)
        snprintf(line, sizeof(line), "最新 %d/%d mmHg · 心率 %d · %s",
                 list[0]->sys, list[0]->dia, list[0]->pulse, list[0]->ts);
    else
        snprintf(line, sizeof(line), "最新 %d/%d mmHg · %s", list[0]->sys, list[0]->dia, list[0]->ts);
    gfx_draw_text(p->x + 16, p->y + 36, line, 15, UI->muted);

    int left = p->x + 50, top = p->y + 68;
    int cw = p->w - 66, ch = 176, bottom = top + ch;
    for (int v = 60; v <= 180; v += 40) {
        int yy = bottom - (v - 40) * ch / 160;
        gfx_draw_line(left, yy, left + cw, yy, 1, UI->hairline);
        char lab[8];
        snprintf(lab, sizeof(lab), "%d", v);
        gfx_draw_text(p->x + 10, yy - 8, lab, 12, UI->muted);
    }
    gfx_draw_line(left, bottom, left + cw, bottom, 1, UI->line_strong);

    int slot = cw / 7;
    for (int k = 0; k < n; k++) {
        const HealthEntry *e = list[n - 1 - k];
        int cx = left + k * slot + slot / 2;
        int ysv = bottom - (e->sys - 40) * ch / 160;
        int ydv = bottom - (e->dia - 40) * ch / 160;
        if (ysv < top) ysv = top;
        if (ydv < top) ydv = top;
        if (ysv > bottom - 3) ysv = bottom - 3;
        if (ydv > bottom - 3) ydv = bottom - 3;
        gfx_fill_round_rect(cx - 14, ysv, 12, bottom - ysv, 3, UI->accent);
        gfx_fill_round_rect(cx + 2, ydv, 12, bottom - ydv, 3, UI->ink_soft);

        char val[16];
        snprintf(val, sizeof(val), "%d/%d", e->sys, e->dia);
        gfx_draw_text_centered((Rect){left + k * slot, bottom + 4, slot, 16}, val, 11, UI->ink);
    }

    gfx_fill_round_rect(p->x + 16, p->y + 276, 12, 12, 3, UI->accent);
    gfx_draw_text(p->x + 34, p->y + 273, "高压", 13, UI->muted);
    gfx_fill_round_rect(p->x + 86, p->y + 276, 12, 12, 3, UI->ink_soft);
    gfx_draw_text(p->x + 104, p->y + 273, "低压", 13, UI->muted);
    gfx_draw_text(p->x + 156, p->y + 273, "从左到右：由早到晚", 13, UI->muted);

    gfx_draw_text(p->x + 16, p->y + 298, "量血压前先安静休息 5 分钟，袖带和心脏同高。", 13, UI->muted);
}

static void render_trend_sugar(const Rect *p) {
    gfx_draw_text_bold(p->x + 16, p->y + 10, "血糖趋势 · 最近 7 次", 18, UI->ink);
    const HealthEntry *list[7];
    int n = 0;
    for (int i = 0; i < g_health_count && n < 7; i++) {
        if (g_health[i].sugar > 0.5f) list[n++] = &g_health[i];
    }
    if (n == 0) { draw_trend_empty(p, "血糖"); return; }

    char line[160];
    snprintf(line, sizeof(line), "最新 %.1f mmol/L · %s · %s",
             (double)list[0]->sugar, list[0]->status[0] ? list[0]->status : "已记录", list[0]->ts);
    gfx_draw_text(p->x + 16, p->y + 36, line, 15, UI->muted);

    int left = p->x + 44, top = p->y + 68;
    int cw = p->w - 60, ch = 176, bottom = top + ch;
    for (int v = 5; v <= 20; v += 5) {
        int yy = bottom - v * ch / 20;
        gfx_draw_line(left, yy, left + cw, yy, 1, UI->hairline);
        char lab[8];
        snprintf(lab, sizeof(lab), "%d", v);
        gfx_draw_text(p->x + 8, yy - 8, lab, 12, UI->muted);
    }
    gfx_draw_line(left, bottom, left + cw, bottom, 1, UI->line_strong);

    int y78 = bottom - (int)(7.8f * ch / 20.0f);
    int y111 = bottom - (int)(11.1f * ch / 20.0f);
    trend_dash_line(left, left + cw, y78, UI->warn);
    trend_dash_line(left, left + cw, y111, UI->danger);

    int slot = cw / 7;
    for (int k = 0; k < n; k++) {
        const HealthEntry *e = list[n - 1 - k];
        int cx = left + k * slot + slot / 2;
        int yv = bottom - (int)(e->sugar * (float)ch / 20.0f);
        if (yv < top) yv = top;
        if (yv > bottom - 3) yv = bottom - 3;
        gfx_fill_round_rect(cx - 9, yv, 18, bottom - yv, 4, UI->accent);
        char val[16];
        snprintf(val, sizeof(val), "%.1f", (double)e->sugar);
        gfx_draw_text_centered((Rect){left + k * slot, bottom + 4, slot, 16}, val, 11, UI->ink);
    }

    gfx_draw_text(p->x + 16, p->y + 273, "虚线：7.8 / 11.1 为偏高提醒线", 13, UI->muted);
    gfx_draw_text(p->x + 16, p->y + 298, "数值只作记录参考，身体不舒服请联系家人或就医。", 13, UI->muted);
}

void elder_med_render(AppState *st) {
    gfx_clear_wallpaper(st->wallpaper_theme);
    app_draw_topbar(st, "吃药提醒与健康日记", 1);

    Rect t0, t1, t2;
    get_tab_rects(&t0, &t1, &t2);
    ui_btn(t0, "按时吃药打卡", g_tab == 0 ? UI_BTN_PRIMARY : UI_BTN_GHOST, 0, 19);
    ui_btn(t1, "血压 / 血糖日记", g_tab == 1 ? UI_BTN_PRIMARY : UI_BTN_GHOST, 0, 19);
    ui_btn(t2, "趋势图", g_tab == 2 ? UI_BTN_PRIMARY : UI_BTN_GHOST, 0, 19);

    int w = gfx_width(), h = gfx_height();
    int y0 = TOPBAR_H + 68;

    if (g_tab == 0) {
        char today[16];
        today_ymd(today, sizeof(today));
        med_check_new_day(today);
        int show_n = g_med_count > 3 ? 3 : g_med_count;
        int row_h = 82, gap = 6;
        for (int i = 0; i < show_n; i++) {
            int ry = y0 + i * (row_h + gap);
            Rect card = {20, ry, w - 40, row_h};
            ui_card(card, 0);

            int taken = (strcmp(g_meds[i].last_taken, today) == 0);
            gfx_draw_text_bold(card.x + 18, card.y + 10, g_meds[i].time_str, 30, UI->accent);
            gfx_draw_text_bold(card.x + 132, card.y + 10, g_meds[i].name, 24, UI->ink);
            gfx_draw_text(card.x + 132, card.y + 42, g_meds[i].dosage, 16, UI->muted);

            Rect b_tog   = {w - 306, ry + 16, 92, 50};
            Rect b_taken = {w - 202, ry + 16, 168, 50};
            ui_btn(b_tog, g_meds[i].enabled ? "已开" : "关闭",
                   g_meds[i].enabled ? UI_BTN_GHOST : UI_BTN_QUIET, 0, 18);
            ui_btn(b_taken, taken ? "今日已服 ✓" : "点我吃药打卡",
                   taken ? UI_BTN_QUIET : UI_BTN_PRIMARY, 0, 19);
        }

        int enabled_n = 0, taken_n = 0;
        for (int i = 0; i < g_med_count; i++) {
            if (!g_meds[i].enabled) continue;
            enabled_n++;
            if (strcmp(g_meds[i].last_taken, today) == 0) taken_n++;
        }
        int pend = elder_med_pending_count();
        char l1[64], l2[48];
        snprintf(l1, sizeof(l1), "已服 %d/%d · 待服 %d", taken_n, enabled_n, pend);
        snprintf(l2, sizeof(l2), "今日漏服 %d 次", g_missed_today);
        gfx_draw_text(472, h - 58, l1, 15, UI->ink_soft);
        gfx_draw_text(472, h - 36, l2, 15, g_missed_today > 0 ? UI->warn : UI->muted);

        ui_btn((Rect){20, h - 68, 220, 52}, "语音播报今天吃啥药", UI_BTN_GHOST, 0, 18);
        ui_btn((Rect){256, h - 68, 200, 52}, "刷新最新计划", UI_BTN_GHOST, 0, 18);
    } else if (g_tab == 1) {
        int lw = 356;
        Rect b_voice = {20, y0, lw, 68};
        int rec = elder_rec_is_active();
        if (rec) {
            char lb[48];
            snprintf(lb, sizeof(lb), "正在听... 点击结束 (%d秒)", elder_rec_elapsed_ms() / 1000 + 1);
            ui_btn(b_voice, lb, UI_BTN_DANGER, 0, 20);
        } else {
            ui_btn(b_voice, g_uploading ? "正在记录..." : "语音报血压/血糖", UI_BTN_PRIMARY, 0, 22);
        }

        Rect box_reply = {20, y0 + 80, lw, 86};
        ui_card(box_reply, 0);
        pthread_mutex_lock(&g_mu);
        char rep[160];
        snprintf(rep, sizeof(rep), "%s", g_health_reply);
        pthread_mutex_unlock(&g_mu);
        gfx_draw_text_page((Rect){box_reply.x + 12, box_reply.y + 10, box_reply.w - 24, box_reply.h - 20},
                           rep, (int)strlen(rep), 0, 17, 6, UI->ink);

        /* Recent 3 logs */
        Rect hist_box = {20, y0 + 178, lw, h - (y0 + 178) - 16};
        ui_card(hist_box, 0);
        gfx_draw_text_bold(hist_box.x + 14, hist_box.y + 10, "最近健康记录", 18, UI->accent);
        if (g_health_count == 0) {
            gfx_draw_text(hist_box.x + 14, hist_box.y + 52, "暂无记录，快记一次吧", 18, UI->muted);
        } else {
            int hn = g_health_count > 3 ? 3 : g_health_count;
            for (int i = 0; i < hn; i++) {
                char row[96];
                snprintf(row, sizeof(row), "%s  %d/%d  血糖%.1f (%s)",
                         g_health[i].ts, g_health[i].sys, g_health[i].dia,
                         g_health[i].sugar, g_health[i].status);
                gfx_draw_text(hist_box.x + 14, hist_box.y + 42 + i * 30, row, 14, UI->ink);
            }
        }

        /* Right side: large steppers */
        int rx = 392, rw = w - rx - 20;
        ui_card((Rect){rx, y0, rw, h - y0 - 16}, 0);
        gfx_draw_text_bold(rx + 14, y0 + 4, "手动快速记录", 20, UI->ink);

        int ys[4] = {y0 + 34, y0 + 80, y0 + 126, y0 + 172};
        char vals[4][32];
        snprintf(vals[0], 32, "高压 %d", g_in_sys);
        snprintf(vals[1], 32, "低压 %d", g_in_dia);
        snprintf(vals[2], 32, "心率 %d", g_in_pul);
        snprintf(vals[3], 32, "血糖 %.1f", (float)g_in_sug10 / 10.0f);
        for (int i = 0; i < 4; i++) {
            ui_btn((Rect){rx + 12, ys[i], 68, 44}, "－", UI_BTN_QUIET, 0, 22);
            gfx_draw_text_centered((Rect){rx + 84, ys[i], rw - 168, 44}, vals[i], 20, UI->ink);
            ui_btn((Rect){rx + rw - 80, ys[i], 68, 44}, "＋", UI_BTN_QUIET, 0, 22);
        }

        ui_btn((Rect){rx + 12, y0 + 224, rw - 24, 54}, "保存并同步给子女", UI_BTN_PRIMARY, 0, 22);
        char ml[64];
        snprintf(ml, sizeof(ml), "测量时机：%s（点击切换）", g_in_meal_after ? "餐后" : "餐前");
        ui_btn((Rect){rx + 12, y0 + 282, rw - 24, 44}, ml, UI_BTN_GHOST, 0, 18);
    } else {
        ui_card((Rect){20, y0, 368, h - y0 - 20}, 0);
        ui_card((Rect){402, y0, 378, h - y0 - 20}, 0);
        render_trend_bp(&(Rect){20, y0, 368, h - y0 - 20});
        render_trend_sugar(&(Rect){402, y0, 378, h - y0 - 20});
    }
}
