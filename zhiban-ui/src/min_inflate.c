/* Minimal raw DEFLATE (RFC1951) decoder, fixed + dynamic Huffman, no dynamic allocation. */
#include "min_inflate.h"

typedef struct {
    const uint8_t *src;
    size_t len, pos;
    uint32_t bitbuf;
    int bitcnt;
    uint8_t *dst;
    size_t dcap, dlen;
} Inf;

static int get_bit(Inf *s) {
    if (s->bitcnt == 0) {
        if (s->pos >= s->len) return -1;
        s->bitbuf = s->src[s->pos++];
        s->bitcnt = 8;
    }
    int b = (int)(s->bitbuf & 1);
    s->bitbuf >>= 1;
    s->bitcnt--;
    return b;
}

static int get_bits(Inf *s, int n) {
    int v = 0;
    for (int i = 0; i < n; i++) {
        int b = get_bit(s);
        if (b < 0) return -1;
        v |= (b << i);
    }
    return v;
}

static int put_byte(Inf *s, uint8_t b) {
    if (s->dlen >= s->dcap) return -1;
    s->dst[s->dlen++] = b;
    return 0;
}

typedef struct {
    int count[16];
    int sym[288];
} Huff;

static int build_huff(Huff *h, const uint8_t *lens, int n) {
    for (int i = 0; i < 16; i++) h->count[i] = 0;
    for (int i = 0; i < n; i++) h->count[lens[i]]++;
    h->count[0] = 0;
    int offs[16], sum = 0;
    for (int i = 1; i < 16; i++) {
        offs[i] = sum;
        sum += h->count[i];
    }
    for (int i = 0; i < n; i++) {
        if (lens[i]) h->sym[offs[lens[i]]++] = i;
    }
    return 0;
}

static int decode_sym(Inf *s, const Huff *h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len <= 15; len++) {
        int b = get_bit(s);
        if (b < 0) return -1;
        code |= b;
        int cnt = h->count[len];
        if (code - cnt < first) return h->sym[index + (code - first)];
        index += cnt;
        first = (first + cnt) << 1;
        code <<= 1;
    }
    return -1;
}

static const uint16_t LEN_BASE[29] = {
    3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258
};
static const uint8_t LEN_EXTRA[29] = {
    0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0
};
static const uint16_t DIST_BASE[30] = {
    1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577
};
static const uint8_t DIST_EXTRA[30] = {
    0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13
};
static const uint8_t CL_ORDER[19] = {
    16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15
};

