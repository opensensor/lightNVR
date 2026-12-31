/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 *
 * Unit tests for the webhook destination delivery transport:
 *   - loopback HTTP fixture serves canned responses over a real socket
 *   - SSRF refusal is exercised without any connection being attempted
 *   - signature verified both via known vector and via the server capture
 */

#define _POSIX_C_SOURCE 200809L

#include "unity.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <mbedtls/md.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>
#include <pthread.h>
#include <ctype.h>

#include "web/webhook_destination_client.h"

/* Portable memmem/strcasestr (glibc extensions under _POSIX_C_SOURCE). */
static void *test_memmem(const void *haystack, size_t haystack_len,
                         const void *needle, size_t needle_len) {
    if (needle_len == 0) return (void *)haystack;
    const unsigned char *h = haystack, *n = needle;
    for (size_t i = 0; i + needle_len <= haystack_len; i++) {
        if (memcmp(h + i, n, needle_len) == 0) return (void *)(h + i);
    }
    return NULL;
}

static char *test_strcasestr(char *start, const char *needle) {
    size_t needle_len = strlen(needle);
    for (char *p = start; *p; p++) {
        size_t i = 0;
        while (i < needle_len && p[i] &&
               tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) {
            i++;
        }
        if (i == needle_len) return p;
    }
    return NULL;
}

#define TEST_BODY \
    "{\"id\":\"evt-1\",\"type\":\"io.lightnvr.camera.motion.v1\",\"n\":\"ln\nbyte\"}"
#define TEST_EVENT_ID "9f1b2c3d-1111-4222-8333-555566667777"
#define TEST_TIMESTAMP 1700000000ULL

static const char *kTestSecret = "test-secret";

/* ---------------- loopback HTTP fixture ---------------- */

enum response_mode {
    RESP_200,
    RESP_404,
    RESP_500,
    RESP_503,
    RESP_301,
    RESP_SLEEP, /* accept, read, sleep 3s, then 200 */
};

typedef struct {
    int listen_fd;
    int port;
    enum response_mode mode;
    pthread_t thread;
    volatile int accepted;   /* 1 once accept() returned */
    char request[16384];
    size_t request_len;
    bool thread_started;
} test_server_t;

