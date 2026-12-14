#define _POSIX_C_SOURCE 200809L
#include "ctl_util.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

bool ct_equal(const char *a, const char *b)
{
    if (!a || !b) {
        return false;
    }
    size_t la = strlen(a);
    size_t lb = strlen(b);
    if (la == 0 || lb == 0) {
        return false;
    }
    size_t diff = la ^ lb;
    for (size_t i = 0; i < lb; i++) {
        diff |= (unsigned char)(a[i % la] ^ b[i]);
    }
    return diff == 0;
}

void sb_appendf(char *buf, size_t cap, size_t *pos, const char *fmt, ...)
{
    if (!buf || cap == 0 || !pos || *pos >= cap) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf + *pos, cap - *pos, fmt, ap);
    va_end(ap);

    if (n < 0) {
        buf[*pos] = '\0';
        return;
    }
    if ((size_t)n >= cap - *pos) {
        *pos = cap - 1;
        buf[*pos] = '\0';
    } else {
        *pos += (size_t)n;
    }
}

void json_append_escaped(char *dst, size_t cap, size_t *pos, const char *src)
{
    if (!dst || cap == 0 || !pos || *pos >= cap) {
        return;
    }
    for (size_t i = 0; src && src[i] != '\0'; i++) {
        unsigned char ch = (unsigned char)src[i];
        const char *esc = NULL;
        if (ch == '"') esc = "\\\"";
        else if (ch == '\\') esc = "\\\\";
        else if (ch == '\n') esc = "\\n";
        else if (ch == '\r') esc = "\\r";
        else if (ch == '\t') esc = "\\t";
        else if (ch < 0x20) continue;

        if (esc) {
            size_t el = strlen(esc);
            if (*pos + el + 1 >= cap) break;
            memcpy(dst + *pos, esc, el);
            *pos += el;
        } else {
            if (*pos + 2 >= cap) break;
            dst[(*pos)++] = (char)ch;
        }
    }
    dst[*pos] = '\0';
}

/* ---------------- Recursive-descent JSON parser ---------------- */

static const char *skip_ws(const char *p)
{
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') {
        p++;
    }
    return p;
}

