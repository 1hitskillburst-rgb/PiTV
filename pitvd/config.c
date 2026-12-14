#define _POSIX_C_SOURCE 200809L
#include "pitvd.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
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
    cfg->grab              = true;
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

static bool parse_int_clamped(const char *val, int lo, int hi, int *out)
{
    char *end = NULL;
    long v;
    if (!val || *val == '\0') return false;
    errno = 0;
    v = strtol(val, &end, 10);
    if (errno != 0 || end == val || *end != '\0') {
        return false;
    }
    if (v < lo) v = lo;
    if (v > hi) v = hi;
    *out = (int)v;
    return true;
}

static bool parse_double_clamped(const char *val, double lo, double hi, double *out)
{
    char *end = NULL;
    double v;
    if (!val || *val == '\0') return false;
    errno = 0;
    v = strtod(val, &end);
    if (errno != 0 || end == val || *end != '\0' || !isfinite(v)) {
        return false;
    }
    if (v < lo) v = lo;
    if (v > hi) v = hi;
    *out = v;
    return true;
}

static bool parse_bool(const char *val, bool *out)
{
    if (strcmp(val, "1") == 0 || strcmp(val, "true") == 0 || strcmp(val, "yes") == 0) {
        *out = true;
        return true;
    }
    if (strcmp(val, "0") == 0 || strcmp(val, "false") == 0 || strcmp(val, "no") == 0) {
        *out = false;
        return true;
    }
    return false;
}

int pitv_config_parse_line(pitv_config_t *cfg, const char *raw_line)
{
    char buf[1024];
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
        return parse_int_clamped(val, 500, 24000, &cfg->deadzone) ? 0 : -1;
    } else if (strcmp(key, "pointer_speed") == 0) {
        return parse_double_clamped(val, 1.0, 60.0, &cfg->pointer_speed) ? 0 : -1;
    } else if (strcmp(key, "pointer_accel") == 0) {
        return parse_double_clamped(val, 1.0, 4.0, &cfg->pointer_accel) ? 0 : -1;
    } else if (strcmp(key, "precision_scale") == 0) {
        return parse_double_clamped(val, 0.1, 1.0, &cfg->precision_scale) ? 0 : -1;
    } else if (strcmp(key, "scroll_speed") == 0) {
        return parse_double_clamped(val, 0.02, 1.0, &cfg->scroll_speed) ? 0 : -1;
    } else if (strcmp(key, "trigger_threshold") == 0) {
        return parse_int_clamped(val, 16, 250, &cfg->trigger_threshold) ? 0 : -1;
    } else if (strcmp(key, "guide_hold_ms") == 0) {
        return parse_int_clamped(val, 500, 10000, &cfg->guide_hold_ms) ? 0 : -1;
    } else if (strcmp(key, "rumble") == 0) {
        return parse_bool(val, &cfg->rumble) ? 0 : -1;
    } else if (strcmp(key, "grab") == 0) {
        return parse_bool(val, &cfg->grab) ? 0 : -1;
    } else if (strcmp(key, "dpad_mode") == 0) {
        if (strcmp(val, "tab") == 0) {
            cfg->dpad_mode = DPAD_TAB;
            return 0;
        }
        if (strcmp(val, "arrows") == 0) {
            cfg->dpad_mode = DPAD_ARROWS;
            return 0;
        }
        return -1;
    } else if (strcmp(key, "key_a_ui") == 0) {
        uint16_t kc = pitv_parse_keycode(val);
        if (!kc) return -1;
        cfg->key_a_ui = kc;
    } else if (strcmp(key, "key_b_ui") == 0) {
        uint16_t kc = pitv_parse_keycode(val);
        if (!kc) return -1;
        cfg->key_b_ui = kc;
    } else if (strcmp(key, "key_x") == 0) {
        uint16_t kc = pitv_parse_keycode(val);
        if (!kc) return -1;
        cfg->key_x = kc;
    } else if (strcmp(key, "key_lt") == 0) {
        uint16_t kc = pitv_parse_keycode(val);
        if (!kc) return -1;
        cfg->key_lt = kc;
    } else if (strcmp(key, "key_rt") == 0) {
        uint16_t kc = pitv_parse_keycode(val);
        if (!kc) return -1;
        cfg->key_rt = kc;
    } else {
        return -1;
    }

    return 0;
}

int pitv_config_load(pitv_config_t *cfg, const char *path)
{
    FILE *fp;
    char line[1024];
    unsigned int lineno = 0;

    pitv_config_defaults(cfg);
    if (!path) {
        return -1;
    }

    fp = fopen(path, "r");
    if (!fp) {
        return (errno == ENOENT) ? 0 : -1;
    }

    while (fgets(line, sizeof(line), fp) != NULL) {
        lineno++;
        size_t len = strlen(line);
        if (len == sizeof(line) - 1 && line[len - 1] != '\n') {
            /* Drain remainder of overlong line so it doesn't split into fake directives */
            int ch;
            while ((ch = fgetc(fp)) != EOF && ch != '\n') {}
        }
        if (pitv_config_parse_line(cfg, line) < 0) {
            fprintf(stderr, "pitvd: warning: invalid config at %s:%u\n", path, lineno);
        }
    }

    fclose(fp);
    return 0;
}
