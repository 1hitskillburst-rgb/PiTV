#define _POSIX_C_SOURCE 200809L
#include "pitvd.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/inotify.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/timerfd.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#define MAX_EPOLL_EVENTS 16
#define BITS_PER_LONG    (sizeof(long) * 8)
#define NBITS(x)         ((((x) - 1) / BITS_PER_LONG) + 1)
#define TEST_BIT(bit, arr) \
    (((arr)[(bit) / BITS_PER_LONG] >> ((bit) % BITS_PER_LONG)) & 1UL)

typedef struct {
    pitv_config_t  cfg;
    const char    *config_path;
    const char    *sock_path;
    uinput_dev_t   uinput;
    controller_t   ctrls[PITVD_MAX_CONTROLLERS];
    pitv_mode_t    mode;

    int epoll_fd;
    int inotify_fd;
    int timer_fd;
    int signal_fd;
    int ctl_sock_fd;
    bool timer_armed;

    /* Sub-pixel and sub-notch fractional accumulators */
    double ptr_rem_x;
    double ptr_rem_y;
    double scr_rem_v;
    double scr_rem_h;

    /* Track whether user recently aimed with stick vs D-pad in UI mode */
    uint64_t last_stick_move_ms;
    uint64_t last_dpad_ms;
    uint16_t active_a_code;
} pitvd_state_t;

static uint64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000L);
}

static void init_controller_slot(controller_t *c)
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

static void setup_rumble(controller_t *c)
{
    unsigned long ff_bits[NBITS(FF_MAX)];
    struct ff_effect effect;

    memset(ff_bits, 0, sizeof(ff_bits));
    if (ioctl(c->fd, EVIOCGBIT(EV_FF, sizeof(ff_bits)), ff_bits) < 0) {
        return;
    }
    if (!TEST_BIT(FF_RUMBLE, ff_bits)) {
        return;
    }

    memset(&effect, 0, sizeof(effect));
    effect.type = FF_RUMBLE;
    effect.id   = -1;
    effect.u.rumble.strong_magnitude = 0x3000;
    effect.u.rumble.weak_magnitude   = 0x5000;
    effect.replay.length = 110;
    effect.replay.delay  = 0;

    if (ioctl(c->fd, EVIOCSFF, &effect) == 0) {
        c->ff_supported = true;
        c->ff_id = effect.id;
    }
}

static void trigger_rumble(pitvd_state_t *st, controller_t *c)
{
    struct input_event play;
    ssize_t n;

    if (!st->cfg.rumble || !c->ff_supported || c->ff_id < 0) {
        return;
    }
    memset(&play, 0, sizeof(play));
    play.type  = EV_FF;
    play.code  = (uint16_t)c->ff_id;
    play.value = 1;
    n = write(c->fd, &play, sizeof(play));
    (void)n;
}

static void trigger_rumble_all(pitvd_state_t *st)
{
    for (int i = 0; i < PITVD_MAX_CONTROLLERS; i++) {
        if (st->ctrls[i].fd >= 0) {
            trigger_rumble(st, &st->ctrls[i]);
        }
    }
}

static void close_controller(pitvd_state_t *st, int idx)
{
    controller_t *c = &st->ctrls[idx];
    if (c->fd < 0) {
        return;
    }
    (void)epoll_ctl(st->epoll_fd, EPOLL_CTL_DEL, c->fd, NULL);
    close(c->fd);
    fprintf(stderr, "pitvd: disconnected %s (%s)\n", c->name, c->path);
    init_controller_slot(c);
}

