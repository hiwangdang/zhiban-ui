#include "elder_common.h"
#include "apps.h"
#include "net_http.h"
#include "sound_fx.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define STUDIO_CONF_PATH "/mnt/udisk/studio.conf"

/* ================== Lunar Calendar (2020-2035) ================== */
static const uint32_t s_lunar_info[16] = {
    0x07954, /* 2020 leap 4 */
    0x06aa0, /* 2021 */
    0x0ad50, /* 2022 */
    0x05b52, /* 2023 leap 2 */
    0x04b60, /* 2024 */
    0x0a6e6, /* 2025 leap 6 */
    0x0a4e0, /* 2026 */
    0x0d260, /* 2027 */
    0x0ea65, /* 2028 leap 5 */
    0x0d530, /* 2029 */
    0x05aa0, /* 2030 */
    0x076a3, /* 2031 leap 3 */
    0x096d0, /* 2032 */
    0x04afb, /* 2033 leap 11 */
    0x04ad0, /* 2034 */
    0x0a4d0  /* 2035 */
};

static long days_since_epoch_civil(int y, int m, int d) {
    y -= (m <= 2);
    long era = (y >= 0 ? y : y - 399) / 400;
    long yoe = (long)y - era * 400;
    long doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097L + doe;
}

static int lunar_leap_month(int ly_idx) {
    return (int)(s_lunar_info[ly_idx] & 0xF);
}

static int lunar_leap_days(int ly_idx) {
    if (!lunar_leap_month(ly_idx)) return 0;
    return (s_lunar_info[ly_idx] & 0x10000U) ? 30 : 29;
}

static int lunar_month_days(int ly_idx, int m) {
    return (s_lunar_info[ly_idx] & (1U << (16 - m))) ? 30 : 29;
}

static int lunar_year_days(int ly_idx) {
    int sum = 0;
    for (int m = 1; m <= 12; m++) sum += lunar_month_days(ly_idx, m);
    sum += lunar_leap_days(ly_idx);
    return sum;
}

void elder_format_lunar(int gy, int gm, int gd, char *out, size_t cap) {
    static const char *tg[10] = {"甲","乙","丙","丁","戊","己","庚","辛","壬","癸"};
    static const char *dz[12] = {"子","丑","寅","卯","辰","巳","午","未","申","酉","戌","亥"};
    static const char *sx[12] = {"鼠","牛","虎","兔","龙","蛇","马","羊","猴","鸡","狗","猪"};
    static const char *lmon[12] = {"正","二","三","四","五","六","七","八","九","十","十一","腊"};
    static const char *lday[30] = {
        "初一","初二","初三","初四","初五","初六","初七","初八","初九","初十",
        "十一","十二","十三","十四","十五","十六","十七","十八","十九","二十",
        "廿一","廿二","廿三","廿四","廿五","廿六","廿七","廿八","廿九","三十"
    };

    long base = days_since_epoch_civil(2020, 1, 25); /* 2020年正月初一 */
    long cur  = days_since_epoch_civil(gy, gm, gd);
    long offset = cur - base;
    if (offset < 0 || gy < 2020 || gy > 2035) {
        snprintf(out, cap, "农历 %d月%d日", gm, gd);
        return;
    }

    int ly_idx = 0;
    while (ly_idx < 15) {
        int yd = lunar_year_days(ly_idx);
        if (offset < yd) break;
        offset -= yd;
        ly_idx++;
    }
    int ly = 2020 + ly_idx;
    int leap = lunar_leap_month(ly_idx);
    int is_leap = 0;
    int lm = 1;
    for (lm = 1; lm <= 12; lm++) {
        int md = lunar_month_days(ly_idx, lm);
        if (offset < md) break;
        offset -= md;
        if (lm == leap) {
            int lmd = lunar_leap_days(ly_idx);
            if (offset < lmd) {
                is_leap = 1;
                break;
            }
            offset -= lmd;
        }
    }
    if (lm > 12) lm = 12;
    int ld = (int)offset + 1;
    if (ld < 1) ld = 1;
    if (ld > 30) ld = 30;

    int cy = ly - 4;
    const char *gan = tg[((cy % 10) + 10) % 10];
    const char *zhi = dz[((cy % 12) + 12) % 12];
    const char *ani = sx[((cy % 12) + 12) % 12];

    snprintf(out, cap, "%s%s%s年 %s%s月%s",
             gan, zhi, ani, is_leap ? "闰" : "", lmon[lm - 1], lday[ld - 1]);
}

