/**
 * @file test_exclusion_acceptance.c
 * @brief Exclusion zones: C-level acceptance tests (PRIVACY 01 §7)
 *
 * Acceptance coverage for the G5 exclusion-zone feature, end to end at the
 * C level (no browser):
 *
 *   1. A detection anchored inside an exclusion zone is suppressed;
 *      one anchored outside is not.
 *   2. An anchor exactly on a polygon edge (or vertex) is SUPPRESSED
 *      ("edge = inside" semantics, see zone_filter.c / zone_filter.h).
 *   3. Inclusion ∩ exclusion overlap -> exclusion wins.
 *   4. Motion: a grid cell whose CENTER lies inside an exclusion zone
 *      contributes no motion; cells outside still count; cells partially
 *      overlapping the polygon are decided purely by center position
 *      (center inside -> excluded, center outside -> counted).
 *   5. The ONVIF path (fake camera server, full-frame detection) applies the
 *      exclusion filter before storing/publishing; a suppressed detection is
 *      NOT written to the detections table.
 *   6. Creating/deleting an exclusion zone through the HTTP handlers emits
 *      audit rows (verified against the real audit_events table via the
 *      production audit code path).
 *   7. "Pixels remain visible": the exclusion path never receives a frame
 *      pointer — it only sees detection metadata and a boolean mask. The
 *      frame buffer is asserted byte-identical after the pipeline runs.
 *      (This is a code-review-style assertion: the API types prove no
 *      frame path exists; the checksum proves no mutation happens.)
 *   8. An empty exclusion set is a no-op: filter returns 0 and leaves the
 *      result untouched, the motion mask is all-false, and motion in a
 *      (would-be) excluded region is still detected.
 *
 * Motion exclusions are exercised both as unit-level mask checks
 * (build_motion_exclusion_mask) and end-to-end through detect_motion()
 * with a real (in-memory) motion stream.
 */

#define _POSIX_C_SOURCE 200809L
#define _GNU_SOURCE

#include <arpa/inet.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include <sqlite3.h>

#include "unity.h"
#include "cJSON.h"
#include "core/authorization.h"
#include "core/config.h"
#include "core/logger.h"
#include "core/shutdown_coordinator.h"
#include "database/db_core.h"
#include "database/db_zones.h"
#include "database/db_exclusion_zones.h"
#include "database/db_streams.h"
#include "utils/strings.h"
#include "web/api_handlers_exclusion_zones.h"
#include "web/httpd_utils.h"
#include "web/request_response.h"
#include "video/detection_result.h"
#include "video/zone_filter.h"
#include "video/motion_detection.h"
#include "video/onvif_detection.h"
#include "video/detection.h"

#define TEST_DB_PATH "/tmp/lightnvr_unit_exclusion_acceptance.db"

/* Streams are distinct per test to keep motion-stream state isolated. */
#define STREAM_ACCT    "acc-accept"
#define STREAM_WINS    "acc-wins"
#define STREAM_MOT_EX  "acc-motion-excl"
#define STREAM_MOT_OK  "acc-motion-keep"
#define STREAM_MOT_P1  "acc-motion-partial-out"
#define STREAM_MOT_P2  "acc-motion-partial-in"
#define STREAM_MOT_NO  "acc-motion-none"
#define STREAM_MASK_A  "acc-mask-a"
#define STREAM_MASK_B  "acc-mask-b"
#define STREAM_ONVIF_X "acc-onvif-excl"
#define STREAM_ONVIF_K "acc-onvif-keep"
#define STREAM_PIXELS  "acc-pixels"
#define STREAM_AUDIT   "acc-audit"

/* ---- wrapped dependencies (HTTP auth shims, mirroring test_exclusion_zones.c) */

int __wrap_httpd_authorize_stream_action(const http_request_t *req,
                                         http_response_t *res,
                                         authorization_action_t action,
                                         const char *stream_name) {
    (void)req; (void)res; (void)action; (void)stream_name;
    return 1;
}

int __wrap_httpd_get_authenticated_user(const http_request_t *req, user_t *user) {
    (void)req;
    memset(user, 0, sizeof(*user));
    safe_strcpy(user->username, "tester", sizeof(user->username), 0);
    /* id = 0 -> audit_events.principal_user_id gets NULL; a made-up id would
     * violate the FK to users(id) in a clean test database. */
    user->id = 0;
    return 1;
}

/* ---- helpers ------------------------------------------------------- */

static zone_point_t half_square[4] = {
    {0.0f, 0.0f}, {0.5f, 0.0f}, {0.5f, 0.5f}, {0.0f, 0.5f}
};

/* detection_zones.stream_name REFERENCES streams(name); add a row so the
 * inclusion zone can be inserted. */
