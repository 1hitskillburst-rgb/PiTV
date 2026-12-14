#define _POSIX_C_SOURCE 200809L
#include "pitvd.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/uinput.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int set_bit(int fd, unsigned long req, int bit)
{
    return ioctl(fd, req, bit);
}

int uinput_create(uinput_dev_t *dev, const char *name)
{
    struct uinput_setup usetup;
    int fd;

    if (!dev) {
        return -1;
    }
    dev->fd = -1;
    dev->emit_hook = NULL;
    dev->emit_ctx = NULL;

    fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        return -1;
    }

    /* Enable key events, relative pointer/wheel events, and sync */
    if (set_bit(fd, UI_SET_EVBIT, EV_KEY) < 0 ||
        set_bit(fd, UI_SET_EVBIT, EV_REL) < 0 ||
        set_bit(fd, UI_SET_EVBIT, EV_SYN) < 0) {
        close(fd);
        return -1;
    }

    /* Mouse buttons */
    if (set_bit(fd, UI_SET_KEYBIT, BTN_LEFT) < 0 ||
        set_bit(fd, UI_SET_KEYBIT, BTN_RIGHT) < 0 ||
        set_bit(fd, UI_SET_KEYBIT, BTN_MIDDLE) < 0) {
        close(fd);
        return -1;
    }

    /* Standard keyboard keys (KEY_ESC .. KEY_MICMUTE) */
    for (int k = KEY_ESC; k <= KEY_MICMUTE; k++) {
        if (set_bit(fd, UI_SET_KEYBIT, k) < 0) {
            close(fd);
            return -1;
        }
    }

    /* Relative axes */
    if (set_bit(fd, UI_SET_RELBIT, REL_X) < 0 ||
        set_bit(fd, UI_SET_RELBIT, REL_Y) < 0 ||
        set_bit(fd, UI_SET_RELBIT, REL_WHEEL) < 0 ||
        set_bit(fd, UI_SET_RELBIT, REL_HWHEEL) < 0) {
        close(fd);
        return -1;
    }

    memset(&usetup, 0, sizeof(usetup));
    usetup.id.bustype = BUS_VIRTUAL;
    usetup.id.vendor  = 0x1D6B;
    usetup.id.product = 0x5054; /* "PT" */
    usetup.id.version = 1;
    snprintf(usetup.name, sizeof(usetup.name), "%s",
             name ? name : PITVD_VIRTUAL_NAME);

    if (ioctl(fd, UI_DEV_SETUP, &usetup) < 0 ||
        ioctl(fd, UI_DEV_CREATE) < 0) {
        close(fd);
        return -1;
    }

    dev->fd = fd;
    return 0;
}

void uinput_destroy(uinput_dev_t *dev)
{
    if (!dev || dev->fd < 0) {
        return;
    }
    (void)ioctl(dev->fd, UI_DEV_DESTROY);
    close(dev->fd);
    dev->fd = -1;
}

void uinput_emit(uinput_dev_t *dev, uint16_t type, uint16_t code, int32_t value)
{
    struct input_event ev;
    ssize_t n;

    if (!dev) {
        return;
    }
    if (dev->emit_hook) {
        dev->emit_hook(dev->emit_ctx, type, code, value);
        return;
    }
    if (dev->fd < 0) {
        return;
    }

    memset(&ev, 0, sizeof(ev));
    ev.type  = type;
    ev.code  = code;
    ev.value = value;

    n = write(dev->fd, &ev, sizeof(ev));
    (void)n;
}

void uinput_sync(uinput_dev_t *dev)
{
    uinput_emit(dev, EV_SYN, SYN_REPORT, 0);
}

void uinput_send_key(uinput_dev_t *dev, uint16_t code, int32_t value)
{
    uinput_emit(dev, EV_KEY, code, value);
    uinput_sync(dev);
}

void uinput_tap_key(uinput_dev_t *dev, uint16_t code)
{
    uinput_emit(dev, EV_KEY, code, 1);
    uinput_sync(dev);
    uinput_emit(dev, EV_KEY, code, 0);
    uinput_sync(dev);
}

void uinput_tap_combo(uinput_dev_t *dev, uint16_t mod, uint16_t key)
{
    uinput_emit(dev, EV_KEY, mod, 1);
    uinput_sync(dev);
    uinput_emit(dev, EV_KEY, key, 1);
    uinput_sync(dev);
    uinput_emit(dev, EV_KEY, key, 0);
    uinput_sync(dev);
    uinput_emit(dev, EV_KEY, mod, 0);
    uinput_sync(dev);
}

void uinput_move_rel(uinput_dev_t *dev, int32_t dx, int32_t dy)
{
    if (dx == 0 && dy == 0) {
        return;
    }
    if (dx != 0) {
        uinput_emit(dev, EV_REL, REL_X, dx);
    }
    if (dy != 0) {
        uinput_emit(dev, EV_REL, REL_Y, dy);
    }
    uinput_sync(dev);
}

void uinput_scroll(uinput_dev_t *dev, int32_t wheel_v, int32_t wheel_h)
{
    if (wheel_v == 0 && wheel_h == 0) {
        return;
    }
    if (wheel_v != 0) {
        uinput_emit(dev, EV_REL, REL_WHEEL, wheel_v);
    }
    if (wheel_h != 0) {
        uinput_emit(dev, EV_REL, REL_HWHEEL, wheel_h);
    }
    uinput_sync(dev);
}