void elder_solar_term(int gy, int gm, int gd, char *out, size_t cap) {
    static const char *names[24] = {
        "小寒","大寒","立春","雨水","惊蛰","春分",
        "清明","谷雨","立夏","小满","芒种","夏至",
        "小暑","大暑","立秋","处暑","白露","秋分",
        "寒露","霜降","立冬","小雪","大雪","冬至"
    };
    static const int approx_day[24] = {
        5, 20, 4, 19, 5, 20,
        4, 20, 5, 21, 5, 21,
        7, 23, 7, 23, 7, 23,
        8, 23, 7, 22, 7, 21
    };
    if (gm < 1 || gm > 12) {
        out[0] = '\0';
        return;
    }
    int i0 = (gm - 1) * 2;
    int i1 = i0 + 1;
    int d0 = approx_day[i0] + (((gy & 3) == 0 && gm <= 2) ? 1 : 0);
    int d1 = approx_day[i1];
    if (gd == d0) {
        snprintf(out, cap, "今日节气: %s", names[i0]);
    } else if (gd == d1) {
        snprintf(out, cap, "今日节气: %s", names[i1]);
    } else if (gd < d0) {
        snprintf(out, cap, "近节气 · %s(%d日)", names[i0], d0);
    } else if (gd < d1) {
        snprintf(out, cap, "节气 · %s(%d日)", names[i1], d1);
    } else {
        int ni = (i1 + 1) % 24;
        snprintf(out, cap, "下节气 · %s", names[ni]);
    }
}

/* ================== Studio & Speech Helpers ================== */
void elder_get_studio_url(char *out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = '\0';
    FILE *f = fopen(STUDIO_CONF_PATH, "r");
    if (!f) return;
    char line[192];
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "STUDIO_URL=", 11) == 0) {
            char *v = line + 11;
            char *nl = strpbrk(v, "\r\n \t");
            if (nl) *nl = '\0';
            if (strncmp(v, "http://", 7) == 0) {
                size_t l = strlen(v);
                while (l > 0 && v[l - 1] == '/') v[--l] = '\0';
                snprintf(out, cap, "%s", v);
            }
        }
    }
    fclose(f);
}

static void url_encode_utf8(const char *s, char *out, size_t cap) {
    static const char hex[] = "0123456789ABCDEF";
    size_t j = 0;
    for (size_t i = 0; s[i] && j + 4 < cap; i++) {
        unsigned char c = (unsigned char)s[i];
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.') {
            out[j++] = (char)c;
        } else {
            out[j++] = '%';
            out[j++] = hex[(c >> 4) & 0xF];
            out[j++] = hex[c & 0xF];
        }
    }
    out[j] = '\0';
}

void elder_speak_text(const char *text) {
    if (!text || !text[0]) return;
    fm_pause_if_playing();
    zen_pause_if_playing();

    char studio[128];
    elder_get_studio_url(studio, sizeof(studio));
    char enc[768];
    char short_txt[200];
    snprintf(short_txt, sizeof(short_txt), "%s", text);
    url_encode_utf8(short_txt, enc, sizeof(enc));

    char url[1024];
    if (studio[0]) {
        snprintf(url, sizeof(url), "%s/api/tts?lang=zh&text=%s", studio, enc);
    } else {
        snprintf(url, sizeof(url), "http://dict.youdao.com/dictvoice?audio=%s&le=zh", enc);
    }
    sound_fx_play_mp3_url(url, "/mnt/udisk/tts_cache/elder_tts.mp3");
}

