#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#define DEFAULT_PORT       8787
#define DEFAULT_WEB_ROOT   "/opt/pitv/launcher"
#define DEFAULT_TILES_PATH "/etc/pitv/tiles.json"
#define DEFAULT_TOKEN_PATH "/etc/pitv/api.token"
#define DEFAULT_PITVD_SOCK "/run/pitv/pitvd.sock"

#define REQ_BUF_SZ  81920
#define CMD_OUT_SZ  32768

typedef struct {
    int         port;
    const char *web_root;
    const char *tiles_path;
    const char *token_path;
    const char *pitvd_sock;
    char        token[128];
} ctl_cfg_t;

static volatile sig_atomic_t g_running = 1;

static void on_sig(int sig)
{
    (void)sig;
    g_running = 0;
}

static bool ct_equal(const char *a, const char *b)
{
    size_t la = strlen(a);
    size_t lb = strlen(b);
    unsigned char diff = (unsigned char)(la ^ lb);
    size_t n = la < lb ? la : lb;
    for (size_t i = 0; i < n; i++) {
        diff |= (unsigned char)(a[i] ^ b[i]);
    }
    return diff == 0 && la > 0;
}

static int load_token(ctl_cfg_t *cfg)
{
    FILE *fp = fopen(cfg->token_path, "r");
    if (!fp) {
        return -1;
    }
    if (!fgets(cfg->token, sizeof(cfg->token), fp)) {
        fclose(fp);
        return -1;
    }
    fclose(fp);
    size_t len = strlen(cfg->token);
    while (len > 0 && (cfg->token[len - 1] == '\n' ||
                       cfg->token[len - 1] == '\r' ||
                       cfg->token[len - 1] == ' ')) {
        cfg->token[--len] = '\0';
    }
    return len > 0 ? 0 : -1;
}

static ssize_t write_all(int fd, const void *buf, size_t len)
{
    const char *p = (const char *)buf;
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = write(fd, p + sent, len - sent);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        sent += (size_t)n;
    }
    return (ssize_t)sent;
}

static void send_response(int fd, int status, const char *status_text,
                          const char *ctype, const char *body, size_t body_len)
{
    char hdr[512];
    int hlen = snprintf(
        hdr, sizeof(hdr),
        "HTTP/1.1 %d %s\r\n"
        "Content-Type: %s\r\n"
        "Content-Length: %zu\r\n"
        "Cache-Control: no-store\r\n"
        "X-Content-Type-Options: nosniff\r\n"
        "Connection: close\r\n\r\n",
        status, status_text, ctype, body_len);
    if (hlen > 0) {
        (void)write_all(fd, hdr, (size_t)hlen);
        if (body && body_len > 0) {
            (void)write_all(fd, body, body_len);
        }
    }
}

static void send_json(int fd, int status, const char *json)
{
    const char *st_text = (status == 200) ? "OK" :
                          (status == 400) ? "Bad Request" :
                          (status == 401) ? "Unauthorized" :
                          (status == 404) ? "Not Found" : "Internal Error";
    send_response(fd, status, st_text, "application/json; charset=utf-8",
                  json, strlen(json));
}

static void json_append_escaped(char *dst, size_t cap, size_t *pos, const char *src)
{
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
    if (*pos < cap) {
        dst[*pos] = '\0';
    }
}

