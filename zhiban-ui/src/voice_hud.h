#ifndef VOICE_HUD_H
#define VOICE_HUD_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void voice_hud_init(void);
void voice_hud_trigger_wakeup(uint64_t now_ms);
void voice_hud_trigger_interrupt(uint64_t now_ms);
void voice_hud_on_hw_button(uint64_t now_ms);
void voice_hud_trigger_abort(void);
/* Returns 1 if overlay state changed / animation needs redraw */
int  voice_hud_tick(uint64_t now_ms);
int  voice_hud_is_active(void);
int  voice_hud_is_session_busy(void);
/* Returns 1 if tap was consumed by the overlay */
int  voice_hud_handle_tap(int x, int y);
void voice_hud_render(uint64_t now_ms);
void voice_hud_get_texts(char *asr, size_t alen, char *tts, size_t tlen);

#ifdef __cplusplus
}
#endif

#endif