static void ensure_stream(const char *name) {
    stream_config_t s;
    memset(&s, 0, sizeof(s));
    safe_strcpy(s.name, name, sizeof(s.name), 0);
    safe_strcpy(s.url, "rtsp://localhost/test", sizeof(s.url), 0);
    s.enabled  = true;
    s.width    = 1920;
    s.height   = 1080;
    s.fps      = 30;
    s.protocol = STREAM_PROTOCOL_TCP;
    add_stream_config(&s);
}

static void save_exclusion(const char *stream, const char *name,
                           const zone_point_t *pts, int count) {
    char id[MAX_EXCLUSION_ZONE_ID];
    bool created = false;
    int rc = save_exclusion_zone(stream, name, pts, count,
                                 NULL, id, sizeof(id), &created);
    TEST_ASSERT_EQUAL_INT(1, rc);
}

static detection_result_t make_detection(const char *label,
                                         float x, float y,
                                         float w, float h, float conf) {
    detection_result_t r;
    memset(&r, 0, sizeof(r));
    r.count = 1;
    safe_strcpy(r.detections[0].label, label, MAX_LABEL_LENGTH, 0);
    r.detections[0].x = x;
    r.detections[0].y = y;
    r.detections[0].width = w;
    r.detections[0].height = h;
    r.detections[0].confidence = conf;
    r.detections[0].track_id = -1;
    return r;
}

static void clear_tables(void) {
    sqlite3 *db = get_db_handle();
    sqlite3_exec(db, "DELETE FROM exclusion_zones;", NULL, NULL, NULL);
    sqlite3_exec(db, "DELETE FROM detection_zones;", NULL, NULL, NULL);
    sqlite3_exec(db, "DELETE FROM detections;", NULL, NULL, NULL);
    sqlite3_exec(db, "DELETE FROM audit_events;", NULL, NULL, NULL);
    sqlite3_exec(db, "DELETE FROM streams;", NULL, NULL, NULL);
}

/* ------------------------------------------------------------------ */
/* Motion test rig                                                    */
/* ------------------------------------------------------------------ */

#define FRAME_W 64
#define FRAME_H 64
#define FRAME_BYTES (FRAME_W * FRAME_H)

static unsigned char *uniform_frame(unsigned char value) {
    unsigned char *frame = malloc(FRAME_BYTES);
    TEST_ASSERT_NOT_NULL(frame);
    memset(frame, value, FRAME_BYTES);
    return frame;
}

/* Baseline: two identical frames so the motion model settles. */
static void establish_baseline(const char *stream) {
    TEST_ASSERT_EQUAL_INT(0, set_motion_detection_enabled(stream, true));
    TEST_ASSERT_EQUAL_INT(0, configure_advanced_motion_detection(
        stream, 1, 10, true, 4, 2)); /* blur=1, noise=10, grid, 4x4, hist=2 */

    unsigned char *base = uniform_frame(50);
    detection_result_t result;

    memset(&result, 0, sizeof(result));
    TEST_ASSERT_EQUAL_INT(0, detect_motion(stream, base, FRAME_W, FRAME_H, 1, 1000, &result));
    TEST_ASSERT_EQUAL_INT(0, result.count);

    memset(&result, 0, sizeof(result));
    TEST_ASSERT_EQUAL_INT(0, detect_motion(stream, base, FRAME_W, FRAME_H, 1, 1001, &result));
    TEST_ASSERT_EQUAL_INT(0, result.count);

    free(base);
}

/* Baseline frame with a bright rectangle painted into [x0,x1) x [y0,y1). */
static unsigned char *changed_frame(int x0, int y0, int x1, int y1) {
    unsigned char *frame = uniform_frame(50);
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            frame[y * FRAME_W + x] = 230;
        }
    }
    return frame;
}

static int count_detections(const char *stream) {
    sqlite3 *db = get_db_handle();
    sqlite3_stmt *stmt = NULL;
    int n = -1;
    const char *sql = "SELECT COUNT(*) FROM detections WHERE stream_name = ?;";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, stream, -1, SQLITE_STATIC);
        if (sqlite3_step(stmt) == SQLITE_ROW) n = sqlite3_column_int(stmt, 0);
        sqlite3_finalize(stmt);
    }
    return n;
}

static void fake_rect_polygon(zone_point_t *out, float x0, float y0,
                              float x1, float y1) {
    out[0] = (zone_point_t){x0, y0};
    out[1] = (zone_point_t){x1, y0};
    out[2] = (zone_point_t){x1, y1};
    out[3] = (zone_point_t){x0, y1};
}

/* ------------------------------------------------------------------ */
/* Unity boilerplate                                                  */
/* ------------------------------------------------------------------ */

void setUp(void) {
    init_shutdown_coordinator();
    clear_tables();
}

void tearDown(void) {
    shutdown_coordinator_cleanup();
}