static int run_cmd_capture(const char *const argv[], char *out, size_t out_sz)
{
    int pfd[2];
    if (pipe(pfd) < 0) {
        return -1;
    }

    pid_t pid = fork();
    if (pid < 0) {
        close(pfd[0]);
        close(pfd[1]);
        return -1;
    }

    if (pid == 0) {
        close(pfd[0]);
        dup2(pfd[1], STDOUT_FILENO);
        dup2(pfd[1], STDERR_FILENO);
        close(pfd[1]);
        setenv("LC_ALL", "C", 1);
        execvp(argv[0], (char *const *)argv);
        _exit(127);
    }

    close(pfd[1]);
    size_t total = 0;
    while (total + 1 < out_sz) {
        ssize_t n = read(pfd[0], out + total, out_sz - 1 - total);
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (n == 0) break;
        total += (size_t)n;
    }
    out[total] = '\0';
    close(pfd[0]);

    int st = 0;
    if (waitpid(pid, &st, 0) < 0) {
        return -1;
    }
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static void run_cmd_detached(const char *const argv[])
{
    pid_t pid = fork();
    if (pid == 0) {
        if (fork() == 0) {
            int devnull = open("/dev/null", O_RDWR);
            if (devnull >= 0) {
                dup2(devnull, STDIN_FILENO);
                dup2(devnull, STDOUT_FILENO);
                dup2(devnull, STDERR_FILENO);
                close(devnull);
            }
            execvp(argv[0], (char *const *)argv);
            _exit(127);
        }
        _exit(0);
    }
    if (pid > 0) {
        (void)waitpid(pid, NULL, 0);
    }
}

static int send_pitvd_cmd(const ctl_cfg_t *cfg, const char *cmd)
{
    struct sockaddr_un addr;
    int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;

    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if (strlen(cfg->pitvd_sock) >= sizeof(addr.sun_path)) {
        close(fd);
        return -1;
    }
    snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", cfg->pitvd_sock);
    ssize_t n = sendto(fd, cmd, strlen(cmd), 0,
                       (struct sockaddr *)&addr, sizeof(addr));
    close(fd);
    return n > 0 ? 0 : -1;
}

/* Simple flat JSON string extractor for {"key":"value"} */
static bool json_get_str(const char *json, const char *key, char *out, size_t cap)
{
    char pat[64];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(json, pat);
    if (!p) return false;
    p += strlen(pat);
    while (*p && (*p == ' ' || *p == '\t' || *p == ':')) p++;
    if (*p != '"') return false;
    p++;

    size_t i = 0;
    while (*p && *p != '"' && i + 1 < cap) {
        if (*p == '\\' && *(p + 1) != '\0') {
            p++;
        }
        out[i++] = *p++;
    }
    out[i] = '\0';
    return (*p == '"');
}

static bool json_get_int(const char *json, const char *key, int *out)
{
    char pat[64];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(json, pat);
    if (!p) return false;
    p += strlen(pat);
    while (*p && (*p == ' ' || *p == '\t' || *p == ':')) p++;
    if (!*p || (!isdigit((unsigned char)*p) && *p != '-')) return false;
    *out = atoi(p);
    return true;
}

static bool is_valid_mac(const char *s)
{
    if (strlen(s) != 17) return false;
    for (int i = 0; i < 17; i++) {
        if ((i % 3) == 2) {
            if (s[i] != ':') return false;
        } else {
            if (!isxdigit((unsigned char)s[i])) return false;
        }
    }
    return true;
}

static bool is_safe_ident(const char *s, size_t max_len)
{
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

static bool is_safe_text(const char *s, size_t max_len)
{
    size_t len = strlen(s);
    if (len == 0 || len > max_len) return false;
    for (size_t i = 0; i < len; i++) {
        if ((unsigned char)s[i] < 0x20) return false;
    }
    return true;
}

static void handle_api_status(int fd)
{
    char out[CMD_OUT_SZ];
    char net_esc[256] = "Offline";
    double temp_c = 0.0;
    int vol_pct = 100;
    bool muted = false;
    long mem_total_mb = 0;
    long mem_avail_mb = 0;

    FILE *tf = fopen("/sys/class/thermal/thermal_zone0/temp", "r");
    if (tf) {
        long mdeg = 0;
        if (fscanf(tf, "%ld", &mdeg) == 1) {
            temp_c = (double)mdeg / 1000.0;
        }
        fclose(tf);
    }

    FILE *mf = fopen("/proc/meminfo", "r");
    if (mf) {
        char line[128];
        while (fgets(line, sizeof(line), mf)) {
            long kb = 0;
            if (sscanf(line, "MemTotal: %ld kB", &kb) == 1) mem_total_mb = kb / 1024;
            else if (sscanf(line, "MemAvailable: %ld kB", &kb) == 1) mem_avail_mb = kb / 1024;
        }
        fclose(mf);
    }

    const char *wp_argv[] = { "wpctl", "get-volume", "@DEFAULT_AUDIO_SINK@", NULL };
    if (run_cmd_capture(wp_argv, out, sizeof(out)) == 0) {
        double v = 1.0;
        if (sscanf(out, "Volume: %lf", &v) == 1) {
            vol_pct = (int)(v * 100.0 + 0.5);
        }
        if (strstr(out, "[MUTED]") != NULL) {
            muted = true;
        }
    }

    const char *nm_argv[] = { "nmcli", "-t", "-f", "TYPE,STATE,CONNECTION", "dev", NULL };
    if (run_cmd_capture(nm_argv, out, sizeof(out)) == 0) {
        char *save = NULL;
        char *line = strtok_r(out, "\n", &save);
        while (line) {
            char *c1 = strchr(line, ':');
            char *c2 = c1 ? strchr(c1 + 1, ':') : NULL;
            if (c1 && c2 && strncmp(c1 + 1, "connected", 9) == 0) {
                size_t p = 0;
                char tmp[192];
                *c1 = '\0';
                snprintf(tmp, sizeof(tmp), "%s: %s", line, c2 + 1);
                json_append_escaped(net_esc, sizeof(net_esc), &p, tmp);
                break;
            }
            line = strtok_r(NULL, "\n", &save);
        }
    }

    char resp[1024];
    snprintf(resp, sizeof(resp),
             "{\"temp_c\":%.1f,\"mem_total_mb\":%ld,\"mem_avail_mb\":%ld,"
             "\"volume\":%d,\"muted\":%s,\"network\":\"%s\"}",
             temp_c, mem_total_mb, mem_avail_mb,
             vol_pct, muted ? "true" : "false", net_esc);
    send_json(fd, 200, resp);
}

static void handle_api_wifi_list(int fd)
{
    char out[CMD_OUT_SZ];
    const char *argv[] = {
        "nmcli", "-t", "-e", "no", "-f", "IN-USE,SSID,SIGNAL,SECURITY",
        "dev", "wifi", "list", NULL
    };
    if (run_cmd_capture(argv, out, sizeof(out)) != 0) {
        send_json(fd, 200, "[]");
        return;
    }

    char resp[CMD_OUT_SZ];
    size_t pos = 0;
    pos += (size_t)snprintf(resp + pos, sizeof(resp) - pos, "[");

    char *save = NULL;
    char *line = strtok_r(out, "\n", &save);
    bool first = true;
    while (line && pos + 512 < sizeof(resp)) {
        char *f1 = strchr(line, ':');
        char *f2 = f1 ? strchr(f1 + 1, ':') : NULL;
        char *f3 = f2 ? strchr(f2 + 1, ':') : NULL;
        if (f1 && f2 && f3) {
            *f1 = *f2 = *f3 = '\0';
            const char *in_use = line;
            const char *ssid = f1 + 1;
            int sig = atoi(f2 + 1);
            const char *sec = f3 + 1;
            if (*ssid != '\0') {
                char ssid_e[256] = {0};
                char sec_e[128] = {0};
                size_t p1 = 0, p2 = 0;
                json_append_escaped(ssid_e, sizeof(ssid_e), &p1, ssid);
                json_append_escaped(sec_e, sizeof(sec_e), &p2, sec);
                pos += (size_t)snprintf(
                    resp + pos, sizeof(resp) - pos,
                    "%s{\"active\":%s,\"ssid\":\"%s\",\"signal\":%d,\"security\":\"%s\"}",
                    first ? "" : ",",
                    (in_use[0] == '*') ? "true" : "false",
                    ssid_e, sig, sec_e);
                first = false;
            }
        }
        line = strtok_r(NULL, "\n", &save);
    }
    snprintf(resp + pos, sizeof(resp) - pos, "]");
    send_json(fd, 200, resp);
}

static void handle_api_wifi_connect(int fd, const char *body)
{
    char ssid[96] = {0};
    char pass[128] = {0};
    char out[2048];
    if (!json_get_str(body, "ssid", ssid, sizeof(ssid)) || !is_safe_text(ssid, 64)) {
        send_json(fd, 400, "{\"ok\":false,\"error\":\"invalid ssid\"}");
        return;
    }
    (void)json_get_str(body, "password", pass, sizeof(pass));

    int rc;
    if (pass[0] != '\0') {
        const char *argv[] = { "nmcli", "dev", "wifi", "connect", ssid, "password", pass, NULL };
        rc = run_cmd_capture(argv, out, sizeof(out));
    } else {
        const char *argv[] = { "nmcli", "dev", "wifi", "connect", ssid, NULL };
        rc = run_cmd_capture(argv, out, sizeof(out));
    }

    char esc[1024] = {0};
    size_t p = 0;
    json_append_escaped(esc, sizeof(esc), &p, out);
    char resp[1280];
    snprintf(resp, sizeof(resp), "{\"ok\":%s,\"message\":\"%s\"}",
             rc == 0 ? "true" : "false", esc);
    send_json(fd, rc == 0 ? 200 : 400, resp);
}

static void handle_api_bt_list(int fd)
{
    char devs[CMD_OUT_SZ] = {0};
    char conn[CMD_OUT_SZ] = {0};
    const char *a_all[]  = { "bluetoothctl", "devices", NULL };
    const char *a_conn[] = { "bluetoothctl", "devices", "Connected", NULL };
    (void)run_cmd_capture(a_all, devs, sizeof(devs));
    (void)run_cmd_capture(a_conn, conn, sizeof(conn));

    char resp[CMD_OUT_SZ];
    size_t pos = 0;
    pos += (size_t)snprintf(resp + pos, sizeof(resp) - pos, "[");

    char *save = NULL;
    char *line = strtok_r(devs, "\n", &save);
    bool first = true;
    while (line && pos + 384 < sizeof(resp)) {
        if (strncmp(line, "Device ", 7) == 0 && strlen(line) > 25) {
            char mac[18];
            memcpy(mac, line + 7, 17);
            mac[17] = '\0';
            if (is_valid_mac(mac)) {
                const char *name = line + 25;
                bool is_conn = (strstr(conn, mac) != NULL);
                char name_e[256] = {0};
                size_t p = 0;
                json_append_escaped(name_e, sizeof(name_e), &p, name);
                pos += (size_t)snprintf(
                    resp + pos, sizeof(resp) - pos,
                    "%s{\"mac\":\"%s\",\"name\":\"%s\",\"connected\":%s}",
                    first ? "" : ",", mac, name_e, is_conn ? "true" : "false");
                first = false;
            }
        }
        line = strtok_r(NULL, "\n", &save);
    }
    snprintf(resp + pos, sizeof(resp) - pos, "]");
    send_json(fd, 200, resp);
}

static void handle_api_bt_action(int fd, const char *body)
{
    char action[32] = {0};
    char mac[32] = {0};
    char out[2048] = {0};

    if (!json_get_str(body, "action", action, sizeof(action))) {
        send_json(fd, 400, "{\"ok\":false,\"error\":\"missing action\"}");
        return;
    }

    if (strcmp(action, "pair_xbox") == 0) {
        const char *argv[] = { "sudo", "/usr/local/bin/pitv-pair", "--auto", NULL };
        run_cmd_detached(argv);
        send_json(fd, 200, "{\"ok\":true,\"message\":\"Scanning for Xbox controller in pairing mode...\"}");
        return;
    }

    if (!json_get_str(body, "mac", mac, sizeof(mac)) || !is_valid_mac(mac)) {
        send_json(fd, 400, "{\"ok\":false,\"error\":\"invalid mac\"}");
        return;
    }

    if (strcmp(action, "connect") == 0 ||
        strcmp(action, "disconnect") == 0 ||
        strcmp(action, "remove") == 0) {
        const char *argv[] = { "bluetoothctl", action, mac, NULL };
        int rc = run_cmd_capture(argv, out, sizeof(out));
        send_json(fd, rc == 0 ? 200 : 400,
                  rc == 0 ? "{\"ok\":true}" : "{\"ok\":false}");
        return;
    }

    send_json(fd, 400, "{\"ok\":false,\"error\":\"unknown action\"}");
}

static void handle_api_audio_get(int fd)
{
    char out[CMD_OUT_SZ] = {0};
    char resp[CMD_OUT_SZ];
    int vol_pct = 100;
    bool muted = false;

    const char *v_argv[] = { "wpctl", "get-volume", "@DEFAULT_AUDIO_SINK@", NULL };
    if (run_cmd_capture(v_argv, out, sizeof(out)) == 0) {
        double v = 1.0;
        if (sscanf(out, "Volume: %lf", &v) == 1) vol_pct = (int)(v * 100.0 + 0.5);
        if (strstr(out, "[MUTED]") != NULL) muted = true;
    }

    size_t pos = (size_t)snprintf(resp, sizeof(resp),
                                  "{\"volume\":%d,\"muted\":%s,\"sinks\":[",
                                  vol_pct, muted ? "true" : "false");

    const char *s_argv[] = { "wpctl", "status", NULL };
    if (run_cmd_capture(s_argv, out, sizeof(out)) == 0) {
        bool in_audio = false;
        bool in_sinks = false;
        bool first = true;
        char *save = NULL;
        char *line = strtok_r(out, "\n", &save);
        while (line && pos + 384 < sizeof(resp)) {
            if (strncmp(line, "Audio", 5) == 0) { in_audio = true; in_sinks = false; }
            else if (strncmp(line, "Video", 5) == 0 || strncmp(line, "Settings", 8) == 0) {
                in_audio = false; in_sinks = false;
            } else if (in_audio && strstr(line, "Sinks:") != NULL) {
                in_sinks = true;
            } else if (in_sinks && (strstr(line, "Sources:") != NULL ||
                                    strstr(line, "Filters:") != NULL ||
                                    strstr(line, "Streams:") != NULL)) {
                in_sinks = false;
            } else if (in_sinks) {
                const char *p = line;
                bool def = false;
                while (*p && !isdigit((unsigned char)*p)) {
                    if (*p == '*') def = true;
                    p++;
                }
                if (isdigit((unsigned char)*p)) {
                    int id = atoi(p);
                    const char *dot = strchr(p, '.');
                    if (dot) {
                        const char *nm = dot + 1;
                        while (*nm == ' ') nm++;
                        char nm_e[256] = {0};
                        size_t np = 0;
                        json_append_escaped(nm_e, sizeof(nm_e), &np, nm);
                        pos += (size_t)snprintf(
                            resp + pos, sizeof(resp) - pos,
                            "%s{\"id\":%d,\"name\":\"%s\",\"default\":%s}",
                            first ? "" : ",", id, nm_e, def ? "true" : "false");
                        first = false;
                    }
                }
            }
            line = strtok_r(NULL, "\n", &save);
        }
    }
    snprintf(resp + pos, sizeof(resp) - pos, "]}");
    send_json(fd, 200, resp);
}

static void handle_api_audio_set(int fd, const char *body)
{
    int vol = -1;
    char mute[16] = {0};
    int sink_id = -1;

    if (json_get_int(body, "volume", &vol)) {
        if (vol < 0) vol = 0;
        if (vol > 150) vol = 150;
        char arg[16];
        snprintf(arg, sizeof(arg), "%d%%", vol);
        const char *argv[] = { "wpctl", "set-volume", "@DEFAULT_AUDIO_SINK@", arg, NULL };
        char out[256];
        (void)run_cmd_capture(argv, out, sizeof(out));
    }
    if (json_get_str(body, "mute", mute, sizeof(mute)) &&
        (strcmp(mute, "toggle") == 0 || strcmp(mute, "0") == 0 || strcmp(mute, "1") == 0)) {
        const char *argv[] = { "wpctl", "set-mute", "@DEFAULT_AUDIO_SINK@", mute, NULL };
        char out[256];
        (void)run_cmd_capture(argv, out, sizeof(out));
    }
    if (json_get_int(body, "sink", &sink_id) && sink_id > 0) {
        char arg[16];
        snprintf(arg, sizeof(arg), "%d", sink_id);
        const char *argv[] = { "wpctl", "set-default", arg, NULL };
        char out[256];
        (void)run_cmd_capture(argv, out, sizeof(out));
    }
    handle_api_audio_get(fd);
}

static void handle_api_display_get(int fd)
{
    char out[CMD_OUT_SZ] = {0};
    const char *argv[] = { "wlr-randr", NULL };
    if (run_cmd_capture(argv, out, sizeof(out)) != 0) {
        send_json(fd, 200, "{\"output\":\"\",\"modes\":[]}");
        return;
    }

    char output_name[64] = {0};
    char resp[CMD_OUT_SZ];
    size_t pos = 0;
    bool in_modes = false;
    bool first = true;

    char *save = NULL;
    char *line = strtok_r(out, "\n", &save);
    while (line) {
        if (line[0] != ' ' && line[0] != '\t') {
            if (output_name[0] == '\0') {
                sscanf(line, "%63s", output_name);
                pos = (size_t)snprintf(resp, sizeof(resp),
                                       "{\"output\":\"%s\",\"modes\":[", output_name);
            } else {
                break;
            }
        } else if (strstr(line, "Modes:") != NULL) {
            in_modes = true;
        } else if (in_modes && pos + 256 < sizeof(resp)) {
            char mode_str[64] = {0};
            char hz_str[32] = {0};
            if (sscanf(line, " %63s px, %31s Hz", mode_str, hz_str) == 2) {
                bool cur = (strstr(line, "(current)") != NULL);
                char val[128];
                snprintf(val, sizeof(val), "%s@%sHz", mode_str, hz_str);
                pos += (size_t)snprintf(
                    resp + pos, sizeof(resp) - pos,
                    "%s{\"mode\":\"%s\",\"current\":%s}",
                    first ? "" : ",", val, cur ? "true" : "false");
                first = false;
            } else if (line[0] == ' ' && line[2] != ' ') {
                in_modes = false;
            }
        }
        line = strtok_r(NULL, "\n", &save);
    }
    if (pos == 0) {
        send_json(fd, 200, "{\"output\":\"\",\"modes\":[]}");
        return;
    }
    snprintf(resp + pos, sizeof(resp) - pos, "]}");
    send_json(fd, 200, resp);
}

static void handle_api_display_set(int fd, const char *body)
{
    char output[64] = {0};
    char mode[64] = {0};
    char out[1024];

    if (!json_get_str(body, "output", output, sizeof(output)) ||
        !json_get_str(body, "mode", mode, sizeof(mode)) ||
        !is_safe_ident(output, 48) || !is_safe_ident(mode, 48)) {
        send_json(fd, 400, "{\"ok\":false,\"error\":\"invalid output or mode\"}");
        return;
    }

    const char *argv[] = { "wlr-randr", "--output", output, "--mode", mode, NULL };
    int rc = run_cmd_capture(argv, out, sizeof(out));
    send_json(fd, rc == 0 ? 200 : 400,
              rc == 0 ? "{\"ok\":true}" : "{\"ok\":false}");
}

static void handle_api_tiles_save(int fd, const ctl_cfg_t *cfg, const char *body)
{
    size_t len = strlen(body);
    while (len > 0 && isspace((unsigned char)body[len - 1])) len--;
    while (*body && isspace((unsigned char)*body)) { body++; len--; }

    if (len < 2 || len > 65536 || body[0] != '[' || body[len - 1] != ']') {
        send_json(fd, 400, "{\"ok\":false,\"error\":\"tiles must be a JSON array\"}");
        return;
    }

    char tmp_path[256];
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", cfg->tiles_path);
    FILE *fp = fopen(tmp_path, "w");
    if (fp) {
        fwrite(body, 1, len, fp);
        fputc('\n', fp);
        fclose(fp);
        if (rename(tmp_path, cfg->tiles_path) == 0) {
            send_json(fd, 200, "{\"ok\":true}");
            return;
        }
        (void)unlink(tmp_path);
    }

    /* Fallback if directory is 0755 root:root and only tiles.json is group-writable */
    fp = fopen(cfg->tiles_path, "w");
    if (!fp) {
        send_json(fd, 500, "{\"ok\":false,\"error\":\"cannot write tiles\"}");
        return;
    }
    fwrite(body, 1, len, fp);
    fputc('\n', fp);
    fclose(fp);
    send_json(fd, 200, "{\"ok\":true}");
}

static void handle_api_power(int fd, const char *body)
{
    char action[32] = {0};
    if (!json_get_str(body, "action", action, sizeof(action))) {
        send_json(fd, 400, "{\"ok\":false}");
        return;
    }

    if (strcmp(action, "reboot") == 0 ||
        strcmp(action, "shutdown") == 0 ||
        strcmp(action, "restart-brave") == 0 ||
        strcmp(action, "update") == 0) {
        const char *argv[] = { "sudo", "/usr/local/bin/pitv-power", action, NULL };
        send_json(fd, 200, "{\"ok\":true}");
        run_cmd_detached(argv);
        return;
    }
    send_json(fd, 400, "{\"ok\":false,\"error\":\"invalid action\"}");
}

static void serve_file(int fd, const char *path, const char *ctype)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        send_response(fd, 404, "Not Found", "text/plain", "Not Found\n", 10);
        return;
    }
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (sz < 0 || sz > 1048576L) {
        fclose(fp);
        send_response(fd, 500, "Internal Error", "text/plain", "Too large\n", 10);
        return;
    }
    char *buf = malloc((size_t)sz + 1);
    if (!buf) {
        fclose(fp);
        send_response(fd, 500, "Internal Error", "text/plain", "OOM\n", 4);
        return;
    }
    size_t n = fread(buf, 1, (size_t)sz, fp);
    fclose(fp);
    send_response(fd, 200, "OK", ctype, buf, n);
    free(buf);
}

