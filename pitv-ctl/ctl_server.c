#define _POSIX_C_SOURCE 200809L
#include "ctl_server.h"
#include "ctl_util.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <libgen.h>
#include <limits.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static uint64_t monotonic_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000L);
}

int ctl_load_token(ctl_cfg_t *cfg)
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

static void send_response_extra(int fd, int status, const char *status_text,
                                const char *ctype, const char *extra_hdrs,
                                const char *body, size_t body_len)
{
    char hdr[1024];
    int hlen = snprintf(
        hdr, sizeof(hdr),
        "HTTP/1.1 %d %s\r\n"
        "Content-Type: %s\r\n"
        "Content-Length: %zu\r\n"
        "Cache-Control: no-store\r\n"
        "X-Content-Type-Options: nosniff\r\n"
        "X-Frame-Options: DENY\r\n"
        "Referrer-Policy: no-referrer\r\n"
        "Content-Security-Policy: default-src 'self'; style-src 'self' 'unsafe-inline'; script-src 'self'; frame-ancestors 'none'; base-uri 'self'; form-action 'self'\r\n"
        "%s"
        "Connection: close\r\n\r\n",
        status, status_text, ctype, body_len, extra_hdrs ? extra_hdrs : "");
    if (hlen > 0 && (size_t)hlen < sizeof(hdr)) {
        (void)write_all(fd, hdr, (size_t)hlen);
        if (body && body_len > 0) {
            (void)write_all(fd, body, body_len);
        }
    }
}

static void send_response(int fd, int status, const char *status_text,
                          const char *ctype, const char *body, size_t body_len)
{
    send_response_extra(fd, status, status_text, ctype, NULL, body, body_len);
}

static const char *status_reason(int status)
{
    switch (status) {
    case 200: return "OK";
    case 303: return "See Other";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 413: return "Payload Too Large";
    case 503: return "Service Unavailable";
    default:  return "Internal Error";
    }
}

static void send_json(int fd, int status, const char *json)
{
    send_response(fd, status, status_reason(status),
                  "application/json; charset=utf-8", json, strlen(json));
}

static void close_inherited_fds(int keep_fd)
{
    long maxfd = sysconf(_SC_OPEN_MAX);
    if (maxfd < 0 || maxfd > 4096) maxfd = 1024;
    for (int fd = 3; fd < (int)maxfd; fd++) {
        if (fd != keep_fd) {
            close(fd);
        }
    }
}

static void discover_wayland_display(char *out, size_t cap)
{
    const char *xrd = getenv("XDG_RUNTIME_DIR");
    const char *cur = getenv("WAYLAND_DISPLAY");
    char cand[256];

    out[0] = '\0';
    if (!xrd || !*xrd) return;

    if (cur && *cur) {
        snprintf(cand, sizeof(cand), "%s/%s", xrd, cur);
        if (access(cand, F_OK) == 0) {
            snprintf(out, cap, "%s", cur);
            return;
        }
    }

    DIR *d = opendir(xrd);
    if (!d) return;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (strncmp(ent->d_name, "wayland-", 8) == 0 &&
            strstr(ent->d_name, ".lock") == NULL &&
            strlen(ent->d_name) < cap) {
            memcpy(out, ent->d_name, strlen(ent->d_name) + 1);
            break;
        }
    }
    closedir(d);
}

static int run_cmd_capture_timeout(const char *const argv[], char *out,
                                   size_t out_sz, int timeout_ms,
                                   bool with_wayland)
{
    int pfd[2];
    char wl[256] = {0};

    if (out_sz > 0) out[0] = '\0';
    if (pipe(pfd) < 0) {
        return -1;
    }
    (void)fcntl(pfd[0], F_SETFD, FD_CLOEXEC);
    (void)fcntl(pfd[1], F_SETFD, FD_CLOEXEC);

    if (with_wayland) {
        discover_wayland_display(wl, sizeof(wl));
    }

    pid_t pid = fork();
    if (pid < 0) {
        close(pfd[0]);
        close(pfd[1]);
        return -1;
    }

    if (pid == 0) {
        int devnull = open("/dev/null", O_RDONLY);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            close(devnull);
        }
        dup2(pfd[1], STDOUT_FILENO);
        dup2(pfd[1], STDERR_FILENO);
        close(pfd[0]);
        close(pfd[1]);
        close_inherited_fds(-1);
        setenv("LC_ALL", "C", 1);
        if (with_wayland && wl[0] != '\0') {
            setenv("WAYLAND_DISPLAY", wl, 1);
        }
        execvp(argv[0], (char *const *)argv);
        _exit(127);
    }

    close(pfd[1]);
    size_t total = 0;
    uint64_t start = monotonic_ms();
    bool timed_out = false;

    while (total + 1 < out_sz) {
        int rem = timeout_ms;
        if (timeout_ms > 0) {
            uint64_t elapsed = monotonic_ms() - start;
            if (elapsed >= (uint64_t)timeout_ms) {
                timed_out = true;
                break;
            }
            rem = (int)((uint64_t)timeout_ms - elapsed);
        }

        struct pollfd p = { .fd = pfd[0], .events = POLLIN, .revents = 0 };
        int pr = poll(&p, 1, rem);
        if (pr < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (pr == 0) {
            timed_out = true;
            break;
        }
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

    if (timed_out) {
        (void)kill(pid, SIGKILL);
    }
    int st = 0;
    while (waitpid(pid, &st, 0) < 0) {
        if (errno != EINTR) return -1;
    }
    if (timed_out) return -1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static int run_cmd_capture(const char *const argv[], char *out, size_t out_sz)
{
    return run_cmd_capture_timeout(argv, out, out_sz, 15000, false);
}

static void run_cmd_detached(const char *const argv[], bool with_wayland)
{
    char wl[256] = {0};
    if (with_wayland) {
        discover_wayland_display(wl, sizeof(wl));
    }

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
            close_inherited_fds(-1);
            if (with_wayland && wl[0] != '\0') {
                setenv("WAYLAND_DISPLAY", wl, 1);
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

/* ---------------- API route handlers ---------------- */

static bool is_virtual_iface_type(const char *t)
{
    return strcmp(t, "loopback") == 0 ||
           strcmp(t, "bridge") == 0 ||
           strcmp(t, "tun") == 0 ||
           strcmp(t, "veth") == 0 ||
           strcmp(t, "dummy") == 0;
}

static void copy_str(char *dst, size_t dst_sz, const char *src)
{
    if (dst_sz == 0) return;
    size_t n = strlen(src);
    if (n >= dst_sz) n = dst_sz - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static void trim_crlf_ws(char *s)
{
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == '\n' || s[len - 1] == '\r' ||
                       s[len - 1] == ' ' || s[len - 1] == '\t')) {
        s[--len] = '\0';
    }
}

static bool read_small_file(const char *path, char *out, size_t out_sz)
{
    if (!path || !out || out_sz < 2) return false;
    FILE *fp = fopen(path, "r");
    if (!fp) return false;
    size_t n = fread(out, 1, out_sz - 1, fp);
    fclose(fp);
    out[n] = '\0';
    trim_crlf_ws(out);
    return n > 0;
}

int ctl_parse_capacity_level(const char *level)
{
    if (!level || level[0] == '\0') return -1;
    char tmp[32];
    copy_str(tmp, sizeof(tmp), level);
    trim_crlf_ws(tmp);
    if (strcasecmp(tmp, "Full") == 0) return 100;
    if (strcasecmp(tmp, "High") == 0) return 80;
    if (strcasecmp(tmp, "Normal") == 0) return 50;
    if (strcasecmp(tmp, "Low") == 0) return 20;
    if (strcasecmp(tmp, "Critical") == 0) return 5;
    return -1;
}

static bool is_known_controller_prefix(const char *name)
{
    return strncasecmp(name, "hid-", 4) == 0 ||
           strncasecmp(name, "xbox", 4) == 0 ||
           strncasecmp(name, "xpad", 4) == 0 ||
           strncasecmp(name, "ps-controller", 13) == 0 ||
           strncasecmp(name, "sony_controller", 15) == 0 ||
           strncasecmp(name, "nintendo", 8) == 0 ||
           strncasecmp(name, "dualsense", 9) == 0 ||
           strncasecmp(name, "dualshock", 9) == 0 ||
           strncasecmp(name, "joy-con", 7) == 0 ||
           strncasecmp(name, "joycon", 6) == 0;
}

static bool str_contains_ci(const char *hay, const char *needle)
{
    if (!hay || !needle || needle[0] == '\0') return false;
    size_t nlen = strlen(needle);
    for (const char *p = hay; *p; p++) {
        if (strncasecmp(p, needle, nlen) == 0) return true;
    }
    return false;
}

static bool is_preferred_controller_name(const char *dname, const char *model)
{
    return strncasecmp(dname, "xbox", 4) == 0 ||
           strncasecmp(dname, "xpad", 4) == 0 ||
           strncasecmp(dname, "ps-controller", 13) == 0 ||
           strncasecmp(dname, "sony_controller", 15) == 0 ||
           strncasecmp(dname, "nintendo", 8) == 0 ||
           strncasecmp(dname, "dualsense", 9) == 0 ||
           strncasecmp(dname, "dualshock", 9) == 0 ||
           strncasecmp(dname, "joy-con", 7) == 0 ||
           strncasecmp(dname, "joycon", 6) == 0 ||
           str_contains_ci(model, "xbox") ||
           str_contains_ci(model, "controller") ||
           str_contains_ci(model, "gamepad") ||
           str_contains_ci(model, "dualsense") ||
           str_contains_ci(model, "dualshock") ||
           str_contains_ci(model, "joy-con");
}

static bool ps_read_attr(const char *base_dir, const char *entry, const char *attr,
                         char *out, size_t out_sz)
{
    char path[PATH_MAX];
    int plen = snprintf(path, sizeof(path), "%s/%s/%s", base_dir, entry, attr);
    if (plen <= 0 || (size_t)plen >= sizeof(path)) return false;
    return read_small_file(path, out, out_sz);
}

bool ctl_read_battery_from_dir(const char *base_dir, int *pct_out,
                               bool *charging_out, char *status_out,
                               size_t status_cap)
{
    if (pct_out) *pct_out = -1;
    if (charging_out) *charging_out = false;
    if (status_out && status_cap > 0) status_out[0] = '\0';
    if (!base_dir) return false;

    DIR *d = opendir(base_dir);
    if (!d) return false;

    bool found = false;
    bool found_preferred = false;
    int best_pct = -1;
    bool best_charging = false;
    char best_status[64] = {0};

    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.') continue;

        char type_buf[32] = {0};
        if (ps_read_attr(base_dir, ent->d_name, "type", type_buf, sizeof(type_buf)) &&
            type_buf[0] != '\0' && strcasecmp(type_buf, "Battery") != 0) {
            continue;
        }

        char scope_buf[32] = {0};
        bool has_scope = ps_read_attr(base_dir, ent->d_name, "scope", scope_buf, sizeof(scope_buf));
        if (has_scope && strcasecmp(scope_buf, "System") == 0) {
            continue;
        }

        bool is_device_scope = has_scope && strcasecmp(scope_buf, "Device") == 0;
        if (!is_device_scope && !is_known_controller_prefix(ent->d_name)) {
            continue;
        }

        char cap_buf[32] = {0};
        int pct = -1;
        if (ps_read_attr(base_dir, ent->d_name, "capacity", cap_buf, sizeof(cap_buf))) {
            char *end = NULL;
            long v = strtol(cap_buf, &end, 10);
            if (end != cap_buf && v >= 0 && v <= 100) {
                pct = (int)v;
            }
        }
        if (pct < 0) {
            char lvl_buf[32] = {0};
            if (ps_read_attr(base_dir, ent->d_name, "capacity_level", lvl_buf, sizeof(lvl_buf))) {
                pct = ctl_parse_capacity_level(lvl_buf);
            }
        }
        if (pct < 0) continue;

        char model_buf[96] = {0};
        (void)ps_read_attr(base_dir, ent->d_name, "model_name", model_buf, sizeof(model_buf));
        bool preferred = is_preferred_controller_name(ent->d_name, model_buf);

        char st_buf[64] = {0};
        (void)ps_read_attr(base_dir, ent->d_name, "status", st_buf, sizeof(st_buf));
        bool chg = (strcasecmp(st_buf, "Charging") == 0);

        if (!found || (preferred && !found_preferred)) {
            found = true;
            found_preferred = preferred;
            best_pct = pct;
            best_charging = chg;
            copy_str(best_status, sizeof(best_status), st_buf);
            if (preferred) break;
        }
    }
    closedir(d);

    if (!found) return false;
    if (pct_out) *pct_out = best_pct;
    if (charging_out) *charging_out = best_charging;
    if (status_out && status_cap > 0) copy_str(status_out, status_cap, best_status);
    return true;
}

bool ctl_parse_bt_info_battery(const char *info_out, int *pct_out)
{
    if (pct_out) *pct_out = -1;
    if (!info_out || !pct_out) return false;

    const char *p = strstr(info_out, "Battery Percentage:");
    if (!p) return false;
    p += strlen("Battery Percentage:");
    while (*p == ' ' || *p == '\t') p++;

    /* BlueZ emits "Battery Percentage: 0x4b (75)" */
    const char *eol = strchr(p, '\n');
    const char *lparen = strchr(p, '(');
    if (lparen && (!eol || lparen < eol)) {
        char *end = NULL;
        long v = strtol(lparen + 1, &end, 10);
        if (end != lparen + 1 && v >= 0 && v <= 100) {
            *pct_out = (int)v;
            return true;
        }
        return false;
    }
    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        char *end = NULL;
        long v = strtol(p + 2, &end, 16);
        if (end != p + 2 && v >= 0 && v <= 100) {
            *pct_out = (int)v;
            return true;
        }
        return false;
    }
    char *end = NULL;
    long v = strtol(p, &end, 10);
    if (end != p && (*end == '\0' || *end == '\n' || *end == '\r' || *end == ' ' || *end == '\t' || *end == '%') &&
        v >= 0 && v <= 100) {
        *pct_out = (int)v;
        return true;
    }
    return false;
}

bool ctl_detect_usb_xbox_in_dir(const char *usb_dir)
{
    if (!usb_dir) return false;
    DIR *d = opendir(usb_dir);
    if (!d) return false;

    bool found = false;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        char vid[16] = {0};
        char pid[16] = {0};
        if (!ps_read_attr(usb_dir, ent->d_name, "idVendor", vid, sizeof(vid)) ||
            strcasecmp(vid, "045e") != 0) {
            continue;
        }
        if (!ps_read_attr(usb_dir, ent->d_name, "idProduct", pid, sizeof(pid))) {
            continue;
        }
        if (strcasecmp(pid, "0b12") == 0 ||
            strcasecmp(pid, "0b13") == 0 ||
            strcasecmp(pid, "02ea") == 0 ||
            strcasecmp(pid, "02e0") == 0 ||
            strcasecmp(pid, "02fd") == 0 ||
            strcasecmp(pid, "02dd") == 0 ||
            strcasecmp(pid, "02d1") == 0 ||
            strcasecmp(pid, "0b0a") == 0 ||
            strcasecmp(pid, "0b0c") == 0 ||
            strcasecmp(pid, "0b20") == 0 ||
            strcasecmp(pid, "0b22") == 0) {
            found = true;
            break;
        }
    }
    closedir(d);
    return found;
}

