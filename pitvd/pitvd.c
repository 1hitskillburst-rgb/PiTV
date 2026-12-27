#define _POSIX_C_SOURCE 200809L
#include "pitvd.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <libgen.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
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

static uint64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000L);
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

static void trigger_rumble_all(pitvd_state_t *st)
{
    if (!st->cfg.rumble) return;
    for (int i = 0; i < PITVD_MAX_CONTROLLERS; i++) {
        controller_t *c = &st->ctrls[i];
        if (c->fd >= 0 && c->ff_supported && c->ff_id >= 0) {
            struct input_event play;
            memset(&play, 0, sizeof(play));
            play.type  = EV_FF;
            play.code  = (uint16_t)c->ff_id;
            play.value = 1;
            ssize_t n = write(c->fd, &play, sizeof(play));
            (void)n;
        }
    }
}

static void close_controller(pitvd_state_t *st, int idx)
{
    controller_t *c = &st->ctrls[idx];
    if (c->fd < 0) {
        return;
    }
    pitvd_release_controller_keys(st, c);
    (void)epoll_ctl(st->epoll_fd, EPOLL_CTL_DEL, c->fd, NULL);
    (void)ioctl(c->fd, EVIOCGRAB, 0);
    close(c->fd);
    fprintf(stderr, "pitvd: disconnected %s (%s)\n", c->name, c->path);
    pitvd_init_controller_slot(c);
}

static bool is_gamepad_fd(int fd, char *name_out, size_t name_sz,
                          unsigned long *abs_bits_out)
{
    unsigned long ev_bits[NBITS(EV_MAX)];
    unsigned long key_bits[NBITS(KEY_MAX)];

    memset(ev_bits, 0, sizeof(ev_bits));
    memset(key_bits, 0, sizeof(key_bits));
    memset(abs_bits_out, 0, sizeof(unsigned long) * NBITS(ABS_MAX));

    if (ioctl(fd, EVIOCGNAME(name_sz), name_out) < 0) {
        snprintf(name_out, name_sz, "Unknown Input");
    }
    if (strcmp(name_out, PITVD_VIRTUAL_NAME) == 0 ||
        strcmp(name_out, PITVD_VIRTUAL_KBD_NAME) == 0 ||
        strcmp(name_out, PITVD_VIRTUAL_MOUSE_NAME) == 0) {
        return false;
    }

    if (ioctl(fd, EVIOCGBIT(0, sizeof(ev_bits)), ev_bits) < 0) {
        return false;
    }
    if (!TEST_BIT(EV_KEY, ev_bits) || !TEST_BIT(EV_ABS, ev_bits)) {
        return false;
    }
    if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(key_bits)), key_bits) < 0 ||
        ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(unsigned long) * NBITS(ABS_MAX)), abs_bits_out) < 0) {
        return false;
    }

    bool has_gamepad_btn = TEST_BIT(BTN_SOUTH, key_bits);
    bool has_stick = TEST_BIT(ABS_X, abs_bits_out) && TEST_BIT(ABS_Y, abs_bits_out);
    return has_gamepad_btn && has_stick;
}

static bool query_axis_info(int fd, uint16_t axis, axis_range_t *out, int32_t *cur_val)
{
    struct input_absinfo info;
    if (ioctl(fd, EVIOCGABS((unsigned int)axis), &info) == 0) {
        if (out && info.maximum > info.minimum) {
            out->min = info.minimum;
            out->max = info.maximum;
        }
        if (cur_val) {
            *cur_val = info.value;
        }
        return true;
    }
    return false;
}

