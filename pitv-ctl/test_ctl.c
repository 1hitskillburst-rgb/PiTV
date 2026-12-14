#define _POSIX_C_SOURCE 200809L
#include "ctl_server.h"
#include "ctl_util.h"

#include <arpa/inet.h>
#include <assert.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static void test_helpers(void)
{
    /* Constant-time equal including >= 256 byte lengths */
    char long_a[300], long_b[300];
    memset(long_a, 'x', 260); long_a[260] = '\0';
    memset(long_b, 'x', 4);   long_b[4] = '\0';
    assert(ct_equal("abc", "abc") == true);
    assert(ct_equal("abc", "abd") == false);
    assert(ct_equal("", "") == false);
    assert(ct_equal(long_a, long_b) == false); /* 260 ^ 4 == 256 (0x100) must NOT wrap mod 256 */

    /* sb_appendf bounds safety */
    char sbuf[16];
    size_t pos = 0;
    sb_appendf(sbuf, sizeof(sbuf), &pos, "hello ");
    sb_appendf(sbuf, sizeof(sbuf), &pos, "world extra long text");
    assert(pos == sizeof(sbuf) - 1);
    assert(strlen(sbuf) == sizeof(sbuf) - 1);

    /* JSON parser with pretty whitespace, nested values, escapes, spoofed inner quotes */
    const char *pretty = "{\n  \"nested\": {\"password\": \"fake\"},\n  \"ssid\": \"foo\\\"password\\\":\\\"bar\\\"\",\n  \"password\": \"realpass\",\n  \"volume\": 75,\n  \"open\": true\n}";
    char val[128];
    int ival = 0;
    bool bval = false;
    assert(json_find_object_str(pretty, "password", val, sizeof(val)) && strcmp(val, "realpass") == 0);
    assert(json_find_object_int(pretty, "volume", &ival) && ival == 75);
    assert(json_find_object_bool(pretty, "open", &bval) && bval == true);

    /* tiles.json validation blocks XSS / invalid JSON */
    char norm[4096];
    assert(!json_validate_tiles_array("[this is invalid json]", norm, sizeof(norm)));
    assert(!json_validate_tiles_array("[{\"name\":\"XSS\",\"url\":\"javascript:alert(1)\"}]", norm, sizeof(norm)));
    assert(!json_validate_tiles_array("[{\"name\":\"Data\",\"url\":\"data:text/html,hi\"}]", norm, sizeof(norm)));
    assert(json_validate_tiles_array("[{\"name\":\"YT\",\"url\":\"https://www.youtube.com/tv\",\"color\":\"#dc2626\"}]", norm, sizeof(norm)));

    /* nmcli escaped colon splitting */
    char flds[4][256];
    assert(nmcli_split_escaped("*:My\\:WiFi\\\\Home:88:WPA2", flds, 4) == 4);
    assert(strcmp(flds[0], "*") == 0);
    assert(strcmp(flds[1], "My:WiFi\\Home") == 0);
    assert(strcmp(flds[2], "88") == 0);
    assert(strcmp(flds[3], "WPA2") == 0);

    /* wlr-randr dual-HDMI parser & 1-space line safety */
    const char *wlr =
        "HDMI-A-1 \"LG\"\n"
        "  Enabled: no\n"
        "  Modes:\n"
        "    1920x1080 px, 60.000000 Hz\n"
        " \n"
        "HDMI-A-2 \"Samsung\"\n"
        "  Enabled: yes\n"
        "  Modes:\n"
        "    1920x1080 px, 60.000000 Hz (preferred, current)\n";
    char wjson[2048];
    ctl_parse_wlr_randr_to_json(wlr, wjson, sizeof(wjson));
    assert(strstr(wjson, "\"output\":\"HDMI-A-2\"") != NULL);
    assert(strstr(wjson, "1920x1080@60.000000Hz") != NULL);

    /* Host header validation */
    assert(is_valid_host_hdr("127.0.0.1:8787", 8787));
    assert(is_valid_host_hdr("localhost:8787", 8787));
    assert(!is_valid_host_hdr("evil.com:8787", 8787));

    printf("[PASS] pitv-ctl helper & parser unit tests\n");
}

static int connect_loopback(int port)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    assert(fd >= 0);
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port = htons((uint16_t)port);
    assert(connect(fd, (struct sockaddr *)&a, sizeof(a)) == 0);
    return fd;
}

static void send_http_and_read(int port, const char *req, char *resp, size_t cap)
{
    int fd = connect_loopback(port);
    assert(write(fd, req, strlen(req)) == (ssize_t)strlen(req));
    size_t pos = 0;
    while (pos + 1 < cap) {
        ssize_t n = read(fd, resp + pos, cap - 1 - pos);
        if (n <= 0) break;
        pos += (size_t)n;
    }
    resp[pos] = '\0';
    close(fd);
}

