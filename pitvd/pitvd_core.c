#define _POSIX_C_SOURCE 200809L
#include "pitvd.h"

#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

int pitvd_send_osk(pitvd_state_t *st, const char *cmd)
{
    if (!st || !cmd) {
        return -1;
    }
    if (st->osk_hook) {
        st->osk_hook(st->osk_ctx, cmd);
        return 0;
    }
    if (!st->osk_sock_path || !st->osk_sock_path[0]) {
        st->osk_active = false;
        return -1;
    }

    int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        st->osk_active = false;
        return -1;
    }
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if (strlen(st->osk_sock_path) >= sizeof(addr.sun_path)) {
        close(fd);
        st->osk_active = false;
        return -1;
    }
    snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", st->osk_sock_path);
    ssize_t n = sendto(fd, cmd, strlen(cmd), 0,
                       (struct sockaddr *)&addr, sizeof(addr));
    close(fd);
    if (n <= 0) {
        /* Keyboard exited or crashed — self-heal back to normal mode */
        st->osk_active = false;
        return -1;
    }
    return 0;
}

void pitvd_init_controller_slot(controller_t *c)
{
    memset(c, 0, sizeof(*c));
    c->fd = -1;
    c->ff_id = -1;
    c->range_lx = (axis_range_t){ -32768, 32767 };
    c->range_ly = (axis_range_t){ -32768, 32767 };
    c->range_rx = (axis_range_t){ -32768, 32767 };
    c->range_ry = (axis_range_t){ -32768, 32767 };
    c->range_lt = (axis_range_t){ 0, 255 };
    c->range_rt = (axis_range_t){ 0, 255 };
}

static void release_active_key(pitvd_state_t *st, uint16_t *code_slot)
{
    if (*code_slot != 0) {
        uinput_send_key(&st->uinput, *code_slot, 0);
        *code_slot = 0;
    }
}

void pitvd_release_controller_keys(pitvd_state_t *st, controller_t *c)
{
    release_active_key(st, &c->active_a_code);
    release_active_key(st, &c->active_b_code);
    release_active_key(st, &c->active_x_code);
    release_active_key(st, &c->active_lt_code);
    release_active_key(st, &c->active_rt_code);
    release_active_key(st, &c->active_dpad_x_code);
    release_active_key(st, &c->active_dpad_y_code);

    c->lb_held = false;
    c->ls_held = false;
    c->rs_held = false;
    c->lt_active = false;
    c->rt_active = false;
    c->mode_combo_fired = false;
    c->guide_held = false;
    c->guide_long_fired = false;
    c->hat_x = 0;
    c->hat_y = 0;
    c->lx = 0;
    c->ly = 0;
    c->rx = 0;
    c->ry = 0;
}

static void trigger_rumble_hw(const pitvd_state_t *st, const controller_t *c)
{
    struct input_event play;
    if (!st->cfg.rumble || !c->ff_supported || c->ff_id < 0 || c->fd < 0) {
        return;
    }
    memset(&play, 0, sizeof(play));
    play.type  = EV_FF;
    play.code  = (uint16_t)c->ff_id;
    play.value = 1;
    ssize_t n = write(c->fd, &play, sizeof(play));
    (void)n;
}

static void toggle_mode(pitvd_state_t *st, const controller_t *c)
{
    st->mode = (st->mode == MODE_POINTER) ? MODE_UI : MODE_POINTER;
    fprintf(stderr, "pitvd: mode -> %s\n",
            st->mode == MODE_POINTER ? "POINTER" : "UI");
    if (c) {
        trigger_rumble_hw(st, c);
    }
}

