#define _POSIX_C_SOURCE 200809L
#include "pitvd.h"

#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/uinput.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static void test_config_and_math(void)
{
    pitv_config_t cfg;
    pitv_config_defaults(&cfg);

    assert(cfg.deadzone == 4500);
    assert(cfg.guide_hold_ms == 3000);
    assert(cfg.dpad_mode == DPAD_ARROWS);

    assert(pitv_config_parse_line(&cfg, "# comment line") == 0);
    assert(pitv_config_parse_line(&cfg, "deadzone = 6000") == 0);
    assert(cfg.deadzone == 6000);
    assert(pitv_config_parse_line(&cfg, "dpad_mode = tab") == 0);
    assert(cfg.dpad_mode == DPAD_TAB);
    assert(pitv_config_parse_line(&cfg, "rumble = false") == 0);
    assert(cfg.rumble == false);
    assert(pitv_config_parse_line(&cfg, "key_x = BTN_MIDDLE") == 0);
    assert(cfg.key_x == BTN_MIDDLE);

    /* Deadzone suppresses small stick drift */
    assert(pitv_calc_pointer_delta(3000, 4500, 14.0, 1.8, false, 0.35) == 0.0);
    assert(pitv_calc_pointer_delta(-4500, 4500, 14.0, 1.8, false, 0.35) == 0.0);

    /* Full stick produces exact speed, precision mode scales down */
    double full = pitv_calc_pointer_delta(32767, 4500, 14.0, 1.8, false, 0.35);
    double prec = pitv_calc_pointer_delta(32767, 4500, 14.0, 1.8, true, 0.35);
    assert(fabs(full - 14.0) < 0.001);
    assert(fabs(prec - (14.0 * 0.35)) < 0.001);

    /* Trigger normalization */
    assert(pitv_normalize_axis(0, 0, 1023, 0, 255) == 0);
    assert(pitv_normalize_axis(1023, 0, 1023, 0, 255) == 255);
    assert(pitv_normalize_axis(512, 0, 1023, 0, 255) >= 127);

    printf("[PASS] config & stick math unit tests\n");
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

    pid_t pid = fork();
    if (pid == 0) {
        execl("./pitvd", "./pitvd", "--pointer", NULL);
        _exit(127);
    }

    struct timespec ts = { 0, 300000000L }; /* 300 ms */
    nanosleep(&ts, NULL);

    char out_path[280];
    assert(find_virtual_input_event(PITVD_VIRTUAL_NAME, out_path, sizeof(out_path)) == 0);
    int out_fd = open(out_path, O_RDONLY | O_NONBLOCK);
    assert(out_fd >= 0);

    /* Inject A press in pointer mode -> expect BTN_LEFT */
    sim_emit(sim_fd, EV_KEY, BTN_SOUTH, 1);
    sim_emit(sim_fd, EV_KEY, BTN_SOUTH, 0);

    /* Inject right stick deflection -> expect REL_X/Y from left stick */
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
    ioctl(sim_fd, UI_DEV_DESTROY);
    close(sim_fd);

    assert(saw_btn_left);
    assert(saw_rel_x);
    printf("[PASS] simulated Xbox evdev -> pitvd -> uinput integration test\n");
}

int main(void)
{
    test_config_and_math();
    test_uinput_integration();
    return 0;
}
