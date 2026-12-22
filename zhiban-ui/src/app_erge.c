/* 儿歌童谣：播放内存卡 / U 盘中的儿歌 MP3
 * - 自动扫描 /mnt/card/erge 与 /mnt/udisk/erge 下的 .mp3
 * - 若目录为空，读取同目录 list.txt（每行：歌名|音频直链）自动下载到 /mnt/card/erge
 * - 播放复用音乐播放器的 MP3 解码链路（zen_play_file） */
#include "apps.h"

#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>

#define ERGE_MAX 96
#define ERGE_PER_PAGE 6
#define ERGE_DIR_CARD  "/mnt/card/erge"
#define ERGE_DIR_UDISK "/mnt/udisk/erge"
#define ERGE_LIST_CARD  ERGE_DIR_CARD "/list.txt"
#define ERGE_LIST_UDISK ERGE_DIR_UDISK "/list.txt"

typedef struct {
    char path[320];
    char title[64];
} ErgeSong;

static ErgeSong g_erge[ERGE_MAX];
static int g_erge_cnt = 0;
static int g_erge_page = 0;
static int g_erge_cur = -1;
static volatile int g_erge_dirty = 0;

/* 自动下载状态 */
static volatile int g_dl_running = 0;
static volatile int g_dl_total = 0, g_dl_done = 0, g_dl_fail = 0;
static volatile int g_dl_no_list = 0;
static char g_dl_cur[64] = "";

static void erge_utf8_trunc(char *dst, size_t cap, const char *src, int max_chars) {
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

static int erge_cmp(const void *a, const void *b) {
    return strcmp(((const ErgeSong *)a)->title, ((const ErgeSong *)b)->title);
}

static void erge_scan_dir(const char *dir) {
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d)) != NULL && g_erge_cnt < ERGE_MAX) {
        const char *nm = de->d_name;
        size_t n = strlen(nm);
        if (n < 5 || strcasecmp(nm + n - 4, ".mp3") != 0) continue;
        char stem[64];
        size_t sl = n - 4;
        if (sl >= sizeof(stem)) sl = sizeof(stem) - 1;
        memcpy(stem, nm, sl);
        stem[sl] = '\0';
        /* 去掉常见的前导序号，如 "01." "1-" "2_" */
        char *p = stem;
        while (*p >= '0' && *p <= '9') p++;
        while (*p == '.' || *p == '-' || *p == '_' || *p == ' ') p++;
        while (strncmp(p, "、", 3) == 0) p += 3;
        if (*p) memmove(stem, p, strlen(p) + 1);

        ErgeSong *s = &g_erge[g_erge_cnt];
        snprintf(s->path, sizeof(s->path), "%s/%s", dir, nm);
        erge_utf8_trunc(s->title, sizeof(s->title), stem, 20);
        g_erge_cnt++;
    }
    closedir(d);
}

static void erge_scan(void) {
    g_erge_cnt = 0;
    erge_scan_dir(ERGE_DIR_CARD);
    erge_scan_dir(ERGE_DIR_UDISK);
    if (g_erge_cnt > 1) qsort(g_erge, (size_t)g_erge_cnt, sizeof(ErgeSong), erge_cmp);
    int mp = (g_erge_cnt + ERGE_PER_PAGE - 1) / ERGE_PER_PAGE;
    if (mp < 1) mp = 1;
    if (g_erge_page >= mp) g_erge_page = mp - 1;
}

static int erge_pages(void) {
    int mp = (g_erge_cnt + ERGE_PER_PAGE - 1) / ERGE_PER_PAGE;
    return mp > 0 ? mp : 1;
}

/* ============ 下载（内置轻量 HTTP GET，写文件） ============ */
static int erge_parse_url(const char *url, char *host, size_t hl, char *port, size_t pl,
                          char *path, size_t pal) {
    if (strncmp(url, "http://", 7) != 0) return -1;
    const char *p = url + 7;
    const char *slash = strchr(p, '/');
    const char *hostend = slash ? slash : p + strlen(p);
    const char *colon = memchr(p, ':', (size_t)(hostend - p));
    size_t hlen = (size_t)((colon ? colon : hostend) - p);
    if (hlen == 0 || hlen >= hl) return -1;
    memcpy(host, p, hlen);
    host[hlen] = '\0';
    if (colon) {
        size_t plen = (size_t)(hostend - colon - 1);
        if (plen >= pl) return -1;
        memcpy(port, colon + 1, plen);
        port[plen] = '\0';
    } else {
        snprintf(port, pl, "80");
    }
    snprintf(path, pal, "%s", slash ? slash : "/");
    return 0;
}

