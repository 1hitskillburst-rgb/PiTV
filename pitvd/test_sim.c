#define _POSIX_C_SOURCE 200809L
#include "pitvd.h"

#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/uinput.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

typedef struct {
    uint16_t type;
    uint16_t code;
    int32_t  value;
} cap_ev_t;

typedef struct {
    cap_ev_t items[256];
    size_t   count;
} cap_log_t;

static void cap_hook(void *ctx, uint16_t type, uint16_t code, int32_t value)
{
    cap_log_t *log = (cap_log_t *)ctx;
    if (log->count < sizeof(log->items) / sizeof(log->items[0])) {
        log->items[log->count++] = (cap_ev_t){ type, code, value };
    }
}

static bool has_ev(const cap_log_t *log, uint16_t type, uint16_t code, int32_t value)
{
    for (size_t i = 0; i < log->count; i++) {
        if (log->items[i].type == type &&
            log->items[i].code == code &&
            log->items[i].value == value) {
            return true;
        }
    }
    return false;
}

static int count_ev(const cap_log_t *log, uint16_t type, uint16_t code, int32_t value)
{
    int n = 0;
    for (size_t i = 0; i < log->count; i++) {
        if (log->items[i].type == type &&
            log->items[i].code == code &&
            log->items[i].value == value) {
            n++;
        }
    }
    return n;
}

static void test_config_and_math(void)
{
    pitv_config_t cfg;
    pitv_config_defaults(&cfg);

    assert(cfg.deadzone == 4500);
    assert(cfg.guide_hold_ms == 3000);
    assert(cfg.dpad_mode == DPAD_ARROWS);
    assert(cfg.grab == true);

    assert(pitv_config_parse_line(&cfg, "# comment line") == 0);
    assert(pitv_config_parse_line(&cfg, "deadzone = 6000") == 0);
    assert(cfg.deadzone == 6000);
    assert(pitv_config_parse_line(&cfg, "dpad_mode = tab") == 0);
    assert(cfg.dpad_mode == DPAD_TAB);
    assert(pitv_config_parse_line(&cfg, "rumble = false") == 0);
    assert(cfg.rumble == false);
    assert(pitv_config_parse_line(&cfg, "grab = 0") == 0);
    assert(cfg.grab == false);
    assert(pitv_config_parse_line(&cfg, "key_x = BTN_MIDDLE") == 0);
    assert(cfg.key_x == BTN_MIDDLE);

    /* Reject malformed numeric/boolean values rather than turning into 0 */
    assert(pitv_config_parse_line(&cfg, "deadzone = notanumber") < 0);
    assert(cfg.deadzone == 6000);
    assert(pitv_config_parse_line(&cfg, "unknown_key = 123") < 0);

    /* Radial deadzone & INT32_MIN safety */
    double dx = 0.0, dy = 0.0;
    pitv_calc_pointer_vec(3000, 3000, 4500, 14.0, 1.8, false, 0.35, &dx, &dy);
    assert(dx == 0.0 && dy == 0.0); /* hypot(3000,3000)=4242 <= 4500 */

    pitv_calc_pointer_vec(4000, 4000, 4500, 14.0, 1.8, false, 0.35, &dx, &dy);
    assert(dx > 0.0 && fabs(dx - dy) < 0.0001); /* diagonal moves cleanly inside radial dz */

    pitv_calc_pointer_vec(32767, 0, 4500, 14.0, 1.8, false, 0.35, &dx, &dy);
    assert(fabs(dx - 14.0) < 0.001 && fabs(dy) < 0.001);

    pitv_calc_pointer_vec(32767, 0, 4500, 14.0, 1.8, true, 0.35, &dx, &dy);
    assert(fabs(dx - (14.0 * 0.35)) < 0.001);

    /* INT32_MIN edge case should not trigger signed overflow UB */
    double dmin = pitv_calc_pointer_delta(INT32_MIN, 4500, 14.0, 1.8, false, 0.35);
    assert(dmin < 0.0);

    /* Trigger normalization */
    assert(pitv_normalize_axis(0, 0, 1023, 0, 255) == 0);
    assert(pitv_normalize_axis(1023, 0, 1023, 0, 255) == 255);
    assert(pitv_normalize_axis(512, 0, 1023, 0, 255) >= 127);

    printf("[PASS] config & radial stick math unit tests\n");
}