static int start_listener(test_server_t *srv, int *port_out) {
    memset(srv, 0, sizeof(*srv));
    srv->listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (srv->listen_fd < 0) return -1;
    int one = 1;
    setsockopt(srv->listen_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0; /* ephemeral */
    if (bind(srv->listen_fd, (struct sockaddr *)&addr, sizeof(addr)) != 0 ||
        listen(srv->listen_fd, 1) != 0) {
        close(srv->listen_fd);
        return -1;
    }
    socklen_t len = sizeof(addr);
    if (getsockname(srv->listen_fd, (struct sockaddr *)&addr, &len) != 0) {
        close(srv->listen_fd);
        return -1;
    }
    srv->port = ntohs(addr.sin_port);
    if (port_out) *port_out = srv->port;
    return 0;
}

/* Wait briefly; true if a connection is pending on the listener. */
static bool listen_pending(test_server_t *srv) {
    struct pollfd pfd = { .fd = srv->listen_fd, .events = POLLIN };
    int rc = poll(&pfd, 1, 0);
    return rc > 0 && (pfd.revents & POLLIN) != 0;
}

static void *server_main(void *arg) {
    test_server_t *srv = arg;
    struct pollfd pfd = { .fd = srv->listen_fd, .events = POLLIN };
    int rc = poll(&pfd, 1, 10000);
    if (rc <= 0) return NULL;
    int client = accept(srv->listen_fd, NULL, NULL);
    if (client < 0) return NULL;
    srv->accepted = 1;

    /* Read the full request: headers, then Content-Length bytes of body. */
    size_t total = 0;
    size_t header_end = 0;   /* offset just past \r\n\r\n */
    size_t content_length = 0;
    bool headers_done = false;
    for (;;) {
        char buf[2048];
        ssize_t n = recv(client, buf, sizeof(buf), 0);
        if (n <= 0) break;
        size_t space = sizeof(srv->request) - total;
        if (space > (size_t)n) space = (size_t)n;
        memcpy(srv->request + total, buf, space);
        total += space;
        if (!headers_done) {
            char *end = test_memmem(srv->request, total, "\r\n\r\n", 4);
            if (end) {
                headers_done = true;
                header_end = (size_t)(end - srv->request) + 4;
                /* Parse Content-Length from the header block. */
                char head[8192];
                size_t head_len = header_end < sizeof(head) ? header_end : sizeof(head) - 1;
                memcpy(head, srv->request, head_len);
                head[head_len] = '\0';
                char *cl = test_strcasestr(head, "Content-Length:");
                if (cl) content_length = (size_t)strtoul(cl + 15, NULL, 10);
            }
        }
        if (headers_done) {
            size_t body = total - header_end;
            if (body >= content_length) break;
        }
        if (total >= sizeof(srv->request) - 1) break;
    }
    srv->request_len = total;
    srv->request[total] = '\0';

    if (srv->mode == RESP_SLEEP) {
        sleep(3);
    }

    const char *response = NULL;
    switch (srv->mode) {
        case RESP_200:
        case RESP_SLEEP:
            response = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok";
            break;
        case RESP_404:
            response = "HTTP/1.1 404 Not Found\r\nContent-Length: 9\r\nConnection: close\r\n\r\nnot found";
            break;
        case RESP_500:
            response = "HTTP/1.1 500 Internal Server Error\r\nContent-Length: 7\r\nConnection: close\r\n\r\nboom!!!";
            break;
        case RESP_503:
            response = "HTTP/1.1 503 Service Unavailable\r\nContent-Length: 7\r\nConnection: close\r\n\r\nboom!!!";
            break;
        case RESP_301:
            response = "HTTP/1.1 301 Moved Permanently\r\nLocation: http://127.0.0.1/should-not-follow\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            break;
    }
    if (response) {
        (void)send(client, response, strlen(response), MSG_NOSIGNAL);
    }
    shutdown(client, SHUT_RDWR);
    close(client);
    return NULL;
}

static void server_start(test_server_t *srv, enum response_mode mode) {
    srv->mode = mode;
    srv->accepted = 0;
    srv->request_len = 0;
    srv->request[0] = '\0';
    srv->thread_started =
        pthread_create(&srv->thread, NULL, server_main, srv) == 0;
}

static void server_stop(test_server_t *srv) {
    if (srv->thread_started) pthread_join(srv->thread, NULL);
    if (srv->listen_fd >= 0) close(srv->listen_fd);
}

static bool server_saw_connection(test_server_t *srv) {
    return srv->accepted != 0;
}

/* Kill any pending connection attempt quickly for refusal tests. */
static bool pending_connection(test_server_t *srv) {
    return listen_pending(srv);
}

/* ---------------- destination fixture ---------------- */

static void make_dest(webhook_destination_t *dest, const char *url,
                      bool allow_private, bool allow_insecure_http,
                      int timeout_ms) {
    memset(dest, 0, sizeof(*dest));
    snprintf(dest->url, sizeof(dest->url), "%s", url);
    snprintf(dest->secret, sizeof(dest->secret), "%s", kTestSecret);
    dest->timeout_ms = timeout_ms;
    dest->allow_private = allow_private;
    dest->allow_insecure_http = allow_insecure_http;
}

static char server_url[128];

static const char *loopback_url(int port, const char *path) {
    snprintf(server_url, sizeof(server_url), "http://127.0.0.1:%d%s", port, path);
    return server_url;
}

/* ---------------- tests ---------------- */

static void test_happy_path_200_and_signature(void) {
    test_server_t srv;
    TEST_ASSERT_EQUAL_INT(0, start_listener(&srv, NULL));
    server_start(&srv, RESP_200);

    webhook_destination_t dest;
    make_dest(&dest, loopback_url(srv.port, "/hook?a=b&c=d"), true, true, 5000);

    const char *body = TEST_BODY;
    char error[WEBHOOK_DESTINATION_ERROR_MAX];
    webhook_result_t rc = webhook_destination_publish(
        &dest, body, strlen(body), TEST_EVENT_ID, TEST_TIMESTAMP,
        error, sizeof(error));
    server_stop(&srv);

    TEST_ASSERT_EQUAL_INT(WEBHOOK_RESULT_OK, rc);
    TEST_ASSERT_TRUE(server_saw_connection(&srv));

    /* Request line and query preserved */
    TEST_ASSERT_NOT_NULL(strstr(srv.request, "POST /hook?a=b&c=d HTTP/1.1"));
    TEST_ASSERT_NOT_NULL(strstr(srv.request, "Content-Type: application/json"));
    TEST_ASSERT_NOT_NULL(strstr(srv.request, "Content-Length: "));
    /* Expect: must not force a 100-continue */
    TEST_ASSERT_NULL(strstr(srv.request, "Expect: 100"));
    TEST_ASSERT_NOT_NULL(strstr(srv.request, "User-Agent: lightnvr/"));
    TEST_ASSERT_NOT_NULL(strstr(srv.request, "X-LightNVR-Event-Id: " TEST_EVENT_ID));
    TEST_ASSERT_NOT_NULL(strstr(srv.request, "X-LightNVR-Timestamp: 1700000000"));

    /* Body must be byte-exact at the tail of the captured request. */
    size_t body_len = strlen(body);
    TEST_ASSERT_TRUE(srv.request_len >= body_len);
    TEST_ASSERT_EQUAL_MEMORY(body, srv.request + srv.request_len - body_len,
                             body_len);

    /* Signature header must equal HMAC-SHA256(secret, "<ts>.<body>"). */
    char *sig = strstr(srv.request, "X-LightNVR-Signature: t=");
    TEST_ASSERT_NOT_NULL(sig);
    char ts_part[32] = {0};
    char v1[65] = {0};
    int matched = sscanf(sig, "X-LightNVR-Signature: t=%31[0-9],v1=%64[0-9a-f]",
                         ts_part, v1);
    TEST_ASSERT_EQUAL_INT(2, matched);
    TEST_ASSERT_EQUAL_STRING("1700000000", ts_part);

    const mbedtls_md_info_t *info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    unsigned char digest[32];
    unsigned char payload[256];
    int prefix_len = snprintf((char *)payload, sizeof(payload), "1700000000.");
    memcpy(payload + prefix_len, body, body_len);
    TEST_ASSERT_EQUAL_INT(0, mbedtls_md_hmac(info,
                                             (const unsigned char *)kTestSecret,
                                             strlen(kTestSecret), payload,
                                             (size_t)prefix_len + body_len,
                                             digest));
    char expected[65];
    for (int i = 0; i < 32; i++) snprintf(expected + i * 2, 3, "%02x", digest[i]);
    expected[64] = '\0';
    TEST_ASSERT_EQUAL_STRING(expected, v1);
}

static void test_known_signature_vector(void) {
    char out[65];
    int rc = webhook_signature_hmac_hex("test-secret", 1700000000ULL,
                                        "hello world", strlen("hello world"), out);
    TEST_ASSERT_EQUAL_INT(0, rc);
    /* Computed offline with Python hmac. */
    TEST_ASSERT_EQUAL_STRING(
        "1b80d4d38b7f005a7fb93ae49f369d30b192162a64db5cd754dfbf97898e18f0",
        out);
}

static void test_known_signature_vector_one_second(void) {
    /* Timestamp of 1 (one second after the epoch) signed against the shared
     * TEST_BODY fixture: payload is "1." "<body>". Precomputed with Python
     * hmac.new(b"test-secret", b"1." + body, sha256). */
    char out[65];
    const char *body = TEST_BODY;
    int rc = webhook_signature_hmac_hex("test-secret", 1ULL, body,
                                        strlen(body), out);
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_EQUAL_STRING(
        "79da2401e582f90d22ea134030bf83f25b66be89196b0902405b014a7cfce122",
        out);
}

static void test_500_is_retryable(void) {
    test_server_t srv;
    TEST_ASSERT_EQUAL_INT(0, start_listener(&srv, NULL));
    server_start(&srv, RESP_500);

    webhook_destination_t dest;
    make_dest(&dest, loopback_url(srv.port, "/hook"), true, true, 5000);
    const char *body = TEST_BODY;
    char error[WEBHOOK_DESTINATION_ERROR_MAX] = {0};
    webhook_result_t rc = webhook_destination_publish(
        &dest, body, strlen(body), TEST_EVENT_ID, TEST_TIMESTAMP,
        error, sizeof(error));
    server_stop(&srv);
    TEST_ASSERT_EQUAL_INT(WEBHOOK_RESULT_RETRYABLE, rc);
    TEST_ASSERT_NOT_NULL(strstr(error, "500"));
}

static void test_503_is_retryable(void) {
    test_server_t srv;
    TEST_ASSERT_EQUAL_INT(0, start_listener(&srv, NULL));
    server_start(&srv, RESP_503);

    webhook_destination_t dest;
    make_dest(&dest, loopback_url(srv.port, "/hook"), true, true, 5000);
    const char *body = TEST_BODY;
    webhook_result_t rc = webhook_destination_publish(
        &dest, body, strlen(body), TEST_EVENT_ID, TEST_TIMESTAMP, NULL, 0);
    server_stop(&srv);
    TEST_ASSERT_EQUAL_INT(WEBHOOK_RESULT_RETRYABLE, rc);
}

static void test_404_is_permanent(void) {
    test_server_t srv;
    TEST_ASSERT_EQUAL_INT(0, start_listener(&srv, NULL));
    server_start(&srv, RESP_404);

    webhook_destination_t dest;
    make_dest(&dest, loopback_url(srv.port, "/hook"), true, true, 5000);
    const char *body = TEST_BODY;
    webhook_result_t rc = webhook_destination_publish(
        &dest, body, strlen(body), TEST_EVENT_ID, TEST_TIMESTAMP, NULL, 0);
    server_stop(&srv);
    TEST_ASSERT_EQUAL_INT(WEBHOOK_RESULT_PERMANENT, rc);
}

static void test_301_is_permanent_and_not_followed(void) {
    test_server_t srv;
    TEST_ASSERT_EQUAL_INT(0, start_listener(&srv, NULL));
    server_start(&srv, RESP_301);

    webhook_destination_t dest;
    make_dest(&dest, loopback_url(srv.port, "/hook"), true, true, 5000);
    const char *body = TEST_BODY;
    char error[WEBHOOK_DESTINATION_ERROR_MAX] = {0};
    webhook_result_t rc = webhook_destination_publish(
        &dest, body, strlen(body), TEST_EVENT_ID, TEST_TIMESTAMP,
        error, sizeof(error));
    server_stop(&srv);
    TEST_ASSERT_EQUAL_INT(WEBHOOK_RESULT_PERMANENT, rc);
    /* Exactly one request reached the server: no redirect was followed. */
    TEST_ASSERT_EQUAL_INT(1, srv.accepted);
    TEST_ASSERT_NOT_NULL(strstr(srv.request, "POST /hook"));
}

static void test_loopback_refused_without_allow_private(void) {
    test_server_t srv;
    TEST_ASSERT_EQUAL_INT(0, start_listener(&srv, NULL));

    webhook_destination_t dest;
    make_dest(&dest, loopback_url(srv.port, "/hook"), false, true, 2000);
    const char *body = TEST_BODY;
    char error[WEBHOOK_DESTINATION_ERROR_MAX] = {0};
    webhook_result_t rc = webhook_destination_publish(
        &dest, body, strlen(body), TEST_EVENT_ID, TEST_TIMESTAMP,
        error, sizeof(error));
    bool connected = pending_connection(&srv);
    close(srv.listen_fd);

    TEST_ASSERT_EQUAL_INT(WEBHOOK_RESULT_PERMANENT, rc);
    TEST_ASSERT_FALSE(connected);
    TEST_ASSERT_NOT_NULL(strstr(error, "forbidden"));
}

static void test_rfc1918_refused_without_allow_private(void) {
    test_server_t srv;
    TEST_ASSERT_EQUAL_INT(0, start_listener(&srv, NULL));

    webhook_destination_t dest;
    make_dest(&dest, "http://192.168.1.10:9/hook", false, true, 2000);
    const char *body = TEST_BODY;
    char error[WEBHOOK_DESTINATION_ERROR_MAX] = {0};
    webhook_result_t rc = webhook_destination_publish(
        &dest, body, strlen(body), TEST_EVENT_ID, TEST_TIMESTAMP,
        error, sizeof(error));
    close(srv.listen_fd);
    TEST_ASSERT_EQUAL_INT(WEBHOOK_RESULT_PERMANENT, rc);
    TEST_ASSERT_NOT_NULL(strstr(error, "forbidden"));
}

static void test_metadata_ip_always_refused(void) {
    /* Cloud metadata endpoint must be refused even with allow_private=1. */
    webhook_destination_t dest;
    webhook_destination_t dest6;
    make_dest(&dest, "http://169.254.169.254/latest/meta-data", true, true, 2000);
    char error[WEBHOOK_DESTINATION_ERROR_MAX] = {0};
    const char *body = TEST_BODY;
    webhook_result_t rc = webhook_destination_publish(
        &dest, body, strlen(body), TEST_EVENT_ID, TEST_TIMESTAMP,
        error, sizeof(error));
    TEST_ASSERT_EQUAL_INT(WEBHOOK_RESULT_PERMANENT, rc);
    TEST_ASSERT_NOT_NULL(strstr(error, "forbidden"));

    /* IPv4-mapped IPv6 form of the metadata address. */
    make_dest(&dest6, "http://[::ffff:169.254.169.254]/latest/meta-data",
              true, true, 2000);
    memset(error, 0, sizeof(error));
    rc = webhook_destination_publish(
        &dest6, body, strlen(body), TEST_EVENT_ID, TEST_TIMESTAMP,
        error, sizeof(error));
    TEST_ASSERT_EQUAL_INT(WEBHOOK_RESULT_PERMANENT, rc);
    TEST_ASSERT_NOT_NULL(strstr(error, "forbidden"));

    /* NAT64 (64:ff9b::a9fe:a9fe) and 6to4 (2002:a9fe:a9fe::) tunnels of the
     * same metadata address must be refused too. */
    webhook_destination_t dest_nat64;
    make_dest(&dest_nat64, "http://[64:ff9b::a9fe:a9fe]/latest/meta-data",
              true, true, 2000);
    memset(error, 0, sizeof(error));
    rc = webhook_destination_publish(
        &dest_nat64, body, strlen(body), TEST_EVENT_ID, TEST_TIMESTAMP,
        error, sizeof(error));
    TEST_ASSERT_EQUAL_INT(WEBHOOK_RESULT_PERMANENT, rc);
    TEST_ASSERT_NOT_NULL(strstr(error, "forbidden"));

    webhook_destination_t dest_6to4;
    make_dest(&dest_6to4, "http://[2002:a9fe:a9fe::]/latest/meta-data",
              true, true, 2000);
    memset(error, 0, sizeof(error));
    rc = webhook_destination_publish(
        &dest_6to4, body, strlen(body), TEST_EVENT_ID, TEST_TIMESTAMP,
        error, sizeof(error));
    TEST_ASSERT_EQUAL_INT(WEBHOOK_RESULT_PERMANENT, rc);
    TEST_ASSERT_NOT_NULL(strstr(error, "forbidden"));
}

static void test_cgnat_range_refused_without_allow_private(void) {
    /* 100.64.0.0/10 carrier-grade NAT space must be refused by default. */
    webhook_destination_t dest;
    make_dest(&dest, "http://100.64.0.1:9/hook", false, true, 1000);
    const char *body = TEST_BODY;
    char error[WEBHOOK_DESTINATION_ERROR_MAX] = {0};
    webhook_result_t rc = webhook_destination_publish(
        &dest, body, strlen(body), TEST_EVENT_ID, TEST_TIMESTAMP,
        error, sizeof(error));
    TEST_ASSERT_EQUAL_INT(WEBHOOK_RESULT_PERMANENT, rc);
    TEST_ASSERT_NOT_NULL(strstr(error, "forbidden"));
}

static void test_zero_network_refused_without_allow_private(void) {
    /* 0.0.0.0/8 "this network" must be refused by default. */
    webhook_destination_t dest;
    make_dest(&dest, "http://0.0.0.0:9/hook", false, true, 1000);
    const char *body = TEST_BODY;
    char error[WEBHOOK_DESTINATION_ERROR_MAX] = {0};
    webhook_result_t rc = webhook_destination_publish(
        &dest, body, strlen(body), TEST_EVENT_ID, TEST_TIMESTAMP,
        error, sizeof(error));
    TEST_ASSERT_EQUAL_INT(WEBHOOK_RESULT_PERMANENT, rc);
    TEST_ASSERT_NOT_NULL(strstr(error, "forbidden"));
}

static void test_rfc5736_192_0_0_refused_without_allow_private(void) {
    /* 192.0.0.0/24 (IETF protocol assignments) must be refused by default. */
    webhook_destination_t dest;
    make_dest(&dest, "http://192.0.0.1:9/hook", false, true, 1000);
    const char *body = TEST_BODY;
    char error[WEBHOOK_DESTINATION_ERROR_MAX] = {0};
    webhook_result_t rc = webhook_destination_publish(
        &dest, body, strlen(body), TEST_EVENT_ID, TEST_TIMESTAMP,
        error, sizeof(error));
    TEST_ASSERT_EQUAL_INT(WEBHOOK_RESULT_PERMANENT, rc);
    TEST_ASSERT_NOT_NULL(strstr(error, "forbidden"));
}

static void test_allow_private_allows_rfc1918_but_not_metadata(void) {
    /* allow_private=1 permits RFC1918 (delivery may proceed; the connect
     * itself fails here, which is retryable, never "forbidden"). */
    webhook_destination_t dest;
    make_dest(&dest, "http://192.168.255.254:9/hook", true, true, 500);
    const char *body = TEST_BODY;
    char error[WEBHOOK_DESTINATION_ERROR_MAX] = {0};
    /* The delivery itself will fail (no such host here), but it must fail
     * for network reasons, never as an SSRF policy refusal. Port 9 (discard)
     * is used so a live RFC1918 service is not actually disturbed. */
    webhook_result_t rc = webhook_destination_publish(
        &dest, body, strlen(body), TEST_EVENT_ID, TEST_TIMESTAMP,
        error, sizeof(error));
    TEST_ASSERT_NULL(strstr(error, "forbidden"));

    /* The metadata endpoint stays refused even with allow_private=1. */
    webhook_destination_t meta;
    make_dest(&meta, "http://169.254.169.254/latest/meta-data",
              true, true, 1000);
    memset(error, 0, sizeof(error));
    rc = webhook_destination_publish(
        &meta, body, strlen(body), TEST_EVENT_ID, TEST_TIMESTAMP,
        error, sizeof(error));
    TEST_ASSERT_EQUAL_INT(WEBHOOK_RESULT_PERMANENT, rc);
    TEST_ASSERT_NOT_NULL(strstr(error, "forbidden"));
}

static void test_connection_refused_is_retryable(void) {
    /* Nothing listens on the port: curl reports COULDNT_CONNECT, which must
     * map to RETRYABLE so the outbox retries instead of dead-lettering. */
    test_server_t srv;
    TEST_ASSERT_EQUAL_INT(0, start_listener(&srv, NULL));
    int port = srv.port;
    close(srv.listen_fd);

    char url[128];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/hook", port);
    webhook_destination_t dest;
    make_dest(&dest, url, true, true, 2000);
    const char *body = TEST_BODY;
    webhook_result_t rc = webhook_destination_publish(
        &dest, body, strlen(body), TEST_EVENT_ID, TEST_TIMESTAMP,
        NULL, 0);
    TEST_ASSERT_EQUAL_INT(WEBHOOK_RESULT_RETRYABLE, rc);
}

static void test_http_scheme_refused_without_allow_insecure_http(void) {
    test_server_t srv;
    TEST_ASSERT_EQUAL_INT(0, start_listener(&srv, NULL));

    webhook_destination_t dest;
    make_dest(&dest, loopback_url(srv.port, "/hook"), true, false, 2000);
    const char *body = TEST_BODY;
    char error[WEBHOOK_DESTINATION_ERROR_MAX] = {0};
    webhook_result_t rc = webhook_destination_publish(
        &dest, body, strlen(body), TEST_EVENT_ID, TEST_TIMESTAMP,
        error, sizeof(error));
    bool connected = pending_connection(&srv);
    close(srv.listen_fd);

    TEST_ASSERT_EQUAL_INT(WEBHOOK_RESULT_PERMANENT, rc);
    TEST_ASSERT_FALSE(connected);
}

static void test_userinfo_refused(void) {
    test_server_t srv;
    TEST_ASSERT_EQUAL_INT(0, start_listener(&srv, NULL));

    char url[128];
    snprintf(url, sizeof(url), "http://user:pass@127.0.0.1:%d/hook", srv.port);
    webhook_destination_t dest;
    make_dest(&dest, url, true, true, 2000);
    const char *body = TEST_BODY;
    char error[WEBHOOK_DESTINATION_ERROR_MAX] = {0};
    webhook_result_t rc = webhook_destination_publish(
        &dest, body, strlen(body), TEST_EVENT_ID, TEST_TIMESTAMP,
        error, sizeof(error));
    bool connected = pending_connection(&srv);
    close(srv.listen_fd);

    TEST_ASSERT_EQUAL_INT(WEBHOOK_RESULT_PERMANENT, rc);
    TEST_ASSERT_FALSE(connected);
}

static void test_timeout_is_retryable(void) {
    test_server_t srv;
    TEST_ASSERT_EQUAL_INT(0, start_listener(&srv, NULL));
    server_start(&srv, RESP_SLEEP);

    webhook_destination_t dest;
    make_dest(&dest, loopback_url(srv.port, "/hook"), true, true, 1000);
    const char *body = TEST_BODY;
    webhook_result_t rc = webhook_destination_publish(
        &dest, body, strlen(body), TEST_EVENT_ID, TEST_TIMESTAMP, NULL, 0);
    server_stop(&srv);
    TEST_ASSERT_EQUAL_INT(WEBHOOK_RESULT_RETRYABLE, rc);
}

static void test_ipv6_loopback_refused(void) {
    struct addrinfo hints = {0}, *res = NULL;
    hints.ai_family = AF_INET6;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo("::1", NULL, &hints, &res) != 0) {
        /* No IPv6 loopback in this environment; skip rather than fail. */
        TEST_IGNORE_MESSAGE("IPv6 loopback not available");
        return;
    }
    freeaddrinfo(res);

    webhook_destination_t dest;
    make_dest(&dest, "http://[::1]:9/hook", false, true, 1000);
    const char *body = TEST_BODY;
    char error[WEBHOOK_DESTINATION_ERROR_MAX] = {0};
    webhook_result_t rc = webhook_destination_publish(
        &dest, body, strlen(body), TEST_EVENT_ID, TEST_TIMESTAMP,
        error, sizeof(error));
    TEST_ASSERT_EQUAL_INT(WEBHOOK_RESULT_PERMANENT, rc);
    TEST_ASSERT_NOT_NULL(strstr(error, "forbidden"));
}