static bool is_gamepad_fd(int fd, char *name_out, size_t name_sz)
{
    unsigned long ev_bits[NBITS(EV_MAX)];
    unsigned long key_bits[NBITS(KEY_MAX)];
    unsigned long abs_bits[NBITS(ABS_MAX)];

    memset(ev_bits, 0, sizeof(ev_bits));
    memset(key_bits, 0, sizeof(key_bits));
    memset(abs_bits, 0, sizeof(abs_bits));

    if (ioctl(fd, EVIOCGNAME(name_sz), name_out) < 0) {
        snprintf(name_out, name_sz, "Unknown Input");
    }
    if (strcmp(name_out, PITVD_VIRTUAL_NAME) == 0) {
        return false;
    }

    if (ioctl(fd, EVIOCGBIT(0, sizeof(ev_bits)), ev_bits) < 0) {
        return false;
    }
    if (!TEST_BIT(EV_KEY, ev_bits) || !TEST_BIT(EV_ABS, ev_bits)) {
        return false;
    }
    if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(key_bits)), key_bits) < 0 ||
        ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(abs_bits)), abs_bits) < 0) {
        return false;
    }

    bool has_gamepad_btn = TEST_BIT(BTN_SOUTH, key_bits) ||
                           TEST_BIT(BTN_GAMEPAD, key_bits);
    bool has_stick = TEST_BIT(ABS_X, abs_bits) && TEST_BIT(ABS_Y, abs_bits);
    return has_gamepad_btn && has_stick;
}

static void query_axis_range(int fd, uint16_t axis, axis_range_t *out)
{
    struct input_absinfo info;
    if (ioctl(fd, EVIOCGABS(axis), &info) == 0 && info.maximum > info.minimum) {
        out->min = info.minimum;
        out->max = info.maximum;
    }
}

static void try_open_device(pitvd_state_t *st, const char *path)
{
    int free_idx = -1;
    int fd;
    char name[128];
    struct epoll_event ev;

    for (int i = 0; i < PITVD_MAX_CONTROLLERS; i++) {
        if (st->ctrls[i].fd >= 0 && strcmp(st->ctrls[i].path, path) == 0) {
            return; /* already open */
        }
        if (st->ctrls[i].fd < 0 && free_idx < 0) {
            free_idx = i;
        }
    }
    if (free_idx < 0) {
        return;
    }

    /* Open RDWR if rumble is enabled so we can upload FF_RUMBLE; fallback RDONLY */
    fd = open(path, O_RDWR | O_NONBLOCK);
    if (fd < 0) {
        fd = open(path, O_RDONLY | O_NONBLOCK);
    }
    if (fd < 0) {
        return;
    }

    if (!is_gamepad_fd(fd, name, sizeof(name))) {
        close(fd);
        return;
    }

    controller_t *c = &st->ctrls[free_idx];
    init_controller_slot(c);
    c->fd = fd;
    snprintf(c->path, sizeof(c->path), "%s", path);
    snprintf(c->name, sizeof(c->name), "%s", name);

    query_axis_range(fd, ABS_X,  &c->range_lx);
    query_axis_range(fd, ABS_Y,  &c->range_ly);
    query_axis_range(fd, ABS_RX, &c->range_rx);
    query_axis_range(fd, ABS_RY, &c->range_ry);
    query_axis_range(fd, ABS_Z,  &c->range_lt);
    query_axis_range(fd, ABS_RZ, &c->range_rt);

    if (st->cfg.rumble) {
        setup_rumble(c);
    }

    memset(&ev, 0, sizeof(ev));
    ev.events  = EPOLLIN;
    ev.data.fd = fd;
    if (epoll_ctl(st->epoll_fd, EPOLL_CTL_ADD, fd, &ev) < 0) {
        close(fd);
        init_controller_slot(c);
        return;
    }

    fprintf(stderr, "pitvd: connected %s (%s)%s\n",
            c->name, c->path, c->ff_supported ? " [rumble]" : "");
}

static void scan_input_dir(pitvd_state_t *st)
{
    DIR *dir = opendir("/dev/input");
    struct dirent *ent;

    if (!dir) {
        return;
    }

    while ((ent = readdir(dir)) != NULL) {
        if (strncmp(ent->d_name, "event", 5) == 0) {
            char path[280];
            snprintf(path, sizeof(path), "/dev/input/%s", ent->d_name);
            try_open_device(st, path);
        }
    }
    closedir(dir);
}

