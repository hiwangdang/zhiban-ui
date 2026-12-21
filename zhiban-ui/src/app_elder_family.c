#include "apps.h"
#include "elder_common.h"
#include "net_http.h"
#include "sound_fx.h"
#include "voice_hud.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define MSG_PATH     "/mnt/udisk/elder_messages.txt"
#define CONTACT_PATH "/mnt/udisk/elder_contacts.txt"
#define SEEN_PATH    "/mnt/udisk/elder_msg_seen.txt"
#define ANNOUNCE_PATH "/mnt/udisk/elder_msg_announced.txt"
#define CHECKIN_PATH "/mnt/udisk/elder_checkin.txt"
#define MAX_MSGS     20
#define MAX_SEEN     96

typedef struct {
    char ts[24];
    char sender[28];
    char dir[16];
    char text[220];
} FamilyMsg;

static FamilyMsg g_msgs[MAX_MSGS];
static int g_msg_count = 0;
static int g_unread = 0;
static int g_msg_sel = 0;

static char g_c_name[32] = "子女/家人";
static char g_c_phone[36] = "请在电脑后台填写电话";
static char g_c_note[80] = "血型与常用药备注";

static int g_tab = 0; /* 0=亲情留言, 1=平安签到与紧急求助 */
static int g_sos_screen = 0;
static uint64_t g_sos_beep_ms = 0;
static volatile int g_uploading = 0;
static int g_dirty = 0;
static char g_reply_status[140] = "点下面的大按钮，直接给子女发语音留言";
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;

static uint32_t g_seen[MAX_SEEN];
static int g_seen_n = 0;
static int g_seen_loaded = 0;
static uint32_t g_last_announced = 0;
static int g_announced_loaded = 0;
static uint64_t g_bg_check_ms = 0;

static int msg_is_to_robot(const FamilyMsg *m) {
    return strcmp(m->dir, "to_robot") == 0;
}

static uint32_t msg_hash(const FamilyMsg *m) {
    uint32_t h = 2166136261u;
    const char *parts[4] = {m->ts, m->sender, m->dir, m->text};
    for (int p = 0; p < 4; p++) {
        for (const unsigned char *c = (const unsigned char *)parts[p]; *c; c++) {
            h ^= *c;
            h *= 16777619u;
        }
        h ^= 0x1fu;
        h *= 16777619u;
    }
    return h ? h : 1u;
}

static int seen_contains(uint32_t h) {
    for (int i = 0; i < g_seen_n; i++)
        if (g_seen[i] == h) return 1;
    return 0;
}

static void seen_save(void) {
    FILE *f = fopen(SEEN_PATH, "w");
    if (!f) return;
    for (int i = 0; i < g_seen_n; i++) fprintf(f, "%08x\n", g_seen[i]);
    fclose(f);
}

static void seen_remember(uint32_t h) {
    if (!h || seen_contains(h)) return;
    if (g_seen_n >= MAX_SEEN) {
        memmove(g_seen, g_seen + 32, sizeof(uint32_t) * (MAX_SEEN - 32));
        g_seen_n = MAX_SEEN - 32;
    }
    g_seen[g_seen_n++] = h;
}

static void seen_load(void) {
    g_seen_n = 0;
    FILE *f = fopen(SEEN_PATH, "r");
    if (!f) { g_seen_loaded = 0; return; }
    char line[32];
    while (fgets(line, sizeof(line), f) && g_seen_n < MAX_SEEN) {
        unsigned long v = strtoul(line, NULL, 16);
        if (v) g_seen[g_seen_n++] = (uint32_t)v;
    }
    fclose(f);
    g_seen_loaded = 1;
}

static int family_unread_recount(void) {
    int c = 0;
    for (int i = 0; i < g_msg_count; i++) {
        if (msg_is_to_robot(&g_msgs[i]) && !seen_contains(msg_hash(&g_msgs[i]))) c++;
    }
    return c;
}