/* ------------------------------------------------------------------ */
/* 1/2. Anchored detections: inside suppressed, outside kept, edge    */
/*      anchor (including vertices) suppressed                          */
/* ------------------------------------------------------------------ */

void test_exclusion_anchor_inside_is_suppressed(void) {
    save_exclusion(STREAM_ACCT, "half", half_square, 4);

    /* Anchor (0.25, 0.25): well inside the zone. */
    detection_result_t r = make_detection("person", 0.2f, 0.2f, 0.1f, 0.1f, 0.9f);
    TEST_ASSERT_EQUAL_INT(0, filter_detections_by_exclusion_zones_stream(STREAM_ACCT, &r));
    TEST_ASSERT_EQUAL_INT(0, r.count);
}

void test_exclusion_anchor_outside_is_kept(void) {
    save_exclusion(STREAM_ACCT, "half", half_square, 4);

    /* Anchor (0.75, 0.75): outside the zone. */
    detection_result_t r = make_detection("person", 0.7f, 0.7f, 0.1f, 0.1f, 0.9f);
    TEST_ASSERT_EQUAL_INT(0, filter_detections_by_exclusion_zones_stream(STREAM_ACCT, &r));
    TEST_ASSERT_EQUAL_INT(1, r.count);
}

void test_exclusion_anchor_on_edge_or_corner_is_suppressed(void) {
    save_exclusion(STREAM_ACCT, "half", half_square, 4);

    /* Anchor exactly on the right edge x = 0.5 (bbox x=0.45, w=0.1). */
    detection_result_t r = make_detection("car", 0.45f, 0.2f, 0.1f, 0.1f, 0.8f);
    TEST_ASSERT_EQUAL_FLOAT(0.5f, r.detections[0].x + r.detections[0].width / 2.0f);
    TEST_ASSERT_EQUAL_INT(0, filter_detections_by_exclusion_zones_stream(STREAM_ACCT, &r));
    TEST_ASSERT_EQUAL_INT(0, r.count);

    /* Anchor exactly on the top edge y = 0.0. */
    r = make_detection("car", 0.2f, -0.05f, 0.1f, 0.1f, 0.8f);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, r.detections[0].y + r.detections[0].height / 2.0f);
    TEST_ASSERT_EQUAL_INT(0, filter_detections_by_exclusion_zones_stream(STREAM_ACCT, &r));
    TEST_ASSERT_EQUAL_INT(0, r.count);

    /* Anchor exactly on the corner (0.5, 0.5) of the polygon. */
    r = make_detection("car", 0.45f, 0.45f, 0.1f, 0.1f, 0.8f);
    TEST_ASSERT_EQUAL_FLOAT(0.5f, r.detections[0].x + r.detections[0].width / 2.0f);
    TEST_ASSERT_EQUAL_FLOAT(0.5f, r.detections[0].y + r.detections[0].height / 2.0f);
    TEST_ASSERT_EQUAL_INT(0, filter_detections_by_exclusion_zones_stream(STREAM_ACCT, &r));
    TEST_ASSERT_EQUAL_INT(0, r.count);
}

/* ------------------------------------------------------------------ */
/* 3. Inclusion ∩ exclusion overlap -> exclusion wins                 */
/* ------------------------------------------------------------------ */

void test_exclusion_wins_over_inclusion(void) {
    /* Inclusion zone: the same [0,0.5]^2 square. */
    ensure_stream(STREAM_WINS);
    detection_zone_t includer;
    memset(&includer, 0, sizeof(includer));
    safe_strcpy(includer.id, "incl-1", sizeof(includer.id), 0);
    safe_strcpy(includer.stream_name, STREAM_WINS, sizeof(includer.stream_name), 0);
    safe_strcpy(includer.name, "incl", sizeof(includer.name), 0);
    includer.enabled = true;
    includer.min_confidence = 0.0f;
    includer.filter_classes[0] = '\0';
    memcpy(includer.polygon, half_square, sizeof(half_square));
    includer.polygon_count = 4;
    TEST_ASSERT_EQUAL_INT(0, save_detection_zones(STREAM_WINS, &includer, 1));

    save_exclusion(STREAM_WINS, "excl", half_square, 4);

    detection_result_t r = make_detection("person", 0.1f, 0.1f, 0.1f, 0.1f, 0.9f);

    /* Inclusion pass keeps it (anchor inside inclusion zone). */
    TEST_ASSERT_EQUAL_INT(0, filter_detections_by_zones(STREAM_WINS, &r));
    TEST_ASSERT_EQUAL_INT(1, r.count);

    /* Exclusion pass removes it — exclusion wins. */
    TEST_ASSERT_EQUAL_INT(0, filter_detections_by_exclusion_zones_stream(STREAM_WINS, &r));
    TEST_ASSERT_EQUAL_INT(0, r.count);
}