static int hex_val(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static const char *parse_json_string(const char *p, char *out, size_t cap, bool store)
{
    if (*p != '"') return NULL;
    p++;
    size_t pos = 0;

    while (*p && *p != '"') {
        unsigned char ch = (unsigned char)*p;
        if (ch < 0x20) {
            return NULL; /* unescaped control char invalid in JSON */
        }
        if (ch == '\\') {
            p++;
            if (!*p) return NULL;
            char decoded = *p;
            if (*p == 'n') decoded = '\n';
            else if (*p == 'r') decoded = '\r';
            else if (*p == 't') decoded = '\t';
            else if (*p == 'b') decoded = '\b';
            else if (*p == 'f') decoded = '\f';
            else if (*p == '"' || *p == '\\' || *p == '/') decoded = *p;
            else if (*p == 'u') {
                int d[4];
                for (int k = 0; k < 4; k++) {
                    p++;
                    if (!*p || (d[k] = hex_val(*p)) < 0) return NULL;
                }
                unsigned int cp = (unsigned int)((d[0] << 12) | (d[1] << 8) | (d[2] << 4) | d[3]);
                if (store) {
                    if (cp < 0x80) {
                        if (pos + 1 < cap) out[pos++] = (char)cp;
                    } else if (cp < 0x800) {
                        if (pos + 2 < cap) {
                            out[pos++] = (char)(0xC0 | (cp >> 6));
                            out[pos++] = (char)(0x80 | (cp & 0x3F));
                        }
                    } else {
                        if (pos + 3 < cap) {
                            out[pos++] = (char)(0xE0 | (cp >> 12));
                            out[pos++] = (char)(0x80 | ((cp >> 6) & 0x3F));
                            out[pos++] = (char)(0x80 | (cp & 0x3F));
                        }
                    }
                }
                p++;
                continue;
            } else {
                return NULL;
            }
            if (store && pos + 1 < cap) {
                out[pos++] = decoded;
            }
            p++;
        } else {
            if (store && pos + 1 < cap) {
                out[pos++] = (char)ch;
            }
            p++;
        }
    }
    if (*p != '"') return NULL;
    if (store && cap > 0) {
        out[pos] = '\0';
    }
    return p + 1;
}

static const char *skip_json_value(const char *p, int depth)
{
    if (depth > 32) return NULL;
    p = skip_ws(p);
    if (!*p) return NULL;

    if (*p == '"') {
        return parse_json_string(p, NULL, 0, false);
    }
    if (*p == '{') {
        p = skip_ws(p + 1);
        if (*p == '}') return p + 1;
        for (;;) {
            p = skip_ws(p);
            if (*p != '"') return NULL;
            p = parse_json_string(p, NULL, 0, false);
            if (!p) return NULL;
            p = skip_ws(p);
            if (*p != ':') return NULL;
            p = skip_json_value(p + 1, depth + 1);
            if (!p) return NULL;
            p = skip_ws(p);
            if (*p == ',') { p++; continue; }
            if (*p == '}') return p + 1;
            return NULL;
        }
    }
    if (*p == '[') {
        p = skip_ws(p + 1);
        if (*p == ']') return p + 1;
        for (;;) {
            p = skip_json_value(p, depth + 1);
            if (!p) return NULL;
            p = skip_ws(p);
            if (*p == ',') { p++; continue; }
            if (*p == ']') return p + 1;
            return NULL;
        }
    }
    if (strncmp(p, "true", 4) == 0) return p + 4;
    if (strncmp(p, "false", 5) == 0) return p + 5;
    if (strncmp(p, "null", 4) == 0) return p + 4;
    if (*p == '-' || isdigit((unsigned char)*p)) {
        if (*p == '-') p++;
        if (!isdigit((unsigned char)*p)) return NULL;
        while (isdigit((unsigned char)*p)) p++;
        if (*p == '.') {
            p++;
            if (!isdigit((unsigned char)*p)) return NULL;
            while (isdigit((unsigned char)*p)) p++;
        }
        if (*p == 'e' || *p == 'E') {
            p++;
            if (*p == '+' || *p == '-') p++;
            if (!isdigit((unsigned char)*p)) return NULL;
            while (isdigit((unsigned char)*p)) p++;
        }
        return p;
    }
    return NULL;
}

static const char *find_top_level_val(const char *json, const char *key)
{
    if (!json || !key) return NULL;
    const char *p = skip_ws(json);
    if (*p != '{') return NULL;
    p = skip_ws(p + 1);
    if (*p == '}') return NULL;

    char kbuf[128];
    for (;;) {
        p = skip_ws(p);
        if (*p != '"') return NULL;
        p = parse_json_string(p, kbuf, sizeof(kbuf), true);
        if (!p) return NULL;
        p = skip_ws(p);
        if (*p != ':') return NULL;
        p = skip_ws(p + 1);

        if (strcmp(kbuf, key) == 0) {
            return p;
        }
        p = skip_json_value(p, 0);
        if (!p) return NULL;
        p = skip_ws(p);
        if (*p == ',') { p++; continue; }
        return NULL;
    }
}

bool json_find_object_str(const char *json, const char *key, char *out, size_t cap)
{
    const char *v = find_top_level_val(json, key);
    if (!v || *v != '"') return false;
    return parse_json_string(v, out, cap, true) != NULL;
}

bool json_find_object_int(const char *json, const char *key, int *out)
{
    const char *v = find_top_level_val(json, key);
    if (!v || (*v != '-' && !isdigit((unsigned char)*v))) return false;
    char *end = NULL;
    long lv = strtol(v, &end, 10);
    if (end == v) return false;
    const char *after = skip_ws(end);
    if (*after != ',' && *after != '}' && *after != '\0') return false;
    *out = (int)lv;
    return true;
}

bool json_find_object_bool(const char *json, const char *key, bool *out)
{
    const char *v = find_top_level_val(json, key);
    if (!v) return false;
    if (strncmp(v, "true", 4) == 0) {
        *out = true;
        return true;
    }
    if (strncmp(v, "false", 5) == 0) {
        *out = false;
        return true;
    }
    return false;
}

bool is_http_or_https_url(const char *url)
{
    if (!url) return false;
    size_t len = strlen(url);
    if (len < 10 || len > 512) return false;
    if (strncmp(url, "http://", 7) != 0 && strncmp(url, "https://", 8) != 0) {
        return false;
    }
    const char *host = strstr(url, "://") + 3;
    if (*host == '\0' || *host == '/') return false;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)url[i];
        if (c <= 0x20 || c == 0x7F) return false;
    }
    return true;
}