static void mark_msg_seen(int idx) {
    if (idx < 0 || idx >= g_msg_count) return;
    FamilyMsg *m = &g_msgs[idx];
    if (!msg_is_to_robot(m)) return;
    uint32_t h = msg_hash(m);
    if (seen_contains(h)) return;
    seen_remember(h);
    seen_save();
    g_unread = family_unread_recount();
}

static void announced_load(void) {
    g_announced_loaded = 0;
    FILE *f = fopen(ANNOUNCE_PATH, "r");
    if (!f) return;
    char line[32];
    if (fgets(line, sizeof(line), f)) {
        g_last_announced = (uint32_t)strtoul(line, NULL, 16);
        g_announced_loaded = 1;
    }
    fclose(f);
}

static void announced_save(void) {
    FILE *f = fopen(ANNOUNCE_PATH, "w");
    if (!f) return;
    fprintf(f, "%08x\n", g_last_announced);
    fclose(f);
}

static int family_newest_to_robot_index(void) {
    for (int i = 0; i < g_msg_count; i++)
        if (msg_is_to_robot(&g_msgs[i])) return i;
    return -1;
}

static void checkin_append_now(void) {
    time_t now = time(NULL);
    struct tm tmv;
    localtime_r(&now, &tmv);
    FILE *f = fopen(CHECKIN_PATH, "a");
    if (f) {
        fprintf(f, "%04d-%02d-%02d %02d:%02d\n",
                tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday,
                tmv.tm_hour, tmv.tm_min);
        fclose(f);
    }
}

int elder_family_checked_in_today(char *out, size_t cap) {
    time_t now = time(NULL);
    struct tm tmv;
    localtime_r(&now, &tmv);
    char today[16];
    snprintf(today, sizeof(today), "%04d-%02d-%02d", tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday);
    char hhmm[8] = "";
    FILE *f = fopen(CHECKIN_PATH, "r");
    if (f) {
        char line[64];
        while (fgets(line, sizeof(line), f)) {
            if (strncmp(line, today, 10) == 0 && line[10] == ' ') {
                snprintf(hhmm, sizeof(hhmm), "%.5s", line + 11);
            }
        }
        fclose(f);
    }
    if (hhmm[0]) {
        if (out && cap) snprintf(out, cap, "今日已报平安 %s", hhmm);
        return 1;
    }
    if (out && cap) snprintf(out, cap, "今日还没报平安");
    return 0;
}

static uint32_t family_content_sig(void) {
    uint32_t h = 2166136261u ^ (uint32_t)g_msg_count;
    for (int i = 0; i < g_msg_count; i++) {
        h ^= msg_hash(&g_msgs[i]);
        h *= 16777619u;
    }
    return h;
}

static void load_msgs_local(void) {
    g_msg_count = 0;
    FILE *f = fopen(MSG_PATH, "r");
    if (f) {
        char line[320];
        while (fgets(line, sizeof(line), f) && g_msg_count < MAX_MSGS) {
            char *nl = strpbrk(line, "\r\n");
            if (nl) *nl = '\0';
            char *p1 = strchr(line, '|');
            char *p2 = p1 ? strchr(p1 + 1, '|') : NULL;
            char *p3 = p2 ? strchr(p2 + 1, '|') : NULL;
            if (!p1 || !p2 || !p3) continue;
            *p1 = *p2 = *p3 = '\0';
            snprintf(g_msgs[g_msg_count].ts, 24, "%s", line);
            snprintf(g_msgs[g_msg_count].sender, 28, "%s", p1 + 1);
            snprintf(g_msgs[g_msg_count].dir, 16, "%s", p2 + 1);
            snprintf(g_msgs[g_msg_count].text, 220, "%s", p3 + 1);
            g_msg_count++;
        }
        fclose(f);
    }
    if (g_msg_count == 0) {
        snprintf(g_msgs[0].ts, 24, "今天");
        snprintf(g_msgs[0].sender, 28, "子女/家人");
        snprintf(g_msgs[0].dir, 16, "to_robot");
        snprintf(g_msgs[0].text, 220, "爸妈，想我们了就点下方按钮发一段语音，电脑手机上马上就能收到！");
        g_msg_count = 1;
    }
    if (g_msg_sel >= g_msg_count) g_msg_sel = 0;
}