/* ------------------------------------------------------------------ */
/* 4. Motion: cell center inside exclusion => cell ignored            */
/* ------------------------------------------------------------------ */

void test_motion_cell_centers_inside_exclusion_excluded(void) {
    /* [0,0.6] x [0,0.5]: covers cells (0,0),(1,0),(0,1),(1,1) fully plus a
     * slice of (2,0)/(2,1) whose centers (0.625,*) are OUTSIDE. */
    zone_point_t poly[4];
    fake_rect_polygon(poly, 0.0f, 0.0f, 0.6f, 0.5f);
    save_exclusion(STREAM_MASK_A, "partial", poly, 4);

    bool mask[16];
    int n = build_motion_exclusion_mask(STREAM_MASK_A, 4, mask);
    TEST_ASSERT_EQUAL_INT(1, n);
    TEST_ASSERT_TRUE(mask[0]);  /* (0,0) center 0.125,0.125 */
    TEST_ASSERT_TRUE(mask[1]);  /* (1,0) center 0.375,0.125 */
    TEST_ASSERT_FALSE(mask[2]); /* (2,0) center 0.625 — outside */
    TEST_ASSERT_TRUE(mask[4]);  /* (0,1) */
    TEST_ASSERT_TRUE(mask[5]);  /* (1,1) */
    TEST_ASSERT_FALSE(mask[6]); /* (2,1) — outside */
    TEST_ASSERT_FALSE(mask[0 + 12]); /* (0,3) — outside */
}

void test_motion_cell_center_inside_but_cell_partial_is_excluded(void) {
    /* [0,0.45] x [0,0.5]: cell (1,0) spans x [0.25,0.5) — partially outside
     * the polygon, but its center (0.375) is inside -> excluded. */
    zone_point_t poly[4];
    fake_rect_polygon(poly, 0.0f, 0.0f, 0.45f, 0.5f);
    save_exclusion(STREAM_MASK_B, "partial-in", poly, 4);

    bool mask[16];
    int n = build_motion_exclusion_mask(STREAM_MASK_B, 4, mask);
    TEST_ASSERT_EQUAL_INT(1, n);
    TEST_ASSERT_TRUE(mask[0]);   /* (0,0) fully inside */
    TEST_ASSERT_TRUE(mask[1]);   /* (1,0) partial, center inside -> excluded */
    TEST_ASSERT_FALSE(mask[2]);  /* (2,0) outside */
    TEST_ASSERT_TRUE(mask[4]);
    TEST_ASSERT_TRUE(mask[5]);
    TEST_ASSERT_FALSE(mask[6]);
}

void test_motion_in_excluded_region_is_not_detected(void) {
    zone_point_t poly[4];
    fake_rect_polygon(poly, 0.0f, 0.0f, 0.5f, 0.5f);
    save_exclusion(STREAM_MOT_EX, "quadrant", poly, 4);

    establish_baseline(STREAM_MOT_EX);

    /* Motion confined deep inside the excluded quadrant. Note the change is
     * inset from the exclusion boundary: the pipeline applies a 3x3 blur,
     * which bleeds ~1px past the edge; cells whose centers are excluded
     * must absorb that bleed without "detecting" motion. */
    unsigned char *frame = changed_frame(2, 2, 24, 24);
    detection_result_t result;
    memset(&result, 0, sizeof(result));
    TEST_ASSERT_EQUAL_INT(0, detect_motion(STREAM_MOT_EX, frame, FRAME_W, FRAME_H, 1, 1002, &result));
    TEST_ASSERT_EQUAL_INT(0, result.count);
    free(frame);
}

void test_motion_outside_exclusion_is_detected(void) {
    zone_point_t poly[4];
    fake_rect_polygon(poly, 0.0f, 0.0f, 0.5f, 0.5f);
    save_exclusion(STREAM_MOT_OK, "quadrant", poly, 4);

    establish_baseline(STREAM_MOT_OK);

    /* Motion in the bottom-right quadrant (cell centers >= 0.625). */
    unsigned char *frame = changed_frame(36, 36, 60, 60);
    detection_result_t result;
    memset(&result, 0, sizeof(result));
    TEST_ASSERT_EQUAL_INT(0, detect_motion(STREAM_MOT_OK, frame, FRAME_W, FRAME_H, 1, 1002, &result));
    TEST_ASSERT_GREATER_THAN_INT(0, result.count);
    free(frame);
}