static void emit_dpad_axis(pitvd_state_t *st, controller_t *c,
                           bool is_x, int32_t prev, int32_t curr, uint64_t ts_ms)
{
    if (prev == curr) {
        return;
    }
    if (curr != 0) {
        st->last_dpad_ms = ts_ms;
    }

    if (is_x) {
        release_active_key(st, &c->active_dpad_x_code);
        if (curr < 0) {
            if (c->lb_held || st->cfg.dpad_mode == DPAD_TAB) {
                uinput_tap_combo(&st->uinput, KEY_LEFTSHIFT, KEY_TAB);
            } else {
                c->active_dpad_x_code = KEY_LEFT;
                uinput_send_key(&st->uinput, KEY_LEFT, 1);
            }
        } else if (curr > 0) {
            if (c->lb_held || st->cfg.dpad_mode == DPAD_TAB) {
                uinput_tap_key(&st->uinput, KEY_TAB);
            } else {
                c->active_dpad_x_code = KEY_RIGHT;
                uinput_send_key(&st->uinput, KEY_RIGHT, 1);
            }
        }
    } else {
        release_active_key(st, &c->active_dpad_y_code);
        if (curr < 0) {
            uint16_t kc = c->lb_held ? KEY_VOLUMEUP : KEY_UP;
            c->active_dpad_y_code = kc;
            uinput_send_key(&st->uinput, kc, 1);
        } else if (curr > 0) {
            uint16_t kc = c->lb_held ? KEY_VOLUMEDOWN : KEY_DOWN;
            c->active_dpad_y_code = kc;
            uinput_send_key(&st->uinput, kc, 1);
        }
    }
}

static void handle_trigger_bool(pitvd_state_t *st, bool *active_flag,
                                uint16_t *active_slot, uint16_t target_code,
                                bool now_active)
{
    if (now_active == *active_flag) {
        return;
    }
    *active_flag = now_active;
    if (now_active) {
        release_active_key(st, active_slot);
        *active_slot = target_code;
        uinput_send_key(&st->uinput, target_code, 1);
    } else {
        release_active_key(st, active_slot);
    }
}