static bool any_tick_needed(pitvd_state_t *st)
{
    int dz = st->cfg.deadzone;
    for (int i = 0; i < PITVD_MAX_CONTROLLERS; i++) {
        controller_t *c = &st->ctrls[i];
        if (c->fd < 0) continue;
        if (c->guide_held && !c->guide_long_fired) return true;
        if (abs(c->lx) > dz || abs(c->ly) > dz ||
            abs(c->rx) > dz || abs(c->ry) > dz) {
            return true;
        }
    }
    return false;
}

static void update_timer(pitvd_state_t *st)
{
    bool needed = any_tick_needed(st);
    struct itimerspec its;

    if (needed == st->timer_armed) {
        return;
    }

    memset(&its, 0, sizeof(its));
    if (needed) {
        its.it_interval.tv_sec  = 0;
        its.it_interval.tv_nsec = PITVD_TICK_NS;
        its.it_value.tv_sec     = 0;
        its.it_value.tv_nsec    = PITVD_TICK_NS;
    }
    if (timerfd_settime(st->timer_fd, 0, &its, NULL) == 0) {
        st->timer_armed = needed;
    }
}

static void emit_dpad_axis(pitvd_state_t *st, controller_t *c,
                           bool is_x, int32_t prev, int32_t curr)
{
    if (prev == curr) {
        return;
    }
    if (curr != 0) {
        st->last_dpad_ms = now_ms();
    }

    if (is_x) {
        /* Release old */
        if (prev < 0) {
            if (c->lb_held || st->cfg.dpad_mode == DPAD_TAB) {
                uinput_send_key(&st->uinput, KEY_TAB, 0);
                uinput_send_key(&st->uinput, KEY_LEFTSHIFT, 0);
            } else {
                uinput_send_key(&st->uinput, KEY_LEFT, 0);
            }
        } else if (prev > 0) {
            if (c->lb_held || st->cfg.dpad_mode == DPAD_TAB) {
                uinput_send_key(&st->uinput, KEY_TAB, 0);
            } else {
                uinput_send_key(&st->uinput, KEY_RIGHT, 0);
            }
        }
        /* Press new */
        if (curr < 0) {
            if (c->lb_held || st->cfg.dpad_mode == DPAD_TAB) {
                uinput_tap_combo(&st->uinput, KEY_LEFTSHIFT, KEY_TAB);
            } else {
                uinput_send_key(&st->uinput, KEY_LEFT, 1);
            }
        } else if (curr > 0) {
            if (c->lb_held || st->cfg.dpad_mode == DPAD_TAB) {
                uinput_tap_key(&st->uinput, KEY_TAB);
            } else {
                uinput_send_key(&st->uinput, KEY_RIGHT, 1);
            }
        }
    } else {
        /* Y axis: LB + Up/Down -> Volume */
        if (prev < 0) {
            uinput_send_key(&st->uinput,
                            c->lb_held ? KEY_VOLUMEUP : KEY_UP, 0);
        } else if (prev > 0) {
            uinput_send_key(&st->uinput,
                            c->lb_held ? KEY_VOLUMEDOWN : KEY_DOWN, 0);
        }

        if (curr < 0) {
            uinput_send_key(&st->uinput,
                            c->lb_held ? KEY_VOLUMEUP : KEY_UP, 1);
        } else if (curr > 0) {
            uinput_send_key(&st->uinput,
                            c->lb_held ? KEY_VOLUMEDOWN : KEY_DOWN, 1);
        }
    }
}

static void toggle_mode(pitvd_state_t *st, controller_t *c)
{
    st->mode = (st->mode == MODE_POINTER) ? MODE_UI : MODE_POINTER;
    fprintf(stderr, "pitvd: mode -> %s\n",
            st->mode == MODE_POINTER ? "POINTER" : "UI");
    if (c) {
        trigger_rumble(st, c);
    } else {
        trigger_rumble_all(st);
    }
}