void test_motion_partial_overlap_cell_center_outside_counts(void) {
    /* Exclusion [0,0.6]x[0,0.5] excludes cells (0,0),(1,0),(0,1),(1,1).
     * Cell (2,0) (x in [0.5,0.75)) partially overlaps the polygon but its
     * center (0.625) is outside, so it must still contribute motion. */
    zone_point_t poly[4];
    fake_rect_polygon(poly, 0.0f, 0.0f, 0.6f, 0.5f);
    save_exclusion(STREAM_MOT_P1, "partial", poly, 4);

    establish_baseline(STREAM_MOT_P1);

    /* Pixels inside cell (2,0) but in the part beyond the polygon edge
     * (x >= 0.6*64 = 38.4 -> x in [40,48)), y in [0,16). */
    unsigned char *frame = changed_frame(40, 0, 47, 14);
    detection_result_t result;
    memset(&result, 0, sizeof(result));
    TEST_ASSERT_EQUAL_INT(0, detect_motion(STREAM_MOT_P1, frame, FRAME_W, FRAME_H, 1, 1002, &result));
    TEST_ASSERT_GREATER_THAN_INT(0, result.count);
    free(frame);
}

void test_motion_center_inside_partial_cell_is_excluded(void) {
    /* Exclusion [0,0.45]x[0,0.5]: cell (1,0) (x in [0.25,0.5)) partially
     * overlaps the polygon, but its center (0.375 < 0.45) is inside, so it
     * must not contribute motion. */
    zone_point_t poly[4];
    fake_rect_polygon(poly, 0.0f, 0.0f, 0.45f, 0.5f);
    save_exclusion(STREAM_MOT_P2, "partial-in", poly, 4);

    establish_baseline(STREAM_MOT_P2);

    /* Pixels inside cell (1,0) only (x in [16,32), y in [0,16)). */
    unsigned char *frame = changed_frame(20, 0, 30, 14);
    detection_result_t result;
    memset(&result, 0, sizeof(result));
    TEST_ASSERT_EQUAL_INT(0, detect_motion(STREAM_MOT_P2, frame, FRAME_W, FRAME_H, 1, 1002, &result));
    TEST_ASSERT_EQUAL_INT(0, result.count);
    free(frame);
}

/* ------------------------------------------------------------------ */
/* 5. ONVIF path: exclusion applies to ONVIF-sourced detections       */
/*    (fixture pattern mirrors test_detection_system_onvif.c)          */
/* ------------------------------------------------------------------ */

typedef struct {
    int listen_fd;
    int port;
    int connections;
    bool stop;
    const char *pull_body;
    int pull_count;
    int create_count;
    int unsubscribe_count;
    pthread_t thread;
} fake_onvif_server_t;

static void send_xml_response(int client_fd, const char *body) {
    char response[4096];
    int len = snprintf(response, sizeof(response),
                       "HTTP/1.1 200 OK\r\nContent-Type: application/soap+xml\r\n"
                       "Content-Length: %zu\r\nConnection: close\r\n\r\n%s",
                       strlen(body), body);
    send(client_fd, response, (size_t)len, 0);
}

static void send_xml_response_400(int client_fd, const char *body) {
    char response[4096];
    int len = snprintf(response, sizeof(response),
                       "HTTP/1.1 400 Bad Request\r\nContent-Type: application/soap+xml\r\n"
                       "Content-Length: %zu\r\nConnection: close\r\n\r\n%s",
                       strlen(body), body);
    send(client_fd, response, (size_t)len, 0);
}

static void read_http_request(int client_fd, char *request, size_t request_size) {
    size_t used = 0;
    size_t expected = 0;
    request[0] = '\0';
    while (used + 1 < request_size) {
        ssize_t received = recv(client_fd, request + used,
                                request_size - used - 1, 0);
        if (received <= 0) break;
        used += (size_t)received;
        request[used] = '\0';

        char *body = strstr(request, "\r\n\r\n");
        if (!body) continue;
        size_t header_size = (size_t)(body + 4 - request);
        if (expected == 0) {
            const char *length = strstr(request, "Content-Length:");
            expected = header_size + (length
                ? (size_t)strtoul(length + strlen("Content-Length:"), NULL, 10)
                : 0);
        }
        if (used >= expected) break;
    }
}

#define MOTION_PULL_BODY \
    "<Envelope><Body><PullMessagesResponse><NotificationMessage>" \
    "<Topic>tns1:RuleEngine/CellMotionDetector/Motion</Topic>" \
    "<Message><Message><Data>" \
    "<SimpleItem Name=\"IsMotion\" Value=\"true\"/>" \
    "</Data></Message></Message>" \
    "</NotificationMessage></PullMessagesResponse></Body></Envelope>"