int min_inflate(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_cap, size_t *out_len) {
    Inf s = {src, src_len, 0, 0, 0, dst, dst_cap, 0};
    static const uint8_t dlen[288] = {
        8,8,8,8,8,8,8,8,8,8,8,8,8,8,8,8,
        8,8,8,8,8,8,8,8,8,8,8,8,8,8,8,8,
        8,8,8,8,8,8,8,8,8,8,8,8,8,8,8,8,
        8,8,8,8,8,8,8,8,8,8,8,8,8,8,8,8,
        8,8,8,8,8,8,8,8,8,8,8,8,8,8,8,8,
        8,8,8,8,8,8,8,8,8,8,8,8,8,8,8,8,
        8,8,8,8,8,8,8,8,8,8,8,8,8,8,8,8,
        8,8,8,8,8,8,8,8,8,8,8,8,8,8,8,8,
        8,8,8,8,8,8,8,8,8,8,8,8,8,8,8,8,
        9,9,9,9,9,9,9,9,9,9,9,9,9,9,9,9,
        9,9,9,9,9,9,9,9,9,9,9,9,9,9,9,9,
        9,9,9,9,9,9,9,9,9,9,9,9,9,9,9,9,
        9,9,9,9,9,9,9,9,9,9,9,9,9,9,9,9,
        9,9,9,9,9,9,9,9,9,9,9,9,9,9,9,9,
        9,9,9,9,9,9,9,9,9,9,9,9,9,9,9,9,
        9,9,9,9,9,9,9,9,9,9,9,9,9,9,9,9,
        7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,
        7,7,7,7,7,7,7,7,8,8,8,8,8,8,8,8,
    };
    static const uint8_t ddist[32] = {5,5,5,5,5,5,5,5,5,5,5,5,5,5,5,5,5,5,5,5,5,5,5,5,5,5,5,5,5,5,5,5};
    Huff lit_fixed, dist_fixed;
    build_huff(&lit_fixed, dlen, 288);
    build_huff(&dist_fixed, ddist, 32);

    int final = 0;
    while (!final) {
        int b = get_bit(&s);
        if (b < 0) return -1;
        final = b;
        int type = get_bits(&s, 2);
        if (type < 0) return -1;
        if (type == 0) {
            s.bitbuf = 0; s.bitcnt = 0; /* align to byte */
            int len = get_bits(&s, 16), nlen = get_bits(&s, 16);
            if (len < 0 || nlen < 0 || (len ^ nlen) != 0xFFFF) return -1;
            for (int i = 0; i < len; i++) {
                int v = get_bits(&s, 8);
                if (v < 0 || put_byte(&s, (uint8_t)v)) return -1;
            }
        } else if (type == 1 || type == 2) {
            Huff lit, dist;
            if (type == 1) { lit = lit_fixed; dist = dist_fixed; }
            else {
                int hlit = get_bits(&s, 5), hdist = get_bits(&s, 5), hclen = get_bits(&s, 4);
                if (hlit < 0 || hdist < 0 || hclen < 0) return -1;
                hlit += 257; hdist += 1; hclen += 4;
                uint8_t cl[19] = {0};
                for (int i = 0; i < hclen; i++) {
                    int v = get_bits(&s, 3);
                    if (v < 0) return -1;
                    cl[CL_ORDER[i]] = (uint8_t)v;
                }
                Huff ch;
                build_huff(&ch, cl, 19);
                uint8_t lens[288 + 32] = {0};
                int total = hlit + hdist, i = 0;
                while (i < total) {
                    int sym = decode_sym(&s, &ch);
                    if (sym < 0) return -1;
                    if (sym < 16) lens[i++] = (uint8_t)sym;
                    else if (sym == 16) {
                        if (i == 0) return -1;
                        int rep = get_bits(&s, 2);
                        if (rep < 0) return -1;
                        rep += 3;
                        uint8_t prev = lens[i - 1];
                        while (rep-- > 0 && i < total) lens[i++] = prev;
                    } else if (sym == 17 || sym == 18) {
                        int rep = get_bits(&s, sym == 17 ? 3 : 7);
                        if (rep < 0) return -1;
                        rep += (sym == 17 ? 3 : 11);
                        while (rep-- > 0 && i < total) lens[i++] = 0;
                    } else return -1;
                }
                build_huff(&lit, lens, hlit);
                build_huff(&dist, lens + hlit, hdist);
            }
            for (;;) {
                int sym = decode_sym(&s, &lit);
                if (sym < 0) return -1;
                if (sym == 256) break;
                if (sym < 256) {
                    if (put_byte(&s, (uint8_t)sym)) return -1;
                } else {
                    sym -= 257;
                    if (sym >= 29) return -1;
                    int e = get_bits(&s, LEN_EXTRA[sym]);
                    if (e < 0) return -1;
                    int length = LEN_BASE[sym] + e;
                    int ds = decode_sym(&s, &dist);
                    if (ds < 0 || ds >= 30) return -1;
                    int de = get_bits(&s, DIST_EXTRA[ds]);
                    if (de < 0) return -1;
                    int distance = DIST_BASE[ds] + de;
                    if (distance > (int)s.dlen) return -1;
                    for (int k = 0; k < length; k++) {
                        if (put_byte(&s, s.dst[s.dlen - distance])) return -1;
                    }
                }
            }
        } else return -1;
    }
    if (out_len) *out_len = s.dlen;
    return 0;
}