static void handle_button(pitvd_state_t *st, controller_t *c,
                          uint16_t code, int32_t value)
{
    bool down = (value != 0);

    switch (code) {
    case BTN_TL: /* LB */
        c->lb_held = down;
        break;
    case BTN_TR: /* RB */
        c->rb_held = down;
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
            if (st->mode == MODE_UI &&
                st->last_stick_move_ms <= st->last_dpad_ms) {
                st->active_a_code = st->cfg.key_a_ui;
            } else if (st->mode == MODE_UI &&
                       (now_ms() - st->last_stick_move_ms) > 2000ULL) {
                st->active_a_code = st->cfg.key_a_ui;
            } else {
                st->active_a_code = BTN_LEFT;
            }
            uinput_send_key(&st->uinput, st->active_a_code, 1);
        } else {
            uint16_t code_rel = st->active_a_code ? st->active_a_code :
                (st->mode == MODE_UI ? st->cfg.key_a_ui : BTN_LEFT);
            uinput_send_key(&st->uinput, code_rel, 0);
            st->active_a_code = 0;
        }
        break;

    case BTN_WEST: /* X */
        uinput_send_key(&st->uinput, st->cfg.key_x, down ? 1 : 0);
        break;

    case BTN_EAST: /* B */
        if (st->mode == MODE_UI) {
            uinput_send_key(&st->uinput, st->cfg.key_b_ui, down ? 1 : 0);
        } else if (down) {
            uinput_tap_combo(&st->uinput, KEY_LEFTALT, KEY_LEFT);
        }
        break;

    case BTN_NORTH: /* Y */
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

    case BTN_START: /* Menu -> Launcher Home */
        if (down) {
            uinput_tap_combo(&st->uinput, KEY_LEFTALT, KEY_HOME);
        }
        break;

    case BTN_SELECT: /* View -> Reload page */
        if (down) {
            uinput_tap_combo(&st->uinput, KEY_LEFTCTRL, KEY_R);
        }
        break;

    case BTN_TL2: /* Digital LT fallback */
        uinput_send_key(&st->uinput, st->cfg.key_lt, down ? 1 : 0);
        break;

    case BTN_TR2: /* Digital RT fallback */
        uinput_send_key(&st->uinput, st->cfg.key_rt, down ? 1 : 0);
        break;

    case BTN_MODE: /* Xbox / Guide button */
        if (down) {
            if (!c->guide_held) {
                c->guide_held = true;
                c->guide_long_fired = false;
                c->guide_press_ms = now_ms();
            }
        } else {
            if (c->guide_held && !c->guide_long_fired) {
                /* Short tap -> Toggle PiTV Overlay (labwc Super+G) */
                uinput_tap_combo(&st->uinput, KEY_LEFTMETA, KEY_G);
            }
            c->guide_held = false;
            c->guide_long_fired = false;
        }
        break;

    default:
        break;
    }
}

static void handle_abs(pitvd_state_t *st, controller_t *c,
                       uint16_t code, int32_t value)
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
    case ABS_Z: {
        int32_t norm = pitv_normalize_axis(value, c->range_lt.min,
                                           c->range_lt.max, 0, 255);
        bool active = (norm >= st->cfg.trigger_threshold);
        c->lt = norm;
        if (active != c->lt_active) {
            c->lt_active = active;
            uinput_send_key(&st->uinput, st->cfg.key_lt, active ? 1 : 0);
        }
        break;
    }
    case ABS_RZ: {
        int32_t norm = pitv_normalize_axis(value, c->range_rt.min,
                                           c->range_rt.max, 0, 255);
        bool active = (norm >= st->cfg.trigger_threshold);
        c->rt = norm;
        if (active != c->rt_active) {
            c->rt_active = active;
            uinput_send_key(&st->uinput, st->cfg.key_rt, active ? 1 : 0);
        }
        break;
    }
    case ABS_HAT0X: {
        int32_t dir = (value > 0) ? 1 : ((value < 0) ? -1 : 0);
        emit_dpad_axis(st, c, true, c->hat_x, dir);
        c->hat_x = dir;
        break;
    }
    case ABS_HAT0Y: {
        int32_t dir = (value > 0) ? 1 : ((value < 0) ? -1 : 0);
        emit_dpad_axis(st, c, false, c->hat_y, dir);
        c->hat_y = dir;
        break;
    }
    default:
        break;
    }
}

