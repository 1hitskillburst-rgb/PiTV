#ifndef PITV_CTL_UTIL_H
#define PITV_CTL_UTIL_H

#include <stdbool.h>
#include <stddef.h>

/* Constant-time string comparison (non-empty) */
bool ct_equal(const char *a, const char *b);

/* Safe bounded snprintf append helper */
void sb_appendf(char *buf, size_t cap, size_t *pos, const char *fmt, ...)
    __attribute__((format(printf, 4, 5)));

/* JSON string escaping */
void json_append_escaped(char *dst, size_t cap, size_t *pos, const char *src);

/* Recursive-descent JSON helpers */
bool json_find_object_str(const char *json, const char *key, char *out, size_t cap);
bool json_find_object_int(const char *json, const char *key, int *out);
bool json_find_object_bool(const char *json, const char *key, bool *out);

/* Validate & normalize tiles.json array: http(s) URLs only, valid hex color, bounded strings */
bool json_validate_tiles_array(const char *json, char *norm_out, size_t norm_cap);

/* Validation helpers */
bool is_valid_mac(const char *s);
bool is_safe_ident(const char *s, size_t max_len);
bool is_safe_text(const char *s, size_t max_len);
bool is_http_or_https_url(const char *url);
bool is_valid_hex_color(const char *c);
bool is_valid_host_hdr(const char *host, int port);

/* Case-insensitive HTTP header lookup inside [req, hdr_end) */
bool http_get_header(const char *req, const char *hdr_end,
                     const char *name, char *out, size_t cap);

/* Parse escaped nmcli -t line (colon separator, \: and \\ escapes) */
size_t nmcli_split_escaped(const char *line, char fields[][256], size_t max_fields);

/* URL-decode application/x-www-form-urlencoded value */
void url_decode_inplace(char *s);
bool form_get_param(const char *body, const char *key, char *out, size_t cap);

#endif /* PITV_CTL_UTIL_H */