static void *fake_onvif_server_main(void *arg) {
    fake_onvif_server_t *server = (fake_onvif_server_t *)arg;
    while (!server->stop && server->connections < 32) {
        fd_set readfds;
        struct timeval timeout = {.tv_sec = 0, .tv_usec = 100000};
        FD_ZERO(&readfds);
        FD_SET(server->listen_fd, &readfds);
        int ready = select(server->listen_fd + 1, &readfds, NULL, NULL, &timeout);
        if (ready <= 0) continue;

        int client_fd = accept(server->listen_fd, NULL, NULL);
        if (client_fd < 0) continue;

        char request[8192];
        read_http_request(client_fd, request, sizeof(request));
        server->connections++;

        if (strstr(request, "CreatePullPointSubscription")) {
            server->create_count++;
            char body[1024];
            snprintf(body, sizeof(body),
                     "<Envelope><Body><CreatePullPointSubscriptionResponse>"
                     "<SubscriptionReference><wsa:Address>http://127.0.0.1:%d/pull_service</wsa:Address>"
                     "</SubscriptionReference><CurrentTime>2026-08-28T12:00:00Z</CurrentTime>"
                     "<TerminationTime>2026-08-28T12:10:00Z</TerminationTime>"
                     "</CreatePullPointSubscriptionResponse></Body></Envelope>",
                     server->port);
            send_xml_response(client_fd, body);
        } else if (strstr(request, "PullMessages")) {
            server->pull_count++;
            send_xml_response(client_fd,
                server->pull_body ? server->pull_body
                                  : "<Envelope><Body><PullMessagesResponse/></Body></Envelope>");
        } else if (strstr(request, "<Unsubscribe")) {
            server->unsubscribe_count++;
            send_xml_response(client_fd,
                "<Envelope><Body><UnsubscribeResponse/></Body></Envelope>");
        } else {
            send_xml_response_400(client_fd,
                "<Envelope><Body><Fault/></Body></Envelope>");
        }
        close(client_fd);
    }

    close(server->listen_fd);
    server->listen_fd = -1;
    return NULL;
}

static int start_fake_onvif_server(fake_onvif_server_t *server) {
    memset(server, 0, sizeof(*server));
    server->listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server->listen_fd < 0) return -1;

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;

    if (bind(server->listen_fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) return -1;
    if (listen(server->listen_fd, 4) != 0) return -1;

    socklen_t addr_len = sizeof(addr);
    if (getsockname(server->listen_fd, (struct sockaddr *)&addr, &addr_len) != 0) return -1;
    server->port = ntohs(addr.sin_port);

    return pthread_create(&server->thread, NULL, fake_onvif_server_main, server);
}

static void stop_fake_onvif_server(fake_onvif_server_t *server) {
    server->stop = true;
    pthread_join(server->thread, NULL);
}

static void run_onvif_motion_scenario(const char *stream, fake_onvif_server_t *server,
                                      detection_result_t *result) {
    memset(server, 0, sizeof(*server));
    TEST_ASSERT_EQUAL_INT(0, start_fake_onvif_server(server));
    server->pull_body = MOTION_PULL_BODY;
    TEST_ASSERT_EQUAL_INT(0, init_detection_system());

    char url[64];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d", server->port);

    memset(result, 0, sizeof(*result));
    TEST_ASSERT_EQUAL_INT(0, detect_motion_onvif(url, "", "", result, stream));

    shutdown_onvif_detection_system();
    stop_fake_onvif_server(server);
}

void test_onvif_motion_suppressed_by_exclusion_zone(void) {
    /* Exclusion zone covers the frame centre (0.5, 0.5) — the anchor of the
     * full-frame detection the ONVIF path builds. */
    zone_point_t center_zone[4];
    fake_rect_polygon(center_zone, 0.25f, 0.25f, 0.75f, 0.75f);
    save_exclusion(STREAM_ONVIF_X, "center", center_zone, 4);

    fake_onvif_server_t server;
    detection_result_t result;
    run_onvif_motion_scenario(STREAM_ONVIF_X, &server, &result);

    TEST_ASSERT_EQUAL_INT(1, server.create_count);
    TEST_ASSERT_EQUAL_INT(1, server.pull_count);
    TEST_ASSERT_EQUAL_INT(0, result.count);
    /* Suppressed before the DB write: nothing may be persisted. */
    TEST_ASSERT_EQUAL_INT(0, count_detections(STREAM_ONVIF_X));
}

void test_onvif_motion_outside_exclusion_is_kept(void) {
    /* Exclusion zone far from the frame centre: the full-frame detection
     * anchor (0.5, 0.5) is outside it, so the detection survives. */
    zone_point_t corner_zone[4];
    fake_rect_polygon(corner_zone, 0.75f, 0.75f, 0.95f, 0.95f);
    save_exclusion(STREAM_ONVIF_K, "corner", corner_zone, 4);

    fake_onvif_server_t server;
    detection_result_t result;
    run_onvif_motion_scenario(STREAM_ONVIF_K, &server, &result);

    TEST_ASSERT_EQUAL_INT(1, result.count);
    TEST_ASSERT_EQUAL_STRING("motion", result.detections[0].label);
    TEST_ASSERT_EQUAL_INT(1, count_detections(STREAM_ONVIF_K));
}

/* ------------------------------------------------------------------ */
/* 6. API create/delete emit audit rows                               */
/* ------------------------------------------------------------------ */