static bool read_controller_battery(int *pct_out, bool *charging_out,
                                    char *status_out, size_t status_cap)
{
    if (ctl_read_battery_from_dir("/sys/class/power_supply", pct_out,
                                  charging_out, status_out, status_cap)) {
        return true;
    }

    bool usb_xbox = ctl_detect_usb_xbox_in_dir("/sys/bus/usb/devices");

    /* Fallback: BlueZ GATT Battery Service (org.bluez.Battery1) for Xbox BLE */
    char conn_out[4096] = {0};
    const char *conn_argv[] = { "bluetoothctl", "devices", "Connected", NULL };
    if (run_cmd_capture_timeout(conn_argv, conn_out, sizeof(conn_out), 2000, false) != 0) {
        return false;
    }

    char *save = NULL;
    char *line = strtok_r(conn_out, "\n", &save);
    while (line) {
        if (strncmp(line, "Device ", 7) == 0 && strlen(line) >= 24) {
            char mac[18];
            memcpy(mac, line + 7, 17);
            mac[17] = '\0';
            if (is_valid_mac(mac)) {
                char info_out[4096] = {0};
                const char *info_argv[] = { "bluetoothctl", "info", mac, NULL };
                if (run_cmd_capture_timeout(info_argv, info_out, sizeof(info_out), 2000, false) == 0) {
                    int pct = -1;
                    if (ctl_parse_bt_info_battery(info_out, &pct)) {
                        if (pct_out) *pct_out = pct;
                        if (charging_out) *charging_out = usb_xbox;
                        if (status_out && status_cap > 0) {
                            copy_str(status_out, status_cap,
                                     usb_xbox ? "Charging (USB)" : "Discharging");
                        }
                        return true;
                    }
                }
            }
        }
        line = strtok_r(NULL, "\n", &save);
    }
    return false;
}

static void handle_api_status(int fd)
{
    char out[CMD_OUT_SZ];
    char net_esc[600] = "Offline";
    double temp_c = 0.0;
    int vol_pct = 100;
    bool muted = false;
    long mem_total_mb = 0;
    long mem_avail_mb = 0;
    int ctrl_bat = -1;
    bool ctrl_chg = false;
    char ctrl_bat_status[64] = {0};
    bool has_ctrl_bat = read_controller_battery(&ctrl_bat, &ctrl_chg,
                                                ctrl_bat_status, sizeof(ctrl_bat_status));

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
            char flds[3][256];
            if (nmcli_split_escaped(line, flds, 3) == 3 &&
                !is_virtual_iface_type(flds[0]) &&
                strncmp(flds[1], "connected", 9) == 0) {
                size_t p = 0;
                char tmp[520];
                snprintf(tmp, sizeof(tmp), "%s: %s", flds[0], flds[2]);
                json_append_escaped(net_esc, sizeof(net_esc), &p, tmp);
                break;
            }
            line = strtok_r(NULL, "\n", &save);
        }
    }

    char bat_val[16];
    if (has_ctrl_bat) {
        snprintf(bat_val, sizeof(bat_val), "%d", ctrl_bat);
    } else {
        copy_str(bat_val, sizeof(bat_val), "null");
    }
    char bat_st_esc[128] = {0};
    size_t bp = 0;
    json_append_escaped(bat_st_esc, sizeof(bat_st_esc), &bp, ctrl_bat_status);

    char resp[1536];
    snprintf(resp, sizeof(resp),
             "{\"temp_c\":%.1f,\"mem_total_mb\":%ld,\"mem_avail_mb\":%ld,"
             "\"volume\":%d,\"muted\":%s,\"network\":\"%s\","
             "\"controller_battery\":%s,\"controller_battery_charging\":%s,"
             "\"controller_battery_status\":\"%s\"}",
             temp_c, mem_total_mb, mem_avail_mb,
             vol_pct, muted ? "true" : "false", net_esc,
             bat_val, ctrl_chg ? "true" : "false", bat_st_esc);
    send_json(fd, 200, resp);
}

static void read_home_wifi(const ctl_cfg_t *cfg, char *out, size_t out_sz)
{
    if (out_sz > 0) out[0] = '\0';
    if (!cfg || !cfg->home_wifi_path || cfg->home_wifi_path[0] == '\0') return;
    (void)read_small_file(cfg->home_wifi_path, out, out_sz);
}