bool is_valid_hex_color(const char *c)
{
    if (!c || c[0] != '#') return false;
    size_t len = strlen(c);
    if (len != 4 && len != 7) return false;
    for (size_t i = 1; i < len; i++) {
        if (!isxdigit((unsigned char)c[i])) return false;
    }
    return true;
}

bool json_validate_tiles_array(const char *json, char *norm_out, size_t norm_cap)
{
    if (!json || !norm_out || norm_cap < 16) return false;
    const char *p = skip_ws(json);
    if (*p != '[') return false;
    p = skip_ws(p + 1);

    size_t pos = 0;
    sb_appendf(norm_out, norm_cap, &pos, "[\n");

    if (*p == ']') {
        p = skip_ws(p + 1);
        if (*p != '\0') return false;
        sb_appendf(norm_out, norm_cap, &pos, "]");
        return true;
    }

    size_t count = 0;
    for (;;) {
        if (count >= 64) return false;
        p = skip_ws(p);
        if (*p != '{') return false;
        p = skip_ws(p + 1);

        char name[96] = {0};
        char url[520] = {0};
        char color[16] = "#2563eb";
        char badge[16] = {0};
        bool has_name = false;
        bool has_url = false;

        if (*p != '}') {
            for (;;) {
                char key[64];
                p = skip_ws(p);
                if (*p != '"') return false;
                p = parse_json_string(p, key, sizeof(key), true);
                if (!p) return false;
                p = skip_ws(p);
                if (*p != ':') return false;
                p = skip_ws(p + 1);

                if (strcmp(key, "name") == 0) {
                    if (*p != '"') return false;
                    p = parse_json_string(p, name, sizeof(name), true);
                    if (!p || !is_safe_text(name, 64)) return false;
                    has_name = true;
                } else if (strcmp(key, "url") == 0) {
                    if (*p != '"') return false;
                    p = parse_json_string(p, url, sizeof(url), true);
                    if (!p || !is_http_or_https_url(url)) return false;
                    has_url = true;
                } else if (strcmp(key, "color") == 0) {
                    if (*p != '"') return false;
                    p = parse_json_string(p, color, sizeof(color), true);
                    if (!p || !is_valid_hex_color(color)) return false;
                } else if (strcmp(key, "badge") == 0) {
                    if (*p != '"') return false;
                    p = parse_json_string(p, badge, sizeof(badge), true);
                    if (!p) return false;
                    if (badge[0] != '\0' && !is_safe_text(badge, 8)) return false;
                } else {
                    p = skip_json_value(p, 1);
                    if (!p) return false;
                }

                p = skip_ws(p);
                if (*p == ',') { p++; continue; }
                if (*p == '}') { p++; break; }
                return false;
            }
        } else {
            return false;
        }

        if (!has_name || !has_url) return false;

        if (badge[0] == '\0') {
            snprintf(badge, sizeof(badge), "%.2s", name);
            for (size_t i = 0; badge[i]; i++) {
                badge[i] = (char)toupper((unsigned char)badge[i]);
            }
        }

        char name_e[256] = {0}, url_e[1088] = {0}, badge_e[32] = {0};
        size_t np = 0, up = 0, bp = 0;
        json_append_escaped(name_e, sizeof(name_e), &np, name);
        json_append_escaped(url_e, sizeof(url_e), &up, url);
        json_append_escaped(badge_e, sizeof(badge_e), &bp, badge);

        sb_appendf(norm_out, norm_cap, &pos,
                   "%s  {\"name\":\"%s\",\"url\":\"%s\",\"color\":\"%s\",\"badge\":\"%s\"}",
                   count == 0 ? "" : ",\n", name_e, url_e, color, badge_e);
        count++;

        p = skip_ws(p);
        if (*p == ',') { p++; continue; }
        if (*p == ']') {
            p = skip_ws(p + 1);
            if (*p != '\0') return false;
            break;
        }
        return false;
    }

    sb_appendf(norm_out, norm_cap, &pos, "\n]");
    return pos + 2 < norm_cap;
}

bool is_valid_mac(const char *s)
{
    if (!s || strlen(s) != 17) return false;
    for (int i = 0; i < 17; i++) {
        if ((i % 3) == 2) {
            if (s[i] != ':') return false;
        } else {
            if (!isxdigit((unsigned char)s[i])) return false;
        }
    }
    return true;
}

