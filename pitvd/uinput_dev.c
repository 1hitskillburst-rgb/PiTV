#define _POSIX_C_SOURCE 200809L
#include "pitvd.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/uinput.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

static int set_bit(int fd, unsigned long req, int bit)
{
    return ioctl(fd, req, bit);
}

static bool is_mouse_btn(uint16_t code)
{
    return code == BTN_LEFT || code == BTN_RIGHT || code == BTN_MIDDLE;
}

static int create_virtual_kbd(const char *name)
{
    struct uinput_setup usetup;
    int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        return -1;
    }

    if (set_bit(fd, UI_SET_EVBIT, EV_KEY) < 0 ||
        set_bit(fd, UI_SET_EVBIT, EV_SYN) < 0) {
        close(fd);
        return -1;
    }

    for (int k = KEY_ESC; k <= KEY_MICMUTE; k++) {
        if (set_bit(fd, UI_SET_KEYBIT, k) < 0) {
            close(fd);
            return -1;
        }
    }

    memset(&usetup, 0, sizeof(usetup));
    usetup.id.bustype = BUS_USB;
    usetup.id.vendor  = 0x1D6B;
    usetup.id.product = 0x5055; /* PiTV Keyboard */
    usetup.id.version = 2;
    snprintf(usetup.name, sizeof(usetup.name), "%s", name);

    if (ioctl(fd, UI_DEV_SETUP, &usetup) < 0 ||
        ioctl(fd, UI_DEV_CREATE) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static int create_virtual_mouse(const char *name)
{
    struct uinput_setup usetup;
    int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        return -1;
    }

    /* Pure mouse capability set so udev/libinput classifies as ID_INPUT_MOUSE=1 */
    if (set_bit(fd, UI_SET_EVBIT, EV_KEY) < 0 ||
        set_bit(fd, UI_SET_EVBIT, EV_REL) < 0 ||
        set_bit(fd, UI_SET_EVBIT, EV_SYN) < 0 ||
        set_bit(fd, UI_SET_KEYBIT, BTN_LEFT) < 0 ||
        set_bit(fd, UI_SET_KEYBIT, BTN_RIGHT) < 0 ||
        set_bit(fd, UI_SET_KEYBIT, BTN_MIDDLE) < 0 ||
        set_bit(fd, UI_SET_RELBIT, REL_X) < 0 ||
        set_bit(fd, UI_SET_RELBIT, REL_Y) < 0 ||
        set_bit(fd, UI_SET_RELBIT, REL_WHEEL) < 0 ||
        set_bit(fd, UI_SET_RELBIT, REL_HWHEEL) < 0) {
        close(fd);
        return -1;
    }

    memset(&usetup, 0, sizeof(usetup));
    usetup.id.bustype = BUS_USB;
    usetup.id.vendor  = 0x1D6B;
    usetup.id.product = 0x5054; /* PiTV Mouse */
    usetup.id.version = 2;
    snprintf(usetup.name, sizeof(usetup.name), "%s", name);

    if (ioctl(fd, UI_DEV_SETUP, &usetup) < 0 ||
        ioctl(fd, UI_DEV_CREATE) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

int uinput_create(uinput_dev_t *dev, const char *name)
{
    (void)name;
    if (!dev) {
        return -1;
    }
    dev->fd = -1;
    dev->kbd_fd = -1;
    dev->mouse_fd = -1;
    dev->emit_hook = NULL;
    dev->emit_ctx = NULL;

    dev->kbd_fd = create_virtual_kbd(PITVD_VIRTUAL_KBD_NAME);
    if (dev->kbd_fd < 0) {
        return -1;
    }

    dev->mouse_fd = create_virtual_mouse(PITVD_VIRTUAL_MOUSE_NAME);
    if (dev->mouse_fd < 0) {
        (void)ioctl(dev->kbd_fd, UI_DEV_DESTROY);
        close(dev->kbd_fd);
        dev->kbd_fd = -1;
        return -1;
    }

    dev->fd = dev->kbd_fd;
    return 0;
}

void uinput_destroy(uinput_dev_t *dev)
{
    if (!dev) {
        return;
    }
    if (dev->mouse_fd >= 0) {
        (void)ioctl(dev->mouse_fd, UI_DEV_DESTROY);
        close(dev->mouse_fd);
        dev->mouse_fd = -1;
    }
    if (dev->kbd_fd >= 0) {
        (void)ioctl(dev->kbd_fd, UI_DEV_DESTROY);
        close(dev->kbd_fd);
        dev->kbd_fd = -1;
    }
    dev->fd = -1;
}

static void emit_on_fd(uinput_dev_t *dev, int target_fd,
                       uint16_t type, uint16_t code, int32_t value)
{
    struct input_event ev;
    if (!dev) {
        return;
    }
    if (dev->emit_hook) {
        dev->emit_hook(dev->emit_ctx, type, code, value);
        return;
    }
    if (target_fd < 0) {
        return;
    }

    memset(&ev, 0, sizeof(ev));
    ev.type  = type;
    ev.code  = code;
    ev.value = value;

    ssize_t n = write(target_fd, &ev, sizeof(ev));
    (void)n;
}

void uinput_emit(uinput_dev_t *dev, uint16_t type, uint16_t code, int32_t value)
{
    if (!dev) return;
    int target_fd = (type == EV_REL || (type == EV_KEY && is_mouse_btn(code)))
        ? dev->mouse_fd : dev->kbd_fd;
    emit_on_fd(dev, target_fd, type, code, value);
}

void uinput_sync(uinput_dev_t *dev)
{
    if (!dev) return;
    emit_on_fd(dev, dev->kbd_fd, EV_SYN, SYN_REPORT, 0);
}

void uinput_send_key(uinput_dev_t *dev, uint16_t code, int32_t value)
{
    if (!dev) return;
    int target_fd = is_mouse_btn(code) ? dev->mouse_fd : dev->kbd_fd;
    emit_on_fd(dev, target_fd, EV_KEY, code, value);
    emit_on_fd(dev, target_fd, EV_SYN, SYN_REPORT, 0);
}

void uinput_tap_key(uinput_dev_t *dev, uint16_t code)
{
    uinput_send_key(dev, code, 1);
    uinput_send_key(dev, code, 0);
}

void uinput_tap_combo(uinput_dev_t *dev, uint16_t mod, uint16_t key)
{
    uinput_send_key(dev, mod, 1);
    uinput_send_key(dev, key, 1);
    uinput_send_key(dev, key, 0);
    uinput_send_key(dev, mod, 0);
}

void uinput_move_rel(uinput_dev_t *dev, int32_t dx, int32_t dy)
{
    if (!dev || (dx == 0 && dy == 0)) {
        return;
    }
    if (dx != 0) {
        emit_on_fd(dev, dev->mouse_fd, EV_REL, REL_X, dx);
    }
    if (dy != 0) {
        emit_on_fd(dev, dev->mouse_fd, EV_REL, REL_Y, dy);
    }
    emit_on_fd(dev, dev->mouse_fd, EV_SYN, SYN_REPORT, 0);
}

void uinput_scroll(uinput_dev_t *dev, int32_t wheel_v, int32_t wheel_h)
{
    if (!dev || (wheel_v == 0 && wheel_h == 0)) {
        return;
    }
    if (wheel_v != 0) {
        emit_on_fd(dev, dev->mouse_fd, EV_REL, REL_WHEEL, wheel_v);
    }
    if (wheel_h != 0) {
        emit_on_fd(dev, dev->mouse_fd, EV_REL, REL_HWHEEL, wheel_h);
    }
    emit_on_fd(dev, dev->mouse_fd, EV_SYN, SYN_REPORT, 0);
}
