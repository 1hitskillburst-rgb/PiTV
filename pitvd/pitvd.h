#ifndef PITVD_H
#define PITVD_H

#include <stdbool.h>
#include <stdint.h>
#include <linux/input.h>

#define PITVD_MAX_CONTROLLERS 4
#define PITVD_VIRTUAL_NAME    "PiTV Virtual Input"
#define PITVD_DEFAULT_CONFIG  "/etc/pitv/mapping.conf"
#define PITVD_DEFAULT_SOCK    "/run/pitv/pitvd.sock"
#define PITVD_TICK_HZ         125
#define PITVD_TICK_NS         (1000000000L / PITVD_TICK_HZ)

typedef enum {
    MODE_POINTER = 0,
    MODE_UI      = 1
} pitv_mode_t;

typedef enum {
    DPAD_ARROWS = 0,
    DPAD_TAB    = 1
} pitv_dpad_mode_t;

typedef struct {
    int    deadzone;            /* 0..32767, default 4500 */
    double pointer_speed;       /* pixels/tick at full tilt, default 14.0 */
    double pointer_accel;       /* exponent >= 1.0, default 1.8 */
    double precision_scale;     /* multiplier while LB held, default 0.35 */
    double scroll_speed;        /* ticks/sec scale, default 18.0 */
    int    trigger_threshold;   /* 0..255 (or normalized), default 128 */
    int    guide_hold_ms;       /* hold duration for power menu, default 3000 */
    bool   rumble;              /* rumble on mode switch / power hold */
    pitv_dpad_mode_t dpad_mode; /* default arrows or tab */

    /* Configurable action keycodes (Linux KEY_* or BTN_*) */
    uint16_t key_a_ui;          /* default KEY_ENTER */
    uint16_t key_b_ui;          /* default KEY_ESC */
    uint16_t key_x;             /* default BTN_RIGHT */
    uint16_t key_lt;            /* default KEY_PAGEUP */
    uint16_t key_rt;            /* default KEY_PAGEDOWN */
} pitv_config_t;

typedef struct {
    int32_t min;
    int32_t max;
} axis_range_t;

typedef struct {
    int      fd;
    char     path[280];
    char     name[128];

    /* Normalized axis states (-32768..32767 for sticks, 0..255 for triggers) */
    int32_t  lx;
    int32_t  ly;
    int32_t  rx;
    int32_t  ry;
    int32_t  lt;
    int32_t  rt;
    int32_t  hat_x;
    int32_t  hat_y;

    axis_range_t range_lx;
    axis_range_t range_ly;
    axis_range_t range_rx;
    axis_range_t range_ry;
    axis_range_t range_lt;
    axis_range_t range_rt;

    bool     lb_held;
    bool     rb_held;
    bool     ls_held;
    bool     rs_held;
    bool     lt_active;
    bool     rt_active;
    bool     mode_combo_fired;

    bool     guide_held;
    bool     guide_long_fired;
    uint64_t guide_press_ms;

    bool     ff_supported;
    int      ff_id;
} controller_t;

typedef struct {
    int fd;
} uinput_dev_t;

/* config.c */
void pitv_config_defaults(pitv_config_t *cfg);
int  pitv_config_load(pitv_config_t *cfg, const char *path);
int  pitv_config_parse_line(pitv_config_t *cfg, const char *line);
uint16_t pitv_parse_keycode(const char *name);

/* uinput_dev.c */
int  uinput_create(uinput_dev_t *dev, const char *name);
void uinput_destroy(uinput_dev_t *dev);
void uinput_emit(uinput_dev_t *dev, uint16_t type, uint16_t code, int32_t value);
void uinput_sync(uinput_dev_t *dev);
void uinput_send_key(uinput_dev_t *dev, uint16_t code, int32_t value);
void uinput_tap_key(uinput_dev_t *dev, uint16_t code);
void uinput_tap_combo(uinput_dev_t *dev, uint16_t mod, uint16_t key);
void uinput_move_rel(uinput_dev_t *dev, int32_t dx, int32_t dy);
void uinput_scroll(uinput_dev_t *dev, int32_t wheel_v, int32_t wheel_h);

/* stick math helpers (exposed for unit tests) */
double pitv_calc_pointer_delta(int32_t raw_axis, int deadzone, double speed,
                               double accel, bool precision, double precision_scale);
double pitv_calc_scroll_delta(int32_t raw_axis, int deadzone, double speed);
int32_t pitv_normalize_axis(int32_t val, int32_t min_val, int32_t max_val,
                            int32_t out_min, int32_t out_max);

#endif /* PITVD_H */