static void save_msgs_local(void) {
    FILE *f = fopen(MSG_PATH, "w");
    if (!f) return;
    for (int i = 0; i < g_msg_count; i++) {
        fprintf(f, "%s|%s|%s|%s\n", g_msgs[i].ts, g_msgs[i].sender, g_msgs[i].dir, g_msgs[i].text);
    }
    fclose(f);
}

static void load_contacts_local(void) {
    FILE *f = fopen(CONTACT_PATH, "r");
    if (!f) return;
    char line[200];
    if (fgets(line, sizeof(line), f)) {
        char *nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        char *p1 = strchr(line, '|');
        char *p2 = p1 ? strchr(p1 + 1, '|') : NULL;
        if (p1) {
            *p1 = '\0';
            if (p2) *p2 = '\0';
            if (line[0]) snprintf(g_c_name, sizeof(g_c_name), "%s", line);
            if (p1[1]) snprintf(g_c_phone, sizeof(g_c_phone), "%s", p1 + 1);
            if (p2 && p2[1]) snprintf(g_c_note, sizeof(g_c_note), "%s", p2 + 1);
        }
    }
    fclose(f);
}

static void on_voice_reply_done(const uint8_t *pcm, size_t len, void *ud) {
    (void)ud;
    if (!pcm || len < 3200) {
        pthread_mutex_lock(&g_mu);
        snprintf(g_reply_status, sizeof(g_reply_status), "说话时间太短了，请多说两秒再试");
        g_uploading = 0;
        g_dirty = 1;
        pthread_mutex_unlock(&g_mu);
        return;
    }

    char studio[128];
    elder_get_studio_url(studio, sizeof(studio));
    if (!studio[0]) {
        pthread_mutex_lock(&g_mu);
        snprintf(g_reply_status, sizeof(g_reply_status), "未连接电脑端 Studio，暂时无法发往后台");
        g_uploading = 0;
        g_dirty = 1;
        pthread_mutex_unlock(&g_mu);
        return;
    }

    char url[192], resp[1024];
    snprintf(url, sizeof(url), "%s/api/elder/reply_audio", studio);
    int code = http_post_raw(url, "application/octet-stream", pcm, len, resp, sizeof(resp));
    char text_out[220] = "";
    int ok = (code == 200 && (strstr(resp, "\"ok\":true") || strstr(resp, "\"ok\": true")));
    if (ok) {
        elder_json_str(resp, "text", text_out, sizeof(text_out));
        elder_record_activity("发亲情语音留言");
    }

    pthread_mutex_lock(&g_mu);
    if (ok) {
        if (g_msg_count == MAX_MSGS) {
            memmove(&g_msgs[1], &g_msgs[0], sizeof(FamilyMsg) * (MAX_MSGS - 1));
        } else {
            memmove(&g_msgs[1], &g_msgs[0], sizeof(FamilyMsg) * (size_t)g_msg_count);
            g_msg_count++;
        }
        time_t now = time(NULL);
        struct tm tmv;
        localtime_r(&now, &tmv);
        snprintf(g_msgs[0].ts, 24, "%02d-%02d %02d:%02d",
                 tmv.tm_mon + 1, tmv.tm_mday, tmv.tm_hour, tmv.tm_min);
        snprintf(g_msgs[0].sender, 28, "我(长辈本机)");
        snprintf(g_msgs[0].dir, 16, "from_robot");
        snprintf(g_msgs[0].text, 220, "%s", text_out[0] ? text_out : "已发送原声语音留言");
        save_msgs_local();
        g_msg_sel = 0;
        snprintf(g_reply_status, sizeof(g_reply_status), "语音留言已发给家人！他们可在后台听原声");
    } else {
        snprintf(g_reply_status, sizeof(g_reply_status), "发送失败 (HTTP %d)，请检查电脑后台是否开启", code);
    }
    g_uploading = 0;
    g_dirty = 1;
    pthread_mutex_unlock(&g_mu);

    if (ok) elder_speak_text("语音已经发给家里人啦！");
}