static void process_controller_events(pitvd_state_t *st, int idx)
{
    struct input_event evs[32];
    controller_t *c = &st->ctrls[idx];

    for (;;) {
        ssize_t n = read(c->fd, evs, sizeof(evs));
        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                break;
            }
            close_controller(st, idx);
            return;
        }
        if (n == 0) {
            close_controller(st, idx);
            return;
        }

        size_t count = (size_t)n / sizeof(struct input_event);
        for (size_t i = 0; i < count; i++) {
            if (evs[i].type == EV_KEY) {
                handle_button(st, c, evs[i].code, evs[i].value);
            } else if (evs[i].type == EV_ABS) {
                handle_abs(st, c, evs[i].code, evs[i].value);
            }
        }
    }
}

static void process_tick(pitvd_state_t *st)
{
    uint64_t expirations = 0;
    ssize_t n = read(st->timer_fd, &expirations, sizeof(expirations));
    (void)n;

    uint64_t now = now_ms();
    double dx_sum = 0.0;
    double dy_sum = 0.0;
    double sv_sum = 0.0;
    double sh_sum = 0.0;

    for (int i = 0; i < PITVD_MAX_CONTROLLERS; i++) {
        controller_t *c = &st->ctrls[i];
        if (c->fd < 0) continue;

        /* Check 3-second Guide hold -> Power Menu (labwc Super+P) */
        if (c->guide_held && !c->guide_long_fired &&
            (now - c->guide_press_ms) >= (uint64_t)st->cfg.guide_hold_ms) {
            c->guide_long_fired = true;
            trigger_rumble(st, c);
            uinput_tap_combo(&st->uinput, KEY_LEFTMETA, KEY_P);
        }

        dx_sum += pitv_calc_pointer_delta(c->lx, st->cfg.deadzone,
                                          st->cfg.pointer_speed,
                                          st->cfg.pointer_accel,
                                          c->lb_held,
                                          st->cfg.precision_scale);
        dy_sum += pitv_calc_pointer_delta(c->ly, st->cfg.deadzone,
                                          st->cfg.pointer_speed,
                                          st->cfg.pointer_accel,
                                          c->lb_held,
                                          st->cfg.precision_scale);

        /* Right stick Y up (negative) scrolls up (positive REL_WHEEL) */
        sv_sum -= pitv_calc_scroll_delta(c->ry, st->cfg.deadzone,
                                         st->cfg.scroll_speed);
        sh_sum += pitv_calc_scroll_delta(c->rx, st->cfg.deadzone,
                                         st->cfg.scroll_speed);
    }

    st->ptr_rem_x += dx_sum;
    st->ptr_rem_y += dy_sum;
    int32_t ix = (int32_t)st->ptr_rem_x;
    int32_t iy = (int32_t)st->ptr_rem_y;
    st->ptr_rem_x -= (double)ix;
    st->ptr_rem_y -= (double)iy;
    if (ix != 0 || iy != 0) {
        st->last_stick_move_ms = now;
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

static void process_inotify(pitvd_state_t *st)
{
    char buf[2048];
    for (;;) {
        ssize_t n = read(st->inotify_fd, buf, sizeof(buf));
        if (n <= 0) {
            break;
        }
        ssize_t off = 0;
        while (off < n) {
            struct inotify_event *ev = (struct inotify_event *)(buf + off);
            if (ev->len > 0 && strncmp(ev->name, "event", 5) == 0) {
                char path[280];
                snprintf(path, sizeof(path), "/dev/input/%s", ev->name);
                if (ev->mask & (IN_CREATE | IN_ATTRIB)) {
                    try_open_device(st, path);
                } else if (ev->mask & IN_DELETE) {
                    for (int i = 0; i < PITVD_MAX_CONTROLLERS; i++) {
                        if (st->ctrls[i].fd >= 0 &&
                            strcmp(st->ctrls[i].path, path) == 0) {
                            close_controller(st, i);
                        }
                    }
                }
            }
            off += (ssize_t)sizeof(struct inotify_event) + (ssize_t)ev->len;
        }
    }
}

static int setup_ctl_socket(const char *sock_path)
{
    struct sockaddr_un addr;
    int fd;

    if (!sock_path || !*sock_path) {
        return -1;
    }

    /* Ensure parent dir (/run/pitv) exists if default */
    (void)mkdir("/run/pitv", 0755);
    (void)unlink(sock_path);

    fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        return -1;
    }

    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if (strlen(sock_path) >= sizeof(addr.sun_path)) {
        close(fd);
        return -1;
    }
    snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", sock_path);

    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(fd);
        return -1;
    }
    /* Allow pitv user/group (systemd RuntimeDirectoryGroup=pitv) to send mode cmds */
    (void)chmod(sock_path, 0666);
    return fd;
}