static int write_home_wifi(const ctl_cfg_t *cfg, const char *ssid)
{
    if (!cfg || !cfg->home_wifi_path || cfg->home_wifi_path[0] == '\0') {
        return -1;
    }
    if (!ssid || ssid[0] == '\0') {
        if (unlink(cfg->home_wifi_path) != 0 && errno != ENOENT) {
            return -1;
        }
        return 0;
    }

    char tmp_path[PATH_MAX];
    int plen = snprintf(tmp_path, sizeof(tmp_path), "%s.tmp.%ld",
                        cfg->home_wifi_path, (long)getpid());
    if (plen <= 0 || (size_t)plen >= sizeof(tmp_path)) {
        return -1;
    }

    FILE *fp = fopen(tmp_path, "w");
    if (!fp) return -1;

    size_t len = strlen(ssid);
    bool ok = (fwrite(ssid, 1, len, fp) == len &&
               fputc('\n', fp) != EOF &&
               fflush(fp) == 0 &&
               fsync(fileno(fp)) == 0);
    if (fclose(fp) != 0) ok = false;

    if (!ok || rename(tmp_path, cfg->home_wifi_path) != 0) {
        (void)unlink(tmp_path);
        return -1;
    }
    return 0;
}

typedef struct {
    char ssid[96];
    char security[64];
    int  signal;
    bool active;
    bool bookmarked;
    bool saved;
} wifi_net_t;

static int cmp_wifi_nets(const void *a, const void *b)
{
    const wifi_net_t *wa = (const wifi_net_t *)a;
    const wifi_net_t *wb = (const wifi_net_t *)b;
    if (wa->active != wb->active) return (int)wb->active - (int)wa->active;
    if (wa->bookmarked != wb->bookmarked) return (int)wb->bookmarked - (int)wa->bookmarked;
    if (wa->saved != wb->saved) return (int)wb->saved - (int)wa->saved;
    return wb->signal - wa->signal;
}

typedef struct {
    char name[96];
} saved_ssid_t;

static bool wifi_is_saved_in_list(const saved_ssid_t *saved_ssids, size_t n_saved, const char *ssid)
{
    for (size_t i = 0; i < n_saved; i++) {
        if (strcmp(saved_ssids[i].name, ssid) == 0) return true;
    }
    return false;
}

static void handle_api_wifi_list(int fd, const ctl_cfg_t *cfg)
{
    char out[CMD_OUT_SZ];
    char saved_out[CMD_OUT_SZ];
    char home_ssid[96] = {0};
    saved_ssid_t saved_ssids[64];
    size_t n_saved = 0;

    read_home_wifi(cfg, home_ssid, sizeof(home_ssid));

    const char *saved_argv[] = {
        "nmcli", "-t", "-f", "NAME,TYPE", "connection", "show", NULL
    };
    if (run_cmd_capture(saved_argv, saved_out, sizeof(saved_out)) == 0) {
        char *ssave = NULL;
        char *sline = strtok_r(saved_out, "\n", &ssave);
        while (sline && n_saved < 64) {
            char sflds[2][256];
            if (nmcli_split_escaped(sline, sflds, 2) == 2 &&
                strcmp(sflds[1], "802-11-wireless") == 0 &&
                sflds[0][0] != '\0') {
                copy_str(saved_ssids[n_saved].name, sizeof(saved_ssids[n_saved].name), sflds[0]);
                n_saved++;
            }
            sline = strtok_r(NULL, "\n", &ssave);
        }
    }

    const char *argv[] = {
        "nmcli", "-t", "-f", "IN-USE,SSID,SIGNAL,SECURITY",
        "dev", "wifi", "list", NULL
    };
    if (run_cmd_capture(argv, out, sizeof(out)) != 0) {
        send_json(fd, 200, "[]");
        return;
    }

    /* Deduplicate by SSID (mesh routers / 2.4+5 GHz emit multiple BSSIDs per name).
     * Keep active row or strongest signal per SSID. */
    wifi_net_t nets[64];
    size_t n_nets = 0;
    char *save = NULL;
    char *line = strtok_r(out, "\n", &save);
    while (line) {
        char flds[4][256];
        if (nmcli_split_escaped(line, flds, 4) == 4 && flds[1][0] != '\0') {
            char ssid_key[96];
            copy_str(ssid_key, sizeof(ssid_key), flds[1]);
            bool act = (flds[0][0] == '*');
            int sig = atoi(flds[2]);
            int found = -1;
            for (size_t i = 0; i < n_nets; i++) {
                if (strcmp(nets[i].ssid, ssid_key) == 0) {
                    found = (int)i;
                    break;
                }
            }
            if (found >= 0) {
                if ((act && !nets[found].active) ||
                    (act == nets[found].active && sig > nets[found].signal)) {
                    nets[found].active = act;
                    if (act) nets[found].saved = true;
                    nets[found].signal = sig;
                    copy_str(nets[found].security, sizeof(nets[found].security), flds[3]);
                }
            } else if (n_nets < 64) {
                wifi_net_t *wn = &nets[n_nets++];
                copy_str(wn->ssid, sizeof(wn->ssid), ssid_key);
                copy_str(wn->security, sizeof(wn->security), flds[3]);
                wn->signal = sig;
                wn->active = act;
                wn->bookmarked = (home_ssid[0] != '\0' && strcmp(wn->ssid, home_ssid) == 0);
                wn->saved = act || wifi_is_saved_in_list(saved_ssids, n_saved, wn->ssid);
            }
        }
        line = strtok_r(NULL, "\n", &save);
    }

    if (n_nets > 1) {
        qsort(nets, n_nets, sizeof(nets[0]), cmp_wifi_nets);
    }

    char resp[CMD_OUT_SZ];
    size_t pos = 0;
    sb_appendf(resp, sizeof(resp), &pos, "[");
    for (size_t i = 0; i < n_nets && pos + 512 < sizeof(resp); i++) {
        char ssid_e[256] = {0};
        char sec_e[160] = {0};
        size_t p1 = 0, p2 = 0;
        json_append_escaped(ssid_e, sizeof(ssid_e), &p1, nets[i].ssid);
        json_append_escaped(sec_e, sizeof(sec_e), &p2, nets[i].security);
        sb_appendf(resp, sizeof(resp), &pos,
                   "%s{\"active\":%s,\"bookmarked\":%s,\"saved\":%s,\"ssid\":\"%s\",\"signal\":%d,\"security\":\"%s\"}",
                   i == 0 ? "" : ",",
                   nets[i].active ? "true" : "false",
                   nets[i].bookmarked ? "true" : "false",
                   nets[i].saved ? "true" : "false",
                   ssid_e, nets[i].signal, sec_e);
    }
    sb_appendf(resp, sizeof(resp), &pos, "]");
    send_json(fd, 200, resp);
}

static void handle_api_wifi_bookmark_get(int fd, const ctl_cfg_t *cfg)
{
    char home_ssid[96] = {0};
    read_home_wifi(cfg, home_ssid, sizeof(home_ssid));

    char esc[256] = {0};
    size_t p = 0;
    json_append_escaped(esc, sizeof(esc), &p, home_ssid);

    char resp[320];
    snprintf(resp, sizeof(resp), "{\"ssid\":\"%s\"}", esc);
    send_json(fd, 200, resp);
}

static void handle_api_wifi_bookmark_set(int fd, const ctl_cfg_t *cfg, const char *body)
{
    char ssid[96] = {0};
    char prev[96] = {0};
    if (!json_find_object_str(body, "ssid", ssid, sizeof(ssid))) {
        send_json(fd, 400, "{\"ok\":false,\"error\":\"missing ssid\"}");
        return;
    }
    if (ssid[0] != '\0' && (!is_safe_text(ssid, 64) || ssid[0] == '-')) {
        send_json(fd, 400, "{\"ok\":false,\"error\":\"invalid ssid\"}");
        return;
    }

    read_home_wifi(cfg, prev, sizeof(prev));
    if (write_home_wifi(cfg, ssid) != 0) {
        send_json(fd, 500, "{\"ok\":false,\"error\":\"failed to save bookmark\"}");
        return;
    }

    /* Best-effort: boost NetworkManager autoconnect priority for bookmarked home network */
    char mod_out[256];
    if (prev[0] != '\0' && strcmp(prev, ssid) != 0) {
        const char *reset_argv[] = {
            "nmcli", "connection", "modify", prev,
            "connection.autoconnect-priority", "0", NULL
        };
        (void)run_cmd_capture_timeout(reset_argv, mod_out, sizeof(mod_out), 3000, false);
    }
    if (ssid[0] != '\0') {
        const char *boost_argv[] = {
            "nmcli", "connection", "modify", ssid,
            "connection.autoconnect", "yes",
            "connection.autoconnect-priority", "100", NULL
        };
        (void)run_cmd_capture_timeout(boost_argv, mod_out, sizeof(mod_out), 3000, false);
    }

    char esc[256] = {0};
    size_t p = 0;
    json_append_escaped(esc, sizeof(esc), &p, ssid);

    char resp[384];
    snprintf(resp, sizeof(resp), "{\"ok\":true,\"ssid\":\"%s\"}", esc);
    send_json(fd, 200, resp);
}

