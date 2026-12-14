#ifndef PITV_CTL_SERVER_H
#define PITV_CTL_SERVER_H

#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>

#define DEFAULT_PORT       8787
#define DEFAULT_WEB_ROOT   "/opt/pitv/launcher"
#define DEFAULT_TILES_PATH "/var/lib/pitv/tiles.json"
#define DEFAULT_TOKEN_PATH "/etc/pitv/api.token"
#define DEFAULT_PITVD_SOCK "/run/pitv/pitvd.sock"

#define CTL_WORKERS        4
#define CTL_QUEUE_CAP      64
#define REQ_BUF_SZ         81920
#define CMD_OUT_SZ         32768

typedef struct {
    int         port;
    const char *web_root;
    const char *tiles_path;
    const char *token_path;
    const char *pitvd_sock;
    char        token[128];
} ctl_cfg_t;

typedef struct {
    ctl_cfg_t       cfg;
    int             listen_fd;
    volatile bool   stop;

    /* Worker pool queue */
    pthread_mutex_t q_mtx;
    pthread_cond_t  q_not_empty;
    int             q_fds[CTL_QUEUE_CAP];
    size_t          q_head;
    size_t          q_tail;
    size_t          q_count;
    pthread_t       workers[CTL_WORKERS];
    bool            workers_started;

    /* Overlay toggle lifecycle state */
    pthread_mutex_t ov_mtx;
    bool            ov_open;
    int             ov_pending_action; /* 0=none, 1=close, 2=power */
    uint64_t        ov_last_poll_ms;
} ctl_server_t;

int  ctl_load_token(ctl_cfg_t *cfg);
int  ctl_server_start(ctl_server_t *srv, const ctl_cfg_t *cfg);
void ctl_server_accept_loop(ctl_server_t *srv);
void ctl_server_stop(ctl_server_t *srv);

/* Exposed for unit testing stdout parsers */
void ctl_parse_wlr_randr_to_json(const char *raw, char *resp, size_t resp_cap);

#endif /* PITV_CTL_SERVER_H */