static void *sos_thread(void *arg) {
    (void)arg;
    char studio[128];
    elder_get_studio_url(studio, sizeof(studio));
    if (studio[0]) {
        char url[192], resp[256];
        snprintf(url, sizeof(url), "%s/api/elder/sos", studio);
        http_post(url, NULL, "{\"note\":\"长辈按下机器人紧急求助按钮 SOS\"}", resp, sizeof(resp));
    }
    return NULL;
}

void elder_family_init(void) {
    seen_load();
    announced_load();
    load_msgs_local();
    load_contacts_local();
    if (!g_seen_loaded) {
        /* 第一次升级到带已读记录的版本：把现有留言当作已读，避免开机突然念旧消息 */
        for (int i = 0; i < g_msg_count; i++)
            if (msg_is_to_robot(&g_msgs[i])) seen_remember(msg_hash(&g_msgs[i]));
        seen_save();
        g_seen_loaded = 1;
    }
    g_unread = family_unread_recount();
    if (!g_announced_loaded) {
        int ni = family_newest_to_robot_index();
        if (ni >= 0) g_last_announced = msg_hash(&g_msgs[ni]);
        announced_save();
        g_announced_loaded = 1;
    }
}

void elder_family_shutdown(void) {
    if (elder_rec_is_active()) elder_rec_stop(1);
}

void elder_family_reload(void) {
    pthread_mutex_lock(&g_mu);
    load_msgs_local();
    pthread_mutex_unlock(&g_mu);
    load_contacts_local();
    g_unread = family_unread_recount();
    if (g_unread > 0) g_msg_sel = 0;
}

void elder_family_open_sos_tab(void) {
    load_contacts_local();
    g_tab = 1;
    g_sos_screen = 0;
}

static void elder_family_start_sos(AppState *st) {
    if (g_sos_screen) return;
    elder_family_open_sos_tab();
    g_sos_screen = 1;
    g_sos_beep_ms = st->now_ms + 3000ULL;
    sound_fx_play(SFX_ALARM);
    elder_record_activity("sos");
    pthread_t th;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_create(&th, &attr, sos_thread, NULL);
    pthread_attr_destroy(&attr);
    st->screen = SCREEN_ELDER_FAMILY;
    st->need_redraw = 1;
}

/* 本地急症关键词：直接读语音识别文字，不依赖大模型、网络或 studio。 */
void elder_family_voice_emergency_tick(AppState *st) {
    static const char *kws[] = {
        "摔倒", "跌倒", "摔跤", "救命", "胸口疼", "胸口痛", "胸口闷",
        "喘不上气", "喘不过气", "呼吸困难", "晕倒", "中风"
    };
    static char last_asr[384] = "";
    char asr[384];
    asr[0] = '\0';
    voice_hud_get_texts(asr, sizeof(asr), NULL, 0);
    if (!st->elder_mode) {
        snprintf(last_asr, sizeof(last_asr), "%s", asr);
        return;
    }
    if (!asr[0]) {
        last_asr[0] = '\0';
        return;
    }
    if (strcmp(asr, last_asr) == 0) return;
    snprintf(last_asr, sizeof(last_asr), "%s", asr);
    if (g_sos_screen) return;
    for (size_t i = 0; i < sizeof(kws) / sizeof(kws[0]); i++) {
        if (strstr(asr, kws[i])) {
            elder_family_start_sos(st);
            return;
        }
    }
}