static void handle_client(int cfd, const ctl_cfg_t *cfg)
{
    char *req = calloc(1, REQ_BUF_SZ);
    if (!req) {
        close(cfd);
        return;
    }

    size_t total = 0;
    char *hdr_end = NULL;
    size_t content_len = 0;

    while (total + 1 < REQ_BUF_SZ) {
        ssize_t n = read(cfd, req + total, REQ_BUF_SZ - 1 - total);
        if (n <= 0) break;
        total += (size_t)n;
        req[total] = '\0';

        if (!hdr_end) {
            hdr_end = strstr(req, "\r\n\r\n");
            if (hdr_end) {
                const char *cl = strstr(req, "\r\nContent-Length:");
                if (!cl) cl = strstr(req, "\r\ncontent-length:");
                if (cl && cl < hdr_end) {
                    content_len = (size_t)strtoul(cl + 17, NULL, 10);
                }
            }
        }
        if (hdr_end) {
            size_t hdr_bytes = (size_t)(hdr_end - req) + 4;
            if (total >= hdr_bytes + content_len) break;
        }
    }

    if (!hdr_end) {
        free(req);
        close(cfd);
        return;
    }

    char method[16] = {0};
    char raw_path[256] = {0};
    if (sscanf(req, "%15s %255s", method, raw_path) != 2) {
        send_json(cfd, 400, "{\"ok\":false}");
        free(req);
        close(cfd);
        return;
    }

    /* Strip query string for routing */
    char *q = strchr(raw_path, '?');
    if (q) *q = '\0';

    const char *body = hdr_end + 4;

    if (strncmp(raw_path, "/api/", 5) == 0) {
        /* Authenticate all /api/* endpoints via Bearer token */
        const char *auth = strstr(req, "\r\nAuthorization:");
        if (!auth) auth = strstr(req, "\r\nauthorization:");
        char bearer[160] = {0};
        if (auth && auth < hdr_end) {
            auth += 16;
            while (*auth == ' ') auth++;
            if (strncmp(auth, "Bearer ", 7) == 0) {
                auth += 7;
                size_t i = 0;
                while (auth[i] && auth[i] != '\r' && auth[i] != '\n' && i + 1 < sizeof(bearer)) {
                    bearer[i] = auth[i];
                    i++;
                }
                bearer[i] = '\0';
            }
        }

        if (!ct_equal(bearer, cfg->token)) {
            send_json(cfd, 401, "{\"ok\":false,\"error\":\"unauthorized\"}");
        } else if (strcmp(method, "GET") == 0 && strcmp(raw_path, "/api/status") == 0) {
            handle_api_status(cfd);
        } else if (strcmp(method, "POST") == 0 && strcmp(raw_path, "/api/mode") == 0) {
            char mode[16] = {0};
            if (json_get_str(body, "mode", mode, sizeof(mode)) &&
                (strcmp(mode, "ui") == 0 || strcmp(mode, "pointer") == 0 ||
                 strcmp(mode, "toggle") == 0)) {
                (void)send_pitvd_cmd(cfg, mode);
                send_json(cfd, 200, "{\"ok\":true}");
            } else {
                send_json(cfd, 400, "{\"ok\":false}");
            }
        } else if (strcmp(method, "POST") == 0 && strcmp(raw_path, "/api/osk") == 0) {
            const char *argv[] = { "/usr/local/bin/pitv-osk-toggle", NULL };
            run_cmd_detached(argv);
            send_json(cfd, 200, "{\"ok\":true}");
        } else if (strcmp(method, "GET") == 0 && strcmp(raw_path, "/api/wifi") == 0) {
            handle_api_wifi_list(cfd);
        } else if (strcmp(method, "POST") == 0 && strcmp(raw_path, "/api/wifi/connect") == 0) {
            handle_api_wifi_connect(cfd, body);
        } else if (strcmp(method, "GET") == 0 && strcmp(raw_path, "/api/bluetooth") == 0) {
            handle_api_bt_list(cfd);
        } else if (strcmp(method, "POST") == 0 && strcmp(raw_path, "/api/bluetooth/pair") == 0) {
            handle_api_bt_action(cfd, body);
        } else if (strcmp(method, "GET") == 0 && strcmp(raw_path, "/api/audio") == 0) {
            handle_api_audio_get(cfd);
        } else if (strcmp(method, "POST") == 0 && strcmp(raw_path, "/api/audio") == 0) {
            handle_api_audio_set(cfd, body);
        } else if (strcmp(method, "GET") == 0 && strcmp(raw_path, "/api/display") == 0) {
            handle_api_display_get(cfd);
        } else if (strcmp(method, "POST") == 0 && strcmp(raw_path, "/api/display") == 0) {
            handle_api_display_set(cfd, body);
        } else if (strcmp(method, "POST") == 0 && strcmp(raw_path, "/api/tiles") == 0) {
            handle_api_tiles_save(cfd, cfg, body);
        } else if (strcmp(method, "POST") == 0 && strcmp(raw_path, "/api/power") == 0) {
            handle_api_power(cfd, body);
        } else {
            send_json(cfd, 404, "{\"ok\":false,\"error\":\"unknown endpoint\"}");
        }
    } else if (strcmp(method, "GET") == 0) {
        char fpath[512];
        if (strcmp(raw_path, "/") == 0 || strcmp(raw_path, "/index.html") == 0) {
            snprintf(fpath, sizeof(fpath), "%s/index.html", cfg->web_root);
            serve_file(cfd, fpath, "text/html; charset=utf-8");
        } else if (strcmp(raw_path, "/overlay.html") == 0) {
            snprintf(fpath, sizeof(fpath), "%s/overlay.html", cfg->web_root);
            serve_file(cfd, fpath, "text/html; charset=utf-8");
        } else if (strcmp(raw_path, "/style.css") == 0) {
            snprintf(fpath, sizeof(fpath), "%s/style.css", cfg->web_root);
            serve_file(cfd, fpath, "text/css; charset=utf-8");
        } else if (strcmp(raw_path, "/app.js") == 0) {
            snprintf(fpath, sizeof(fpath), "%s/app.js", cfg->web_root);
            serve_file(cfd, fpath, "application/javascript; charset=utf-8");
        } else if (strcmp(raw_path, "/tiles.json") == 0) {
            serve_file(cfd, cfg->tiles_path, "application/json; charset=utf-8");
        } else {
            send_response(cfd, 404, "Not Found", "text/plain", "Not Found\n", 10);
        }
    } else {
        send_response(cfd, 405, "Method Not Allowed", "text/plain", "Method Not Allowed\n", 19);
    }

    free(req);
    close(cfd);
}