void pitvd_handle_button(pitvd_state_t *st, controller_t *c,
                         uint16_t code, int32_t value, uint64_t ts_ms)
{
    bool down = (value != 0);

    /* When the snapping on-screen keyboard is active, route face buttons
     * straight to it (sticks still move the mouse; Guide still goes Home). */
    if (st->osk_active && code != BTN_MODE && code != KEY_HOMEPAGE) {
        switch (code) {
        case BTN_SOUTH: /* A -> click if mouse moved recently, else type highlighted key */
            if (!down) {
                if (c->active_a_code != 0) {
                    release_active_key(st, &c->active_a_code);
                }
                return;
            }
            if (st->last_stick_move_ms > st->last_dpad_ms &&
                ts_ms >= st->last_stick_move_ms &&
                (ts_ms - st->last_stick_move_ms) <= 5000ULL) {
                /* Let user click YouTube autofill suggestions / links while OSK stays open */
                release_active_key(st, &c->active_a_code);
                c->active_a_code = BTN_LEFT;
                uinput_send_key(&st->uinput, BTN_LEFT, 1);
                return;
            }
            if (pitvd_send_osk(st, "press") == 0) return;
            break;
        case BTN_X: /* X -> Backspace */
            if (down && pitvd_send_osk(st, "backspace") == 0) return;
            if (!down) return;
            break;
        case BTN_EAST: /* B -> close OSK */
            if (down) {
                (void)pitvd_send_osk(st, "close");
                st->osk_active = false;
            }
            return;
        case BTN_Y: /* Y -> close OSK (self-heal to toggle if already gone) */
            if (down) {
                bool had = (pitvd_send_osk(st, "close") == 0);
                st->osk_active = false;
                if (had) return;
                break;
            }
            return;
        case BTN_START: /* Menu -> Enter (submit search/login) */
            if (down && pitvd_send_osk(st, "enter") == 0) return;
            if (!down) return;
            break;
        case BTN_TL2: /* LT -> toggle Shift */
            if (down && pitvd_send_osk(st, "shift") == 0) return;
            if (!down) return;
            break;
        case BTN_TR2: /* RT -> Space */
            if (down && pitvd_send_osk(st, "space") == 0) return;
            if (!down) return;
            break;
        default:
            break;
        }
    }

    switch (code) {
    case BTN_TL: /* LB */
        c->lb_held = down;
        if (!down && (c->active_dpad_y_code == KEY_VOLUMEUP ||
                      c->active_dpad_y_code == KEY_VOLUMEDOWN)) {
            release_active_key(st, &c->active_dpad_y_code);
        }
        break;

    case BTN_TR: /* RB -> Browser Forward (Alt+Right) */
        if (down) {
            uinput_tap_combo(&st->uinput, KEY_LEFTALT, KEY_RIGHT);
        }
        break;

    case BTN_THUMBL:
        c->ls_held = down;
        if (down && c->rs_held && !c->mode_combo_fired) {
            c->mode_combo_fired = true;
            toggle_mode(st, c);
        } else if (!down && !c->rs_held) {
            c->mode_combo_fired = false;
        }
        break;

    case BTN_THUMBR:
        c->rs_held = down;
        if (down && c->ls_held && !c->mode_combo_fired) {
            c->mode_combo_fired = true;
            toggle_mode(st, c);
        } else if (!down && !c->ls_held) {
            c->mode_combo_fired = false;
        }
        break;

    case BTN_SOUTH: /* A */
        if (down) {
            release_active_key(st, &c->active_a_code);
            if (st->mode == MODE_UI &&
                (st->last_stick_move_ms <= st->last_dpad_ms ||
                 (ts_ms >= st->last_stick_move_ms &&
                  (ts_ms - st->last_stick_move_ms) > 5000ULL))) {
                c->active_a_code = st->cfg.key_a_ui;
            } else {
                c->active_a_code = BTN_LEFT;
            }
            uinput_send_key(&st->uinput, c->active_a_code, 1);
        } else {
            release_active_key(st, &c->active_a_code);
        }
        break;

    case BTN_X: /* Xbox X (Linux BTN_NORTH == 0x133) -> Right click */
        if (down) {
            release_active_key(st, &c->active_x_code);
            c->active_x_code = st->cfg.key_x;
            uinput_send_key(&st->uinput, c->active_x_code, 1);
        } else {
            release_active_key(st, &c->active_x_code);
        }
        break;

    case BTN_EAST: /* B */
        if (down) {
            if (st->mode == MODE_UI) {
                release_active_key(st, &c->active_b_code);
                c->active_b_code = st->cfg.key_b_ui;
                uinput_send_key(&st->uinput, c->active_b_code, 1);
            } else {
                uinput_tap_combo(&st->uinput, KEY_LEFTALT, KEY_LEFT);
            }
        } else {
            release_active_key(st, &c->active_b_code);
        }
        break;

    case BTN_Y: /* Xbox Y (Linux BTN_WEST == 0x134) -> OSK / URL bar */
        if (down) {
            if (c->lb_held) {
                /* Focus browser address bar */
                uinput_tap_combo(&st->uinput, KEY_LEFTCTRL, KEY_L);
            } else {
                /* Toggle wvkbd via labwc Super+K keybind */
                uinput_tap_combo(&st->uinput, KEY_LEFTMETA, KEY_K);
            }
        }
        break;

    case BTN_START: /* Menu -> Return straight Home (Alt+Home) or LB+Menu to close popup tab (Ctrl+W) */
        if (down) {
            if (c->lb_held) {
                uinput_tap_combo(&st->uinput, KEY_LEFTCTRL, KEY_W);
            } else {
                uinput_tap_combo(&st->uinput, KEY_LEFTALT, KEY_HOME);
            }
        }
        break;

    case BTN_SELECT: /* View -> Reload page (hid_microsoft BLE also emits KEY_BACK) */
    case KEY_BACK:
        if (down) {
            uinput_tap_combo(&st->uinput, KEY_LEFTCTRL, KEY_R);
        }
        break;

    case BTN_TL2: /* Digital LT fallback */
        handle_trigger_bool(st, &c->lt_active, &c->active_lt_code, st->cfg.key_lt, down);
        break;

    case BTN_TR2: /* Digital RT fallback */
        handle_trigger_bool(st, &c->rt_active, &c->active_rt_code, st->cfg.key_rt, down);
        break;

    case BTN_MODE:     /* Xbox / Guide button */
    case KEY_HOMEPAGE: /* hid_microsoft BLE Guide keycode */
        if (down) {
            if (!c->guide_held) {
                c->guide_held = true;
                c->guide_long_fired = false;
                c->guide_press_ms = ts_ms;
            }
        } else {
            if (c->guide_held && !c->guide_long_fired) {
                /* Short tap -> Go straight to PiTV Home (destroys current app tab/audio) */
                uinput_tap_combo(&st->uinput, KEY_LEFTALT, KEY_HOME);
            }
            c->guide_held = false;
            c->guide_long_fired = false;
        }
        break;

    default:
        break;
    }
}