static void handle_api_wifi_connect(int fd, const ctl_cfg_t *cfg, const char *body)
{
    char ssid[96] = {0};
    char pass[128] = {0};
    char out[2048];
    if (!json_find_object_str(body, "ssid", ssid, sizeof(ssid)) ||
        !is_safe_text(ssid, 64) || ssid[0] == '-') {
        send_json(fd, 400, "{\"ok\":false,\"error\":\"invalid ssid\"}");
        return;
    }
    bool has_pass = json_find_object_str(body, "password", pass, sizeof(pass));
    if (has_pass && pass[0] != '\0' && !is_safe_text(pass, 128)) {
        send_json(fd, 400, "{\"ok\":false,\"error\":\"invalid password\"}");
        return;
    }

    int rc;
    if (pass[0] != '\0') {
        const char *argv[] = {
            "nmcli", "-w", "15", "dev", "wifi", "connect", ssid, "password", pass, NULL
        };
        rc = run_cmd_capture_timeout(argv, out, sizeof(out), 20000, false);
    } else {
        /* Try saved NetworkManager profile first (no password re-entry needed) */
        const char *up_argv[] = {
            "nmcli", "-w", "15", "connection", "up", "id", ssid, NULL
        };
        rc = run_cmd_capture_timeout(up_argv, out, sizeof(out), 20000, false);
        if (rc != 0) {
            const char *argv[] = {
                "nmcli", "-w", "15", "dev", "wifi", "connect", ssid, NULL
            };
            rc = run_cmd_capture_timeout(argv, out, sizeof(out), 20000, false);
        }
    }

    /* Persist autoconnect so saved networks reconnect automatically on boot */
    if (rc == 0) {
        char home_ssid[96] = {0};
        read_home_wifi(cfg, home_ssid, sizeof(home_ssid));
        bool is_home = (home_ssid[0] != '\0' && strcmp(ssid, home_ssid) == 0);
        char mod_out[256];
        const char *mod_argv[] = {
            "nmcli", "connection", "modify", ssid,
            "connection.autoconnect", "yes",
            "connection.autoconnect-priority", is_home ? "100" : "0", NULL
        };
        (void)run_cmd_capture_timeout(mod_argv, mod_out, sizeof(mod_out), 5000, false);
    }

    /* Clear sensitive passphrase from stack */
    memset(pass, 0, sizeof(pass));

    char esc[1024] = {0};
    size_t p = 0;
    json_append_escaped(esc, sizeof(esc), &p,
                        rc == 0 ? "Connected & saved" : (out[0] ? out : "Connection failed"));
    char resp[1280];
    snprintf(resp, sizeof(resp), "{\"ok\":%s,\"message\":\"%s\"}",
             rc == 0 ? "true" : "false", esc);
    send_json(fd, rc == 0 ? 200 : 400, resp);
}

static void handle_api_wifi_forget(int fd, const char *body)
{
    char ssid[96] = {0};
    char out[1024] = {0};
    if (!json_find_object_str(body, "ssid", ssid, sizeof(ssid)) ||
        !is_safe_text(ssid, 64) || ssid[0] == '-') {
        send_json(fd, 400, "{\"ok\":false,\"error\":\"invalid ssid\"}");
        return;
    }
    const char *argv[] = { "nmcli", "connection", "delete", "id", ssid, NULL };
    int rc = run_cmd_capture_timeout(argv, out, sizeof(out), 10000, false);
    send_json(fd, rc == 0 ? 200 : 400,
              rc == 0 ? "{\"ok\":true,\"message\":\"Network forgotten\"}"
                      : "{\"ok\":false,\"error\":\"Could not forget network\"}");
}

static void handle_api_bt_list(int fd)
{
    char devs[CMD_OUT_SZ] = {0};
    char conn[CMD_OUT_SZ] = {0};
    /* Only return Paired and Connected devices so nearby random BLE MAC beacons
     * (appliances, neighbors' phones, etc.) never clutter the UI as gibberish. */
    const char *a_pair[] = { "bluetoothctl", "devices", "Paired", NULL };
    const char *a_conn[] = { "bluetoothctl", "devices", "Connected", NULL };
    (void)run_cmd_capture(a_pair, devs, sizeof(devs));
    (void)run_cmd_capture(a_conn, conn, sizeof(conn));

    char resp[CMD_OUT_SZ];
    size_t pos = 0;
    sb_appendf(resp, sizeof(resp), &pos, "[");

    char *save = NULL;
    char *line = strtok_r(devs, "\n", &save);
    bool first = true;
    while (line && pos + 384 < sizeof(resp)) {
        if (strncmp(line, "Device ", 7) == 0 && strlen(line) >= 25) {
            char mac[18];
            memcpy(mac, line + 7, 17);
            mac[17] = '\0';
            if (is_valid_mac(mac)) {
                const char *name = line + 25;
                bool is_conn = (strstr(conn, mac) != NULL);
                char name_e[256] = {0};
                size_t p = 0;
                json_append_escaped(name_e, sizeof(name_e), &p, name);
                sb_appendf(resp, sizeof(resp), &pos,
                           "%s{\"mac\":\"%s\",\"name\":\"%s\",\"connected\":%s}",
                           first ? "" : ",", mac, name_e, is_conn ? "true" : "false");
                first = false;
            }
        }
        line = strtok_r(NULL, "\n", &save);
    }
    sb_appendf(resp, sizeof(resp), &pos, "]");
    send_json(fd, 200, resp);
}

static void handle_api_bt_pair_status(int fd)
{
    FILE *fp = fopen("/var/lib/pitv/bt-pair-status.json", "r");
    if (!fp) {
        send_json(fd, 200, "{\"state\":\"idle\",\"step\":\"Ready to pair\"}");
        return;
    }
    char buf[2048];
    size_t n = fread(buf, 1, sizeof(buf) - 1, fp);
    fclose(fp);
    buf[n] = '\0';
    if (n == 0 || buf[0] != '{') {
        send_json(fd, 200, "{\"state\":\"idle\",\"step\":\"Ready to pair\"}");
        return;
    }
    send_response(fd, 200, "OK", "application/json; charset=utf-8", buf, n);
}

static bool json_has_substring(const char *s, const char *needle)
{
    return s && needle && strstr(s, needle) != NULL;
}

static const char *lookup_known_ext_name(const char *id)
{
    if (strcmp(id, "mnjggcdmjocbbbhaepdhchncahnbgone") == 0) return "SponsorBlock";
    if (strcmp(id, "gebbhagfogifgggkldgodflihgfeippi") == 0) return "Return YouTube Dislike";
    if (strcmp(id, "gkeojjjcdcopjkbelgbcpckplegclfeg") == 0) return "AdGuard Extra";
    if (strcmp(id, "bgnkhhnnamicmpeenaelnjfhikgbkllg") == 0) return "AdGuard AdBlocker";
    if (strcmp(id, "ddkjiahejlhfcafbddmgiahcphecmpfh") == 0) return "uBlock Origin Lite";
    if (strcmp(id, "cjpalhdlnbpafiamejdnhcphjbkeiagm") == 0) return "uBlock Origin";
    return NULL;
}

static bool is_valid_ext_id(const char *s)
{
    size_t len = strlen(s);
    if (len != 32) return false;
    for (size_t i = 0; i < len; i++) {
        if (s[i] < 'a' || s[i] > 'p') return false;
    }
    return true;
}

static bool ext_is_managed(const char *id)
{
    FILE *fp = fopen("/etc/pitv/extensions.conf", "r");
    if (!fp) return false;
    char line[256];
    bool found = false;
    while (fgets(line, sizeof(line), fp)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == '\n' || *p == '\0') continue;
        if (strncmp(p, id, 32) == 0) {
            found = true;
            break;
        }
    }
    fclose(fp);
    return found;
}

static void handle_api_extensions_list(int fd)
{
    const char *base = "/var/lib/pitv/brave-profile/Default/Extensions";
    DIR *d = opendir(base);
    if (!d) {
        send_json(fd, 200, "[]");
        return;
    }

    char resp[CMD_OUT_SZ];
    size_t pos = 0;
    sb_appendf(resp, sizeof(resp), &pos, "[");
    bool first = true;

    struct dirent *ent;
    while ((ent = readdir(d)) != NULL && pos + 768 < sizeof(resp)) {
        if (!is_valid_ext_id(ent->d_name)) continue;

        char id_dir[384];
        snprintf(id_dir, sizeof(id_dir), "%s/%s", base, ent->d_name);
        DIR *vd = opendir(id_dir);
        if (!vd) continue;

        char best_ver[64] = {0};
        struct dirent *ve;
        while ((ve = readdir(vd)) != NULL) {
            if (ve->d_name[0] == '.') continue;
            if (strlen(ve->d_name) < sizeof(best_ver)) {
                snprintf(best_ver, sizeof(best_ver), "%s", ve->d_name);
            }
        }
        closedir(vd);
        if (best_ver[0] == '\0') continue;

        char mpath[512];
        snprintf(mpath, sizeof(mpath), "%s/%s/manifest.json", id_dir, best_ver);
        char name[260] = {0};
        char ver[64] = {0};
        const char *known = lookup_known_ext_name(ent->d_name);
        if (known) {
            snprintf(name, sizeof(name), "%s", known);
        }

        FILE *mf = fopen(mpath, "r");
        if (mf) {
            char mbuf[8192];
            size_t mn = fread(mbuf, 1, sizeof(mbuf) - 1, mf);
            fclose(mf);
            mbuf[mn] = '\0';
            (void)json_find_object_str(mbuf, "version", ver, sizeof(ver));
            if (name[0] == '\0') {
                char raw_name[128] = {0};
                if (json_find_object_str(mbuf, "name", raw_name, sizeof(raw_name)) &&
                    strncmp(raw_name, "__MSG_", 6) != 0) {
                    snprintf(name, sizeof(name), "%s", raw_name);
                }
            }
        }
        if (name[0] == '\0') {
            snprintf(name, sizeof(name), "%s", ent->d_name);
        }
        if (ver[0] == '\0') {
            snprintf(ver, sizeof(ver), "%s", best_ver);
        }

        char name_e[520] = {0};
        char ver_e[128] = {0};
        size_t p1 = 0, p2 = 0;
        json_append_escaped(name_e, sizeof(name_e), &p1, name);
        json_append_escaped(ver_e, sizeof(ver_e), &p2, ver);
        sb_appendf(resp, sizeof(resp), &pos,
                   "%s{\"id\":\"%s\",\"name\":\"%s\",\"version\":\"%s\",\"managed\":%s}",
                   first ? "" : ",",
                   ent->d_name, name_e, ver_e,
                   ext_is_managed(ent->d_name) ? "true" : "false");
        first = false;
    }
    closedir(d);
    sb_appendf(resp, sizeof(resp), &pos, "]");
    send_json(fd, 200, resp);
}

