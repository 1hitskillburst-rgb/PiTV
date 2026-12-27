#define _POSIX_C_SOURCE 200809L
#include "ctl_server.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static ctl_server_t *g_srv = NULL;

static void on_sig(int sig)
{
    (void)sig;
    if (g_srv) {
        g_srv->stop = true;
    }
}

static int parse_port(const char *s, int fallback)
{
    if (!s || !*s) return fallback;
    char *end = NULL;
    errno = 0;
    long v = strtol(s, &end, 10);
    if (errno != 0 || end == s || *end != '\0' || v < 1 || v > 65535) {
        return fallback;
    }
    return (int)v;
}

int main(int argc, char **argv)
{
    ctl_cfg_t cfg;
    ctl_server_t srv;

    memset(&cfg, 0, sizeof(cfg));
    cfg.port       = parse_port(getenv("PITV_PORT"), DEFAULT_PORT);
    cfg.web_root   = getenv("PITV_WEB_ROOT") ? getenv("PITV_WEB_ROOT") : DEFAULT_WEB_ROOT;
    cfg.tiles_path = getenv("PITV_TILES_PATH") ? getenv("PITV_TILES_PATH") : DEFAULT_TILES_PATH;
    cfg.token_path = getenv("PITV_TOKEN_PATH") ? getenv("PITV_TOKEN_PATH") : DEFAULT_TOKEN_PATH;
    cfg.pitvd_sock     = getenv("PITVD_SOCK") ? getenv("PITVD_SOCK") : DEFAULT_PITVD_SOCK;
    cfg.home_wifi_path = getenv("PITV_HOME_WIFI_PATH") ? getenv("PITV_HOME_WIFI_PATH") : DEFAULT_HOME_WIFI_PATH;

    for (int i = 1; i < argc; i++) {
        if ((strcmp(argv[i], "-p") == 0 || strcmp(argv[i], "--port") == 0) && i + 1 < argc) {
            cfg.port = parse_port(argv[++i], cfg.port);
        }
    }

    if (ctl_load_token(&cfg) < 0) {
        fprintf(stderr, "pitv-ctl: failed to read API token at %s\n", cfg.token_path);
        return 1;
    }

    signal(SIGPIPE, SIG_IGN);
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_sig;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    if (ctl_server_start(&srv, &cfg) < 0) {
        perror("pitv-ctl: server start (127.0.0.1)");
        return 1;
    }
    g_srv = &srv;

    fprintf(stderr, "pitv-ctl: listening on http://127.0.0.1:%d\n", srv.cfg.port);
    ctl_server_accept_loop(&srv);
    ctl_server_stop(&srv);
    return 0;
}