static void sync_controller_axes(pitvd_state_t *st, controller_t *c, uint64_t ts_ms)
{
    int32_t v = 0;
    if (query_axis_info(c->fd, ABS_X, &c->range_lx, &v)) {
        pitvd_handle_abs(st, c, ABS_X, v, ts_ms);
    }
    if (query_axis_info(c->fd, ABS_Y, &c->range_ly, &v)) {
        pitvd_handle_abs(st, c, ABS_Y, v, ts_ms);
    }
    if (c->rstick_on_z_rz) {
        if (query_axis_info(c->fd, ABS_Z, &c->range_rx, &v)) {
            pitvd_handle_abs(st, c, ABS_Z, v, ts_ms);
        }
        if (query_axis_info(c->fd, ABS_RZ, &c->range_ry, &v)) {
            pitvd_handle_abs(st, c, ABS_RZ, v, ts_ms);
        }
    } else {
        if (query_axis_info(c->fd, ABS_RX, &c->range_rx, &v)) {
            pitvd_handle_abs(st, c, ABS_RX, v, ts_ms);
        }
        if (query_axis_info(c->fd, ABS_RY, &c->range_ry, &v)) {
            pitvd_handle_abs(st, c, ABS_RY, v, ts_ms);
        }
    }
    if (c->triggers_on_brake_gas) {
        if (query_axis_info(c->fd, ABS_BRAKE, &c->range_lt, &v)) {
            pitvd_handle_abs(st, c, ABS_BRAKE, v, ts_ms);
        }
        if (query_axis_info(c->fd, ABS_GAS, &c->range_rt, &v)) {
            pitvd_handle_abs(st, c, ABS_GAS, v, ts_ms);
        }
    } else if (!c->rstick_on_z_rz) {
        if (query_axis_info(c->fd, ABS_Z, &c->range_lt, &v)) {
            pitvd_handle_abs(st, c, ABS_Z, v, ts_ms);
        }
        if (query_axis_info(c->fd, ABS_RZ, &c->range_rt, &v)) {
            pitvd_handle_abs(st, c, ABS_RZ, v, ts_ms);
        }
    }
    if (query_axis_info(c->fd, ABS_HAT0X, NULL, &v)) {
        pitvd_handle_abs(st, c, ABS_HAT0X, v, ts_ms);
    }
    if (query_axis_info(c->fd, ABS_HAT0Y, NULL, &v)) {
        pitvd_handle_abs(st, c, ABS_HAT0Y, v, ts_ms);
    }
}

static void try_open_device(pitvd_state_t *st, const char *path)
{
    int free_idx = -1;
    int fd;
    char name[128];
    unsigned long abs_bits[NBITS(ABS_MAX)];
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
    fd = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    }
    if (fd < 0) {
        return;
    }

    if (!is_gamepad_fd(fd, name, sizeof(name), abs_bits)) {
        close(fd);
        return;
    }

    controller_t *c = &st->ctrls[free_idx];
    pitvd_init_controller_slot(c);
    c->fd = fd;
    snprintf(c->path, sizeof(c->path), "%s", path);
    snprintf(c->name, sizeof(c->name), "%s", name);

    /* Xbox BLE hid_microsoft maps triggers to ABS_BRAKE/ABS_GAS and right stick to ABS_Z/ABS_RZ */
    c->triggers_on_brake_gas = TEST_BIT(ABS_BRAKE, abs_bits) || TEST_BIT(ABS_GAS, abs_bits);
    c->rstick_on_z_rz = c->triggers_on_brake_gas && !TEST_BIT(ABS_RX, abs_bits);

    sync_controller_axes(st, c, now_ms());

    if (st->cfg.rumble) {
        setup_rumble(c);
    }

    if (st->cfg.grab && ioctl(fd, EVIOCGRAB, 1) < 0) {
        fprintf(stderr, "pitvd: warning: EVIOCGRAB failed on %s: %s\n",
                path, strerror(errno));
    }

    memset(&ev, 0, sizeof(ev));
    ev.events  = EPOLLIN;
    ev.data.fd = fd;
    if (epoll_ctl(st->epoll_fd, EPOLL_CTL_ADD, fd, &ev) < 0) {
        (void)ioctl(fd, EVIOCGRAB, 0);
        close(fd);
        pitvd_init_controller_slot(c);
        return;
    }

    fprintf(stderr, "pitvd: connected %s (%s)%s%s\n",
            c->name, c->path,
            c->ff_supported ? " [rumble]" : "",
            c->rstick_on_z_rz ? " [ble-map]" : "");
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