static void init_test_state(pitvd_state_t *st, cap_log_t *log, pitv_mode_t mode)
{
    memset(st, 0, sizeof(*st));
    memset(log, 0, sizeof(*log));
    pitv_config_defaults(&st->cfg);
    st->mode = mode;
    st->uinput.fd = -1;
    st->uinput.kbd_fd = -1;
    st->uinput.mouse_fd = -1;
    st->uinput.emit_hook = cap_hook;
    st->uinput.emit_ctx = log;
    for (int i = 0; i < PITVD_MAX_CONTROLLERS; i++) {
        pitvd_init_controller_slot(&st->ctrls[i]);
    }
    st->ctrls[0].fd = 99;
}

static void test_state_machine(void)
{
    pitvd_state_t st;
    cap_log_t log;

    /* 1. LB + D-Pad Up -> release LB BEFORE D-Pad Up -> KEY_VOLUMEUP must release cleanly */
    init_test_state(&st, &log, MODE_POINTER);
    controller_t *c = &st.ctrls[0];

    pitvd_handle_button(&st, c, BTN_TL, 1, 100);
    pitvd_handle_abs(&st, c, ABS_HAT0Y, -1, 110);
    assert(count_ev(&log, EV_KEY, KEY_VOLUMEUP, 1) == 1);
    pitvd_handle_button(&st, c, BTN_TL, 0, 120); /* LB released early */
    assert(count_ev(&log, EV_KEY, KEY_VOLUMEUP, 0) == 1);
    pitvd_handle_abs(&st, c, ABS_HAT0Y, 0, 130);  /* D-Pad released */
    assert(count_ev(&log, EV_KEY, KEY_UP, 0) == 0);
    assert(count_ev(&log, EV_KEY, KEY_VOLUMEUP, 0) == 1);

    /* 2. Reverse order: hold D-Pad Up -> press LB -> release D-Pad Up -> KEY_UP releases cleanly */
    init_test_state(&st, &log, MODE_POINTER);
    pitvd_handle_abs(&st, c, ABS_HAT0Y, -1, 100);
    pitvd_handle_button(&st, c, BTN_TL, 1, 110);
    pitvd_handle_abs(&st, c, ABS_HAT0Y, 0, 120);
    assert(count_ev(&log, EV_KEY, KEY_UP, 1) == 1);
    assert(count_ev(&log, EV_KEY, KEY_UP, 0) == 1);

    /* 3. B pressed in UI mode -> toggle to POINTER -> release B -> KEY_ESC still releases */
    init_test_state(&st, &log, MODE_UI);
    pitvd_handle_button(&st, c, BTN_EAST, 1, 100);
    assert(has_ev(&log, EV_KEY, KEY_ESC, 1));
    st.mode = MODE_POINTER;
    pitvd_handle_button(&st, c, BTN_EAST, 0, 120);
    assert(has_ev(&log, EV_KEY, KEY_ESC, 0));

    /* 4. Disconnect releases any active held keys */
    init_test_state(&st, &log, MODE_UI);
    pitvd_handle_button(&st, c, BTN_SOUTH, 1, 100);
    pitvd_handle_button(&st, c, BTN_X, 1, 100);
    pitvd_release_controller_keys(&st, c);
    assert(has_ev(&log, EV_KEY, KEY_ENTER, 0));
    assert(has_ev(&log, EV_KEY, BTN_RIGHT, 0));

    /* 5. Xbox BLE hid_microsoft keycodes (KEY_HOMEPAGE & KEY_BACK) & ABS_BRAKE/ABS_GAS */
    init_test_state(&st, &log, MODE_POINTER);
    c->triggers_on_brake_gas = true;
    c->rstick_on_z_rz = true;
    c->range_rx = (axis_range_t){ 0, 65535 };
    c->range_lt = (axis_range_t){ 0, 1023 };

    pitvd_handle_button(&st, c, KEY_BACK, 1, 100);
    assert(has_ev(&log, EV_KEY, KEY_LEFTCTRL, 1) && has_ev(&log, EV_KEY, KEY_R, 1));

    pitvd_handle_button(&st, c, KEY_HOMEPAGE, 1, 200);
    pitvd_handle_button(&st, c, KEY_HOMEPAGE, 0, 300); /* short tap -> Alt+Home */
    assert(has_ev(&log, EV_KEY, KEY_LEFTALT, 1) && has_ev(&log, EV_KEY, KEY_HOME, 1));

    pitvd_handle_button(&st, c, KEY_HOMEPAGE, 1, 1000);
    pitvd_step_ticks(&st, 1, 4100); /* >= 3000 ms -> Super+P */
    assert(has_ev(&log, EV_KEY, KEY_P, 1));

    pitvd_handle_abs(&st, c, ABS_BRAKE, 900, 4200);
    assert(has_ev(&log, EV_KEY, KEY_PAGEUP, 1));
    pitvd_handle_abs(&st, c, ABS_BRAKE, 0, 4300);
    assert(has_ev(&log, EV_KEY, KEY_PAGEUP, 0));

    /* 6. RB emits Alt+Right (Forward) */
    init_test_state(&st, &log, MODE_POINTER);
    pitvd_handle_button(&st, c, BTN_TR, 1, 100);
    assert(has_ev(&log, EV_KEY, KEY_LEFTALT, 1) && has_ev(&log, EV_KEY, KEY_RIGHT, 1));

    /* 7. OSK snapping mode routes D-Pad and face buttons to osk_hook */
    char last_osk[32] = {0};
    init_test_state(&st, &log, MODE_POINTER);
    st.osk_active = true;
    st.osk_ctx = last_osk;
    st.osk_hook = NULL;
    /* Use a tiny inline callback via static helper */
    {
        extern void test_osk_cb(void *ctx, const char *cmd);
        st.osk_hook = test_osk_cb;
    }
    pitvd_handle_abs(&st, c, ABS_HAT0X, -1, 100);
    assert(strcmp(last_osk, "left") == 0);
    pitvd_handle_abs(&st, c, ABS_HAT0X, 0, 110);
    pitvd_handle_abs(&st, c, ABS_HAT0X, 1, 120);
    assert(strcmp(last_osk, "right") == 0);
    pitvd_handle_abs(&st, c, ABS_HAT0Y, -1, 130);
    assert(strcmp(last_osk, "up") == 0);
    pitvd_handle_button(&st, c, BTN_SOUTH, 1, 140);
    assert(strcmp(last_osk, "press") == 0);
    /* Moving the Left Stick after D-Pad lets A click YouTube autofill suggestions */
    last_osk[0] = '\0';
    st.last_stick_move_ms = 145;
    pitvd_handle_button(&st, c, BTN_SOUTH, 1, 146);
    assert(has_ev(&log, EV_KEY, BTN_LEFT, 1) && last_osk[0] == '\0');
    pitvd_handle_button(&st, c, BTN_SOUTH, 0, 147);
    assert(has_ev(&log, EV_KEY, BTN_LEFT, 0));
    /* Using D-Pad again hands A right back to typing */
    pitvd_handle_abs(&st, c, ABS_HAT0X, 0, 148);
    pitvd_handle_abs(&st, c, ABS_HAT0X, -1, 149);
    pitvd_handle_button(&st, c, BTN_SOUTH, 1, 150);
    assert(strcmp(last_osk, "press") == 0);
    pitvd_handle_button(&st, c, BTN_X, 1, 151);
    assert(strcmp(last_osk, "backspace") == 0);
    pitvd_handle_button(&st, c, BTN_START, 1, 160);
    assert(strcmp(last_osk, "enter") == 0);
    pitvd_handle_button(&st, c, BTN_EAST, 1, 170);
    assert(strcmp(last_osk, "close") == 0);
    assert(!st.osk_active);

    printf("[PASS] controller state-machine unit tests\n");
}

