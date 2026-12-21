#ifndef ELDER_COMMON_H
#define ELDER_COMMON_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Chinese lunar calendar (2020..2035) + 24 solar terms */
void elder_format_lunar(int gy, int gm, int gd, char *out, size_t cap);
void elder_solar_term(int gy, int gm, int gd, char *out, size_t cap);

/* Studio URL & non-blocking TTS speech */
void elder_get_studio_url(char *out, size_t cap);
void elder_speak_text(const char *text);

/* Minimal JSON extractors */
int elder_json_str(const char *json, const char *key, char *out, size_t cap);
int elder_json_int(const char *json, const char *key, int fallback);
float elder_json_float(const char *json, const char *key, float fallback);

/* Shared 16kHz PCM mic recorder via /var/upgrade/mp_cli cap */
typedef void (*ElderRecDoneCb)(const uint8_t *pcm, size_t len, void *userdata);
int  elder_rec_start(int max_sec, ElderRecDoneCb cb, void *userdata);
void elder_rec_stop(int cancel);
int  elder_rec_is_active(void);
int  elder_rec_level(void);
int  elder_rec_elapsed_ms(void);

/* Passive daily safety activity tracker & heartbeat */
void elder_record_activity(const char *action);
void elder_get_last_activity_str(char *out, size_t cap);

#ifdef __cplusplus
}
#endif

#endif