static void process_ctl_socket(pitvd_state_t *st)
{
    char buf[64];
    for (;;) {
        ssize_t n = recv(st->ctl_sock_fd, buf, sizeof(buf) - 1, 0);
        if (n <= 0) {
            break;
        }
        buf[n] = '\0';
        if (strncmp(buf, "ui", 2) == 0) {
            if (st->mode != MODE_UI) {
                st->mode = MODE_UI;
                trigger_rumble_all(st);
            }
        } else if (strncmp(buf, "pointer", 7) == 0) {
            if (st->mode != MODE_POINTER) {
                st->mode = MODE_POINTER;
                trigger_rumble_all(st);
            }
        } else if (strncmp(buf, "toggle", 6) == 0) {
            toggle_mode(st, NULL);
        } else if (strncmp(buf, "reload", 6) == 0) {
            (void)pitv_config_load(&st->cfg, st->config_path);
        }
    }
}

static bool process_signal(pitvd_state_t *st)
{
    struct signalfd_siginfo si;
    ssize_t n = read(st->signal_fd, &si, sizeof(si));
    if (n != sizeof(si)) {
        return true;
    }

    switch (si.ssi_signo) {
    case SIGINT:
    case SIGTERM:
        return false;
    case SIGHUP:
        fprintf(stderr, "pitvd: reloading config %s\n", st->config_path);
        (void)pitv_config_load(&st->cfg, st->config_path);
        break;
    case SIGUSR1:
        if (st->mode != MODE_UI) {
            st->mode = MODE_UI;
            trigger_rumble_all(st);
        }
        break;
    case SIGUSR2:
        if (st->mode != MODE_POINTER) {
            st->mode = MODE_POINTER;
            trigger_rumble_all(st);
        }
        break;
    default:
        break;
    }
    return true;
}