void pitvd_handle_abs(pitvd_state_t *st, controller_t *c,
                      uint16_t code, int32_t value, uint64_t ts_ms)
{
    switch (code) {
    case ABS_X:
        c->lx = pitv_normalize_axis(value, c->range_lx.min, c->range_lx.max,
                                    -32768, 32767);
        break;
    case ABS_Y:
        c->ly = pitv_normalize_axis(value, c->range_ly.min, c->range_ly.max,
                                    -32768, 32767);
        break;
    case ABS_RX:
        c->rx = pitv_normalize_axis(value, c->range_rx.min, c->range_rx.max,
                                    -32768, 32767);
        break;
    case ABS_RY:
        c->ry = pitv_normalize_axis(value, c->range_ry.min, c->range_ry.max,
                                    -32768, 32767);
        break;
    case ABS_Z:
        if (c->rstick_on_z_rz) {
            c->rx = pitv_normalize_axis(value, c->range_rx.min, c->range_rx.max,
                                        -32768, 32767);
        } else {
            int32_t norm = pitv_normalize_axis(value, c->range_lt.min,
                                               c->range_lt.max, 0, 255);
            c->lt = norm;
            bool now_act = norm >= st->cfg.trigger_threshold;
            if (st->osk_active) {
                if (now_act && !c->lt_active) (void)pitvd_send_osk(st, "shift");
                c->lt_active = now_act;
            } else {
                handle_trigger_bool(st, &c->lt_active, &c->active_lt_code,
                                    st->cfg.key_lt, now_act);
            }
        }
        break;
    case ABS_RZ:
        if (c->rstick_on_z_rz) {
            c->ry = pitv_normalize_axis(value, c->range_ry.min, c->range_ry.max,
                                        -32768, 32767);
        } else {
            int32_t norm = pitv_normalize_axis(value, c->range_rt.min,
                                               c->range_rt.max, 0, 255);
            c->rt = norm;
            bool now_act = norm >= st->cfg.trigger_threshold;
            if (st->osk_active) {
                if (now_act && !c->rt_active) (void)pitvd_send_osk(st, "space");
                c->rt_active = now_act;
            } else {
                handle_trigger_bool(st, &c->rt_active, &c->active_rt_code,
                                    st->cfg.key_rt, now_act);
            }
        }
        break;
    case ABS_BRAKE: {
        int32_t norm = pitv_normalize_axis(value, c->range_lt.min,
                                           c->range_lt.max, 0, 255);
        c->lt = norm;
        bool now_act = norm >= st->cfg.trigger_threshold;
        if (st->osk_active) {
            if (now_act && !c->lt_active) (void)pitvd_send_osk(st, "shift");
            c->lt_active = now_act;
        } else {
            handle_trigger_bool(st, &c->lt_active, &c->active_lt_code,
                                st->cfg.key_lt, now_act);
        }
        break;
    }
    case ABS_GAS: {
        int32_t norm = pitv_normalize_axis(value, c->range_rt.min,
                                           c->range_rt.max, 0, 255);
        c->rt = norm;
        bool now_act = norm >= st->cfg.trigger_threshold;
        if (st->osk_active) {
            if (now_act && !c->rt_active) (void)pitvd_send_osk(st, "space");
            c->rt_active = now_act;
        } else {
            handle_trigger_bool(st, &c->rt_active, &c->active_rt_code,
                                st->cfg.key_rt, now_act);
        }
        break;
    }
    case ABS_HAT0X: {
        int32_t dir = (value > 0) ? 1 : ((value < 0) ? -1 : 0);
        if (st->osk_active) {
            if (dir != c->hat_x && dir != 0) {
                st->last_dpad_ms = ts_ms;
                (void)pitvd_send_osk(st, dir < 0 ? "left" : "right");
            }
        } else {
            emit_dpad_axis(st, c, true, c->hat_x, dir, ts_ms);
        }
        c->hat_x = dir;
        break;
    }
    case ABS_HAT0Y: {
        int32_t dir = (value > 0) ? 1 : ((value < 0) ? -1 : 0);
        if (st->osk_active) {
            if (dir != c->hat_y && dir != 0) {
                st->last_dpad_ms = ts_ms;
                (void)pitvd_send_osk(st, dir < 0 ? "up" : "down");
            }
        } else {
            emit_dpad_axis(st, c, false, c->hat_y, dir, ts_ms);
        }
        c->hat_y = dir;
        break;
    }
    default:
        break;
    }
}

