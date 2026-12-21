#ifndef NET_HTTP_H
#define NET_HTTP_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Returns HTTP status code (e.g. 200) on success, or negative on socket/DNS error */
int http_get(const char *url, char *out_buf, size_t out_cap);
int http_post(const char *url, const char *auth_bearer, const char *json_body,
              char *out_buf, size_t out_cap);
int http_post_raw(const char *url, const char *content_type, const void *body,
                  size_t body_len, char *out_buf, size_t out_cap);

#ifdef __cplusplus
}
#endif

#endif