static void handle_api_diagnostics(int fd, const ctl_cfg_t *cfg)
{
    char out[4096] = {0};
    char wl[256] = {0};
    discover_wayland_display(wl, sizeof(wl));

    struct stat st;
    bool sock_ok = (stat(cfg->pitvd_sock, &st) == 0);
    bool uinput_exists = (stat("/dev/uinput", &st) == 0);
    unsigned int uinput_mode = uinput_exists ? (unsigned int)(st.st_mode & 0777) : 0;

    char pitvd_state[32] = "unknown";
    const char *sc_argv[] = { "systemctl", "is-active", "pitvd", NULL };
    (void)run_cmd_capture_timeout(sc_argv, out, sizeof(out), 3000, false);
    if (out[0] != '\0') {
        size_t l = strlen(out);
        while (l > 0 && (out[l - 1] == '\n' || out[l - 1] == '\r' || out[l - 1] == ' ')) {
            out[--l] = '\0';
        }
        size_t sp = 0;
        json_append_escaped(pitvd_state, sizeof(pitvd_state), &sp, out);
    }

    bool bt_powered = false;
    bool bt_blocked = false;
    const char *bt_show[] = { "bluetoothctl", "show", NULL };
    if (run_cmd_capture_timeout(bt_show, out, sizeof(out), 3000, false) == 0) {
        bt_powered = json_has_substring(out, "Powered: yes");
    }
    const char *rf_argv[] = { "rfkill", "list", "bluetooth", NULL };
    if (run_cmd_capture_timeout(rf_argv, out, sizeof(out), 2000, false) == 0) {
        bt_blocked = json_has_substring(out, "Soft blocked: yes") ||
                     json_has_substring(out, "Hard blocked: yes");
    }

    int bt_connected_count = 0;
    const char *bt_conn[] = { "bluetoothctl", "devices", "Connected", NULL };
    if (run_cmd_capture_timeout(bt_conn, out, sizeof(out), 3000, false) == 0) {
        char *save = NULL;
        char *line = strtok_r(out, "\n", &save);
        while (line) {
            if (strncmp(line, "Device ", 7) == 0) {
                bt_connected_count++;
            }
            line = strtok_r(NULL, "\n", &save);
        }
    }

    long mem_total_mb = 0;
    long mem_avail_mb = 0;
    FILE *mf = fopen("/proc/meminfo", "r");
    if (mf) {
        char mline[128];
        while (fgets(mline, sizeof(mline), mf)) {
            long kb = 0;
            if (sscanf(mline, "MemTotal: %ld kB", &kb) == 1) mem_total_mb = kb / 1024;
            else if (sscanf(mline, "MemAvailable: %ld kB", &kb) == 1) mem_avail_mb = kb / 1024;
        }
        fclose(mf);
    }

    double disk_total_gb = 0.0;
    double disk_avail_gb = 0.0;
    int disk_used_pct = 0;
    struct statvfs vfs;
    if (statvfs("/", &vfs) == 0 && vfs.f_blocks > 0) {
        double total_b = (double)vfs.f_blocks * (double)vfs.f_frsize;
        double avail_b = (double)vfs.f_bavail * (double)vfs.f_frsize;
        disk_total_gb = total_b / (1024.0 * 1024.0 * 1024.0);
        disk_avail_gb = avail_b / (1024.0 * 1024.0 * 1024.0);
        disk_used_pct = (int)(((total_b - avail_b) / total_b) * 100.0 + 0.5);
    }

    long uptime_sec = 0;
    FILE *uf = fopen("/proc/uptime", "r");
    if (uf) {
        double up = 0.0;
        if (fscanf(uf, "%lf", &up) == 1 && up >= 0.0) {
            uptime_sec = (long)up;
        }
        fclose(uf);
    }

    char ip_addr[64] = "";
    const char *ip_argv[] = { "hostname", "-I", NULL };
    if (run_cmd_capture_timeout(ip_argv, out, sizeof(out), 2000, false) == 0) {
        sscanf(out, "%63s", ip_addr);
    }

    char pitv_commit[32] = "";
    const char *home_env = getenv("HOME");
    char repo_dir[256] = "";
    if (home_env && home_env[0] != '\0') {
        int rn = snprintf(repo_dir, sizeof(repo_dir), "%s/PiTV", home_env);
        if (rn > 0 && (size_t)rn < sizeof(repo_dir) && access(repo_dir, F_OK) == 0) {
            const char *git_argv[] = { "git", "-C", repo_dir, "rev-parse", "--short", "HEAD", NULL };
            if (run_cmd_capture_timeout(git_argv, out, sizeof(out), 2000, false) == 0) {
                trim_crlf_ws(out);
                copy_str(pitv_commit, sizeof(pitv_commit), out);
            }
        }
    }

    bool cec_available = (access("/dev/cec0", F_OK) == 0) &&
                         (access("/usr/bin/cec-client", X_OK) == 0 ||
                          access("/usr/local/bin/cec-client", X_OK) == 0);
    bool terminal_available = (access("/usr/bin/foot", X_OK) == 0 ||
                               access("/usr/local/bin/foot", X_OK) == 0);

    int ctrl_bat = -1;
    bool ctrl_chg = false;
    char ctrl_bat_status[64] = {0};
    bool has_ctrl_bat = read_controller_battery(&ctrl_bat, &ctrl_chg,
                                                ctrl_bat_status, sizeof(ctrl_bat_status));
    char bat_val[16];
    if (has_ctrl_bat) {
        snprintf(bat_val, sizeof(bat_val), "%d", ctrl_bat);
    } else {
        copy_str(bat_val, sizeof(bat_val), "null");
    }
    char bat_st_esc[128] = {0};
    size_t bp = 0;
    json_append_escaped(bat_st_esc, sizeof(bat_st_esc), &bp, ctrl_bat_status);

    char ip_e[128] = {0};
    size_t ipp = 0;
    json_append_escaped(ip_e, sizeof(ip_e), &ipp, ip_addr);

    char ver_e[64] = {0};
    size_t vp = 0;
    json_append_escaped(ver_e, sizeof(ver_e), &vp, pitv_commit);

    char wl_e[320] = {0};
    size_t wp = 0;
    json_append_escaped(wl_e, sizeof(wl_e), &wp, wl);

    char resp[2048];
    snprintf(resp, sizeof(resp),
             "{\"pitvd_state\":\"%s\",\"pitvd_sock_ok\":%s,"
             "\"uinput_exists\":%s,\"uinput_mode\":\"%04o\","
             "\"bt_powered\":%s,\"bt_blocked\":%s,"
             "\"bt_connected_count\":%d,\"wayland_display\":\"%s\","
             "\"controller_battery\":%s,\"controller_battery_charging\":%s,"
             "\"controller_battery_status\":\"%s\","
             "\"mem_total_mb\":%ld,\"mem_avail_mb\":%ld,"
             "\"disk_total_gb\":%.1f,\"disk_avail_gb\":%.1f,\"disk_used_pct\":%d,"
             "\"uptime_sec\":%ld,\"ip_addr\":\"%s\",\"pitv_commit\":\"%s\","
             "\"cec_available\":%s,\"terminal_available\":%s}",
             pitvd_state, sock_ok ? "true" : "false",
             uinput_exists ? "true" : "false", uinput_mode,
             bt_powered ? "true" : "false", bt_blocked ? "true" : "false",
             bt_connected_count, wl_e,
             bat_val, ctrl_chg ? "true" : "false", bat_st_esc,
             mem_total_mb, mem_avail_mb,
             disk_total_gb, disk_avail_gb, disk_used_pct,
             uptime_sec, ip_e, ver_e,
             cec_available ? "true" : "false",
             terminal_available ? "true" : "false");
    send_json(fd, 200, resp);
}

static void handle_api_bt_scan_list(int fd)
{
    FILE *fp = fopen("/var/lib/pitv/bt-scan.json", "r");
    if (!fp) {
        send_json(fd, 200, "[]");
        return;
    }
    char buf[CMD_OUT_SZ];
    size_t n = fread(buf, 1, sizeof(buf) - 1, fp);
    fclose(fp);
    buf[n] = '\0';
    if (n == 0 || buf[0] != '[') {
        send_json(fd, 200, "[]");
        return;
    }
    send_response(fd, 200, "OK", "application/json; charset=utf-8", buf, n);
}