/* ================== JSON Helpers ================== */
static int hex_v(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static size_t put_utf8(char *dst, size_t j, size_t cap, uint32_t cp) {
    if (cp < 0x80) {
        if (j + 1 < cap) dst[j++] = (char)cp;
    } else if (cp < 0x800) {
        if (j + 2 < cap) {
            dst[j++] = (char)(0xC0 | (cp >> 6));
            dst[j++] = (char)(0x80 | (cp & 0x3F));
        }
    } else if (cp < 0x10000) {
        if (j + 3 < cap) {
            dst[j++] = (char)(0xE0 | (cp >> 12));
            dst[j++] = (char)(0x80 | ((cp >> 6) & 0x3F));
            dst[j++] = (char)(0x80 | (cp & 0x3F));
        }
    }
    return j;
}

int elder_json_str(const char *json, const char *key, char *out, size_t cap) {
    if (!json || !key || !out || cap == 0) return -1;
    out[0] = '\0';
    char pat[48];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(json, pat);
    if (!p) return -1;
    p = strchr(p + strlen(pat), ':');
    if (!p) return -1;
    p++;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (*p != '"') return -1;
    p++;
    size_t j = 0;
    while (*p && *p != '"') {
        if (*p == '\\' && p[1]) {
            p++;
            if (*p == 'n') { if (j + 1 < cap) out[j++] = ' '; }
            else if (*p == 'u' && p[1] && p[2] && p[3] && p[4]) {
                int a = hex_v(p[1]), b = hex_v(p[2]), c = hex_v(p[3]), d = hex_v(p[4]);
                if (a >= 0 && b >= 0 && c >= 0 && d >= 0) {
                    uint32_t cp = (uint32_t)((a << 12) | (b << 8) | (c << 4) | d);
                    j = put_utf8(out, j, cap, cp);
                    p += 4;
                }
            } else {
                if (j + 1 < cap) out[j++] = *p;
            }
        } else {
            if (j + 1 < cap) out[j++] = *p;
        }
        p++;
    }
    out[j] = '\0';
    return 0;
}

int elder_json_int(const char *json, const char *key, int fallback) {
    if (!json || !key) return fallback;
    char pat[48];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(json, pat);
    if (!p) return fallback;
    p = strchr(p + strlen(pat), ':');
    if (!p) return fallback;
    p++;
    while (*p == ' ' || *p == '\t') p++;
    if (!isdigit((unsigned char)*p) && *p != '-') return fallback;
    return atoi(p);
}

float elder_json_float(const char *json, const char *key, float fallback) {
    if (!json || !key) return fallback;
    char pat[48];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(json, pat);
    if (!p) return fallback;
    p = strchr(p + strlen(pat), ':');
    if (!p) return fallback;
    p++;
    while (*p == ' ' || *p == '\t') p++;
    if (!isdigit((unsigned char)*p) && *p != '-') return fallback;
    return (float)atof(p);
}

/* ================== Shared 16kHz Mic Recorder ================== */
static pthread_mutex_t g_rec_mu = PTHREAD_MUTEX_INITIALIZER;
static volatile int g_rec_active = 0;
static volatile int g_rec_stop = 0;
static volatile int g_rec_cancel = 0;
static volatile int g_rec_level = 0;
static volatile int g_rec_ms = 0;
static volatile pid_t g_rec_pid = -1;
static int g_rec_max_sec = 10;
static ElderRecDoneCb g_rec_cb = NULL;
static void *g_rec_ud = NULL;

static uint64_t ec_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000ULL);
}

static void *rec_worker(void *arg) {
    (void)arg;
    int max_sec = g_rec_max_sec;
    if (max_sec < 3 || max_sec > 20) max_sec = 10;
    size_t max_bytes = (size_t)16000 * 2 * (size_t)max_sec;

    uint8_t *pcm = (uint8_t *)malloc(max_bytes);
    size_t used = 0;
    if (!pcm) {
        g_rec_active = 0;
        return NULL;
    }

    int pfd[2];
    if (pipe(pfd) != 0) {
        free(pcm);
        g_rec_active = 0;
        return NULL;
    }
    pid_t pid = fork();
    if (pid == 0) {
        close(pfd[0]);
        dup2(pfd[1], STDOUT_FILENO);
        int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
            dup2(devnull, STDERR_FILENO);
            close(devnull);
        }
        close(pfd[1]);
        char sec_s[16];
        snprintf(sec_s, sizeof(sec_s), "%d", max_sec);
        execl("/var/upgrade/mp_cli", "mp_cli", "cap", "16000", sec_s, (char *)NULL);
        _exit(127);
    }
    close(pfd[1]);
    g_rec_pid = pid;

    int fl = fcntl(pfd[0], F_GETFL, 0);
    fcntl(pfd[0], F_SETFL, fl | O_NONBLOCK);
    uint64_t t0 = ec_now_ms();
    struct pollfd pf = {pfd[0], POLLIN, 0};

    while (!g_rec_stop && !g_rec_cancel && used < max_bytes) {
        uint64_t el = ec_now_ms() - t0;
        g_rec_ms = (int)el;
        if (el >= (uint64_t)max_sec * 1000ULL) break;
        int pr = poll(&pf, 1, 80);
        if (pr > 0) {
            ssize_t r = read(pfd[0], pcm + used, max_bytes - used);
            if (r > 0) {
                const int16_t *sp = (const int16_t *)(pcm + used);
                int ns = (int)(r / 2);
                long sum = 0;
                for (int i = 0; i < ns; i++) {
                    int v = sp[i];
                    sum += (v < 0 ? -v : v);
                }
                int avg = ns > 0 ? (int)(sum / ns) : 0;
                int lv = (avg * 100) / 3500;
                if (lv > 100) lv = 100;
                g_rec_level = lv;
                used += (size_t)r;
            } else if (r == 0) {
                break;
            }
        }
    }

    if (g_rec_pid > 0) {
        kill(g_rec_pid, SIGTERM);
        int st_w = 0;
        waitpid(g_rec_pid, &st_w, 0);
        g_rec_pid = -1;
    }
    close(pfd[0]);

    int cancelled = g_rec_cancel;
    ElderRecDoneCb cb = g_rec_cb;
    void *ud = g_rec_ud;
    g_rec_level = 0;
    g_rec_active = 0;

    if (!cancelled && cb) {
        cb(pcm, used, ud);
    }
    free(pcm);
    return NULL;
}