int elder_family_unread_count(void) {
    return g_unread;
}

void elder_family_bg_tick(AppState *st) {
    if (st->now_ms >= g_bg_check_ms && st->now_ms - g_bg_check_ms < 4000ULL) return;
    g_bg_check_ms = st->now_ms;

    pthread_mutex_lock(&g_mu);
    uint32_t before = family_content_sig();
    load_msgs_local();
    uint32_t after = family_content_sig();
    int changed = (before != after);
    int unread_now = changed ? family_unread_recount() : g_unread;
    pthread_mutex_unlock(&g_mu);

    if (changed) {
        g_unread = unread_now;
        if (g_unread > 0) g_msg_sel = 0;
        st->need_redraw = 1;
    }

    int ni = family_newest_to_robot_index();
    if (ni < 0) return;
    if (g_unread <= 0) return;
    FamilyMsg nm = g_msgs[ni];
    uint32_t nh = msg_hash(&nm);
    if (nh == g_last_announced) return;
    if (elder_rec_is_active() || g_sos_screen || elder_med_is_ringing() || voice_hud_is_active()) return;

    g_last_announced = nh;
    announced_save();
    g_msg_sel = 0;
    char say[360];
    if (g_unread == 1) {
        snprintf(say, sizeof(say), "新留言，%s说：%s", nm.sender, nm.text);
    } else {
        snprintf(say, sizeof(say), "您有%d条新留言，最新一条是%s说：%s", g_unread, nm.sender, nm.text);
    }
    elder_speak_text(say);
    st->need_redraw = 1;
}

void elder_family_tick(AppState *st) {
    int need = 0;
    pthread_mutex_lock(&g_mu);
    if (g_dirty) { g_dirty = 0; need = 1; }
    pthread_mutex_unlock(&g_mu);

    if (g_sos_screen && st->now_ms >= g_sos_beep_ms) {
        sound_fx_play(SFX_ALARM);
        g_sos_beep_ms = st->now_ms + 3200ULL;
        need = 1;
    }
    if (elder_rec_is_active()) need = 1;
    if (need) st->need_redraw = 1;
}