static void handle_api_bt_action(int fd, const char *body)
{
    char action[32] = {0};
    char mac[32] = {0};
    char out[2048] = {0};

    if (!json_find_object_str(body, "action", action, sizeof(action))) {
        send_json(fd, 400, "{\"ok\":false,\"error\":\"missing action\"}");
        return;
    }

    if (strcmp(action, "pair_xbox") == 0) {
        const char *argv[] = { "sudo", "/usr/local/bin/pitv-pair", "--auto", NULL };
        run_cmd_detached(argv, false);
        send_json(fd, 200, "{\"ok\":true,\"message\":\"Scanning for Xbox controller in pairing mode...\"}");
        return;
    }

    if (strcmp(action, "scan_any") == 0) {
        const char *argv[] = { "sudo", "/usr/local/bin/pitv-pair", "--scan", NULL };
        run_cmd_detached(argv, false);
        send_json(fd, 200, "{\"ok\":true,\"message\":\"Scanning for nearby Bluetooth devices...\"}");
        return;
    }

    if (!json_find_object_str(body, "mac", mac, sizeof(mac)) || !is_valid_mac(mac)) {
        send_json(fd, 400, "{\"ok\":false,\"error\":\"invalid mac\"}");
        return;
    }

    if (strcmp(action, "pair_mac") == 0) {
        const char *argv[] = { "sudo", "/usr/local/bin/pitv-pair", "--pair-mac", mac, NULL };
        run_cmd_detached(argv, false);
        send_json(fd, 200, "{\"ok\":true,\"message\":\"Pairing device...\"}");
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

    size_t pos = 0;
    sb_appendf(resp, sizeof(resp), &pos,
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
                        sb_appendf(resp, sizeof(resp), &pos,
                                   "%s{\"id\":%d,\"name\":\"%s\",\"default\":%s}",
                                   first ? "" : ",", id, nm_e, def ? "true" : "false");
                        first = false;
                    }
                }
            }
            line = strtok_r(NULL, "\n", &save);
        }
    }
    sb_appendf(resp, sizeof(resp), &pos, "]}");
    send_json(fd, 200, resp);
}

static void handle_api_audio_set(int fd, const char *body)
{
    int vol = -1;
    char mute[16] = {0};
    int sink_id = -1;

    if (json_find_object_int(body, "volume", &vol)) {
        if (vol < 0) vol = 0;
        if (vol > 150) vol = 150;
        char arg[16];
        snprintf(arg, sizeof(arg), "%d%%", vol);
        const char *argv[] = { "wpctl", "set-volume", "@DEFAULT_AUDIO_SINK@", arg, NULL };
        char out[256];
        (void)run_cmd_capture(argv, out, sizeof(out));
    }
    if (json_find_object_str(body, "mute", mute, sizeof(mute)) &&
        (strcmp(mute, "toggle") == 0 || strcmp(mute, "0") == 0 || strcmp(mute, "1") == 0)) {
        const char *argv[] = { "wpctl", "set-mute", "@DEFAULT_AUDIO_SINK@", mute, NULL };
        char out[256];
        (void)run_cmd_capture(argv, out, sizeof(out));
    }
    if (json_find_object_int(body, "sink", &sink_id) && sink_id > 0) {
        char arg[16];
        snprintf(arg, sizeof(arg), "%d", sink_id);
        const char *argv[] = { "wpctl", "set-default", arg, NULL };
        char out[256];
        (void)run_cmd_capture(argv, out, sizeof(out));
    }
    handle_api_audio_get(fd);
}

typedef struct {
    char name[64];
    bool enabled;
    char modes_json[8192];
    size_t modes_pos;
    bool first_mode;
} wlr_out_t;

void ctl_parse_wlr_randr_to_json(const char *raw, char *resp, size_t resp_cap)
{
    char buf[CMD_OUT_SZ];
    snprintf(buf, sizeof(buf), "%s", raw ? raw : "");

    wlr_out_t outs[4];
    memset(outs, 0, sizeof(outs));
    int n_outs = 0;
    int cur_idx = -1;
    bool in_modes = false;

    char *save = NULL;
    char *line = strtok_r(buf, "\n", &save);
    while (line) {
        if (line[0] != ' ' && line[0] != '\t' && line[0] != '\0') {
            in_modes = false;
            if (n_outs < 4) {
                cur_idx = n_outs++;
                sscanf(line, "%63s", outs[cur_idx].name);
                outs[cur_idx].first_mode = true;
                sb_appendf(outs[cur_idx].modes_json, sizeof(outs[cur_idx].modes_json),
                           &outs[cur_idx].modes_pos, "[");
            } else {
                cur_idx = -1;
            }
        } else if (cur_idx >= 0) {
            if (strstr(line, "Enabled: yes") != NULL) {
                outs[cur_idx].enabled = true;
            } else if (strstr(line, "Modes:") != NULL) {
                in_modes = true;
            } else if (in_modes) {
                char mode_str[64] = {0};
                char hz_str[32] = {0};
                if (sscanf(line, " %63s px, %31s Hz", mode_str, hz_str) == 2) {
                    bool cur = (strstr(line, "(current)") != NULL);
                    char val[128], val_e[256] = {0};
                    size_t vp = 0;
                    snprintf(val, sizeof(val), "%s@%sHz", mode_str, hz_str);
                    json_append_escaped(val_e, sizeof(val_e), &vp, val);
                    sb_appendf(outs[cur_idx].modes_json, sizeof(outs[cur_idx].modes_json),
                               &outs[cur_idx].modes_pos,
                               "%s{\"mode\":\"%s\",\"current\":%s}",
                               outs[cur_idx].first_mode ? "" : ",",
                               val_e, cur ? "true" : "false");
                    outs[cur_idx].first_mode = false;
                } else if (line[0] == ' ' && line[1] != '\0' && line[2] != ' ') {
                    in_modes = false;
                }
            }
        }
        line = strtok_r(NULL, "\n", &save);
    }

    if (n_outs == 0) {
        snprintf(resp, resp_cap, "{\"output\":\"\",\"modes\":[]}");
        return;
    }

    int chosen = 0;
    for (int i = 0; i < n_outs; i++) {
        sb_appendf(outs[i].modes_json, sizeof(outs[i].modes_json),
                   &outs[i].modes_pos, "]");
        if (outs[i].enabled) {
            chosen = i;
            break;
        }
    }
    for (int i = chosen + 1; i < n_outs; i++) {
        sb_appendf(outs[i].modes_json, sizeof(outs[i].modes_json),
                   &outs[i].modes_pos, "]");
    }

    char out_e[128] = {0};
    size_t op = 0;
    json_append_escaped(out_e, sizeof(out_e), &op, outs[chosen].name);

    size_t pos = 0;
    sb_appendf(resp, resp_cap, &pos, "{\"output\":\"%s\",\"modes\":%s}",
               out_e, outs[chosen].modes_json);
}

static void handle_api_display_get(int fd)
{
    char out[CMD_OUT_SZ] = {0};
    const char *argv[] = { "wlr-randr", NULL };
    if (run_cmd_capture_timeout(argv, out, sizeof(out), 5000, true) != 0) {
        send_json(fd, 200, "{\"output\":\"\",\"modes\":[]}");
        return;
    }

    char resp[CMD_OUT_SZ];
    ctl_parse_wlr_randr_to_json(out, resp, sizeof(resp));
    send_json(fd, 200, resp);
}

static void handle_api_display_set(int fd, const char *body)
{
    char output[64] = {0};
    char mode[64] = {0};
    char out[1024];

    if (!json_find_object_str(body, "output", output, sizeof(output)) ||
        !json_find_object_str(body, "mode", mode, sizeof(mode)) ||
        !is_safe_ident(output, 48) || !is_safe_ident(mode, 48) ||
        output[0] == '-' || mode[0] == '-') {
        send_json(fd, 400, "{\"ok\":false,\"error\":\"invalid output or mode\"}");
        return;
    }

    const char *argv[] = { "wlr-randr", "--output", output, "--mode", mode, NULL };
    int rc = run_cmd_capture_timeout(argv, out, sizeof(out), 5000, true);
    send_json(fd, rc == 0 ? 200 : 400,
              rc == 0 ? "{\"ok\":true}" : "{\"ok\":false}");
}

static void handle_api_tiles_save(int fd, const ctl_cfg_t *cfg, const char *body)
{
    char *norm = malloc(REQ_BUF_SZ);
    if (!norm) {
        send_json(fd, 500, "{\"ok\":false,\"error\":\"oom\"}");
        return;
    }

    if (!json_validate_tiles_array(body, norm, REQ_BUF_SZ)) {
        free(norm);
        send_json(fd, 400, "{\"ok\":false,\"error\":\"invalid tiles JSON or disallowed URL scheme\"}");
        return;
    }

    size_t len = strlen(norm);
    char tmp_path[PATH_MAX];
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp.%ld", cfg->tiles_path, (long)getpid());

    FILE *fp = fopen(tmp_path, "w");
    if (!fp) {
        free(norm);
        send_json(fd, 500, "{\"ok\":false,\"error\":\"cannot open temp tiles file\"}");
        return;
    }

    bool write_ok = (fwrite(norm, 1, len, fp) == len &&
                     fputc('\n', fp) != EOF &&
                     fflush(fp) == 0 &&
                     fsync(fileno(fp)) == 0);
    if (fclose(fp) != 0) {
        write_ok = false;
    }
    free(norm);

    if (!write_ok || rename(tmp_path, cfg->tiles_path) != 0) {
        (void)unlink(tmp_path);
        send_json(fd, 500, "{\"ok\":false,\"error\":\"atomic write failed\"}");
        return;
    }
    send_json(fd, 200, "{\"ok\":true}");
}

static void handle_api_open(int fd, const ctl_cfg_t *cfg, const char *body)
{
    char url[256] = {0};
    char resolved[256] = {0};

    if (!json_find_object_str(body, "url", url, sizeof(url))) {
        send_json(fd, 400, "{\"ok\":false,\"error\":\"missing url\"}");
        return;
    }

    if (strcmp(url, "brave://extensions") == 0 ||
        strcmp(url, "brave://policy") == 0 ||
        strcmp(url, "brave://settings/shields") == 0) {
        snprintf(resolved, sizeof(resolved), "%s", url);
    } else if (strcmp(url, "/") == 0) {
        snprintf(resolved, sizeof(resolved), "http://127.0.0.1:%d/", cfg->port);
    } else if (strcmp(url, "/#settings") == 0) {
        snprintf(resolved, sizeof(resolved), "http://127.0.0.1:%d/#settings", cfg->port);
    } else {
        send_json(fd, 403, "{\"ok\":false,\"error\":\"url not allowlisted\"}");
        return;
    }

    const char *argv[] = {
        "brave-browser",
        "--ozone-platform=wayland",
        "--user-data-dir=/var/lib/pitv/brave-profile",
        resolved,
        NULL
    };
    run_cmd_detached(argv, true);
    send_json(fd, 200, "{\"ok\":true}");
}