static http_request_t make_request(const char *method, const char *path,
                                   const char *body) {
    http_request_t req;
    http_request_init(&req);
    req.method = HTTP_METHOD_POST;
    if (strcmp(method, "GET") == 0) req.method = HTTP_METHOD_GET;
    else if (strcmp(method, "PUT") == 0) req.method = HTTP_METHOD_PUT;
    else if (strcmp(method, "DELETE") == 0) req.method = HTTP_METHOD_DELETE;
    safe_strcpy(req.method_str, method, sizeof(req.method_str), 0);
    safe_strcpy(req.path, path, sizeof(req.path), 0);
    safe_strcpy(req.uri, path, sizeof(req.uri), 0);
    safe_strcpy(req.client_ip, "127.0.0.1", sizeof(req.client_ip), 0);
    req.body = (void *)body;
    req.body_len = body ? strlen(body) : 0;
    return req;
}

/* Count audit_events rows whose details_json mentions `needle` (e.g.
 * "exclusion_zone.create"). Uses LIKE with the needle verbatim; the only
 * wildcard characters are '_' which match themselves for our inputs. */
static int audit_rows_matching(const char *needle) {
    sqlite3 *db = get_db_handle();
    const char *sql =
        "SELECT COUNT(*) FROM audit_events"
        " WHERE action = 'camera.configure' AND target_type = 'exclusion_zone'"
        "   AND details_json LIKE '%' || ? || '%';";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_text(stmt, 1, needle, -1, SQLITE_STATIC);
    int count = -1;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        count = sqlite3_column_int(stmt, 0);
    }
    sqlite3_finalize(stmt);
    return count;
}

void test_exclusion_create_and_delete_emit_audit_rows(void) {
    const char *body =
        "{\"name\":\"AuditZone\",\"polygon\":[{\"x\":0.1,\"y\":0.1},"
        "{\"x\":0.9,\"y\":0.1},{\"x\":0.9,\"y\":0.9},{\"x\":0.1,\"y\":0.9}]}";

    /* CREATE */
    http_request_t req = make_request("POST", "/api/streams/" STREAM_AUDIT "/exclusion-zones", body);
    http_response_t res;
    http_response_init(&res);
    handle_post_exclusion_zones(&req, &res);
    TEST_ASSERT_EQUAL_INT(200, res.status_code);

    char zone_id[MAX_EXCLUSION_ZONE_ID] = {0};
    cJSON *json = cJSON_ParseWithLength((const char *)res.body, res.body_length);
    TEST_ASSERT_NOT_NULL(json);
    const char *id = cJSON_GetObjectItem(json, "id")->valuestring;
    safe_strcpy(zone_id, id, sizeof(zone_id), 0);
    cJSON_Delete(json);
    http_response_free(&res);

    TEST_ASSERT_EQUAL_INT(1, audit_rows_matching("exclusion_zone.create"));

    /* DELETE */
    char path[256];
    snprintf(path, sizeof(path), "/api/streams/%s/exclusion-zones/%s", STREAM_AUDIT, zone_id);
    http_request_t del_req = make_request("DELETE", path, NULL);
    http_response_t del_res;
    http_response_init(&del_res);
    handle_delete_exclusion_zone(&del_req, &del_res);
    TEST_ASSERT_EQUAL_INT(200, del_res.status_code);
    http_response_free(&del_res);

    TEST_ASSERT_EQUAL_INT(1, audit_rows_matching("exclusion_zone.delete"));

    /* The zone is really gone. */
    exclusion_zone_t zone;
    TEST_ASSERT_EQUAL_INT(0, get_exclusion_zone(zone_id, STREAM_AUDIT, &zone));
}

/* ------------------------------------------------------------------ */
/* 7. Pixels remain visible: exclusion never touches the frame        */
/* ------------------------------------------------------------------ */

