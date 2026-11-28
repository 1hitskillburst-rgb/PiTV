#define _POSIX_C_SOURCE 200809L
#include "pitvd.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *name;
    uint16_t    code;
} key_map_entry_t;

static const key_map_entry_t KEY_TABLE[] = {
    { "KEY_ENTER",      KEY_ENTER },
    { "KEY_ESC",        KEY_ESC },
    { "KEY_TAB",        KEY_TAB },
    { "KEY_SPACE",      KEY_SPACE },
    { "KEY_BACKSPACE",  KEY_BACKSPACE },
    { "KEY_UP",         KEY_UP },
    { "KEY_DOWN",       KEY_DOWN },
    { "KEY_LEFT",       KEY_LEFT },
    { "KEY_RIGHT",      KEY_RIGHT },
    { "KEY_HOME",       KEY_HOME },
    { "KEY_END",        KEY_END },
    { "KEY_PAGEUP",     KEY_PAGEUP },
    { "KEY_PAGEDOWN",   KEY_PAGEDOWN },
    { "KEY_VOLUMEUP",   KEY_VOLUMEUP },
    { "KEY_VOLUMEDOWN", KEY_VOLUMEDOWN },
    { "KEY_MUTE",       KEY_MUTE },
    { "KEY_F5",         KEY_F5 },
    { "KEY_F11",        KEY_F11 },
    { "KEY_F12",        KEY_F12 },
    { "BTN_LEFT",       BTN_LEFT },
    { "BTN_RIGHT",      BTN_RIGHT },
    { "BTN_MIDDLE",     BTN_MIDDLE },
    { NULL,             0 }
};

void pitv_config_defaults(pitv_config_t *cfg)
{
    if (!cfg) {
        return;
    }
    cfg->deadzone          = 4500;
    cfg->pointer_speed     = 14.0;
    cfg->pointer_accel     = 1.8;
    cfg->precision_scale   = 0.35;
    cfg->scroll_speed      = 0.14;
    cfg->trigger_threshold = 128;
    cfg->guide_hold_ms     = 3000;
    cfg->rumble            = true;
    cfg->dpad_mode         = DPAD_ARROWS;
    cfg->key_a_ui          = KEY_ENTER;
    cfg->key_b_ui          = KEY_ESC;
    cfg->key_x             = BTN_RIGHT;
    cfg->key_lt            = KEY_PAGEUP;
    cfg->key_rt            = KEY_PAGEDOWN;
}

uint16_t pitv_parse_keycode(const char *name)
{
    if (!name) {
        return 0;
    }
    for (size_t i = 0; KEY_TABLE[i].name != NULL; i++) {
        if (strcmp(name, KEY_TABLE[i].name) == 0) {
            return KEY_TABLE[i].code;
        }
    }
    return 0;
}

static char *trim_ws(char *s)
{
    char *end;
    while (*s && isspace((unsigned char)*s)) {
        s++;
    }
    if (*s == '\0') {
        return s;
    }
    end = s + strlen(s) - 1;
    while (end > s && isspace((unsigned char)*end)) {
        *end-- = '\0';
    }
    return s;
}

static int clamp_int(int v, int lo, int hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static double clamp_double(double v, double lo, double hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

int pitv_config_parse_line(pitv_config_t *cfg, const char *raw_line)
{
    char buf[256];
    char *eq;
    char *key;
    char *val;
    char *comment;

    if (!cfg || !raw_line) {
        return -1;
    }

    snprintf(buf, sizeof(buf), "%s", raw_line);
    comment = strchr(buf, '#');
    if (comment) {
        *comment = '\0';
    }

    key = trim_ws(buf);
    if (*key == '\0') {
        return 0;
    }

    eq = strchr(key, '=');
    if (!eq) {
        return -1;
    }
    *eq = '\0';
    key = trim_ws(key);
    val = trim_ws(eq + 1);

    if (strcmp(key, "deadzone") == 0) {
        cfg->deadzone = clamp_int(atoi(val), 500, 24000);
    } else if (strcmp(key, "pointer_speed") == 0) {
        cfg->pointer_speed = clamp_double(atof(val), 1.0, 60.0);
    } else if (strcmp(key, "pointer_accel") == 0) {
        cfg->pointer_accel = clamp_double(atof(val), 1.0, 4.0);
    } else if (strcmp(key, "precision_scale") == 0) {
        cfg->precision_scale = clamp_double(atof(val), 0.1, 1.0);
    } else if (strcmp(key, "scroll_speed") == 0) {
        cfg->scroll_speed = clamp_double(atof(val), 0.02, 1.0);
    } else if (strcmp(key, "trigger_threshold") == 0) {
        cfg->trigger_threshold = clamp_int(atoi(val), 16, 250);
    } else if (strcmp(key, "guide_hold_ms") == 0) {
        cfg->guide_hold_ms = clamp_int(atoi(val), 500, 10000);
    } else if (strcmp(key, "rumble") == 0) {
        cfg->rumble = (strcmp(val, "1") == 0 || strcmp(val, "true") == 0 ||
                       strcmp(val, "yes") == 0);
    } else if (strcmp(key, "dpad_mode") == 0) {
        if (strcmp(val, "tab") == 0) {
            cfg->dpad_mode = DPAD_TAB;
        } else {
            cfg->dpad_mode = DPAD_ARROWS;
        }
    } else if (strcmp(key, "key_a_ui") == 0) {
        uint16_t kc = pitv_parse_keycode(val);
        if (kc) cfg->key_a_ui = kc;
    } else if (strcmp(key, "key_b_ui") == 0) {
        uint16_t kc = pitv_parse_keycode(val);
        if (kc) cfg->key_b_ui = kc;
    } else if (strcmp(key, "key_x") == 0) {
        uint16_t kc = pitv_parse_keycode(val);
        if (kc) cfg->key_x = kc;
    } else if (strcmp(key, "key_lt") == 0) {
        uint16_t kc = pitv_parse_keycode(val);
        if (kc) cfg->key_lt = kc;
    } else if (strcmp(key, "key_rt") == 0) {
        uint16_t kc = pitv_parse_keycode(val);
        if (kc) cfg->key_rt = kc;
    } else {
        return -1;
    }

    return 0;
}

int pitv_config_load(pitv_config_t *cfg, const char *path)
{
    FILE *fp;
    char line[256];

    pitv_config_defaults(cfg);
    if (!path) {
        return -1;
    }

    fp = fopen(path, "r");
    if (!fp) {
        return (errno == ENOENT) ? 0 : -1;
    }

    while (fgets(line, sizeof(line), fp) != NULL) {
        (void)pitv_config_parse_line(cfg, line);
    }

    fclose(fp);
    return 0;
}