bool is_safe_ident(const char *s, size_t max_len)
{
    if (!s) return false;
    size_t len = strlen(s);
    if (len == 0 || len > max_len) return false;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        if (!isalnum(c) && c != '-' && c != '_' && c != '.' && c != '@' && c != ':') {
            return false;
        }
    }
    return true;
}

bool is_safe_text(const char *s, size_t max_len)
{
    if (!s) return false;
    size_t len = strlen(s);
    if (len == 0 || len > max_len) return false;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x20 || c == 0x7F) return false;
    }
    return true;
}

bool is_valid_host_hdr(const char *host, int port)
{
    if (!host || *host == '\0') return false;
    char exp1[32], exp2[32];
    snprintf(exp1, sizeof(exp1), "127.0.0.1:%d", port);
    snprintf(exp2, sizeof(exp2), "localhost:%d", port);
    return (strcmp(host, "127.0.0.1") == 0 ||
            strcasecmp(host, "localhost") == 0 ||
            strcmp(host, exp1) == 0 ||
            strcasecmp(host, exp2) == 0);
}

bool http_get_header(const char *req, const char *hdr_end,
                     const char *name, char *out, size_t cap)
{
    size_t nlen = strlen(name);
    const char *p = strstr(req, "\r\n");
    if (!p || p >= hdr_end) return false;
    p += 2;

    while (p < hdr_end) {
        const char *eol = strstr(p, "\r\n");
        if (!eol || eol > hdr_end) eol = hdr_end;
        if ((size_t)(eol - p) > nlen &&
            strncasecmp(p, name, nlen) == 0 &&
            p[nlen] == ':') {
            const char *v = p + nlen + 1;
            while (v < eol && (*v == ' ' || *v == '\t')) v++;
            const char *ve = eol;
            while (ve > v && (ve[-1] == ' ' || ve[-1] == '\t')) ve--;
            size_t vlen = (size_t)(ve - v);
            if (vlen >= cap) vlen = cap - 1;
            memcpy(out, v, vlen);
            out[vlen] = '\0';
            return true;
        }
        if (eol == hdr_end) break;
        p = eol + 2;
    }
    return false;
}

size_t nmcli_split_escaped(const char *line, char fields[][256], size_t max_fields)
{
    if (!line || max_fields == 0) return 0;
    size_t f = 0;
    size_t pos = 0;
    memset(fields[0], 0, 256);

    for (size_t i = 0; line[i] != '\0'; i++) {
        if (line[i] == '\\' && line[i + 1] != '\0') {
            i++;
            if (pos + 1 < 256) fields[f][pos++] = line[i];
        } else if (line[i] == ':') {
            fields[f][pos] = '\0';
            if (f + 1 >= max_fields) {
                return f + 1;
            }
            f++;
            pos = 0;
            memset(fields[f], 0, 256);
        } else {
            if (pos + 1 < 256) fields[f][pos++] = line[i];
        }
    }
    fields[f][pos] = '\0';
    return f + 1;
}

void url_decode_inplace(char *s)
{
    char *dst = s;
    for (const char *src = s; *src; src++) {
        if (*src == '+') {
            *dst++ = ' ';
        } else if (*src == '%' && src[1] && src[2]) {
            int h = hex_val(src[1]);
            int l = hex_val(src[2]);
            if (h >= 0 && l >= 0) {
                *dst++ = (char)((h << 4) | l);
                src += 2;
            } else {
                *dst++ = *src;
            }
        } else {
            *dst++ = *src;
        }
    }
    *dst = '\0';
}

bool form_get_param(const char *body, const char *key, char *out, size_t cap)
{
    if (!body || !key || !out || cap == 0) return false;
    size_t klen = strlen(key);
    const char *p = body;

    while (*p) {
        const char *amp = strchr(p, '&');
        size_t seg_len = amp ? (size_t)(amp - p) : strlen(p);
        const char *eq = memchr(p, '=', seg_len);
        if (eq && (size_t)(eq - p) == klen && strncmp(p, key, klen) == 0) {
            size_t vlen = (size_t)((p + seg_len) - (eq + 1));
            if (vlen >= cap) vlen = cap - 1;
            memcpy(out, eq + 1, vlen);
            out[vlen] = '\0';
            url_decode_inplace(out);
            return true;
        }
        if (!amp) break;
        p = amp + 1;
    }
    return false;
}