static int erge_http_download(const char *url, const char *dest) {
    char cur[512];
    snprintf(cur, sizeof(cur), "%s", url);

    for (int hop = 0; hop < 3; hop++) {
        char host[128], port[16], path[384];
        if (erge_parse_url(cur, host, sizeof(host), port, sizeof(port), path, sizeof(path)) != 0)
            return -1;

        struct addrinfo hints, *res = NULL;
        memset(&hints, 0, sizeof(hints));
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        if (getaddrinfo(host, port, &hints, &res) != 0 || !res) return -1;

        int sock = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
        if (sock < 0) { freeaddrinfo(res); return -1; }

        struct timeval tv = {10, 0};
        setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

        int rc = connect(sock, res->ai_addr, res->ai_addrlen);
        freeaddrinfo(res);
        if (rc != 0) { close(sock); return -1; }

        char req[640];
        snprintf(req, sizeof(req),
                 "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: ZhibanOS/2.0\r\nConnection: close\r\n\r\n",
                 path, host);
        if (send(sock, req, strlen(req), 0) <= 0) { close(sock); return -1; }

        char hdr[4096];
        size_t hl = 0;
        char *body_start = NULL;
        ssize_t n;
        while (hl < sizeof(hdr) - 1) {
            n = recv(sock, hdr + hl, sizeof(hdr) - 1 - hl, 0);
            if (n <= 0) break;
            hl += (size_t)n;
            hdr[hl] = '\0';
            body_start = strstr(hdr, "\r\n\r\n");
            if (body_start) { body_start += 4; break; }
        }
        if (!body_start) { close(sock); return -1; }

        int code = 0;
        char *sp = strchr(hdr, ' ');
        if (sp) code = atoi(sp + 1);
        if (code == 301 || code == 302 || code == 303 || code == 307 || code == 308) {
            char *loc = strstr(hdr, "\r\nLocation:");
            if (!loc) loc = strstr(hdr, "\r\nlocation:");
            if (loc) {
                loc += 11;
                while (*loc == ' ') loc++;
                char *eol = strpbrk(loc, "\r\n");
                if (eol) *eol = '\0';
                if (loc[0] == '/') snprintf(cur, sizeof(cur), "http://%s:%s%s", host, port, loc);
                else snprintf(cur, sizeof(cur), "%s", loc);
                close(sock);
                continue;
            }
        }
        if (code != 200) { close(sock); return -1; }

        char tmp[340];
        snprintf(tmp, sizeof(tmp), "%s.tmp", dest);
        FILE *wf = fopen(tmp, "wb");
        if (!wf) { close(sock); return -1; }

        size_t already = (size_t)((hdr + hl) - body_start);
        size_t total = 0;
        if (already > 0) { fwrite(body_start, 1, already, wf); total += already; }
        char buf[8192];
        while ((n = recv(sock, buf, sizeof(buf), 0)) > 0) {
            fwrite(buf, 1, (size_t)n, wf);
            total += (size_t)n;
        }
        fclose(wf);
        close(sock);
        if (total < 10000) { unlink(tmp); return -1; }
        rename(tmp, dest);
        return 0;
    }
    return -1;
}

static void *erge_dl_thread(void *arg) {
    (void)arg;
    const char *list_path = NULL;
    if (access(ERGE_LIST_CARD, R_OK) == 0) list_path = ERGE_LIST_CARD;
    else if (access(ERGE_LIST_UDISK, R_OK) == 0) list_path = ERGE_LIST_UDISK;

    if (!list_path) {
        g_dl_no_list = 1;
        g_dl_running = 0;
        g_erge_dirty = 1;
        return NULL;
    }

    mkdir(ERGE_DIR_CARD, 0755);

    FILE *f = fopen(list_path, "r");
    if (!f) {
        g_dl_no_list = 1;
        g_dl_running = 0;
        g_erge_dirty = 1;
        return NULL;
    }

    static char lines[96][420];
    int n = 0;
    while (n < 96 && fgets(lines[n], sizeof(lines[n]), f)) {
        char *nl = strpbrk(lines[n], "\r\n");
        if (nl) *nl = '\0';
        if (lines[n][0] == '\0' || lines[n][0] == '#') continue;
        n++;
    }
    fclose(f);

    g_dl_total = n;
    g_dl_done = 0;
    g_dl_fail = 0;

    for (int i = 0; i < n; i++) {
        char *sep = strchr(lines[i], '|');
        if (!sep) { g_dl_fail++; g_dl_done++; continue; }
        *sep = '\0';
        const char *title = lines[i];
        const char *url = sep + 1;
        snprintf(g_dl_cur, sizeof(g_dl_cur), "%s", title);

        char dest[320];
        snprintf(dest, sizeof(dest), "%s/%s.mp3", ERGE_DIR_CARD, title);
        struct stat stt;
        if (stat(dest, &stt) == 0 && stt.st_size > 20000) {
            g_dl_done++;
            continue;
        }
        if (erge_http_download(url, dest) != 0) g_dl_fail++;
        g_dl_done++;
        g_erge_dirty = 1;
    }

    g_dl_running = 0;
    g_erge_dirty = 1;
    return NULL;
}