bool pitvd_any_tick_needed(const pitvd_state_t *st)
{
    int64_t dz2 = (int64_t)st->cfg.deadzone * (int64_t)st->cfg.deadzone;
    for (int i = 0; i < PITVD_MAX_CONTROLLERS; i++) {
        const controller_t *c = &st->ctrls[i];
        if (c->fd < 0) continue;
        if (c->guide_held && !c->guide_long_fired) return true;
        int64_t l2 = (int64_t)c->lx * c->lx + (int64_t)c->ly * c->ly;
        int64_t r2 = (int64_t)c->rx * c->rx + (int64_t)c->ry * c->ry;
        if (l2 > dz2 || r2 > dz2) {
            return true;
        }
    }
    return false;
}

void pitvd_step_ticks(pitvd_state_t *st, uint64_t ticks, uint64_t ts_ms)
{
    double scale = (double)(ticks == 0 ? 1ULL : (ticks > 4ULL ? 4ULL : ticks));
    double dx_sum = 0.0;
    double dy_sum = 0.0;
    double sv_sum = 0.0;
    double sh_sum = 0.0;

    for (int i = 0; i < PITVD_MAX_CONTROLLERS; i++) {
        controller_t *c = &st->ctrls[i];
        if (c->fd < 0) continue;

        /* Check 3-second Guide hold -> Power Menu (labwc Super+P) */
        if (c->guide_held && !c->guide_long_fired &&
            ts_ms >= c->guide_press_ms &&
            (ts_ms - c->guide_press_ms) >= (uint64_t)st->cfg.guide_hold_ms) {
            c->guide_long_fired = true;
            trigger_rumble_hw(st, c);
            uinput_tap_combo(&st->uinput, KEY_LEFTMETA, KEY_P);
        }

        double dx = 0.0, dy = 0.0;
        pitv_calc_pointer_vec(c->lx, c->ly, st->cfg.deadzone,
                              st->cfg.pointer_speed, st->cfg.pointer_accel,
                              c->lb_held, st->cfg.precision_scale, &dx, &dy);
        dx_sum += dx * scale;
        dy_sum += dy * scale;

        double sx = 0.0, sy = 0.0;
        pitv_calc_scroll_vec(c->rx, c->ry, st->cfg.deadzone,
                             st->cfg.scroll_speed, &sx, &sy);
        /* Right stick Y up (negative) scrolls up (positive REL_WHEEL) */
        sv_sum -= sy * scale;
        sh_sum += sx * scale;
    }

    st->ptr_rem_x += dx_sum;
    st->ptr_rem_y += dy_sum;
    int32_t ix = (int32_t)st->ptr_rem_x;
    int32_t iy = (int32_t)st->ptr_rem_y;
    st->ptr_rem_x -= (double)ix;
    st->ptr_rem_y -= (double)iy;
    if (ix != 0 || iy != 0) {
        st->last_stick_move_ms = ts_ms;
    }
    uinput_move_rel(&st->uinput, ix, iy);

    st->scr_rem_v += sv_sum;
    st->scr_rem_h += sh_sum;
    int32_t iv = (int32_t)st->scr_rem_v;
    int32_t ih = (int32_t)st->scr_rem_h;
    st->scr_rem_v -= (double)iv;
    st->scr_rem_h -= (double)ih;
    uinput_scroll(&st->uinput, iv, ih);
}