static void handle_api_overlay_poll(int fd, ctl_server_t *srv)
{
    uint64_t now = monotonic_ms();
    int act = 0;

    pthread_mutex_lock(&srv->ov_mtx);
    srv->ov_open = true;
    srv->ov_last_poll_ms = now;
    act = srv->ov_pending_action;
    srv->ov_pending_action = 0;
    pthread_mutex_unlock(&srv->ov_mtx);

    char resp[96];
    snprintf(resp, sizeof(resp), "{\"close\":%s,\"focus_power\":%s}",
             (act == 1) ? "true" : "false",
             (act == 2) ? "true" : "false");
    send_json(fd, 200, resp);
}

static void handle_api_overlay_state(int fd, ctl_server_t *srv, const char *body)
{
    bool open_val = false;
    if (!json_find_object_bool(body, "open", &open_val)) {
        send_json(fd, 400, "{\"ok\":false}");
        return;
    }
    pthread_mutex_lock(&srv->ov_mtx);
    srv->ov_open = open_val;
    if (open_val) {
        srv->ov_last_poll_ms = monotonic_ms();
    } else {
        srv->ov_pending_action = 0;
    }
    pthread_mutex_unlock(&srv->ov_mtx);
    send_json(fd, 200, "{\"ok\":true}");
}

static void handle_api_overlay_toggle(int fd, ctl_server_t *srv, const char *body)
{
    char mode[16] = "toggle";
    (void)json_find_object_str(body, "mode", mode, sizeof(mode));

    uint64_t now = monotonic_ms();
    const char *action = "open";

    pthread_mutex_lock(&srv->ov_mtx);
    bool active = srv->ov_open && (now - srv->ov_last_poll_ms) < 2000ULL;
    if (active) {
        if (strcmp(mode, "power") == 0) {
            srv->ov_pending_action = 2;
            action = "focused";
        } else {
            srv->ov_pending_action = 1;
            action = "closed";
        }
    } else {
        srv->ov_open = false;
        srv->ov_pending_action = 0;
        action = "open";
    }
    pthread_mutex_unlock(&srv->ov_mtx);

    char resp[64];
    snprintf(resp, sizeof(resp), "{\"action\":\"%s\"}", action);
    send_json(fd, 200, resp);
}

static void handle_api_tiles_reset(int fd, const ctl_cfg_t *cfg)
{
    FILE *dfp = fopen("/opt/pitv/default-tiles.json", "r");
    if (!dfp) {
        send_json(fd, 404, "{\"ok\":false,\"error\":\"default tiles not found\"}");
        return;
    }
    char *raw = malloc(REQ_BUF_SZ);
    if (!raw) {
        fclose(dfp);
        send_json(fd, 500, "{\"ok\":false,\"error\":\"oom\"}");
        return;
    }
    size_t n = fread(raw, 1, REQ_BUF_SZ - 1, dfp);
    fclose(dfp);
    raw[n] = '\0';
    handle_api_tiles_save(fd, cfg, raw);
    free(raw);
}

static void handle_api_update_status(int fd)
{
    FILE *fp = fopen("/var/lib/pitv/update-status.json", "r");
    if (!fp) {
        send_json(fd, 200, "{\"state\":\"idle\",\"message\":\"\"}");
        return;
    }
    char buf[1024];
    size_t n = fread(buf, 1, sizeof(buf) - 1, fp);
    fclose(fp);
    buf[n] = '\0';
    if (n == 0 || buf[0] != '{') {
        send_json(fd, 200, "{\"state\":\"idle\",\"message\":\"\"}");
        return;
    }
    send_response(fd, 200, "OK", "application/json; charset=utf-8", buf, n);
}

static void handle_api_terminal(int fd)
{
    if (access("/usr/bin/foot", X_OK) != 0 && access("/usr/local/bin/foot", X_OK) != 0) {
        send_json(fd, 404, "{\"ok\":false,\"error\":\"foot terminal not installed\"}");
        return;
    }
    const char *argv[] = { "foot", NULL };
    run_cmd_detached(argv, true);
    send_json(fd, 200, "{\"ok\":true}");
}

static void handle_api_power(int fd, const char *body)
{
    char action[32] = {0};
    if (!json_find_object_str(body, "action", action, sizeof(action))) {
        send_json(fd, 400, "{\"ok\":false}");
        return;
    }

    if (strcmp(action, "reboot") == 0 ||
        strcmp(action, "shutdown") == 0 ||
        strcmp(action, "tv-off") == 0 ||
        strcmp(action, "tv-on") == 0 ||
        strcmp(action, "tv-and-pi-off") == 0 ||
        strcmp(action, "restart-brave") == 0 ||
        strcmp(action, "update") == 0 ||
        strcmp(action, "self-update") == 0) {
        const char *argv[] = { "sudo", "/usr/local/bin/pitv-power", action, NULL };
        send_json(fd, 200, "{\"ok\":true}");
        run_cmd_detached(argv, false);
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

static bool extract_cookie_token(const char *cookie_hdr, const char *name,
                                 char *out, size_t cap)
{
    if (!cookie_hdr) return false;
    size_t nlen = strlen(name);
    const char *p = cookie_hdr;

    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == ';') p++;
        if (!*p) break;
        const char *semi = strchr(p, ';');
        size_t seg_len = semi ? (size_t)(semi - p) : strlen(p);
        if (seg_len > nlen + 1 &&
            strncmp(p, name, nlen) == 0 &&
            p[nlen] == '=') {
            size_t vlen = seg_len - (nlen + 1);
            if (vlen >= cap) vlen = cap - 1;
            memcpy(out, p + nlen + 1, vlen);
            out[vlen] = '\0';
            return true;
        }
        if (!semi) break;
        p = semi + 1;
    }
    return false;
}

static bool check_request_auth(const char *req, const char *hdr_end, const ctl_cfg_t *cfg)
{
    char hdr[512];
    if (http_get_header(req, hdr_end, "Authorization", hdr, sizeof(hdr))) {
        if (strncasecmp(hdr, "Bearer ", 7) == 0) {
            if (ct_equal(hdr + 7, cfg->token)) {
                return true;
            }
        }
    }
    if (http_get_header(req, hdr_end, "Cookie", hdr, sizeof(hdr))) {
        char tok[160] = {0};
        if (extract_cookie_token(hdr, "pitv_auth", tok, sizeof(tok)) &&
            ct_equal(tok, cfg->token)) {
            return true;
        }
    }
    return false;
}

static void handle_auth_post(int fd, const ctl_cfg_t *cfg, const char *body)
{
    char tok[160] = {0};
    char next[64] = "/";

    if (!form_get_param(body, "token", tok, sizeof(tok)) ||
        !ct_equal(tok, cfg->token)) {
        send_json(fd, 401, "{\"ok\":false,\"error\":\"unauthorized\"}");
        return;
    }

    char cand_next[64] = {0};
    if (form_get_param(body, "next", cand_next, sizeof(cand_next))) {
        if (strcmp(cand_next, "/") == 0 ||
            strcmp(cand_next, "/index.html") == 0 ||
            strcmp(cand_next, "/#settings") == 0 ||
            strcmp(cand_next, "/overlay.html") == 0 ||
            strcmp(cand_next, "/overlay.html#power") == 0) {
            snprintf(next, sizeof(next), "%s", cand_next);
        }
    }

    char extra[512];
    snprintf(extra, sizeof(extra),
             "Location: http://127.0.0.1:%d%s\r\n"
             "Set-Cookie: pitv_auth=%s; HttpOnly; SameSite=Lax; Path=/; Max-Age=2592000\r\n",
             cfg->port, next, cfg->token);
    send_response_extra(fd, 303, "See Other", "text/plain", extra, "Redirecting\n", 12);
}