static void update_timer(pitvd_state_t *st)
{
    bool needed = pitvd_any_tick_needed(st);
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

static void process_controller_events(pitvd_state_t *st, int idx)
{
    struct input_event evs[32];
    controller_t *c = &st->ctrls[idx];
    uint64_t ts = now_ms();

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
                pitvd_handle_button(st, c, evs[i].code, evs[i].value, ts);
            } else if (evs[i].type == EV_ABS) {
                pitvd_handle_abs(st, c, evs[i].code, evs[i].value, ts);
            } else if (evs[i].type == EV_SYN && evs[i].code == SYN_DROPPED) {
                pitvd_release_controller_keys(st, c);
                sync_controller_axes(st, c, ts);
            }
        }
    }
}

static void process_tick(pitvd_state_t *st)
{
    uint64_t expirations = 0;
    ssize_t n = read(st->timer_fd, &expirations, sizeof(expirations));
    if (n != (ssize_t)sizeof(expirations)) {
        expirations = 1;
    }
    pitvd_step_ticks(st, expirations, now_ms());
}

static void process_inotify(pitvd_state_t *st)
{
    char buf[4096];
    for (;;) {
        ssize_t n = read(st->inotify_fd, buf, sizeof(buf));
        if (n <= 0) {
            break;
        }
        size_t off = 0;
        size_t total = (size_t)n;
        while (off + sizeof(struct inotify_event) <= total) {
            struct inotify_event ev;
            memcpy(&ev, buf + off, sizeof(ev));
            size_t avail = total - off - sizeof(ev);
            if ((size_t)ev.len > avail) {
                break;
            }
            if (ev.len > 0) {
                const char *name = buf + off + sizeof(ev);
                if (memchr(name, '\0', ev.len) != NULL &&
                    strncmp(name, "event", 5) == 0) {
                    char path[280];
                    snprintf(path, sizeof(path), "/dev/input/%s", name);
                    if (ev.mask & (IN_CREATE | IN_ATTRIB)) {
                        try_open_device(st, path);
                    } else if (ev.mask & IN_DELETE) {
                        for (int i = 0; i < PITVD_MAX_CONTROLLERS; i++) {
                            if (st->ctrls[i].fd >= 0 &&
                                strcmp(st->ctrls[i].path, path) == 0) {
                                close_controller(st, i);
                            }
                        }
                    }
                }
            }
            off += sizeof(ev) + (size_t)ev.len;
        }
    }
}

static void ensure_parent_dir(const char *path)
{
    char copy[PATH_MAX];
    snprintf(copy, sizeof(copy), "%s", path);
    char *dir = dirname(copy);
    if (dir && *dir && strcmp(dir, "/") != 0 && strcmp(dir, ".") != 0) {
        (void)mkdir(dir, 0750);
    }
}

static int setup_ctl_socket(const char *sock_path)
{
    struct sockaddr_un addr;
    int fd;

    if (!sock_path || !*sock_path) {
        return -1;
    }

    ensure_parent_dir(sock_path);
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
    /* RuntimeDirectoryGroup=@PITV_USER@ owns the directory; restrict socket to owner/group */
    (void)chmod(sock_path, 0660);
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
            st->mode = (st->mode == MODE_POINTER) ? MODE_UI : MODE_POINTER;
            trigger_rumble_all(st);
        } else if (strncmp(buf, "osk_on", 6) == 0) {
            for (int i = 0; i < PITVD_MAX_CONTROLLERS; i++) {
                if (st->ctrls[i].fd >= 0) {
                    pitvd_release_controller_keys(st, &st->ctrls[i]);
                }
            }
            st->osk_active = true;
            st->last_dpad_ms = now_ms();
        } else if (strncmp(buf, "osk_off", 7) == 0) {
            st->osk_active = false;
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

static int send_ctl_datagram(const char *sock_path, const char *cmd)
{
    struct sockaddr_un addr;
    int fd;

    if (!sock_path || !cmd || strlen(sock_path) >= sizeof(addr.sun_path)) {
        return 1;
    }
    fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        return 1;
    }
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", sock_path);
    ssize_t n = sendto(fd, cmd, strlen(cmd), 0,
                       (struct sockaddr *)&addr, sizeof(addr));
    close(fd);
    return n > 0 ? 0 : 1;
}