static void *srv_thread(void *arg)
{
    ctl_server_accept_loop((ctl_server_t *)arg);
    return NULL;
}

static void test_http_integration(void)
{
    char tiles_path[128], tok_path[128];
    snprintf(tiles_path, sizeof(tiles_path), "/tmp/pitv-test-tiles-%ld.json", (long)getpid());
    snprintf(tok_path, sizeof(tok_path), "/tmp/pitv-test-tok-%ld", (long)getpid());

    FILE *fp = fopen(tiles_path, "w");
    assert(fp);
    fputs("[{\"name\":\"YT\",\"url\":\"https://www.youtube.com/tv\"}]\n", fp);
    fclose(fp);

    fp = fopen(tok_path, "w");
    assert(fp);
    fputs("secret_test_token_12345\n", fp);
    fclose(fp);

    ctl_cfg_t cfg = {
        .port = 0,
        .web_root = ".",
        .tiles_path = tiles_path,
        .token_path = tok_path,
        .pitvd_sock = "/tmp/nonexistent-pitvd.sock",
        .token = {0}
    };
    assert(ctl_load_token(&cfg) == 0);

    ctl_server_t srv;
    assert(ctl_server_start(&srv, &cfg) == 0);
    int port = srv.cfg.port;

    pthread_t th;
    assert(pthread_create(&th, NULL, srv_thread, &srv) == 0);

    /* 1. Idle slow client must NOT block concurrent healthz/tiles request (REL-001) */
    int idle_fd = connect_loopback(port);
    char req[1024], resp[4096];
    snprintf(req, sizeof(req),
             "GET /healthz HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n\r\n", port);
    send_http_and_read(port, req, resp, sizeof(resp));
    assert(strstr(resp, "200 OK") != NULL);
    close(idle_fd);

    /* 2. DNS rebinding Host rejected */
    snprintf(req, sizeof(req),
             "GET /healthz HTTP/1.1\r\nHost: evil.example\r\n\r\n");
    send_http_and_read(port, req, resp, sizeof(resp));
    assert(strstr(resp, "403 Forbidden") != NULL);

    /* 3. Case-insensitive AUTHORIZATION + pretty JSON on /api/mode */
    const char *mode_body = "{\n  \"mode\":\n  \"ui\"\n}";
    snprintf(req, sizeof(req),
             "POST /api/mode HTTP/1.1\r\n"
             "Host: 127.0.0.1:%d\r\n"
             "AUTHORIZATION: Bearer secret_test_token_12345\r\n"
             "Content-Length: %zu\r\n\r\n%s",
             port, strlen(mode_body), mode_body);
    send_http_and_read(port, req, resp, sizeof(resp));
    assert(strstr(resp, "200 OK") != NULL);

    /* 4. Stored XSS blocked on /api/tiles */
    const char *xss = "[{\"name\":\"X\",\"url\":\"javascript:alert(1)\"}]";
    snprintf(req, sizeof(req),
             "POST /api/tiles HTTP/1.1\r\n"
             "Host: 127.0.0.1:%d\r\n"
             "Authorization: Bearer secret_test_token_12345\r\n"
             "Content-Length: %zu\r\n\r\n%s", port, strlen(xss), xss);
    send_http_and_read(port, req, resp, sizeof(resp));
    assert(strstr(resp, "400 Bad Request") != NULL);

    /* 5. Oversized Content-Length returns 413 */
    snprintf(req, sizeof(req),
             "POST /api/tiles HTTP/1.1\r\n"
             "Host: 127.0.0.1:%d\r\n"
             "Authorization: Bearer secret_test_token_12345\r\n"
             "Content-Length: 999999999\r\n\r\n", port);
    send_http_and_read(port, req, resp, sizeof(resp));
    assert(strstr(resp, "413 Payload Too Large") != NULL);

    /* 6. POST /auth issues HttpOnly cookie and 303 redirect */
    const char *auth_body = "token=secret_test_token_12345&next=%2F";
    snprintf(req, sizeof(req),
             "POST /auth HTTP/1.1\r\n"
             "Host: 127.0.0.1:%d\r\n"
             "Content-Length: %zu\r\n\r\n%s",
             port, strlen(auth_body), auth_body);
    send_http_and_read(port, req, resp, sizeof(resp));
    assert(strstr(resp, "303 See Other") != NULL);
    assert(strstr(resp, "Set-Cookie: pitv_auth=secret_test_token_12345; HttpOnly; SameSite=Strict") != NULL);

    ctl_server_stop(&srv);
    pthread_join(th, NULL);
    (void)unlink(tiles_path);
    (void)unlink(tok_path);

    printf("[PASS] pitv-ctl HTTP server concurrency & security tests\n");
}

int main(void)
{
    test_helpers();
    test_http_integration();
    return 0;
}