int main(int argc, char **argv)
{
    pitvd_state_t st;
    sigset_t mask;
    struct epoll_event ev;
    struct epoll_event events[MAX_EPOLL_EVENTS];
    bool running = true;

    memset(&st, 0, sizeof(st));
    st.config_path = PITVD_DEFAULT_CONFIG;
    st.sock_path   = PITVD_DEFAULT_SOCK;
    st.ctl_sock_fd = -1;
    st.mode = MODE_UI; /* Starts on PiTV Launcher */
    for (int i = 0; i < PITVD_MAX_CONTROLLERS; i++) {
        init_controller_slot(&st.ctrls[i]);
    }

    for (int i = 1; i < argc; i++) {
        if ((strcmp(argv[i], "-c") == 0 || strcmp(argv[i], "--config") == 0) &&
            i + 1 < argc) {
            st.config_path = argv[++i];
        } else if ((strcmp(argv[i], "-s") == 0 || strcmp(argv[i], "--sock") == 0) &&
                   i + 1 < argc) {
            st.sock_path = argv[++i];
        } else if (strcmp(argv[i], "--pointer") == 0) {
            st.mode = MODE_POINTER;
        } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            printf("Usage: %s [-c /etc/pitv/mapping.conf] [-s /run/pitv/pitvd.sock] [--pointer]\n", argv[0]);
            return 0;
        }
    }

    if (pitv_config_load(&st.cfg, st.config_path) < 0) {
        fprintf(stderr, "pitvd: warning: failed loading %s, using defaults\n",
                st.config_path);
    }

    if (uinput_create(&st.uinput, PITVD_VIRTUAL_NAME) < 0) {
        perror("pitvd: uinput_create (/dev/uinput)");
        return 1;
    }

    st.epoll_fd = epoll_create1(EPOLL_CLOEXEC);
    if (st.epoll_fd < 0) {
        perror("pitvd: epoll_create1");
        uinput_destroy(&st.uinput);
        return 1;
    }

    sigemptyset(&mask);
    sigaddset(&mask, SIGINT);
    sigaddset(&mask, SIGTERM);
    sigaddset(&mask, SIGHUP);
    sigaddset(&mask, SIGUSR1);
    sigaddset(&mask, SIGUSR2);
    if (sigprocmask(SIG_BLOCK, &mask, NULL) < 0) {
        perror("pitvd: sigprocmask");
        uinput_destroy(&st.uinput);
        return 1;
    }

    st.signal_fd = signalfd(-1, &mask, SFD_NONBLOCK | SFD_CLOEXEC);
    st.timer_fd  = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
    st.inotify_fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);

    if (st.signal_fd < 0 || st.timer_fd < 0 || st.inotify_fd < 0) {
        perror("pitvd: fd init");
        uinput_destroy(&st.uinput);
        return 1;
    }

    (void)inotify_add_watch(st.inotify_fd, "/dev/input",
                            IN_CREATE | IN_ATTRIB | IN_DELETE);

    int fds[3] = { st.signal_fd, st.timer_fd, st.inotify_fd };
    for (int i = 0; i < 3; i++) {
        memset(&ev, 0, sizeof(ev));
        ev.events  = EPOLLIN;
        ev.data.fd = fds[i];
        if (epoll_ctl(st.epoll_fd, EPOLL_CTL_ADD, fds[i], &ev) < 0) {
            perror("pitvd: epoll_ctl");
            uinput_destroy(&st.uinput);
            return 1;
        }
    }

    st.ctl_sock_fd = setup_ctl_socket(st.sock_path);
    if (st.ctl_sock_fd >= 0) {
        memset(&ev, 0, sizeof(ev));
        ev.events  = EPOLLIN;
        ev.data.fd = st.ctl_sock_fd;
        (void)epoll_ctl(st.epoll_fd, EPOLL_CTL_ADD, st.ctl_sock_fd, &ev);
    }

    scan_input_dir(&st);
    fprintf(stderr, "pitvd: ready (mode=%s)\n",
            st.mode == MODE_UI ? "UI" : "POINTER");

    while (running) {
        int nfds = epoll_wait(st.epoll_fd, events, MAX_EPOLL_EVENTS, -1);
        if (nfds < 0) {
            if (errno == EINTR) continue;
            perror("pitvd: epoll_wait");
            break;
        }

        for (int i = 0; i < nfds; i++) {
            int fd = events[i].data.fd;
            if (fd == st.signal_fd) {
                running = process_signal(&st);
            } else if (fd == st.timer_fd) {
                process_tick(&st);
            } else if (fd == st.inotify_fd) {
                process_inotify(&st);
            } else if (st.ctl_sock_fd >= 0 && fd == st.ctl_sock_fd) {
                process_ctl_socket(&st);
            } else {
                for (int c = 0; c < PITVD_MAX_CONTROLLERS; c++) {
                    if (st.ctrls[c].fd == fd) {
                        process_controller_events(&st, c);
                        break;
                    }
                }
            }
        }
        update_timer(&st);
    }

    for (int i = 0; i < PITVD_MAX_CONTROLLERS; i++) {
        close_controller(&st, i);
    }
    if (st.ctl_sock_fd >= 0) {
        close(st.ctl_sock_fd);
        (void)unlink(st.sock_path);
    }
    close(st.inotify_fd);
    close(st.timer_fd);
    close(st.signal_fd);
    close(st.epoll_fd);
    uinput_destroy(&st.uinput);
    return 0;
}