void elder_family_handle_event(AppState *st, const TouchEvent *ev) {
    if (ev->type != TOUCH_TAP) return;

    int w = gfx_width(), h = gfx_height();
    if (g_sos_screen) {
        Rect b_cancel = {w / 2 - 140, h - 104, 280, 68};
        if (rect_contains(b_cancel, ev->x, ev->y)) {
            g_sos_screen = 0;
            st->need_redraw = 1;
        }
        return;
    }

    if (app_handle_topbar_tap(st, ev->x, ev->y, 1)) return;

    Rect t0 = {20, TOPBAR_H + 8, (w - 52) / 2, 48};
    Rect t1 = {20 + (w - 52) / 2 + 12, TOPBAR_H + 8, (w - 52) / 2, 48};
    if (rect_contains(t0, ev->x, ev->y)) { g_tab = 0; st->need_redraw = 1; return; }
    if (rect_contains(t1, ev->x, ev->y)) { g_tab = 1; st->need_redraw = 1; return; }

    int y0 = TOPBAR_H + 68;
    if (g_tab == 0) {
        Rect b_prev = {20, y0, 120, 48};
        Rect b_next = {152, y0, 120, 48};
        Rect b_read = {w - 220, y0, 200, 48};
        Rect b_rec  = {20, h - 82, w - 40, 66};

        if (rect_contains(b_prev, ev->x, ev->y) && g_msg_count > 0) {
            g_msg_sel = (g_msg_sel - 1 + g_msg_count) % g_msg_count;
            st->need_redraw = 1;
            return;
        }
        if (rect_contains(b_next, ev->x, ev->y) && g_msg_count > 0) {
            g_msg_sel = (g_msg_sel + 1) % g_msg_count;
            st->need_redraw = 1;
            return;
        }
        if (rect_contains(b_read, ev->x, ev->y) && g_msg_count > 0) {
            mark_msg_seen(g_msg_sel);
            char say[280];
            snprintf(say, sizeof(say), "%s发来的消息：%s",
                     g_msgs[g_msg_sel].sender, g_msgs[g_msg_sel].text);
            elder_speak_text(say);
            elder_record_activity("收听家人留言");
            return;
        }
        if (rect_contains(b_rec, ev->x, ev->y)) {
            if (elder_rec_is_active()) {
                elder_rec_stop(0);
                pthread_mutex_lock(&g_mu);
                g_uploading = 1;
                snprintf(g_reply_status, sizeof(g_reply_status), "正在把您的语音发送给家人...");
                pthread_mutex_unlock(&g_mu);
            } else if (!g_uploading) {
                if (elder_rec_start(10, on_voice_reply_done, NULL) == 0) {
                    pthread_mutex_lock(&g_mu);
                    snprintf(g_reply_status, sizeof(g_reply_status), "正在录音... 说完后点一下按钮就发送");
                    pthread_mutex_unlock(&g_mu);
                }
            }
            st->need_redraw = 1;
            return;
        }
    } else {
        Rect b_check = {20, h - 84, 320, 66};
        Rect b_sos   = {356, h - 84, w - 376, 66};
        if (rect_contains(b_check, ev->x, ev->y)) {
            char ck[64];
            int done = elder_family_checked_in_today(ck, sizeof(ck));
            if (!done) {
                checkin_append_now();
                elder_record_activity("一键报平安");
                elder_speak_text("已经记好您今天报平安，家人那边能看到。");
            } else {
                elder_speak_text("今天已经报过平安啦，谢谢您！");
            }
            st->need_redraw = 1;
            return;
        }
        if (rect_contains(b_sos, ev->x, ev->y)) {
            elder_family_start_sos(st);
            return;
        }
    }
}