int main(int argc, char **argv)
{
    pitvd_state_t st;
    sigset_t mask;
    struct epoll_event ev;
    struct epoll_event events[MAX_EPOLL_EVENTS];
    bool running = true;

    memset(&st, 0, sizeof(st));
    st.config_path   = PITVD_DEFAULT_CONFIG;
    st.sock_path     = PITVD_DEFAULT_SOCK;
    st.osk_sock_path = PITVD_DEFAULT_OSK_SOCK;
    st.ctl_sock_fd   = -1;
    st.mode = MODE_UI; /* Starts on PiTV Launcher */
    for (int i = 0; i < PITVD_MAX_CONTROLLERS; i++) {
        pitvd_init_controller_slot(&st.ctrls[i]);
    }

    const char *send_cmd = NULL;
    for (int i = 1; i < argc; i++) {
        if ((strcmp(argv[i], "-c") == 0 || strcmp(argv[i], "--config") == 0) &&
            i + 1 < argc) {
            st.config_path = argv[++i];
        } else if ((strcmp(argv[i], "-s") == 0 || strcmp(argv[i], "--sock") == 0) &&
                   i + 1 < argc) {
            st.sock_path = argv[++i];
        } else if (strcmp(argv[i], "--send") == 0 && i + 1 < argc) {
            send_cmd = argv[++i];
        } else if (strcmp(argv[i], "--pointer") == 0) {
            st.mode = MODE_POINTER;
        } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            printf("Usage: %s [-c /etc/pitv/mapping.conf] [-s /run/pitv/pitvd.sock] [--pointer] [--send cmd]\n", argv[0]);
            return 0;
        }
    }

    if (send_cmd) {
        return send_ctl_datagram(st.sock_path, send_cmd);
    }

    if (pitv_config_load(&st.cfg, st.config_path) < 0) {
        fprintf(stderr, "pitvd: warning: failed loading %s, using defaults\n",
                st.config_path);
    }

    if (uinput_create(&st.uinput, PITVD_VIRTUAL_NAME) < 0) {
        fprintf(stderr, "pitvd: FAILED to create virtual mouse/keyboard via /dev/uinput (%s). "
                "Check uinput module and /etc/udev/rules.d/99-pitv-uinput.rules\n",
                strerror(errno));
        return 1;
    }
    fprintf(stderr, "pitvd: created virtual devices (%s, %s)\n",
            PITVD_VIRTUAL_KBD_NAME, PITVD_VIRTUAL_MOUSE_NAME);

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
        close(st.epoll_fd);
        uinput_destroy(&st.uinput);
        return 1;
    }

    st.signal_fd  = signalfd(-1, &mask, SFD_NONBLOCK | SFD_CLOEXEC);
    st.timer_fd   = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
    st.inotify_fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);

    if (st.signal_fd < 0 || st.timer_fd < 0 || st.inotify_fd < 0) {
        perror("pitvd: fd init");
        if (st.signal_fd >= 0) close(st.signal_fd);
        if (st.timer_fd >= 0) close(st.timer_fd);
        if (st.inotify_fd >= 0) close(st.inotify_fd);
        close(st.epoll_fd);
        uinput_destroy(&st.uinput);
        return 1;
    }

    if (inotify_add_watch(st.inotify_fd, "/dev/input",
                          IN_CREATE | IN_ATTRIB | IN_DELETE) < 0) {
        perror("pitvd: warning: inotify_add_watch(/dev/input)");
    }

    int fds[3] = { st.signal_fd, st.timer_fd, st.inotify_fd };
    for (int i = 0; i < 3; i++) {
        memset(&ev, 0, sizeof(ev));
        ev.events  = EPOLLIN;
        ev.data.fd = fds[i];
        if (epoll_ctl(st.epoll_fd, EPOLL_CTL_ADD, fds[i], &ev) < 0) {
            perror("pitvd: epoll_ctl");
            close(st.inotify_fd);
            close(st.timer_fd);
            close(st.signal_fd);
            close(st.epoll_fd);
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