static void handle_client(int cfd, ctl_server_t *srv)
{
    const ctl_cfg_t *cfg = &srv->cfg;
    char *req = calloc(1, REQ_BUF_SZ);
    if (!req) {
        close(cfd);
        return;
    }

    size_t total = 0;
    char *hdr_end = NULL;
    size_t hdr_bytes = 0;
    bool has_cl = false;
    size_t content_len = 0;

    while (total + 1 < REQ_BUF_SZ) {
        ssize_t n = read(cfd, req + total, REQ_BUF_SZ - 1 - total);
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (n == 0) break;
        total += (size_t)n;
        req[total] = '\0';

        if (!hdr_end) {
            hdr_end = strstr(req, "\r\n\r\n");
            if (hdr_end) {
                hdr_bytes = (size_t)(hdr_end - req) + 4;
                char cl_str[64];
                if (http_get_header(req, hdr_end, "Content-Length", cl_str, sizeof(cl_str))) {
                    char *end = NULL;
                    errno = 0;
                    unsigned long long clv = strtoull(cl_str, &end, 10);
                    if (errno != 0 || end == cl_str || *end != '\0') {
                        send_json(cfd, 400, "{\"ok\":false,\"error\":\"invalid Content-Length\"}");
                        free(req);
                        close(cfd);
                        return;
                    }
                    if (clv > (unsigned long long)(REQ_BUF_SZ - hdr_bytes - 1)) {
                        send_json(cfd, 413, "{\"ok\":false,\"error\":\"payload too large\"}");
                        free(req);
                        close(cfd);
                        return;
                    }
                    content_len = (size_t)clv;
                    has_cl = true;
                }
            }
        }
        if (hdr_end) {
            if (!has_cl || total >= hdr_bytes + content_len) {
                break;
            }
        }
    }

    if (!hdr_end) {
        free(req);
        close(cfd);
        return;
    }

    if (has_cl && total < hdr_bytes + content_len) {
        send_json(cfd, 400, "{\"ok\":false,\"error\":\"incomplete body\"}");
        free(req);
        close(cfd);
        return;
    }
    if (has_cl) {
        req[hdr_bytes + content_len] = '\0';
    }

    char host_hdr[128] = {0};
    if (!http_get_header(req, hdr_end, "Host", host_hdr, sizeof(host_hdr)) ||
        !is_valid_host_hdr(host_hdr, cfg->port)) {
        send_json(cfd, 403, "{\"ok\":false,\"error\":\"forbidden host\"}");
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

    if (strcmp(method, "GET") == 0 && strcmp(raw_path, "/healthz") == 0) {
        send_json(cfd, 200, "{\"ok\":true}");
    } else if (strcmp(method, "POST") == 0 && strcmp(raw_path, "/auth") == 0) {
        handle_auth_post(cfd, cfg, body);
    } else if (strncmp(raw_path, "/api/", 5) == 0 || strcmp(raw_path, "/tiles.json") == 0) {
        if (!check_request_auth(req, hdr_end, cfg)) {
            send_json(cfd, 401, "{\"ok\":false,\"error\":\"unauthorized\"}");
        } else if (strcmp(method, "GET") == 0 && strcmp(raw_path, "/tiles.json") == 0) {
            serve_file(cfd, cfg->tiles_path, "application/json; charset=utf-8");
        } else if (strcmp(method, "GET") == 0 && strcmp(raw_path, "/api/status") == 0) {
            handle_api_status(cfd);
        } else if (strcmp(method, "POST") == 0 && strcmp(raw_path, "/api/mode") == 0) {
            char mode[16] = {0};
            if (json_find_object_str(body, "mode", mode, sizeof(mode)) &&
                (strcmp(mode, "ui") == 0 || strcmp(mode, "pointer") == 0 ||
                 strcmp(mode, "toggle") == 0)) {
                (void)send_pitvd_cmd(cfg, mode);
                send_json(cfd, 200, "{\"ok\":true}");
            } else {
                send_json(cfd, 400, "{\"ok\":false}");
            }
        } else if (strcmp(method, "POST") == 0 && strcmp(raw_path, "/api/osk") == 0) {
            const char *argv[] = { "/usr/local/bin/pitv-osk-toggle", NULL };
            run_cmd_detached(argv, true);
            send_json(cfd, 200, "{\"ok\":true}");
        } else if (strcmp(method, "POST") == 0 && strcmp(raw_path, "/api/open") == 0) {
            handle_api_open(cfd, cfg, body);
        } else if (strcmp(method, "GET") == 0 && strcmp(raw_path, "/api/overlay/poll") == 0) {
            handle_api_overlay_poll(cfd, srv);
        } else if (strcmp(method, "POST") == 0 && strcmp(raw_path, "/api/overlay/state") == 0) {
            handle_api_overlay_state(cfd, srv, body);
        } else if (strcmp(method, "POST") == 0 && strcmp(raw_path, "/api/overlay/toggle") == 0) {
            handle_api_overlay_toggle(cfd, srv, body);
        } else if (strcmp(method, "GET") == 0 && strcmp(raw_path, "/api/wifi") == 0) {
            handle_api_wifi_list(cfd, cfg);
        } else if (strcmp(method, "GET") == 0 && strcmp(raw_path, "/api/wifi/bookmark") == 0) {
            handle_api_wifi_bookmark_get(cfd, cfg);
        } else if (strcmp(method, "POST") == 0 && strcmp(raw_path, "/api/wifi/bookmark") == 0) {
            handle_api_wifi_bookmark_set(cfd, cfg, body);
        } else if (strcmp(method, "POST") == 0 && strcmp(raw_path, "/api/wifi/connect") == 0) {
            handle_api_wifi_connect(cfd, cfg, body);
        } else if (strcmp(method, "POST") == 0 && strcmp(raw_path, "/api/wifi/forget") == 0) {
            handle_api_wifi_forget(cfd, body);
        } else if (strcmp(method, "GET") == 0 && strcmp(raw_path, "/api/bluetooth") == 0) {
            handle_api_bt_list(cfd);
        } else if (strcmp(method, "GET") == 0 && strcmp(raw_path, "/api/bluetooth/scan") == 0) {
            handle_api_bt_scan_list(cfd);
        } else if (strcmp(method, "GET") == 0 && strcmp(raw_path, "/api/bluetooth/pair-status") == 0) {
            handle_api_bt_pair_status(cfd);
        } else if (strcmp(method, "GET") == 0 && strcmp(raw_path, "/api/diagnostics") == 0) {
            handle_api_diagnostics(cfd, cfg);
        } else if (strcmp(method, "GET") == 0 && strcmp(raw_path, "/api/extensions") == 0) {
            handle_api_extensions_list(cfd);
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
        } else if (strcmp(method, "POST") == 0 && strcmp(raw_path, "/api/tiles/reset") == 0) {
            handle_api_tiles_reset(cfd, cfg);
        } else if (strcmp(method, "GET") == 0 && strcmp(raw_path, "/api/update/status") == 0) {
            handle_api_update_status(cfd);
        } else if (strcmp(method, "POST") == 0 && strcmp(raw_path, "/api/terminal") == 0) {
            handle_api_terminal(cfd);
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
        } else {
            send_response(cfd, 404, "Not Found", "text/plain", "Not Found\n", 10);
        }
    } else {
        send_response(cfd, 405, "Method Not Allowed", "text/plain", "Method Not Allowed\n", 19);
    }

    free(req);
    close(cfd);
}

static void *worker_main(void *arg)
{
    ctl_server_t *srv = (ctl_server_t *)arg;
    for (;;) {
        pthread_mutex_lock(&srv->q_mtx);
        while (srv->q_count == 0 && !srv->stop) {
            pthread_cond_wait(&srv->q_not_empty, &srv->q_mtx);
        }
        if (srv->q_count == 0 && srv->stop) {
            pthread_mutex_unlock(&srv->q_mtx);
            break;
        }
        int cfd = srv->q_fds[srv->q_head];
        srv->q_head = (srv->q_head + 1) % CTL_QUEUE_CAP;
        srv->q_count--;
        pthread_mutex_unlock(&srv->q_mtx);

        handle_client(cfd, srv);
    }
    return NULL;
}

int ctl_server_start(ctl_server_t *srv, const ctl_cfg_t *cfg)
{
    memset(srv, 0, sizeof(*srv));
    srv->cfg = *cfg;
    srv->listen_fd = -1;
    pthread_mutex_init(&srv->q_mtx, NULL);
    pthread_cond_init(&srv->q_not_empty, NULL);
    pthread_mutex_init(&srv->ov_mtx, NULL);

    int sfd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (sfd < 0) {
        return -1;
    }

    int yes = 1;
    (void)setsockopt(sfd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family      = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK); /* 127.0.0.1 only */
    addr.sin_port        = htons((uint16_t)srv->cfg.port);

    if (bind(sfd, (struct sockaddr *)&addr, sizeof(addr)) < 0 ||
        listen(sfd, 32) < 0) {
        close(sfd);
        return -1;
    }

    if (srv->cfg.port == 0) {
        socklen_t sl = sizeof(addr);
        if (getsockname(sfd, (struct sockaddr *)&addr, &sl) == 0) {
            srv->cfg.port = ntohs(addr.sin_port);
        }
    }

    srv->listen_fd = sfd;
    for (int i = 0; i < CTL_WORKERS; i++) {
        if (pthread_create(&srv->workers[i], NULL, worker_main, srv) != 0) {
            srv->stop = true;
            pthread_cond_broadcast(&srv->q_not_empty);
            for (int j = 0; j < i; j++) {
                pthread_join(srv->workers[j], NULL);
            }
            close(sfd);
            srv->listen_fd = -1;
            return -1;
        }
    }
    srv->workers_started = true;
    return 0;
}

void ctl_server_accept_loop(ctl_server_t *srv)
{
    while (!srv->stop) {
        struct pollfd pfd = { .fd = srv->listen_fd, .events = POLLIN, .revents = 0 };
        int pr = poll(&pfd, 1, 500);
        if (pr < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (pr == 0) continue;

        int cfd = accept(srv->listen_fd, NULL, NULL);
        if (cfd < 0) {
            if (errno == EINTR) continue;
            break;
        }

        (void)fcntl(cfd, F_SETFD, FD_CLOEXEC);
        struct timeval tv = { .tv_sec = 5, .tv_usec = 0 };
        (void)setsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        (void)setsockopt(cfd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

        pthread_mutex_lock(&srv->q_mtx);
        if (srv->q_count >= CTL_QUEUE_CAP) {
            pthread_mutex_unlock(&srv->q_mtx);
            send_json(cfd, 503, "{\"ok\":false,\"error\":\"server busy\"}");
            close(cfd);
            continue;
        }
        srv->q_fds[srv->q_tail] = cfd;
        srv->q_tail = (srv->q_tail + 1) % CTL_QUEUE_CAP;
        srv->q_count++;
        pthread_cond_signal(&srv->q_not_empty);
        pthread_mutex_unlock(&srv->q_mtx);
    }
}

void ctl_server_stop(ctl_server_t *srv)
{
    pthread_mutex_lock(&srv->q_mtx);
    srv->stop = true;
    pthread_cond_broadcast(&srv->q_not_empty);
    pthread_mutex_unlock(&srv->q_mtx);

    if (srv->listen_fd >= 0) {
        close(srv->listen_fd);
        srv->listen_fd = -1;
    }
    if (srv->workers_started) {
        for (int i = 0; i < CTL_WORKERS; i++) {
            pthread_join(srv->workers[i], NULL);
        }
        srv->workers_started = false;
    }
    pthread_mutex_destroy(&srv->ov_mtx);
    pthread_cond_destroy(&srv->q_not_empty);
    pthread_mutex_destroy(&srv->q_mtx);
}