static void test_binary_body_is_byte_exact(void) {
    test_server_t srv;
    TEST_ASSERT_EQUAL_INT(0, start_listener(&srv, NULL));
    server_start(&srv, RESP_200);

    unsigned char body[] = {'{', '"', 'a', '"', ':', '"', '\0', '\x01', '\x7f',
                            '"', '}'}; /* embedded NUL */
    webhook_destination_t dest;
    make_dest(&dest, loopback_url(srv.port, "/hook"), true, true, 3000);
    webhook_result_t rc = webhook_destination_publish(
        &dest, (const char *)body, sizeof(body), TEST_EVENT_ID,
        TEST_TIMESTAMP, NULL, 0);
    server_stop(&srv);

    TEST_ASSERT_EQUAL_INT(WEBHOOK_RESULT_OK, rc);
    TEST_ASSERT_TRUE(srv.request_len >= sizeof(body));
    TEST_ASSERT_EQUAL_MEMORY(body, srv.request + srv.request_len - sizeof(body),
                             sizeof(body));
}

static void test_invalid_event_id_refused(void) {
    webhook_destination_t dest;
    make_dest(&dest, "http://127.0.0.1:1/hook", true, true, 1000);
    const char *body = TEST_BODY;
    webhook_result_t rc = webhook_destination_publish(
        &dest, body, strlen(body), "bad\r\nid", TEST_TIMESTAMP, NULL, 0);
    TEST_ASSERT_EQUAL_INT(WEBHOOK_RESULT_PERMANENT, rc);
}