int elder_rec_start(int max_sec, ElderRecDoneCb cb, void *userdata) {
    pthread_mutex_lock(&g_rec_mu);
    if (g_rec_active) {
        pthread_mutex_unlock(&g_rec_mu);
        return -1;
    }
    fm_pause_if_playing();
    zen_pause_if_playing();
    g_rec_active = 1;
    g_rec_stop = 0;
    g_rec_cancel = 0;
    g_rec_level = 0;
    g_rec_ms = 0;
    g_rec_max_sec = max_sec;
    g_rec_cb = cb;
    g_rec_ud = userdata;

    pthread_t th;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    int rc = pthread_create(&th, &attr, rec_worker, NULL);
    pthread_attr_destroy(&attr);
    if (rc != 0) {
        g_rec_active = 0;
        pthread_mutex_unlock(&g_rec_mu);
        return -1;
    }
    pthread_mutex_unlock(&g_rec_mu);
    return 0;
}

void elder_rec_stop(int cancel) {
    if (cancel) g_rec_cancel = 1;
    else g_rec_stop = 1;
}

int elder_rec_is_active(void) { return g_rec_active; }
int elder_rec_level(void) { return g_rec_level; }
int elder_rec_elapsed_ms(void) { return g_rec_ms; }

/* ================== Activity Heartbeat ================== */
static pthread_mutex_t g_act_mu = PTHREAD_MUTEX_INITIALIZER;
static uint64_t g_last_hb_ms = 0;
static time_t g_last_act_ts = 0;
static char g_last_act_label[48] = "开机正常运行";

static void *hb_worker(void *arg) {
    char *act = (char *)arg;
    char studio[128];
    elder_get_studio_url(studio, sizeof(studio));
    if (studio[0]) {
        char url[192], body[128], resp[256];
        snprintf(url, sizeof(url), "%s/api/elder/heartbeat", studio);
        snprintf(body, sizeof(body), "{\"action\":\"%s\"}", act ? act : "interact");
        http_post(url, NULL, body, resp, sizeof(resp));
    }
    free(act);
    return NULL;
}

void elder_record_activity(const char *action) {
    uint64_t now = ec_now_ms();
    int force = (action && (strcmp(action, "med_taken") == 0 || strcmp(action, "sos") == 0 || strcmp(action, "一键报平安") == 0));

    pthread_mutex_lock(&g_act_mu);
    g_last_act_ts = time(NULL);
    if (action && action[0]) {
        snprintf(g_last_act_label, sizeof(g_last_act_label), "%s", action);
    }
    int should_send = force || (g_last_hb_ms == 0) || (now - g_last_hb_ms >= 60000ULL);
    if (should_send) g_last_hb_ms = now;
    pthread_mutex_unlock(&g_act_mu);

    if (!should_send) return;
    char *copy = strdup(action ? action : "interact");
    if (!copy) return;
    pthread_t th;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&th, &attr, hb_worker, copy) != 0) {
        free(copy);
    }
    pthread_attr_destroy(&attr);
}

void elder_get_last_activity_str(char *out, size_t cap) {
    if (!out || cap == 0) return;
    pthread_mutex_lock(&g_act_mu);
    time_t ts = g_last_act_ts;
    char lbl[48];
    snprintf(lbl, sizeof(lbl), "%s", g_last_act_label);
    pthread_mutex_unlock(&g_act_mu);

    if (ts == 0) {
        snprintf(out, cap, "今日开机已签到 · %s", lbl);
    } else {
        struct tm tmv;
        localtime_r(&ts, &tmv);
        snprintf(out, cap, "今日 %02d:%02d 已活跃 (%s)", tmv.tm_hour, tmv.tm_min, lbl);
    }
}
