#ifndef PITVD_H
#define PITVD_H

#include <stdbool.h>
#include <stdint.h>
#include <linux/input.h>

#define PITVD_MAX_CONTROLLERS     4
#define PITVD_VIRTUAL_NAME        "PiTV Virtual Input"
#define PITVD_VIRTUAL_KBD_NAME    "PiTV Virtual Keyboard"
#define PITVD_VIRTUAL_MOUSE_NAME  "PiTV Virtual Mouse"
#define PITVD_DEFAULT_CONFIG      "/etc/pitv/mapping.conf"
#define PITVD_DEFAULT_SOCK    "/run/pitv/pitvd.sock"
#define PITVD_DEFAULT_OSK_SOCK "/run/pitv/osk.sock"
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
    int    deadzone;            /* 0..24000, default 4500 */
    double pointer_speed;       /* pixels/tick at full tilt, default 14.0 */
    double pointer_accel;       /* exponent >= 1.0, default 1.8 */
    double precision_scale;     /* multiplier while LB held, default 0.35 */
    double scroll_speed;        /* scroll notches/tick at full tilt, default 0.14 */
    int    trigger_threshold;   /* 0..255 (normalized), default 128 */
    int    guide_hold_ms;       /* hold duration for power menu, default 3000 */
    bool   rumble;              /* rumble on mode switch / power hold */
    bool   grab;                /* EVIOCGRAB controller evdev to prevent raw event leaks */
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

    bool     triggers_on_brake_gas; /* Xbox BLE hid_microsoft reports ABS_BRAKE/ABS_GAS */
    bool     rstick_on_z_rz;        /* Xbox BLE hid_microsoft reports right stick on ABS_Z/ABS_RZ */

    bool     lb_held;
    bool     ls_held;
    bool     rs_held;
    bool     lt_active;
    bool     rt_active;
    bool     mode_combo_fired;

    /* Per-input active emitted virtual keycodes (prevents stuck keys) */
    uint16_t active_a_code;
    uint16_t active_b_code;
    uint16_t active_x_code;
    uint16_t active_lt_code;
    uint16_t active_rt_code;
    uint16_t active_dpad_x_code;
    uint16_t active_dpad_y_code;

    bool     guide_held;
    bool     guide_long_fired;
    uint64_t guide_press_ms;

    bool     ff_supported;
    int      ff_id;
} controller_t;

typedef void (*uinput_emit_hook_t)(void *ctx, uint16_t type, uint16_t code, int32_t value);
typedef void (*osk_cmd_hook_t)(void *ctx, const char *cmd);

typedef struct {
    int                fd;        /* legacy alias of kbd_fd (>=0 when initialized) */
    int                kbd_fd;
    int                mouse_fd;
    uinput_emit_hook_t emit_hook;
    void              *emit_ctx;
} uinput_dev_t;

typedef struct {
    pitv_config_t  cfg;
    const char    *config_path;
    const char    *sock_path;
    const char    *osk_sock_path;
    uinput_dev_t   uinput;
    controller_t   ctrls[PITVD_MAX_CONTROLLERS];
    pitv_mode_t    mode;
    bool           osk_active;
    osk_cmd_hook_t osk_hook;
    void          *osk_ctx;

    int  epoll_fd;
    int  inotify_fd;
    int  timer_fd;
    int  signal_fd;
    int  ctl_sock_fd;
    bool timer_armed;

    /* Sub-pixel and sub-notch fractional accumulators */
    double ptr_rem_x;
    double ptr_rem_y;
    double scr_rem_v;
    double scr_rem_h;

    /* Track whether user recently aimed with stick vs D-pad in UI mode */
    uint64_t last_stick_move_ms;
    uint64_t last_dpad_ms;
} pitvd_state_t;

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

/* math_util.c */
double pitv_calc_pointer_delta(int32_t raw_axis, int deadzone, double speed,
                               double accel, bool precision, double precision_scale);
double pitv_calc_scroll_delta(int32_t raw_axis, int deadzone, double speed);
void   pitv_calc_pointer_vec(int32_t raw_x, int32_t raw_y, int deadzone, double speed,
                             double accel, bool precision, double precision_scale,
                             double *dx_out, double *dy_out);
void   pitv_calc_scroll_vec(int32_t raw_x, int32_t raw_y, int deadzone, double speed,
                            double *sx_out, double *sy_out);
int32_t pitv_normalize_axis(int32_t val, int32_t min_val, int32_t max_val,
                            int32_t out_min, int32_t out_max);

/* pitvd_core.c (input state machine, shared between pitvd and pitvd-test) */
void pitvd_init_controller_slot(controller_t *c);
void pitvd_release_controller_keys(pitvd_state_t *st, controller_t *c);
void pitvd_handle_button(pitvd_state_t *st, controller_t *c,
                         uint16_t code, int32_t value, uint64_t ts_ms);
void pitvd_handle_abs(pitvd_state_t *st, controller_t *c,
                      uint16_t code, int32_t value, uint64_t ts_ms);
void pitvd_step_ticks(pitvd_state_t *st, uint64_t ticks, uint64_t ts_ms);
bool pitvd_any_tick_needed(const pitvd_state_t *st);
int  pitvd_send_osk(pitvd_state_t *st, const char *cmd);

#endif /* PITVD_H */
