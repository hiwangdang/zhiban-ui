#ifndef MIN_INFLATE_H
#define MIN_INFLATE_H

#include <stddef.h>
#include <stdint.h>

/* Raw DEFLATE (RFC1951) inflate into caller buffer. Returns 0 on success, -1 on error. */
int min_inflate(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_cap, size_t *out_len);

#endif
