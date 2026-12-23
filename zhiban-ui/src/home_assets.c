/* Decode compressed cartoon home assets into RGB565 buffers at startup. */
#include "home_assets.h"
#include "min_inflate.h"
#include <stdlib.h>
#include <string.h>

static uint8_t s_raw[HOME_RAW_SIZE];
static const uint16_t *s_items[10];
static int s_ready = 0;

static int b64_val(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

int home_assets_init(void) {
    if (s_ready) return 0;
    size_t n = strlen(g_home_b64);
    size_t zlen = (n * 3) / 4;
    uint8_t *z = (uint8_t *)malloc(zlen + 4);
    if (!z) return -1;
    size_t di = 0;
    int acc = 0, bits = 0;
    for (size_t i = 0; i < n; i++) {
        int v = b64_val(g_home_b64[i]);
        if (v < 0) continue;
        acc = (acc << 6) | v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            z[di++] = (uint8_t)((acc >> bits) & 0xFF);
        }
    }
    size_t out_len = 0;
    int rc = min_inflate(z, di, s_raw, sizeof(s_raw), &out_len);
    free(z);
    if (rc != 0 || out_len != HOME_RAW_SIZE) return -1;
    size_t off = 0;
    int idx = 0;
    s_items[idx++] = (const uint16_t *)(s_raw + off);
    off += HOME_BG_W * HOME_BG_H * 2;
    for (int i = 0; i < 8; i++) {
        s_items[idx++] = (const uint16_t *)(s_raw + off);
        off += HOME_ICON_W * HOME_ICON_H * 2;
    }
    s_items[idx++] = (const uint16_t *)(s_raw + off);
    s_ready = 1;
    return 0;
}

const uint16_t *home_assets_get(int idx) {
    if (!s_ready || idx < 0 || idx >= 10) return NULL;
    return s_items[idx];
}