int main(int argc, char **argv)
{
    ctl_cfg_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.port       = DEFAULT_PORT;
    cfg.web_root   = getenv("PITV_WEB_ROOT") ? getenv("PITV_WEB_ROOT") : DEFAULT_WEB_ROOT;
    cfg.tiles_path = getenv("PITV_TILES_PATH") ? getenv("PITV_TILES_PATH") : DEFAULT_TILES_PATH;
    cfg.token_path = getenv("PITV_TOKEN_PATH") ? getenv("PITV_TOKEN_PATH") : DEFAULT_TOKEN_PATH;
    cfg.pitvd_sock = getenv("PITVD_SOCK") ? getenv("PITVD_SOCK") : DEFAULT_PITVD_SOCK;

    for (int i = 1; i < argc; i++) {
        if ((strcmp(argv[i], "-p") == 0 || strcmp(argv[i], "--port") == 0) && i + 1 < argc) {
            cfg.port = atoi(argv[++i]);
        }
    }

    if (load_token(&cfg) < 0) {
        fprintf(stderr, "pitv-ctl: failed to read API token at %s\n", cfg.token_path);
        return 1;
    }

    signal(SIGPIPE, SIG_IGN);
    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);

    int sfd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (sfd < 0) {
        perror("pitv-ctl: socket");
        return 1;
    }

    int yes = 1;
    (void)setsockopt(sfd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family      = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK); /* 127.0.0.1 only */
    addr.sin_port        = htons((uint16_t)cfg.port);

    if (bind(sfd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("pitv-ctl: bind 127.0.0.1");
        close(sfd);
        return 1;
    }
    if (listen(sfd, 16) < 0) {
        perror("pitv-ctl: listen");
        close(sfd);
        return 1;
    }

    fprintf(stderr, "pitv-ctl: listening on http://127.0.0.1:%d\n", cfg.port);

    while (g_running) {
        int cfd = accept(sfd, NULL, NULL);
        if (cfd < 0) {
            if (errno == EINTR) continue;
            break;
        }
        handle_client(cfd, &cfg);
    }

    close(sfd);
    return 0;
}