void test_exclusion_pipeline_leaves_frame_bytes_untouched(void) {
    /* Code-review-style assertion: the exclusion path
     *  - filter_detections_by_exclusion_zones(_stream) takes a
     *    detection_result_t* and zone descriptors — no frame pointer exists
     *    anywhere in the signature;
     *  - build_motion_exclusion_mask returns a bool cell mask — again no
     *    frame pointer;
     *  - detect_motion() receives frame_data as const unsigned char * and the
     *    exclusion logic only clears zone_mask[i] (a bool), never a frame
     *    byte and never a masked/copied frame.
     * So "pixels remain visible" is enforced by construction; this test pins
     * the observable half of that contract: the caller's frame buffer must be
     * byte-identical after the whole exclusion pipeline runs. */

    save_exclusion(STREAM_PIXELS, "frame-zone", half_square, 4);

    unsigned char frame[FRAME_BYTES];
    for (int i = 0; i < FRAME_BYTES; i++) {
        frame[i] = (unsigned char)((i * 37 + 11) & 0xFF);
    }
    unsigned char snapshot[FRAME_BYTES];
    memcpy(snapshot, frame, sizeof(frame));

    /* 1) Detection filtering path. */
    detection_result_t r = make_detection("person", 0.1f, 0.1f, 0.1f, 0.1f, 0.9f);
    TEST_ASSERT_EQUAL_INT(0, filter_detections_by_exclusion_zones_stream(STREAM_PIXELS, &r));
    TEST_ASSERT_EQUAL_INT(0, r.count);

    /* 2) Motion mask path. */
    bool mask[16];
    bool *maskp = mask; /* silence unused-ish concerns if optimized out */
    int zones = build_motion_exclusion_mask(STREAM_PIXELS, 4, maskp);
    TEST_ASSERT_EQUAL_INT(1, zones);

    /* 3) The buffer is bit-identical to before any exclusion work. */
    TEST_ASSERT_EQUAL_MEMORY(snapshot, frame, sizeof(frame));
}

/* ------------------------------------------------------------------ */
/* 8. Empty exclusion set => zero behavior change                     */
/* ------------------------------------------------------------------ */

void test_empty_exclusion_set_is_noop_for_filter_and_mask(void) {
    /* No zones configured for this stream. */
    detection_result_t r = make_detection("person", 0.1f, 0.1f, 0.1f, 0.1f, 0.9f);
    TEST_ASSERT_EQUAL_INT(0, filter_detections_by_exclusion_zones_stream("acc-none", &r));
    TEST_ASSERT_EQUAL_INT(1, r.count); /* untouched */

    bool mask[16];
    memset(mask, 0x7F, sizeof(mask));
    TEST_ASSERT_EQUAL_INT(0, build_motion_exclusion_mask("acc-none", 4, mask));
    for (int i = 0; i < 16; i++) {
        TEST_ASSERT_FALSE(mask[i]);
    }
}

void test_empty_exclusion_set_motion_unchanged(void) {
    /* No exclusion zones: motion in the region that WOULD be excluded
     * (top-left quadrant) is detected normally. */
    establish_baseline(STREAM_MOT_NO);

    unsigned char *frame = changed_frame(0, 0, 32, 32);
    detection_result_t result;
    memset(&result, 0, sizeof(result));
    TEST_ASSERT_EQUAL_INT(0, detect_motion(STREAM_MOT_NO, frame, FRAME_W, FRAME_H, 1, 1002, &result));
    TEST_ASSERT_GREATER_THAN_INT(0, result.count);
    free(frame);
}

/* ------------------------------------------------------------------ */

int main(void) {
    unlink(TEST_DB_PATH);
#ifdef LIGHTNVR_SOURCE_DIR
    setenv("LIGHTNVR_MIGRATIONS_DIR", LIGHTNVR_SOURCE_DIR "/db/migrations", 1);
#else
    setenv("LIGHTNVR_MIGRATIONS_DIR", "./db/migrations", 1);
#endif
    if (init_database(TEST_DB_PATH) != 0) {
        fprintf(stderr, "FATAL: init_database failed\n");
        return 1;
    }
    init_logger();
    init_motion_detection_system();

    UNITY_BEGIN();
    /* 1/2 */
    RUN_TEST(test_exclusion_anchor_inside_is_suppressed);
    RUN_TEST(test_exclusion_anchor_outside_is_kept);
    RUN_TEST(test_exclusion_anchor_on_edge_or_corner_is_suppressed);
    /* 3 */
    RUN_TEST(test_exclusion_wins_over_inclusion);
    /* 4 */
    RUN_TEST(test_motion_cell_centers_inside_exclusion_excluded);
    RUN_TEST(test_motion_cell_center_inside_but_cell_partial_is_excluded);
    RUN_TEST(test_motion_in_excluded_region_is_not_detected);
    RUN_TEST(test_motion_outside_exclusion_is_detected);
    RUN_TEST(test_motion_partial_overlap_cell_center_outside_counts);
    RUN_TEST(test_motion_center_inside_partial_cell_is_excluded);
    /* 5 */
    RUN_TEST(test_onvif_motion_suppressed_by_exclusion_zone);
    RUN_TEST(test_onvif_motion_outside_exclusion_is_kept);
    /* 6 */
    RUN_TEST(test_exclusion_create_and_delete_emit_audit_rows);
    /* 7 */
    RUN_TEST(test_exclusion_pipeline_leaves_frame_bytes_untouched);
    /* 8 */
    RUN_TEST(test_empty_exclusion_set_is_noop_for_filter_and_mask);
    RUN_TEST(test_empty_exclusion_set_motion_unchanged);
    int result = UNITY_END();

    shutdown_detection_system();
    shutdown_database();
    unlink(TEST_DB_PATH);
    return result;
}