void test_osk_cb(void *ctx, const char *cmd)
{
    char *buf = (char *)ctx;
    snprintf(buf, 32, "%s", cmd);
}

static int find_virtual_input_event(const char *target_name, char *path_out, size_t sz)
{
    DIR *dir = opendir("/dev/input");
    struct dirent *ent;
    if (!dir) return -1;

    while ((ent = readdir(dir)) != NULL) {
        if (strncmp(ent->d_name, "event", 5) != 0) continue;
        char path[280];
        char name[128];
        int fd;

        snprintf(path, sizeof(path), "/dev/input/%s", ent->d_name);
        fd = open(path, O_RDONLY | O_NONBLOCK);
        if (fd < 0) continue;
        memset(name, 0, sizeof(name));
        if (ioctl(fd, EVIOCGNAME(sizeof(name)), name) >= 0 &&
            strcmp(name, target_name) == 0) {
            close(fd);
            closedir(dir);
            snprintf(path_out, sz, "%s", path);
            return 0;
        }
        close(fd);
    }
    closedir(dir);
    return -1;
}

static int create_sim_xbox(void)
{
    struct uinput_setup usetup;
    struct uinput_abs_setup abs_setup;
    int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK);
    if (fd < 0) {
        return -1;
    }

    ioctl(fd, UI_SET_EVBIT, EV_KEY);
    ioctl(fd, UI_SET_EVBIT, EV_ABS);
    ioctl(fd, UI_SET_EVBIT, EV_SYN);

    uint16_t btns[] = {
        BTN_SOUTH, BTN_EAST, BTN_NORTH, BTN_WEST,
        BTN_TL, BTN_TR, BTN_SELECT, BTN_START, BTN_MODE,
        BTN_THUMBL, BTN_THUMBR
    };
    for (size_t i = 0; i < sizeof(btns) / sizeof(btns[0]); i++) {
        ioctl(fd, UI_SET_KEYBIT, btns[i]);
    }

    uint16_t axes[] = { ABS_X, ABS_Y, ABS_RX, ABS_RY, ABS_Z, ABS_RZ, ABS_HAT0X, ABS_HAT0Y };
    for (size_t i = 0; i < sizeof(axes) / sizeof(axes[0]); i++) {
        ioctl(fd, UI_SET_ABSBIT, axes[i]);
        memset(&abs_setup, 0, sizeof(abs_setup));
        abs_setup.code = axes[i];
        if (axes[i] == ABS_Z || axes[i] == ABS_RZ) {
            abs_setup.absinfo.minimum = 0;
            abs_setup.absinfo.maximum = 1023;
        } else if (axes[i] == ABS_HAT0X || axes[i] == ABS_HAT0Y) {
            abs_setup.absinfo.minimum = -1;
            abs_setup.absinfo.maximum = 1;
        } else {
            abs_setup.absinfo.minimum = -32768;
            abs_setup.absinfo.maximum = 32767;
        }
        ioctl(fd, UI_ABS_SETUP, &abs_setup);
    }

    memset(&usetup, 0, sizeof(usetup));
    usetup.id.bustype = BUS_BLUETOOTH;
    usetup.id.vendor  = 0x045E;
    usetup.id.product = 0x0B13;
    snprintf(usetup.name, sizeof(usetup.name), "PiTV Sim Xbox Controller");

    if (ioctl(fd, UI_DEV_SETUP, &usetup) < 0 ||
        ioctl(fd, UI_DEV_CREATE) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static void sim_emit(int fd, uint16_t type, uint16_t code, int32_t val)
{
    struct input_event ev;
    ssize_t n;
    memset(&ev, 0, sizeof(ev));
    ev.type = type;
    ev.code = code;
    ev.value = val;
    n = write(fd, &ev, sizeof(ev));
    (void)n;

    memset(&ev, 0, sizeof(ev));
    ev.type = EV_SYN;
    ev.code = SYN_REPORT;
    n = write(fd, &ev, sizeof(ev));
    (void)n;
}

static void test_uinput_integration(void)
{
    int sim_fd = create_sim_xbox();
    if (sim_fd < 0) {
        printf("[SKIP] /dev/uinput integration test (open failed: %s; run as root on Linux)\n",
               strerror(errno));
        return;
    }

    char tmp_sock[128];
    snprintf(tmp_sock, sizeof(tmp_sock), "/tmp/pitvd-test-%ld.sock", (long)getpid());

    pid_t pid = fork();
    if (pid == 0) {
        execl("./pitvd", "./pitvd", "--pointer", "-c", "/dev/null", "-s", tmp_sock, NULL);
        _exit(127);
    }

    struct timespec ts = { 0, 300000000L }; /* 300 ms */
    nanosleep(&ts, NULL);

    char out_path[280];
    assert(find_virtual_input_event(PITVD_VIRTUAL_MOUSE_NAME, out_path, sizeof(out_path)) == 0);
    int out_fd = open(out_path, O_RDONLY | O_NONBLOCK);
    assert(out_fd >= 0);

    sim_emit(sim_fd, EV_KEY, BTN_SOUTH, 1);
    sim_emit(sim_fd, EV_KEY, BTN_SOUTH, 0);

    sim_emit(sim_fd, EV_ABS, ABS_X, 24000);
    nanosleep(&ts, NULL);
    sim_emit(sim_fd, EV_ABS, ABS_X, 0);

    bool saw_btn_left = false;
    bool saw_rel_x = false;
    struct input_event ev;
    while (read(out_fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
        if (ev.type == EV_KEY && ev.code == BTN_LEFT && ev.value == 1) {
            saw_btn_left = true;
        }
        if (ev.type == EV_REL && ev.code == REL_X && ev.value > 0) {
            saw_rel_x = true;
        }
    }

    close(out_fd);
    kill(pid, SIGTERM);
    waitpid(pid, NULL, 0);
    (void)unlink(tmp_sock);
    ioctl(sim_fd, UI_DEV_DESTROY);
    close(sim_fd);

    assert(saw_btn_left);
    assert(saw_rel_x);
    printf("[PASS] simulated Xbox evdev -> pitvd -> uinput integration test\n");
}

int main(int argc, char **argv)
{
    bool unit_only = false;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--unit") == 0) {
            unit_only = true;
        }
    }

    test_config_and_math();
    test_state_machine();
    if (!unit_only) {
        test_uinput_integration();
    }
    return 0;
}
