#ifndef TOUCH_INPUT_H
#define TOUCH_INPUT_H

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    TOUCH_NONE = 0,
    TOUCH_DOWN,
    TOUCH_MOVE,
    TOUCH_UP,
    TOUCH_TAP,
    TOUCH_SWIPE_LEFT,
    TOUCH_SWIPE_RIGHT,
    TOUCH_SWIPE_UP,
    TOUCH_SWIPE_DOWN,
    TOUCH_KEY_DOWN,
    TOUCH_KEY_UP
} TouchEventType;

typedef struct {
    TouchEventType type;
    int x;
    int y;
    int start_x;
    int start_y;
    int key_code;
} TouchEvent;

int  touch_init(void);
void touch_shutdown(void);
int  touch_set_grab(int enable);
void touch_set_rotation(int rot);
int  touch_poll(TouchEvent *out_events, int max_events);
void touch_get_state(int *is_down, int *x, int *y);
void touch_get_info(char *dev_path, int dev_path_len,
                    int *min_x, int *max_x, int *min_y, int *max_y);

#ifdef __cplusplus
}
#endif

#endif