void elder_family_render(AppState *st) {
    gfx_clear_wallpaper(st->wallpaper_theme);
    int w = gfx_width(), h = gfx_height();

    if (g_sos_screen) {
        gfx_fill_rect(0, 0, w, h, rgb565(135, 18, 28));
        gfx_draw_text_centered((Rect){20, 26, w - 40, 56}, "紧急求助中 (已向家人发出警报!)", 34, rgb565(255, 255, 255));
        gfx_fill_round_rect(40, 100, w - 80, 240, 20, rgb565(255, 255, 255));
        char line1[96];
        snprintf(line1, sizeof(line1), "紧急联系人：%s", g_c_name);
        gfx_draw_text_centered((Rect){50, 120, w - 100, 44}, line1, 28, rgb565(30, 30, 30));
        gfx_draw_text_centered((Rect){50, 174, w - 100, 68}, g_c_phone, 44, rgb565(180, 25, 35));
        gfx_draw_text_centered((Rect){50, 262, w - 100, 42}, g_c_note, 22, rgb565(70, 70, 70));

        ui_btn((Rect){w / 2 - 140, h - 104, 280, 68}, "我没事，取消警报", UI_BTN_GHOST, 0, 24);
        return;
    }

    app_draw_topbar(st, "亲情留言与平安守护", 1);

    Rect t0 = {20, TOPBAR_H + 8, (w - 52) / 2, 48};
    Rect t1 = {20 + (w - 52) / 2 + 12, TOPBAR_H + 8, (w - 52) / 2, 48};
    ui_btn(t0, "亲情语音留言板", g_tab == 0 ? UI_BTN_PRIMARY : UI_BTN_GHOST, 0, 20);
    ui_btn(t1, "平安签到 & 紧急求助", g_tab == 1 ? UI_BTN_DANGER : UI_BTN_GHOST, 0, 20);

    int y0 = TOPBAR_H + 68;
    if (g_tab == 0) {
        ui_btn((Rect){20, y0, 120, 48}, "上一条", UI_BTN_GHOST, 0, 18);
        ui_btn((Rect){152, y0, 120, 48}, "下一条", UI_BTN_GHOST, 0, 18);
        char idx_s[32];
        snprintf(idx_s, sizeof(idx_s), "第 %d / %d 条", g_msg_count ? g_msg_sel + 1 : 0, g_msg_count);
        gfx_draw_text_bold(290, y0 + 12, idx_s, 20, UI->muted);
        ui_btn((Rect){w - 220, y0, 200, 48}, "大声读出来", UI_BTN_PRIMARY, 0, 20);

        Rect card = {20, y0 + 60, w - 40, h - (y0 + 60) - 96};
        ui_card(card, 0);
        if (g_msg_count > 0) {
            mark_msg_seen(g_msg_sel);
            FamilyMsg *m = &g_msgs[g_msg_sel];
            char hdr[96];
            snprintf(hdr, sizeof(hdr), "%s · %s", m->sender, m->ts);
            gfx_draw_text_bold(card.x + 20, card.y + 18, hdr, 20, UI->accent);
            gfx_draw_text_page((Rect){card.x + 20, card.y + 56, card.w - 40, card.h - 72},
                               m->text, (int)strlen(m->text), 0, 26, 10, UI->ink);
        }

        Rect b_rec = {20, h - 82, w - 40, 66};
        if (elder_rec_is_active()) {
            char rb[64];
            snprintf(rb, sizeof(rb), "正在录音 (%d秒)... 说完点我发送给家人", elder_rec_elapsed_ms() / 1000 + 1);
            ui_btn(b_rec, rb, UI_BTN_DANGER, 0, 22);
        } else {
            pthread_mutex_lock(&g_mu);
            char st_txt[140];
            snprintf(st_txt, sizeof(st_txt), "%s", g_reply_status);
            pthread_mutex_unlock(&g_mu);
            ui_btn(b_rec, g_uploading ? "发送中，请稍候..." : st_txt, UI_BTN_PRIMARY, 0, 20);
        }
    } else {
        Rect card1 = {20, y0, w - 40, 104};
        ui_card(card1, 0);
        char act[96];
        elder_get_last_activity_str(act, sizeof(act));
        gfx_draw_text_bold(card1.x + 20, card1.y + 16, "无感居家平安看护已开启", 24, UI->ok);
        char cks[64];
        int ck_ok = elder_family_checked_in_today(cks, sizeof(cks));
        int ck_w = gfx_measure_text(cks, 16);
        gfx_draw_text(card1.x + card1.w - 20 - ck_w, card1.y + 20, cks, 16,
                      ck_ok ? UI->ok : UI->warn);
        gfx_draw_text(card1.x + 20, card1.y + 56, act, 20, UI->ink);

        Rect card2 = {20, y0 + 116, w - 40, 188};
        ui_card(card2, 0);
        gfx_draw_text_bold(card2.x + 20, card2.y + 16, "紧急联络卡 (可在电脑后台设置)", 20, UI->muted);
        char cname[64];
        snprintf(cname, sizeof(cname), "联系人：%s", g_c_name);
        gfx_draw_text_bold(card2.x + 20, card2.y + 52, cname, 24, UI->ink);
        gfx_draw_text_bold(card2.x + 20, card2.y + 94, g_c_phone, 36, UI->accent);
        gfx_draw_text(card2.x + 20, card2.y + 144, g_c_note, 18, UI->muted);

        ui_btn((Rect){20, h - 84, 320, 66}, "点我给家人报个平安 ✓", UI_BTN_PRIMARY, 0, 20);
        ui_btn((Rect){356, h - 84, w - 376, 66}, "紧急求助 SOS", UI_BTN_DANGER, 0, 24);
    }
}