static void test_invalid_timeout_refused(void) {
    webhook_destination_t dest;
    make_dest(&dest, "http://127.0.0.1:1/hook", true, true, 0);
    const char *body = TEST_BODY;
    webhook_result_t rc = webhook_destination_publish(
        &dest, body, strlen(body), TEST_EVENT_ID, TEST_TIMESTAMP, NULL, 0);
    TEST_ASSERT_EQUAL_INT(WEBHOOK_RESULT_PERMANENT, rc);
}

static void test_signature_helper_rejects_null(void) {
    char out[65];
    TEST_ASSERT_EQUAL_INT(-1, webhook_signature_hmac_hex(NULL, 1, "b", 1, out));
    TEST_ASSERT_EQUAL_INT(-1, webhook_signature_hmac_hex("s", 1, NULL, 1, out));
    TEST_ASSERT_EQUAL_INT(-1, webhook_signature_hmac_hex("s", 1, "b", 1, NULL));
}

static void test_result_strings(void) {
    TEST_ASSERT_EQUAL_STRING("ok", webhook_result_string(WEBHOOK_RESULT_OK));
    TEST_ASSERT_EQUAL_STRING("retryable",
                             webhook_result_string(WEBHOOK_RESULT_RETRYABLE));
    TEST_ASSERT_EQUAL_STRING("permanent",
                             webhook_result_string(WEBHOOK_RESULT_PERMANENT));
}