static void erge_start_download(void) {
    if (g_dl_running) return;
    g_dl_running = 1;
    g_dl_no_list = 0;
    g_dl_total = 0;
    g_dl_done = 0;
    g_dl_fail = 0;
    g_dl_cur[0] = '\0';
    pthread_t th;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&th, &attr, erge_dl_thread, NULL) != 0) g_dl_running = 0;
    pthread_attr_destroy(&attr);
}

/* ============ 生命周期 ============ */
void erge_init(void) {
    erge_scan();
    if (g_erge_cnt == 0) erge_start_download();
}

void erge_reload(void) {
    erge_scan();
    if (g_erge_cnt == 0 && !g_dl_running) erge_start_download();
}

void erge_stop_audio(void) {
    if (zen_is_playing()) zen_pause_if_playing();
    g_erge_cur = -1;
}

void erge_shutdown(void) { erge_stop_audio(); }

void erge_tick(AppState *st) {
    if (g_erge_dirty) {
        g_erge_dirty = 0;
        erge_scan();
        st->need_redraw = 1;
    }
    if (g_erge_cur >= 0 && !zen_is_playing()) {
        g_erge_cur = -1;
        st->need_redraw = 1;
    }
}

typedef struct {
    Rect cells[ERGE_PER_PAGE];
    Rect bot4[4];
} ErgeLayout;

static void get_erge_layout(ErgeLayout *L) {
    int w = gfx_width(), h = gfx_height();
    int y1 = TOPBAR_H + 8;
    Rect card = {18, y1 + 46, w - 36, h - (y1 + 46) - 64};
    int cw = (card.w - 42) / 2, ch = (card.h - 44) / 3;
    for (int i = 0; i < ERGE_PER_PAGE; i++) {
        L->cells[i] = (Rect){card.x + 14 + (i % 2) * (cw + 14),
                             card.y + 12 + (i / 2) * (ch + 10), cw, ch};
    }
    int by = h - 56, bw4 = (w - 36 - 36) / 4;
    for (int i = 0; i < 4; i++) L->bot4[i] = (Rect){18 + i * (bw4 + 12), by, bw4, 46};
}

void erge_handle_event(AppState *st, const TouchEvent *ev) {
    if (ev->type == TOUCH_SWIPE_LEFT) {
        g_erge_page = (g_erge_page + 1) % erge_pages();
        st->need_redraw = 1;
        return;
    }
    if (ev->type == TOUCH_SWIPE_RIGHT) {
        g_erge_page = (g_erge_page + erge_pages() - 1) % erge_pages();
        st->need_redraw = 1;
        return;
    }
    if (ev->type != TOUCH_TAP) return;
    if (app_handle_topbar_tap(st, ev->x, ev->y, 1)) return;

    ErgeLayout L;
    get_erge_layout(&L);

    for (int i = 0; i < ERGE_PER_PAGE; i++) {
        int idx = g_erge_page * ERGE_PER_PAGE + i;
        if (idx < g_erge_cnt && rect_contains(L.cells[i], ev->x, ev->y)) {
            if (g_erge_cur == idx && zen_is_playing()) {
                zen_pause_if_playing();
                g_erge_cur = -1;
            } else {
                zen_play_file(g_erge[idx].path);
                g_erge_cur = idx;
            }
            st->need_redraw = 1;
            return;
        }
    }

    if (rect_contains(L.bot4[0], ev->x, ev->y)) {
        g_erge_page = (g_erge_page + erge_pages() - 1) % erge_pages();
    } else if (rect_contains(L.bot4[2], ev->x, ev->y)) {
        g_erge_page = (g_erge_page + 1) % erge_pages();
    } else if (rect_contains(L.bot4[3], ev->x, ev->y)) {
        erge_stop_audio();
        if (g_erge_cnt == 0 && !g_dl_running) erge_start_download();
    }
    st->need_redraw = 1;
}