void setUp(void) {}
void tearDown(void) {}

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    UNITY_BEGIN();
    RUN_TEST(test_happy_path_200_and_signature);
    RUN_TEST(test_known_signature_vector);
    RUN_TEST(test_known_signature_vector_one_second);
    RUN_TEST(test_connection_refused_is_retryable);
    RUN_TEST(test_500_is_retryable);
    RUN_TEST(test_503_is_retryable);
    RUN_TEST(test_404_is_permanent);
    RUN_TEST(test_301_is_permanent_and_not_followed);
    RUN_TEST(test_loopback_refused_without_allow_private);
    RUN_TEST(test_rfc1918_refused_without_allow_private);
    RUN_TEST(test_metadata_ip_always_refused);
    RUN_TEST(test_cgnat_range_refused_without_allow_private);
    RUN_TEST(test_zero_network_refused_without_allow_private);
    RUN_TEST(test_rfc5736_192_0_0_refused_without_allow_private);
    RUN_TEST(test_allow_private_allows_rfc1918_but_not_metadata);
    RUN_TEST(test_http_scheme_refused_without_allow_insecure_http);
    RUN_TEST(test_userinfo_refused);
    RUN_TEST(test_timeout_is_retryable);
    RUN_TEST(test_ipv6_loopback_refused);
    RUN_TEST(test_binary_body_is_byte_exact);
    RUN_TEST(test_invalid_event_id_refused);
    RUN_TEST(test_invalid_timeout_refused);
    RUN_TEST(test_signature_helper_rejects_null);
    RUN_TEST(test_result_strings);
    return UNITY_END();
}