void erge_render(AppState *st) {
    gfx_clear_wallpaper(st->wallpaper_theme);
    app_draw_topbar(st, "儿歌童谣", 1);

    int w = gfx_width(), h = gfx_height();
    ErgeLayout L;
    get_erge_layout(&L);

    /* 顶部提示行 */
    char info[128];
    if (g_erge_cnt > 0) {
        snprintf(info, sizeof(info), "共 %d 首 · 来自内存卡 /mnt/card/erge", g_erge_cnt);
    } else if (g_dl_running) {
        snprintf(info, sizeof(info), "正在下载 %d/%d：%s", g_dl_done, g_dl_total, g_dl_cur);
    } else if (g_dl_no_list) {
        snprintf(info, sizeof(info), "未找到儿歌，请把 MP3 放入 /mnt/card/erge/");
    } else {
        snprintf(info, sizeof(info), "未找到儿歌，等待下载");
    }
    gfx_draw_text(20, TOPBAR_H + 16, info, 15, UI->muted);

    if (g_erge_cnt <= 0) {
        Rect card = {18, TOPBAR_H + 54, w - 36, h - TOPBAR_H - 54 - 64};
        ui_card(card, 0);
        if (g_dl_running) {
            char t[128];
            snprintf(t, sizeof(t), "正在自动下载儿歌 %d/%d", g_dl_done, g_dl_total);
            gfx_draw_text_centered(card, t, 20, UI->ink);
            gfx_draw_text_centered((Rect){card.x, card.y + 40, card.w, card.h - 40},
                                   g_dl_cur[0] ? g_dl_cur : "请稍候…", 16, UI->muted);
        } else {
            gfx_draw_text_centered(card, "还没有儿歌文件", 20, UI->ink);
            gfx_draw_text_centered((Rect){card.x, card.y + 40, card.w, 30},
                                   "把 MP3 放到内存卡 erge 目录，", 15, UI->muted);
            gfx_draw_text_centered((Rect){card.x, card.y + 68, card.w, 30},
                                   "或在 erge/list.txt 写：歌名|音频直链", 15, UI->muted);
            gfx_draw_text_centered((Rect){card.x, card.y + 96, card.w, 30},
                                   "然后点右下角「重新扫描」", 15, UI->muted);
        }
    } else {
        Rect card = {18, TOPBAR_H + 54, w - 36, h - TOPBAR_H - 54 - 64};
        ui_card(card, 0);
        for (int i = 0; i < ERGE_PER_PAGE; i++) {
            int idx = g_erge_page * ERGE_PER_PAGE + i;
            if (idx >= g_erge_cnt) break;
            Rect r = L.cells[i];
            int playing = (idx == g_erge_cur);
            gfx_fill_round_rect(r.x, r.y, r.w, r.h, 12,
                                playing ? UI->accent_soft : UI->surface_alt);
            gfx_stroke_round_rect(r.x, r.y, r.w, r.h, 12, playing ? 2 : 1,
                                  playing ? UI->accent : UI->hairline);
            char top[96];
            snprintf(top, sizeof(top), "%s %s", playing ? "♪" : "", g_erge[idx].title);
            gfx_draw_text_bold(r.x + 12, r.y + 10, top, 17, UI->ink);
            gfx_draw_text(r.x + 12, r.y + 36,
                          playing ? "正在播放 · 点击停止" : "点击播放", 13,
                          playing ? UI->accent : UI->muted);
        }
    }

    ui_btn(L.bot4[0], "上一页", UI_BTN_GHOST, 0, 14);
    char pg[24];
    snprintf(pg, sizeof(pg), "%d / %d", g_erge_page + 1, erge_pages());
    ui_btn(L.bot4[1], pg, UI_BTN_QUIET, 0, 14);
    ui_btn(L.bot4[2], "下一页", UI_BTN_GHOST, 0, 14);
    ui_btn(L.bot4[3], g_erge_cnt > 0 ? "停止播放" : "重新扫描", UI_BTN_PRIMARY, 0, 14);
}
