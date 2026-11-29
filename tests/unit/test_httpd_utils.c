/**
 * @file test_httpd_utils.c
 * @brief Layer 2 Unity tests for web/httpd_utils.c and related auth/proxy helpers
 *
 * Tests:
 *   httpd_parse_json_body()             - JSON body parsing
 *   httpd_get_basic_auth_credentials()  - Base64 decode of Authorization header
 *   httpd_get_session_token()           - Cookie session= extraction
 *   httpd_get_cookie_value()            - Generic cookie extraction
 *   httpd_is_demo_mode()               - g_config.demo_mode wrapper
 *   httpd_get_authenticated_user()     - auth-disabled and DB-backed Basic/session/API-key authentication paths
 *   httpd_check_admin_privileges()     - admin checks across enabled/disabled auth configurations
 *   auth/session flows                 - password-change and MFA-related behavior
 *   go2rtc proxy handlers              - request/authorization behavior covered by unit tests in this file
 *
 * All tests use synthetic http_request_t structs; no network or browser needed.
 * Database access is required for this suite (setUp() performs auth-table cleanup before each test).
 * "admin:password" in Base64 is "YWRtaW46cGFzc3dvcmQ=".
 */

#define _POSIX_C_SOURCE 200809L
#define _GNU_SOURCE

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include <time.h>
#include <unistd.h>

#include <sqlite3.h>
#include <mbedtls/md.h>

#include <cjson/cJSON.h>

#include "unity.h"
#include "web/httpd_utils.h"
#include "web/request_response.h"
#include "core/config.h"
#include "utils/strings.h"
#include "database/db_auth.h"
#include "database/db_core.h"
#include "database/db_authorization.h"
#include "database/db_streams.h"
#include "web/api_handlers_auth.h"
#include "web/api_handlers_go2rtc_proxy.h"
#include "web/go2rtc_proxy_thread.h"
#include "web/api_handlers.h"
#include "web/api_handlers_users.h"

/* ---- external globals from lightnvr_lib ---- */
extern config_t g_config;

/* ---- header helper ---- */
static void add_header(http_request_t *req, const char *name, const char *value) {
    if (req->num_headers >= MAX_HEADERS) return;
    safe_strcpy(req->headers[req->num_headers].name,  name,  128, 0);
    req->headers[req->num_headers].name[127]  = '\0';
    safe_strcpy(req->headers[req->num_headers].value, value, 1024, 0);
    req->headers[req->num_headers].value[1023] = '\0';
    req->num_headers++;
}

static const char *find_response_header(const http_response_t *res, const char *name) {
    if (!res || !name) return NULL;
    for (int i = 0; i < res->num_headers; i++) {
        if (strcmp(res->headers[i].name, name) == 0) {
            return res->headers[i].value;
        }
    }
    return NULL;
}

static void extract_session_token_from_response(const http_response_t *res, char *token_out, size_t token_out_size) {
    TEST_ASSERT_NOT_NULL(token_out);
    TEST_ASSERT_TRUE(token_out_size > 0);

    const char *set_cookie = find_response_header(res, "Set-Cookie");
    TEST_ASSERT_NOT_NULL(set_cookie);

    const char *token_start = strstr(set_cookie, "session=");
    TEST_ASSERT_NOT_NULL(token_start);
    token_start += strlen("session=");

    const char *token_end = strchr(token_start, ';');
    TEST_ASSERT_NOT_NULL(token_end);

    size_t token_len = (size_t)(token_end - token_start);
    TEST_ASSERT_TRUE(token_len < token_out_size);

    memcpy(token_out, token_start, token_len);
    token_out[token_len] = '\0';
}

static void clear_auth_data(void) {
    sqlite3 *db = get_db_handle();
    TEST_ASSERT_NOT_NULL(db);

    char *errmsg = NULL;
    int rc = sqlite3_exec(db,
        "DELETE FROM trusted_devices;"
        "DELETE FROM sessions;"
        "DELETE FROM users WHERE username != 'admin';"
        "UPDATE users SET must_change_password = 0 WHERE username = 'admin';",
        NULL, NULL, &errmsg);
    if (rc != SQLITE_OK) {
        if (errmsg) {
            fprintf(stderr, "clear_auth_data failed: %s\n", errmsg);
            sqlite3_free(errmsg);
        }
        TEST_FAIL_MESSAGE("Failed to clear auth data");
    }
}

/* ---- Unity boilerplate ---- */
void setUp(void) {
    /* Ensure auth is enabled by default so we control path in each test */
    g_config.web_auth_enabled = true;
    g_config.demo_mode = false;
    g_config.force_mfa_on_login = false;
    g_config.auth_absolute_timeout_hours = 0;
    g_config.trusted_device_days = 30;
    g_config.web_password[0] = '\0';
    g_config.trusted_proxy_cidrs[0] = '\0';
    httpd_set_secure_cookies(false);
    clear_auth_data();
}
void tearDown(void) {
    httpd_set_secure_cookies(false);
}

static void current_test_totp_code_at(time_t now, char code[7]) {
    /* Raw bytes of the JBSWY3DPEHPK3PXP secret configured by the test. */
    const unsigned char key[] = {'H', 'e', 'l', 'l', 'o', '!', 0xde, 0xad, 0xbe, 0xef};
    TEST_ASSERT_TRUE(now >= 0);
    uint64_t step = (uint64_t)now / 30;
    unsigned char counter[8], digest[20];
    for (int i = 7; i >= 0; i--) {
        counter[i] = (unsigned char)(step & 0xff);
        step >>= 8;
    }
    const mbedtls_md_info_t *sha1 = mbedtls_md_info_from_type(MBEDTLS_MD_SHA1);
    TEST_ASSERT_NOT_NULL(sha1);
    TEST_ASSERT_EQUAL_INT(0, mbedtls_md_hmac(sha1, key, sizeof(key),
                                            counter, sizeof(counter), digest));
    int offset = digest[19] & 0x0f;
    uint32_t value = ((uint32_t)(digest[offset] & 0x7f) << 24) |
                     ((uint32_t)digest[offset + 1] << 16) |
                     ((uint32_t)digest[offset + 2] << 8) |
                     digest[offset + 3];
    snprintf(code, 7, "%06u", value % 1000000);
}

static void current_test_totp_code(char code[7]) {
    current_test_totp_code_at(time(NULL), code);
}

static void set_must_change_password(int64_t user_id, bool required) {
    sqlite3 *db = get_db_handle();
    sqlite3_stmt *stmt = NULL;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_prepare_v2(
        db, "UPDATE users SET must_change_password = ? WHERE id = ?;",
        -1, &stmt, NULL));
    sqlite3_bind_int(stmt, 1, required ? 1 : 0);
    sqlite3_bind_int64(stmt, 2, user_id);
    TEST_ASSERT_EQUAL_INT(SQLITE_DONE, sqlite3_step(stmt));
    sqlite3_finalize(stmt);
}

static void add_session_cookie(http_request_t *req, const char *token) {
    char cookie[192];
    snprintf(cookie, sizeof(cookie), "session=%s", token);
    add_header(req, "Cookie", cookie);
}

/* ================================================================
 * httpd_parse_json_body
 * ================================================================ */

void test_parse_json_valid_body(void) {
    const char *js = "{\"foo\":42}";
    http_request_t req;
    http_request_init(&req);
    req.body     = (void *)js;
    req.body_len = strlen(js);

    cJSON *json = httpd_parse_json_body(&req);
    TEST_ASSERT_NOT_NULL(json);

    cJSON *foo = cJSON_GetObjectItem(json, "foo");
    TEST_ASSERT_NOT_NULL(foo);
    TEST_ASSERT_EQUAL_INT(42, (int)cJSON_GetNumberValue(foo));
    cJSON_Delete(json);
}

void test_parse_json_valid_body_without_nul_terminator(void) {
    const unsigned char js[] = { '{', '\"', 'f', 'o', 'o', '\"', ':', '4', '2', '}' };
    http_request_t req;
    http_request_init(&req);
    req.body     = (void *)js;
    req.body_len = sizeof(js);

    cJSON *json = httpd_parse_json_body(&req);
    TEST_ASSERT_NOT_NULL(json);

    cJSON *foo = cJSON_GetObjectItem(json, "foo");
    TEST_ASSERT_NOT_NULL(foo);
    TEST_ASSERT_EQUAL_INT(42, (int)cJSON_GetNumberValue(foo));
    cJSON_Delete(json);
}

void test_parse_json_ignores_bytes_beyond_body_len(void) {
    const unsigned char js[] = { '4', '2', '7', '\0' };
    http_request_t req;
    http_request_init(&req);
    req.body     = (void *)js;
    req.body_len = 2; /* Parse only "42"; reading past body_len would produce 427 */

    cJSON *json = httpd_parse_json_body(&req);
    TEST_ASSERT_NOT_NULL(json);
    TEST_ASSERT_TRUE(cJSON_IsNumber(json));
    TEST_ASSERT_EQUAL_INT(42, (int)cJSON_GetNumberValue(json));
    cJSON_Delete(json);
}

void test_parse_json_rejects_truncated_body(void) {
    const char js[] = "{\"foo\":42}";
    http_request_t req;
    http_request_init(&req);
    req.body = (void *)js;
    req.body_len = strlen("{\"foo\":4");

    TEST_ASSERT_NULL(httpd_parse_json_body(&req));
}

void test_parse_json_invalid_body_returns_null(void) {
    const char *bad = "not json at all {{{";
    http_request_t req;
    http_request_init(&req);
    req.body     = (void *)bad;
    req.body_len = strlen(bad);

    cJSON *json = httpd_parse_json_body(&req);
    TEST_ASSERT_NULL(json);
}

void test_parse_json_null_request_returns_null(void) {
    cJSON *json = httpd_parse_json_body(NULL);
    TEST_ASSERT_NULL(json);
}

void test_parse_json_empty_body_returns_null(void) {
    http_request_t req;
    http_request_init(&req);
    req.body     = NULL;
    req.body_len = 0;

    cJSON *json = httpd_parse_json_body(&req);
    TEST_ASSERT_NULL(json);
}

/* ================================================================
 * httpd_get_basic_auth_credentials
 * ================================================================ */

void test_basic_auth_valid_credentials(void) {
    /* "admin:password" → "YWRtaW46cGFzc3dvcmQ=" */
    http_request_t req;
    http_request_init(&req);
    add_header(&req, "Authorization", "Basic YWRtaW46cGFzc3dvcmQ=");

    char user[64] = {0}, pass[64] = {0};
    int rc = httpd_get_basic_auth_credentials(&req, user, sizeof(user), pass, sizeof(pass));
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_EQUAL_STRING("admin", user);
    TEST_ASSERT_EQUAL_STRING("password", pass);
}

void test_basic_auth_no_header_returns_error(void) {
    http_request_t req;
    http_request_init(&req);

    char user[64], pass[64];
    int rc = httpd_get_basic_auth_credentials(&req, user, sizeof(user), pass, sizeof(pass));
    TEST_ASSERT_EQUAL_INT(-1, rc);
}

void test_basic_auth_wrong_scheme_returns_error(void) {
    http_request_t req;
    http_request_init(&req);
    add_header(&req, "Authorization", "Bearer sometoken123");

    char user[64], pass[64];
    int rc = httpd_get_basic_auth_credentials(&req, user, sizeof(user), pass, sizeof(pass));
    TEST_ASSERT_EQUAL_INT(-1, rc);
}

void test_basic_auth_null_params_returns_error(void) {
    http_request_t req;
    http_request_init(&req);
    add_header(&req, "Authorization", "Basic YWRtaW46cGFzc3dvcmQ=");

    char user[64];
    /* pass buffer NULL */
    int rc = httpd_get_basic_auth_credentials(&req, user, sizeof(user), NULL, 0);
    TEST_ASSERT_EQUAL_INT(-1, rc);
}

void test_get_api_key_prefers_x_api_key_header(void) {
    http_request_t req;
    http_request_init(&req);
    add_header(&req, "X-API-Key", "  key-from-header  ");
    add_header(&req, "Authorization", "Bearer ignored-token");

    char api_key[64] = {0};
    int rc = httpd_get_api_key(&req, api_key, sizeof(api_key));
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_EQUAL_STRING("key-from-header", api_key);
}

void test_get_api_key_supports_bearer_token(void) {
    http_request_t req;
    http_request_init(&req);
    add_header(&req, "Authorization", "Bearer token-123");

    char api_key[64] = {0};
    int rc = httpd_get_api_key(&req, api_key, sizeof(api_key));
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_EQUAL_STRING("token-123", api_key);
}

void test_get_api_key_returns_error_when_missing(void) {
    http_request_t req;
    http_request_init(&req);

    char api_key[64] = {0};
    int rc = httpd_get_api_key(&req, api_key, sizeof(api_key));
    TEST_ASSERT_EQUAL_INT(-1, rc);
}

void test_get_effective_client_ip_uses_peer_by_default(void) {
    g_config.trusted_proxy_cidrs[0] = '\0';

    http_request_t req;
    http_request_init(&req);
    safe_strcpy(req.client_ip, "198.51.100.10", sizeof(req.client_ip), 0);
    add_header(&req, "X-Forwarded-For", "192.0.2.25");

    char client_ip[64] = {0};
    int rc = httpd_get_effective_client_ip(&req, client_ip, sizeof(client_ip));
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_EQUAL_STRING("198.51.100.10", client_ip);
}

void test_get_effective_client_ip_uses_forwarded_for_from_trusted_proxy(void) {
    safe_strcpy(g_config.trusted_proxy_cidrs, "127.0.0.1/32", sizeof(g_config.trusted_proxy_cidrs), 0);

    http_request_t req;
    http_request_init(&req);
    safe_strcpy(req.client_ip, "127.0.0.1", sizeof(req.client_ip), 0);
    add_header(&req, "X-Forwarded-For", "198.51.100.44, 127.0.0.1");

    char client_ip[64] = {0};
    int rc = httpd_get_effective_client_ip(&req, client_ip, sizeof(client_ip));
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_EQUAL_STRING("198.51.100.44", client_ip);
}

void test_get_effective_client_ip_uses_forwarded_for_from_comma_separated_trusted_proxies(void) {
    safe_strcpy(g_config.trusted_proxy_cidrs, "10.0.0.0/8, 127.0.0.1/32",
            sizeof(g_config.trusted_proxy_cidrs), 0);

    http_request_t req;
    http_request_init(&req);
    safe_strcpy(req.client_ip, "127.0.0.1", sizeof(req.client_ip), 0);
    add_header(&req, "X-Forwarded-For", "198.51.100.44, 127.0.0.1");

    char client_ip[64] = {0};
    int rc = httpd_get_effective_client_ip(&req, client_ip, sizeof(client_ip));
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_EQUAL_STRING("198.51.100.44", client_ip);
}

void test_get_effective_client_ip_stops_at_untrusted_intermediary(void) {
    safe_strcpy(g_config.trusted_proxy_cidrs, "127.0.0.1/32",
            sizeof(g_config.trusted_proxy_cidrs), 0);

    http_request_t req;
    http_request_init(&req);
    safe_strcpy(req.client_ip, "127.0.0.1", sizeof(req.client_ip), 0);
    add_header(&req, "X-Forwarded-For", "198.51.100.200, 203.0.113.10, 127.0.0.1");

    char client_ip[64] = {0};
    int rc = httpd_get_effective_client_ip(&req, client_ip, sizeof(client_ip));
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_EQUAL_STRING("203.0.113.10", client_ip);
}

void test_get_effective_client_ip_ignores_forwarded_for_from_untrusted_proxy(void) {
    safe_strcpy(g_config.trusted_proxy_cidrs, "127.0.0.1/32", sizeof(g_config.trusted_proxy_cidrs), 0);

    http_request_t req;
    http_request_init(&req);
    safe_strcpy(req.client_ip, "198.51.100.10", sizeof(req.client_ip), 0);
    add_header(&req, "X-Forwarded-For", "192.0.2.25");

    char client_ip[64] = {0};
    int rc = httpd_get_effective_client_ip(&req, client_ip, sizeof(client_ip));
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_EQUAL_STRING("198.51.100.10", client_ip);
}

/* ================================================================
 * httpd_get_session_token
 * ================================================================ */

void test_get_session_token_valid_cookie(void) {
    http_request_t req;
    http_request_init(&req);
    add_header(&req, "Cookie", "session=abc123");

    char token[64] = {0};
    int rc = httpd_get_session_token(&req, token, sizeof(token));
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_EQUAL_STRING("abc123", token);
}

void test_get_session_token_cookie_with_other_fields(void) {
    http_request_t req;
    http_request_init(&req);
    add_header(&req, "Cookie", "lang=en; session=tok42; path=/");

    char token[64] = {0};
    int rc = httpd_get_session_token(&req, token, sizeof(token));
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_EQUAL_STRING("tok42", token);
}

void test_get_session_token_no_cookie_header_returns_error(void) {
    http_request_t req;
    http_request_init(&req);

    char token[64];
    int rc = httpd_get_session_token(&req, token, sizeof(token));
    TEST_ASSERT_EQUAL_INT(-1, rc);
}

void test_get_session_token_no_session_key_returns_error(void) {
    http_request_t req;
    http_request_init(&req);
    add_header(&req, "Cookie", "user=bob; theme=dark");

    char token[64];
    int rc = httpd_get_session_token(&req, token, sizeof(token));
    TEST_ASSERT_EQUAL_INT(-1, rc);
}

void test_get_cookie_value_extracts_named_cookie(void) {
    http_request_t req;
    http_request_init(&req);
    add_header(&req, "Cookie", "lang=en; trusted_device=trust123; theme=dark");

    char value[64] = {0};
    int rc = httpd_get_cookie_value(&req, "trusted_device", value, sizeof(value));
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_EQUAL_STRING("trust123", value);
}

void test_get_cookie_value_returns_error_for_missing_cookie(void) {
    http_request_t req;
    http_request_init(&req);
    add_header(&req, "Cookie", "lang=en; theme=dark");

    char value[64] = {0};
    int rc = httpd_get_cookie_value(&req, "trusted_device", value, sizeof(value));
    TEST_ASSERT_EQUAL_INT(-1, rc);
}

void test_auth_cookie_helpers_add_and_clear_expected_headers(void) {
    http_response_t res;
    http_response_init(&res);
    g_config.auth_absolute_timeout_hours = 48;

    httpd_add_session_cookie(&res, "session-token");
    httpd_clear_session_cookie(&res);

    TEST_ASSERT_EQUAL_INT(2, res.num_headers);
    TEST_ASSERT_EQUAL_STRING("Set-Cookie", res.headers[0].name);
    TEST_ASSERT_NOT_NULL(strstr(res.headers[0].value, "session=session-token"));
    TEST_ASSERT_NOT_NULL(strstr(res.headers[0].value, "Max-Age=172800"));
    TEST_ASSERT_EQUAL_STRING("Set-Cookie", res.headers[1].name);
    TEST_ASSERT_EQUAL_STRING("session=; Path=/; Max-Age=0; HttpOnly; SameSite=Lax", res.headers[1].value);
}

void test_auth_cookies_are_secure_only_while_https_is_on(void) {
    http_response_t res;
    http_response_t res_disabled;
    http_response_init(&res);
    http_response_init(&res_disabled);
    g_config.trusted_device_days = 7;

    httpd_set_secure_cookies(true);
    httpd_add_session_cookie(&res, "session-token");
    httpd_clear_session_cookie(&res);
    httpd_add_trusted_device_cookie(&res, "trusted-token");
    httpd_clear_trusted_device_cookie(&res);

    TEST_ASSERT_EQUAL_INT(4, res.num_headers);
    for (int i = 0; i < res.num_headers; i++) {
        size_t length = strlen(res.headers[i].value);
        TEST_ASSERT_TRUE(length > 8);
        TEST_ASSERT_EQUAL_STRING("; Secure", res.headers[i].value + length - 8);
    }
    TEST_ASSERT_EQUAL_STRING("session=; Path=/; Max-Age=0; HttpOnly; SameSite=Lax; Secure",
                             res.headers[1].value);

    httpd_set_secure_cookies(false);
    TEST_ASSERT_FALSE(httpd_secure_cookies());

    httpd_add_session_cookie(&res_disabled, "session-token");
    httpd_clear_session_cookie(&res_disabled);
    httpd_add_trusted_device_cookie(&res_disabled, "trusted-token");
    httpd_clear_trusted_device_cookie(&res_disabled);

    TEST_ASSERT_EQUAL_INT(4, res_disabled.num_headers);
    for (int i = 0; i < res_disabled.num_headers; i++) {
        TEST_ASSERT_NULL(strstr(res_disabled.headers[i].value, "Secure"));
    }
    TEST_ASSERT_EQUAL_STRING("session=; Path=/; Max-Age=0; HttpOnly; SameSite=Lax",
                             res_disabled.headers[1].value);

    http_response_free(&res_disabled);
    http_response_free(&res);
}

void test_trusted_device_cookie_helpers_honor_lifetime_setting(void) {
    http_response_t res;
    http_response_init(&res);
    g_config.trusted_device_days = 7;

    httpd_add_trusted_device_cookie(&res, "trusted-token");
    TEST_ASSERT_EQUAL_INT(1, res.num_headers);
    TEST_ASSERT_NOT_NULL(strstr(res.headers[0].value, "trusted_device=trusted-token"));
    TEST_ASSERT_NOT_NULL(strstr(res.headers[0].value, "Max-Age=604800"));

    httpd_clear_trusted_device_cookie(&res);
    TEST_ASSERT_EQUAL_INT(2, res.num_headers);
    TEST_ASSERT_EQUAL_STRING("trusted_device=; Path=/; Max-Age=0; HttpOnly; SameSite=Lax", res.headers[1].value);

    http_response_t disabled_res;
    http_response_init(&disabled_res);
    g_config.trusted_device_days = 0;
    httpd_add_trusted_device_cookie(&disabled_res, "skipped-token");
    TEST_ASSERT_NULL(find_response_header(&disabled_res, "Set-Cookie"));
}

/* ================================================================
 * httpd_is_demo_mode
 * ================================================================ */

void test_is_demo_mode_false_by_default(void) {
    g_config.demo_mode = false;
    TEST_ASSERT_EQUAL_INT(0, httpd_is_demo_mode());
}

void test_is_demo_mode_true_when_set(void) {
    g_config.demo_mode = true;
    TEST_ASSERT_EQUAL_INT(1, httpd_is_demo_mode());
    g_config.demo_mode = false;
}

/* ================================================================
 * httpd_get_authenticated_user — auth-disabled path
 * ================================================================ */

void test_get_authenticated_user_auth_disabled_returns_admin(void) {
    g_config.web_auth_enabled = false;

    http_request_t req;
    http_request_init(&req);

    user_t user;
    memset(&user, 0, sizeof(user));
    int rc = httpd_get_authenticated_user(&req, &user);
    TEST_ASSERT_EQUAL_INT(1, rc);
    TEST_ASSERT_EQUAL_STRING("admin", user.username);
    TEST_ASSERT_EQUAL_INT(USER_ROLE_ADMIN, user.role);
    TEST_ASSERT_TRUE(user.is_active);
    TEST_ASSERT_EQUAL_STRING("auth_disabled", user.authentication_method);
}

void test_get_authenticated_user_null_params_returns_zero(void) {
    http_request_t req;
    http_request_init(&req);
    int rc = httpd_get_authenticated_user(&req, NULL);
    TEST_ASSERT_EQUAL_INT(0, rc);
}

void test_get_authenticated_user_allows_basic_auth_from_allowed_ip(void) {
    int64_t uid = 0;
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_user("test", "password123", NULL, USER_ROLE_USER, true, &uid));
    TEST_ASSERT_EQUAL_INT(0, db_auth_set_allowed_login_cidrs(uid, "192.0.2.0/24"));

    http_request_t req;
    http_request_init(&req);
    add_header(&req, "Authorization", "Basic dGVzdDpwYXNzd29yZDEyMw==");
    safe_strcpy(req.client_ip, "192.0.2.25", sizeof(req.client_ip), 0);

    user_t user;
    memset(&user, 0, sizeof(user));
    int rc = httpd_get_authenticated_user(&req, &user);
    TEST_ASSERT_EQUAL_INT(1, rc);
    TEST_ASSERT_EQUAL_STRING("test", user.username);
    TEST_ASSERT_EQUAL_STRING("basic", user.authentication_method);
}

void test_get_authenticated_user_rejects_basic_auth_from_disallowed_ip(void) {
    int64_t uid = 0;
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_user("test", "password123", NULL, USER_ROLE_USER, true, &uid));
    TEST_ASSERT_EQUAL_INT(0, db_auth_set_allowed_login_cidrs(uid, "192.0.2.0/24"));

    http_request_t req;
    http_request_init(&req);
    add_header(&req, "Authorization", "Basic dGVzdDpwYXNzd29yZDEyMw==");
    safe_strcpy(req.client_ip, "198.51.100.25", sizeof(req.client_ip), 0);

    user_t user;
    memset(&user, 0, sizeof(user));
    int rc = httpd_get_authenticated_user(&req, &user);
    TEST_ASSERT_EQUAL_INT(0, rc);
}

void test_get_authenticated_user_rejects_session_from_disallowed_ip(void) {
    int64_t uid = 0;
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_user("sessip", "password123", NULL, USER_ROLE_USER, true, &uid));

    char token[128] = {0};
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_session(uid, "192.0.2.10", "TestAgent", 3600, token, sizeof(token)));

    http_request_t req;
    http_request_init(&req);
    char cookie[160] = {0};
    snprintf(cookie, sizeof(cookie), "session=%s", token);
    add_header(&req, "Cookie", cookie);
    safe_strcpy(req.user_agent, "TestAgent", sizeof(req.user_agent), 0);
    safe_strcpy(req.client_ip, "192.0.2.10", sizeof(req.client_ip), 0);

    user_t user;
    memset(&user, 0, sizeof(user));

    /* Control: same session must authenticate from its recorded IP without CIDR restriction. */
    int rc = httpd_get_authenticated_user(&req, &user);
    TEST_ASSERT_EQUAL_INT(1, rc);

    /* Apply an excluding CIDR and verify rejection using the same session and same IP. */
    TEST_ASSERT_EQUAL_INT(0, db_auth_set_allowed_login_cidrs(uid, "198.51.100.0/24"));
    memset(&user, 0, sizeof(user));
    rc = httpd_get_authenticated_user(&req, &user);
    TEST_ASSERT_EQUAL_INT(0, rc);
}

void test_get_authenticated_user_allows_api_key_from_trusted_forwarded_ip(void) {
    int64_t uid = 0;
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_user("apitest", "password123", NULL, USER_ROLE_API, true, &uid));
    TEST_ASSERT_EQUAL_INT(0, db_auth_set_allowed_login_cidrs(uid, "192.0.2.0/24"));

    char api_key[64] = {0};
    TEST_ASSERT_EQUAL_INT(0, db_auth_generate_api_key(uid, api_key, sizeof(api_key)));
    safe_strcpy(g_config.trusted_proxy_cidrs, "127.0.0.1/32", sizeof(g_config.trusted_proxy_cidrs), 0);

    http_request_t req;
    http_request_init(&req);
    add_header(&req, "X-API-Key", api_key);
    add_header(&req, "X-Forwarded-For", "192.0.2.55, 127.0.0.1");
    safe_strcpy(req.client_ip, "127.0.0.1", sizeof(req.client_ip), 0);

    user_t user;
    memset(&user, 0, sizeof(user));
    int rc = httpd_get_authenticated_user(&req, &user);
    TEST_ASSERT_EQUAL_INT(1, rc);
    TEST_ASSERT_EQUAL_STRING("apitest", user.username);
    TEST_ASSERT_EQUAL_STRING("legacy_api_key", user.authentication_method);
}

void test_get_authenticated_user_rejects_api_key_with_spoofed_forwarded_ip_from_untrusted_proxy(void) {
    int64_t uid = 0;
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_user("apireject", "password123", NULL, USER_ROLE_API, true, &uid));
    TEST_ASSERT_EQUAL_INT(0, db_auth_set_allowed_login_cidrs(uid, "192.0.2.0/24"));

    char api_key[64] = {0};
    char auth_header[96] = {0};
    TEST_ASSERT_EQUAL_INT(0, db_auth_generate_api_key(uid, api_key, sizeof(api_key)));
    snprintf(auth_header, sizeof(auth_header), "Bearer %s", api_key);
    safe_strcpy(g_config.trusted_proxy_cidrs, "127.0.0.1/32", sizeof(g_config.trusted_proxy_cidrs), 0);

    http_request_t req;
    http_request_init(&req);
    add_header(&req, "Authorization", auth_header);
    add_header(&req, "X-Forwarded-For", "192.0.2.55");
    safe_strcpy(req.client_ip, "198.51.100.10", sizeof(req.client_ip), 0);

    user_t user;
    memset(&user, 0, sizeof(user));
    int rc = httpd_get_authenticated_user(&req, &user);
    TEST_ASSERT_EQUAL_INT(0, rc);
}

void test_required_password_change_restricts_password_auth_but_not_api_keys_or_demo(void) {
    int64_t uid = 0;
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_user(
        "gateadmin", "password123", NULL, USER_ROLE_ADMIN, true, &uid));

    char api_key[64] = {0};
    TEST_ASSERT_EQUAL_INT(0, db_auth_generate_api_key(uid, api_key, sizeof(api_key)));
    set_must_change_password(uid, true);

    char token[128] = {0};
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_session(
        uid, "127.0.0.1", "GateTest", 3600, token, sizeof(token)));

    http_request_t req;
    http_request_init(&req);
    req.method = HTTP_METHOD_GET;
    safe_strcpy(req.path, "/api/settings", sizeof(req.path), 0);
    safe_strcpy(req.client_ip, "127.0.0.1", sizeof(req.client_ip), 0);
    add_session_cookie(&req, token);

    user_t user;
    TEST_ASSERT_EQUAL_INT(0, httpd_get_authenticated_user(&req, &user));

    safe_strcpy(req.path, "/api/auth/verify", sizeof(req.path), 0);
    TEST_ASSERT_EQUAL_INT(1, httpd_get_authenticated_user(&req, &user));
    TEST_ASSERT_TRUE(user.must_change_password);

    req.method = HTTP_METHOD_PUT;
    snprintf(req.path, sizeof(req.path), "/api/auth/users/%lld/password",
             (long long)uid);
    TEST_ASSERT_EQUAL_INT(1, httpd_get_authenticated_user(&req, &user));

    req.method = HTTP_METHOD_GET;
    TEST_ASSERT_EQUAL_INT(0, httpd_get_authenticated_user(&req, &user));
    req.method = HTTP_METHOD_POST;
    TEST_ASSERT_EQUAL_INT(0, httpd_get_authenticated_user(&req, &user));
    req.method = HTTP_METHOD_DELETE;
    TEST_ASSERT_EQUAL_INT(0, httpd_get_authenticated_user(&req, &user));

    req.method = HTTP_METHOD_PUT;
    snprintf(req.path, sizeof(req.path), "/api/auth/users/%lld/password/reset",
             (long long)uid);
    TEST_ASSERT_EQUAL_INT(0, httpd_get_authenticated_user(&req, &user));
    snprintf(req.path, sizeof(req.path), "/api/auth/users/%lld/password/extra",
             (long long)uid);
    TEST_ASSERT_EQUAL_INT(0, httpd_get_authenticated_user(&req, &user));

    safe_strcpy(req.path, "/api/auth/users/999/password", sizeof(req.path), 0);
    TEST_ASSERT_EQUAL_INT(0, httpd_get_authenticated_user(&req, &user));

    http_request_init(&req);
    req.method = HTTP_METHOD_GET;
    safe_strcpy(req.path, "/api/settings", sizeof(req.path), 0);
    safe_strcpy(req.client_ip, "127.0.0.1", sizeof(req.client_ip), 0);
    char bearer[96];
    snprintf(bearer, sizeof(bearer), "Bearer %s", api_key);
    add_header(&req, "Authorization", bearer);
    TEST_ASSERT_EQUAL_INT(1, httpd_get_authenticated_user(&req, &user));
    TEST_ASSERT_EQUAL_STRING("legacy_api_key", user.authentication_method);

    http_request_init(&req);
    req.method = HTTP_METHOD_GET;
    safe_strcpy(req.path, "/api/settings", sizeof(req.path), 0);
    safe_strcpy(req.client_ip, "127.0.0.1", sizeof(req.client_ip), 0);
    add_header(&req, "Authorization",
               "Basic Z2F0ZWFkbWluOnBhc3N3b3JkMTIz");
    TEST_ASSERT_EQUAL_INT(0, httpd_get_authenticated_user(&req, &user));

    g_config.demo_mode = true;
    http_request_init(&req);
    req.method = HTTP_METHOD_GET;
    safe_strcpy(req.path, "/api/settings", sizeof(req.path), 0);
    safe_strcpy(req.client_ip, "127.0.0.1", sizeof(req.client_ip), 0);
    add_session_cookie(&req, token);
    TEST_ASSERT_EQUAL_INT(1, httpd_get_authenticated_user(&req, &user));
}

void test_forced_password_handler_verifies_current_password_clears_flag_and_session(void) {
    int64_t uid = 0;
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_user(
        "changeadmin", "password123", NULL, USER_ROLE_ADMIN, true, &uid));
    set_must_change_password(uid, true);

    char token[128] = {0};
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_session(
        uid, "127.0.0.1", "GateTest", 3600, token, sizeof(token)));

    const char *wrong_body =
        "{\"old_password\":\"wrong-password\",\"new_password\":\"replacement1\"}";
    http_request_t req;
    http_request_init(&req);
    req.method = HTTP_METHOD_PUT;
    snprintf(req.path, sizeof(req.path), "/api/auth/users/%lld/password",
             (long long)uid);
    safe_strcpy(req.client_ip, "127.0.0.1", sizeof(req.client_ip), 0);
    req.body = (void *)wrong_body;
    req.body_len = strlen(wrong_body);
    add_session_cookie(&req, token);

    http_response_t res;
    http_response_init(&res);
    handle_users_change_password(&req, &res);
    TEST_ASSERT_EQUAL_INT(401, res.status_code);

    user_t user_after_wrong_password;
    TEST_ASSERT_EQUAL_INT(0, db_auth_get_user_by_id(uid, &user_after_wrong_password));
    TEST_ASSERT_TRUE(user_after_wrong_password.must_change_password);
    TEST_ASSERT_EQUAL_INT(0, db_auth_authenticate(
        "changeadmin", "password123", NULL));
    TEST_ASSERT_NOT_EQUAL(0, db_auth_authenticate(
        "changeadmin", "replacement1", NULL));
    TEST_ASSERT_EQUAL_INT(0, db_auth_validate_session(token, NULL));

    http_response_free(&res);

    const char *body =
        "{\"old_password\":\"password123\",\"new_password\":\"replacement1\"}";
    req.body = (void *)body;
    req.body_len = strlen(body);
    http_response_init(&res);
    handle_users_change_password(&req, &res);
    TEST_ASSERT_EQUAL_INT(200, res.status_code);
    const char *cleared_cookie = find_response_header(&res, "Set-Cookie");
    TEST_ASSERT_NOT_NULL(cleared_cookie);
    TEST_ASSERT_NOT_NULL(strstr(cleared_cookie, "session=;"));
    http_response_free(&res);

    user_t user;
    TEST_ASSERT_EQUAL_INT(0, db_auth_get_user_by_id(uid, &user));
    TEST_ASSERT_FALSE(user.must_change_password);
    TEST_ASSERT_EQUAL_INT(0, db_auth_authenticate(
        "changeadmin", "replacement1", NULL));
    TEST_ASSERT_NOT_EQUAL(0, db_auth_authenticate(
        "changeadmin", "password123", NULL));
    TEST_ASSERT_NOT_EQUAL(0, db_auth_validate_session(token, NULL));
}

void test_login_enforces_mfa_before_required_password_change_and_verify_recovers_it(void) {
    int64_t uid = 0;
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_user(
        "loginadmin", "password123", NULL, USER_ROLE_ADMIN, true, &uid));
    TEST_ASSERT_EQUAL_INT(0, db_auth_set_totp_secret(uid, "JBSWY3DPEHPK3PXP"));
    TEST_ASSERT_EQUAL_INT(0, db_auth_enable_totp(uid, true));
    set_must_change_password(uid, true);
    g_config.force_mfa_on_login = true;

    const char *body =
        "{\"username\":\"loginadmin\",\"password\":\"password123\"}";
    http_request_t req;
    http_request_init(&req);
    req.method = HTTP_METHOD_POST;
    safe_strcpy(req.path, "/api/auth/login", sizeof(req.path), 0);
    safe_strcpy(req.client_ip, "127.0.0.1", sizeof(req.client_ip), 0);
    safe_strcpy(req.user_agent, "GateTest", sizeof(req.user_agent), 0);
    req.body = (void *)body;
    req.body_len = strlen(body);
    add_header(&req, "Content-Type", "application/json");

    // A pending password change must not waive the second factor: knowing the
    // password alone must not yield even the restricted session, or an
    // attacker holding factor one could overwrite the account's password.
    http_response_t res;
    http_response_init(&res);
    handle_auth_login(&req, &res);
    TEST_ASSERT_EQUAL_INT(401, res.status_code);
    TEST_ASSERT_NULL(find_response_header(&res, "Set-Cookie"));
    http_response_free(&res);

    // Supplying an invalid TOTP must be rejected as well; this guards against
    // implementations that only check for field presence.
    char totp_code[7], invalid_totp_code[7], invalid_totp_body[160];
    current_test_totp_code(totp_code);
    memcpy(invalid_totp_code, totp_code, sizeof(invalid_totp_code));
    invalid_totp_code[0] = (char)('0' + (totp_code[0] - '0' + 1) % 10);

    // Pick a numeric code that cannot match the accepted time window, including
    // a nearby time-step rollover while this request is being prepared.
    {
        time_t now = time(NULL);
        char step_code[7];
        bool collision;
        for (int digit = 1; digit <= 9; digit++) {
            invalid_totp_code[0] = (char)('0' + (totp_code[0] - '0' + digit) % 10);
            collision = false;
            for (int dt = -60; dt <= 60; dt += 30) {
                current_test_totp_code_at(now + dt, step_code);
                if (strcmp(invalid_totp_code, step_code) == 0) {
                    collision = true;
                    break;
                }
            }
            if (!collision) break;
        }
        TEST_ASSERT_FALSE(collision);
    }

    snprintf(invalid_totp_body, sizeof(invalid_totp_body),
             "{\"username\":\"loginadmin\",\"password\":\"password123\",\"totp_code\":\"%s\"}",
             invalid_totp_code);

    http_request_init(&req);
    req.method = HTTP_METHOD_POST;
    safe_strcpy(req.path, "/api/auth/login", sizeof(req.path), 0);
    safe_strcpy(req.client_ip, "127.0.0.1", sizeof(req.client_ip), 0);
    safe_strcpy(req.user_agent, "GateTest", sizeof(req.user_agent), 0);
    req.body = (void *)invalid_totp_body;
    req.body_len = strlen(invalid_totp_body);
    add_header(&req, "Content-Type", "application/json");

    http_response_init(&res);
    handle_auth_login(&req, &res);
    TEST_ASSERT_EQUAL_INT(401, res.status_code);
    TEST_ASSERT_NULL(find_response_header(&res, "Set-Cookie"));
    http_response_free(&res);

    // While TOTP is enabled, a valid second factor must still allow reaching
    // the restricted session when password change is pending.
    char body_with_totp[160];
    current_test_totp_code(totp_code);
    snprintf(body_with_totp, sizeof(body_with_totp),
             "{\"username\":\"loginadmin\",\"password\":\"password123\",\"totp_code\":\"%s\"}",
             totp_code);

    http_request_init(&req);
    req.method = HTTP_METHOD_POST;
    safe_strcpy(req.path, "/api/auth/login", sizeof(req.path), 0);
    safe_strcpy(req.client_ip, "127.0.0.1", sizeof(req.client_ip), 0);
    safe_strcpy(req.user_agent, "GateTest", sizeof(req.user_agent), 0);
    req.body = (void *)body_with_totp;
    req.body_len = strlen(body_with_totp);
    add_header(&req, "Content-Type", "application/json");

    http_response_init(&res);
    handle_auth_login(&req, &res);
    TEST_ASSERT_EQUAL_INT(200, res.status_code);
    char totp_token[128] = {0};
    extract_session_token_from_response(&res, totp_token, sizeof(totp_token));
    cJSON *totp_json = cJSON_Parse((const char *)res.body);
    TEST_ASSERT_NOT_NULL(totp_json);
    TEST_ASSERT_TRUE(cJSON_IsTrue(cJSON_GetObjectItem(totp_json, "must_change_password")));
    cJSON_Delete(totp_json);
    http_response_free(&res);

    // Verify the exact TOTP-issued session is restricted: verify is allowed...
    http_request_init(&req);
    req.method = HTTP_METHOD_GET;
    safe_strcpy(req.path, "/api/auth/verify", sizeof(req.path), 0);
    safe_strcpy(req.client_ip, "127.0.0.1", sizeof(req.client_ip), 0);
    safe_strcpy(req.user_agent, "GateTest", sizeof(req.user_agent), 0);
    add_session_cookie(&req, totp_token);
    http_response_init(&res);
    handle_auth_verify(&req, &res);
    TEST_ASSERT_EQUAL_INT(200, res.status_code);
    cJSON *verify_json = cJSON_Parse((const char *)res.body);
    TEST_ASSERT_NOT_NULL(verify_json);
    TEST_ASSERT_TRUE(cJSON_IsTrue(cJSON_GetObjectItem(verify_json, "must_change_password")));
    cJSON_Delete(verify_json);
    http_response_free(&res);

    // ...but settings access must be denied while password-change is pending.
    http_request_init(&req);
    req.method = HTTP_METHOD_GET;
    safe_strcpy(req.path, "/api/settings", sizeof(req.path), 0);
    safe_strcpy(req.client_ip, "127.0.0.1", sizeof(req.client_ip), 0);
    safe_strcpy(req.user_agent, "GateTest", sizeof(req.user_agent), 0);
    add_session_cookie(&req, totp_token);
    http_response_init(&res);
    handle_get_settings(&req, &res);
    TEST_ASSERT_EQUAL_INT(401, res.status_code);
    http_response_free(&res);

    // The bootstrap account this flag actually ships on has no TOTP, so it
    // reaches the restricted session directly.
    TEST_ASSERT_EQUAL_INT(0, db_auth_enable_totp(uid, false));

    http_request_init(&req);
    req.method = HTTP_METHOD_POST;
    safe_strcpy(req.path, "/api/auth/login", sizeof(req.path), 0);
    safe_strcpy(req.client_ip, "127.0.0.1", sizeof(req.client_ip), 0);
    safe_strcpy(req.user_agent, "GateTest", sizeof(req.user_agent), 0);
    req.body = (void *)body;
    req.body_len = strlen(body);
    add_header(&req, "Content-Type", "application/json");

    http_response_init(&res);
    handle_auth_login(&req, &res);
    TEST_ASSERT_EQUAL_INT(200, res.status_code);
    cJSON *json = cJSON_Parse((const char *)res.body);
    TEST_ASSERT_NOT_NULL(json);
    TEST_ASSERT_TRUE(cJSON_IsTrue(cJSON_GetObjectItem(json, "must_change_password")));
    TEST_ASSERT_NULL(cJSON_GetObjectItem(json, "totp_required"));
    cJSON_Delete(json);

    char token[128] = {0};
    extract_session_token_from_response(&res, token, sizeof(token));
    http_response_free(&res);

    http_request_init(&req);
    req.method = HTTP_METHOD_GET;
    safe_strcpy(req.path, "/api/auth/verify", sizeof(req.path), 0);
    safe_strcpy(req.client_ip, "127.0.0.1", sizeof(req.client_ip), 0);
    safe_strcpy(req.user_agent, "GateTest", sizeof(req.user_agent), 0);
    add_session_cookie(&req, token);
    http_response_init(&res);
    handle_auth_verify(&req, &res);
    TEST_ASSERT_EQUAL_INT(200, res.status_code);
    json = cJSON_Parse((const char *)res.body);
    TEST_ASSERT_NOT_NULL(json);
    TEST_ASSERT_TRUE(cJSON_IsTrue(cJSON_GetObjectItem(json, "must_change_password")));
    cJSON_Delete(json);
    http_response_free(&res);
}

/* ================================================================
 * httpd_check_admin_privileges — auth-disabled path
 * ================================================================ */

void test_check_admin_privileges_auth_disabled_returns_one(void) {
    g_config.web_auth_enabled = false;

    http_request_t req;
    http_request_init(&req);
    http_response_t res;
    http_response_init(&res);

    int rc = httpd_check_admin_privileges(&req, &res);
    TEST_ASSERT_EQUAL_INT(1, rc);

    http_response_free(&res);
}

void test_check_admin_privileges_no_auth_returns_zero(void) {
    /* auth enabled, no credentials → 0 and 401 response */
    g_config.web_auth_enabled = true;

    http_request_t req;
    http_request_init(&req);
    http_response_t res;
    http_response_init(&res);

    int rc = httpd_check_admin_privileges(&req, &res);
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_EQUAL_INT(401, res.status_code);

    http_response_free(&res);
}

void test_check_admin_privileges_admin_user_returns_one(void) {
    g_config.web_auth_enabled = true;

    int64_t uid = 0;
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_user(
        "privadmin", "password123", NULL, USER_ROLE_ADMIN, true, &uid));
    char token[128] = {0};
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_session(
        uid, "127.0.0.1", "GateTest", 3600, token, sizeof(token)));

    http_request_t req;
    http_request_init(&req);
    req.method = HTTP_METHOD_GET;
    safe_strcpy(req.path, "/api/settings", sizeof(req.path), 0);
    safe_strcpy(req.client_ip, "127.0.0.1", sizeof(req.client_ip), 0);
    safe_strcpy(req.user_agent, "GateTest", sizeof(req.user_agent), 0);
    add_session_cookie(&req, token);

    http_response_t res;
    http_response_init(&res);

    int rc = httpd_check_admin_privileges(&req, &res);
    TEST_ASSERT_EQUAL_INT(1, rc);

    http_response_free(&res);
}

void test_check_admin_privileges_non_admin_user_returns_zero_and_403(void) {
    g_config.web_auth_enabled = true;

    int64_t uid = 0;
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_user(
        "privviewer", "password123", NULL, USER_ROLE_USER, true, &uid));
    char token[128] = {0};
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_session(
        uid, "127.0.0.1", "GateTest", 3600, token, sizeof(token)));

    http_request_t req;
    http_request_init(&req);
    req.method = HTTP_METHOD_GET;
    safe_strcpy(req.path, "/api/settings", sizeof(req.path), 0);
    safe_strcpy(req.client_ip, "127.0.0.1", sizeof(req.client_ip), 0);
    safe_strcpy(req.user_agent, "GateTest", sizeof(req.user_agent), 0);
    add_session_cookie(&req, token);

    http_response_t res;
    http_response_init(&res);

    int rc = httpd_check_admin_privileges(&req, &res);
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_EQUAL_INT(403, res.status_code);

    http_response_free(&res);
}

void test_sanitize_attachment_filename_removes_path_and_header_bytes(void) {
    char filename[64];
    httpd_sanitize_attachment_filename(
        "/recordings/front door\"\r\nInjected: yes.mp4", filename,
        sizeof(filename));
    TEST_ASSERT_EQUAL_STRING("front_door___Injected__yes.mp4", filename);

    httpd_sanitize_attachment_filename(NULL, filename, sizeof(filename));
    TEST_ASSERT_EQUAL_STRING("", filename);
}

void test_go2rtc_hls_session_is_ip_bound_when_auth_is_disabled_and_followups_do_not_use_filename_as_camera(void) {
    g_config.web_auth_enabled = false;
    stream_config_t stream;
    memset(&stream, 0, sizeof(stream));
    safe_strcpy(stream.name, "media-cache-camera", sizeof(stream.name), 0);
    safe_strcpy(stream.url, "rtsp://camera/live", sizeof(stream.url), 0);
    stream.enabled = true;
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&stream));

    http_request_t manifest_req;
    http_request_init(&manifest_req);
    safe_strcpy(manifest_req.method_str, "GET", sizeof(manifest_req.method_str), 0);
    safe_strcpy(manifest_req.path, "/go2rtc/api/stream.m3u8",
                sizeof(manifest_req.path), 0);
    safe_strcpy(manifest_req.query_string, "src=media-cache-camera",
                sizeof(manifest_req.query_string), 0);
    safe_strcpy(manifest_req.client_ip, "192.0.2.10",
                sizeof(manifest_req.client_ip), 0);
    http_response_t manifest_res;
    http_response_init(&manifest_res);
    TEST_ASSERT_TRUE(go2rtc_proxy_authorize_request(&manifest_req,
                                                     &manifest_res));
    const char *manifest =
        "#EXTM3U\n/api/hls/playlist.m3u8?id=unit-session-1\n";
    go2rtc_proxy_capture_hls_sessions(&manifest_req, manifest,
                                       strlen(manifest));

    http_request_t segment_req;
    http_request_init(&segment_req);
    safe_strcpy(segment_req.method_str, "GET", sizeof(segment_req.method_str), 0);
    safe_strcpy(segment_req.path, "/go2rtc/api/hls/segment.m4s",
                sizeof(segment_req.path), 0);
    safe_strcpy(segment_req.query_string, "id=unit-session-1",
                sizeof(segment_req.query_string), 0);
    safe_strcpy(segment_req.client_ip, "192.0.2.10",
                sizeof(segment_req.client_ip), 0);
    http_response_t segment_res;
    http_response_init(&segment_res);
    TEST_ASSERT_TRUE(go2rtc_proxy_authorize_request(&segment_req,
                                                     &segment_res));
    TEST_ASSERT_EQUAL_INT(200, segment_res.status_code);

    safe_strcpy(segment_req.client_ip, "192.0.2.11",
                sizeof(segment_req.client_ip), 0);
    TEST_ASSERT_FALSE(go2rtc_proxy_authorize_request(&segment_req,
                                                      &segment_res));
    TEST_ASSERT_EQUAL_INT(403, segment_res.status_code);
    http_response_free(&segment_res);
    http_response_free(&manifest_res);
    TEST_ASSERT_EQUAL_INT(0,
                          delete_stream_config_internal("media-cache-camera",
                                                        true));
}

void test_go2rtc_proxy_only_intercepts_supported_http_paths(void) {
    TEST_ASSERT_TRUE(
        go2rtc_proxy_path_matches("/go2rtc/api/streams"));
    TEST_ASSERT_TRUE(
        go2rtc_proxy_path_matches("/go2rtc/api/reload"));
    TEST_ASSERT_TRUE(
        go2rtc_proxy_path_matches("/go2rtc/api/stream.m3u8"));
    TEST_ASSERT_TRUE(
        go2rtc_proxy_path_matches("/go2rtc/api/hls/segment.m4s"));
    TEST_ASSERT_TRUE(
        go2rtc_proxy_path_matches("/go2rtc/api/frame.jpeg"));

    TEST_ASSERT_TRUE(
        go2rtc_proxy_path_matches("/go2rtc/api/webrtc"));
    TEST_ASSERT_TRUE(go2rtc_proxy_path_matches("/go2rtc/api/ws"));
    TEST_ASSERT_FALSE(
        go2rtc_proxy_path_matches("/go2rtc/api/streams/private"));
    TEST_ASSERT_FALSE(go2rtc_proxy_path_matches("/go2rtc/"));
    TEST_ASSERT_FALSE(go2rtc_proxy_path_matches(NULL));
}

void test_go2rtc_proxy_rejects_traversal_with_a_valid_viewer_hls_session(void) {
    stream_config_t stream = {0};
    safe_strcpy(stream.name, "proxy-security-camera", sizeof(stream.name), 0);
    safe_strcpy(stream.url, "rtsp://camera/live", sizeof(stream.url), 0);
    stream.enabled = true;
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&stream));
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name(stream.name, &stream));

    int64_t version = 0, next_version = 0, user_id = 0;
    TEST_ASSERT_EQUAL_INT(0, db_authorization_get_policy_version(&version));
    authorization_role_t role = {0};
    safe_strcpy(role.name, "Proxy live-only regression", sizeof(role.name), 0);
    role.action_mask = authorization_action_bit(AUTHZ_LIVE_VIEW);
    TEST_ASSERT_EQUAL_INT(0, db_authorization_role_create(&role, version, &next_version));
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_user("proxyviewer", "password123", NULL,
                                               USER_ROLE_VIEWER, true, &user_id));
    authorization_grant_input_t grant = {0};
    safe_strcpy(grant.role_uuid, role.uuid, sizeof(grant.role_uuid), 0);
    safe_strcpy(grant.scope_type, "selector", sizeof(grant.scope_type), 0);
    snprintf(grant.selector_json, sizeof(grant.selector_json),
             "{\"version\":1,\"expression\":{\"op\":\"camera_uuid\","
             "\"values\":[\"%s\"]}}", stream.camera_uuid);
    TEST_ASSERT_EQUAL_INT(0, db_authorization_get_policy_version(&version));
    TEST_ASSERT_EQUAL_INT(0, db_authorization_replace_user_policy(
        user_id, "policy", &grant, 1, version, &next_version));
    char token[64], cookie[96];
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_session(user_id, "192.0.2.20",
                                                 "TestAgent", 3600, token, sizeof(token)));
    snprintf(cookie, sizeof(cookie), "session=%s", token);

    http_request_t req;
    http_request_init(&req);
    safe_strcpy(req.client_ip, "192.0.2.20", sizeof(req.client_ip), 0);
    safe_strcpy(req.method_str, "GET", sizeof(req.method_str), 0);
    safe_strcpy(req.path, "/go2rtc/api/stream.m3u8", sizeof(req.path), 0);
    safe_strcpy(req.query_string, "src=proxy-security-camera", sizeof(req.query_string), 0);
    add_header(&req, "Cookie", cookie);
    http_response_t res;
    http_response_init(&res);
    TEST_ASSERT_TRUE(go2rtc_proxy_authorize_request(&req, &res));
    const char manifest[] = "#EXTM3U\nhls/playlist.m3u8?id=security-viewer-session\n";
    go2rtc_proxy_capture_hls_sessions(&req, manifest, sizeof(manifest) - 1);

    const char *live_paths[] = {"/go2rtc/api/webrtc", "/go2rtc/api/ws", "/go2rtc/api/stream.m3u8"};
    for (int i = 0; i < 3; i++) {
        strcpy(req.path, live_paths[i]);
        strcpy(req.method_str, i == 0 ? "POST" : "GET");
        strcpy(req.query_string, "src=proxy-security-camera");
        TEST_ASSERT_TRUE(go2rtc_proxy_authorize_request(&req, &res));
        strcpy(req.query_string, i == 2 ? "src=proxy-security-camera_sub&mp4=flac&video"
                                       : "src=proxy-security-camera_sub");
        TEST_ASSERT_TRUE(go2rtc_proxy_authorize_request(&req, &res));
        TEST_ASSERT_EQUAL_INT(200, res.status_code);
    }

    stream_config_t denied = stream;
    denied.camera_uuid[0] = '\0';
    safe_strcpy(denied.name, "proxy-other-camera", sizeof(denied.name), 0);
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&denied));
    safe_strcpy(req.query_string, "src=proxy-other-camera", sizeof(req.query_string), 0);
    TEST_ASSERT_FALSE(go2rtc_proxy_authorize_request(&req, &res));
    TEST_ASSERT_EQUAL_INT(403, res.status_code);
    http_response_free(&res);
    http_response_init(&res);
    safe_strcpy(req.query_string, "src=proxy-other-camera_sub", sizeof(req.query_string), 0);
    TEST_ASSERT_FALSE(go2rtc_proxy_authorize_request(&req, &res));
    TEST_ASSERT_EQUAL_INT(403, res.status_code);
    http_response_free(&res);
    http_response_init(&res);

    // An actual camera ending in _sub must not inherit a different camera's grant.
    safe_strcpy(denied.name, "proxy-security-camera_sub", sizeof(denied.name), 0);
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&denied));
    safe_strcpy(req.query_string, "src=proxy-security-camera_sub", sizeof(req.query_string), 0);
    for (int i = 0; i < 3; i++) {
        strcpy(req.path, live_paths[i]);
        strcpy(req.method_str, i == 0 ? "POST" : "GET");
        TEST_ASSERT_FALSE(go2rtc_proxy_authorize_request(&req, &res));
        TEST_ASSERT_EQUAL_INT(403, res.status_code);
        http_response_free(&res);
        http_response_init(&res);
    }
    TEST_ASSERT_EQUAL_INT(0, delete_stream_config_internal("proxy-other-camera", true));
    TEST_ASSERT_EQUAL_INT(0, delete_stream_config_internal("proxy-security-camera_sub", true));
    safe_strcpy(req.method_str, "GET", sizeof(req.method_str), 0);
    safe_strcpy(req.path, "/go2rtc/api/streams", sizeof(req.path), 0);
    TEST_ASSERT_FALSE(go2rtc_proxy_authorize_request(&req, &res));
    TEST_ASSERT_EQUAL_INT(403, res.status_code);
    http_response_free(&res);
    safe_strcpy(req.query_string, "id=security-viewer-session", sizeof(req.query_string), 0);
    const char *media_paths[] = {
        "/go2rtc/api/hls/playlist.m3u8", "/go2rtc/api/hls/init.mp4",
        "/go2rtc/api/hls/segment.ts", "/go2rtc/api/hls/segment.m4s"
    };
    for (size_t i = 0; i < sizeof(media_paths) / sizeof(media_paths[0]); i++) {
        safe_strcpy(req.path, media_paths[i], sizeof(req.path), 0);
        http_response_init(&res);
        TEST_ASSERT_TRUE_MESSAGE(go2rtc_proxy_authorize_request(&req, &res), media_paths[i]);
        http_response_free(&res);
    }
    const char *attack_paths[] = {
        "/go2rtc/api/hls/../streams", "/go2rtc/api/hls/../config",
        "/go2rtc/api/hls/../restart", "/go2rtc/api/hls/../reload",
        "/go2rtc/api/hls/%2e%2e/streams", "/go2rtc/api/hls/%2E%2E%2Fconfig",
        "/go2rtc/api/hls/..%2fstreams", "/go2rtc/api/hls/.%2e/streams",
        "/go2rtc/api/hls/segment.ts/../../streams",
        "/go2rtc/api/hls//../streams", "/go2rtc/api/hls/./segment.ts",
        "/go2rtc/api/hls/segment.ts%2f..%2f..%2fconfig",
        "/go2rtc/api/stream.m3u8/../streams", "/go2rtc/api/frame.jpeg/../config",
        "/go2rtc/api/hls/segment.ts#fragment", "/go2rtc/api/hls/segment.ts?extra=1"
    };
    const char *methods[] = {"GET", "POST", "PUT", "DELETE"};
    for (size_t i = 0; i < sizeof(attack_paths) / sizeof(attack_paths[0]); i++) {
        TEST_ASSERT_FALSE_MESSAGE(go2rtc_proxy_path_matches(attack_paths[i]), attack_paths[i]);
        safe_strcpy(req.path, attack_paths[i], sizeof(req.path), 0);
        for (size_t j = 0; j < sizeof(methods) / sizeof(methods[0]); j++) {
            safe_strcpy(req.method_str, methods[j], sizeof(req.method_str), 0);
            http_response_init(&res);
            TEST_ASSERT_FALSE_MESSAGE(go2rtc_proxy_authorize_request(&req, &res), attack_paths[i]);
            TEST_ASSERT_EQUAL_INT(404, res.status_code);
            http_response_free(&res);
        }
    }
    TEST_ASSERT_EQUAL_INT(0, delete_stream_config_internal(stream.name, true));
}

void test_webrtc_proxy_rejects_publishing_and_ambiguous_sources(void) {
    const char *queries[] = {
        "", "src=", "dst=camera", "src=camera&dst=other", "src=camera&src=other",
        "src=camera;src=other", "src=camera#fragment", "src=camera%00other",
        "src=camera%0a", "src=camera%", "src=camera%2", "src=camera%2g",
        "src=camera&video=h264", "src=camera&%73rc=other"
    };
    http_request_t req;
    http_request_init(&req);
    safe_strcpy(req.method_str, "POST", sizeof(req.method_str), 0);
    safe_strcpy(req.path, "/go2rtc/api/webrtc", sizeof(req.path), 0);
    for (size_t i = 0; i < sizeof(queries) / sizeof(queries[0]); i++) {
        safe_strcpy(req.query_string, queries[i], sizeof(req.query_string), 0);
        http_response_t res;
        http_response_init(&res);
        TEST_ASSERT_FALSE_MESSAGE(go2rtc_proxy_authorize_request(&req, &res), queries[i]);
        TEST_ASSERT_EQUAL_INT(400, res.status_code);
        http_response_free(&res);
    }
    strcpy(req.query_string, "src=");
    memset(req.query_string + 4, 'a', MAX_STREAM_NAME);
    req.query_string[4 + MAX_STREAM_NAME] = '\0';
    http_response_t res;
    http_response_init(&res);
    TEST_ASSERT_FALSE(go2rtc_proxy_authorize_request(&req, &res));
    TEST_ASSERT_EQUAL_INT(400, res.status_code);
    http_response_free(&res);
}

void test_go2rtc_proxy_enforces_registered_methods_even_for_admins(void) {
    g_config.web_auth_enabled = false;
    const char *paths[] = {
        "/go2rtc/api/streams", "/go2rtc/api/reload",
        "/go2rtc/api/stream.m3u8", "/go2rtc/api/frame.jpeg",
        "/go2rtc/api/hls/segment.ts", "/go2rtc/api/webrtc",
        "/go2rtc/api/ws"
    };
    const char *allowed_methods[] = {
        "GET", "POST", "GET", "GET", "GET", "POST", "GET"
    };
    const char *methods[] = {"GET", "POST", "PUT", "DELETE", "HEAD", "PATCH", "OPTIONS", ""};
    http_request_t req;
    http_request_init(&req);
    for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
        safe_strcpy(req.path, paths[i], sizeof(req.path), 0);
        const char *allowed = allowed_methods[i];

        safe_strcpy(req.method_str, allowed, sizeof(req.method_str), 0);
        if (strcmp(paths[i], "/go2rtc/api/stream.m3u8") == 0) {
            safe_strcpy(req.query, "src=test", sizeof(req.query), 0);
        } else if (strcmp(paths[i], "/go2rtc/api/hls/segment.ts") == 0) {
            safe_strcpy(req.query, "session=test", sizeof(req.query), 0);
        } else {
            req.query[0] = '\0';
        }
        http_response_t allowed_res;
        http_response_init(&allowed_res);
        TEST_ASSERT_TRUE(go2rtc_proxy_authorize_request(&req, &allowed_res));
        http_response_free(&allowed_res);

        for (size_t j = 0; j < sizeof(methods) / sizeof(methods[0]); j++) {
            if (strcmp(allowed, methods[j]) == 0) continue;
            safe_strcpy(req.method_str, methods[j], sizeof(req.method_str), 0);
            if (strcmp(paths[i], "/go2rtc/api/stream.m3u8") == 0) {
                safe_strcpy(req.query, "src=test", sizeof(req.query), 0);
            } else if (strcmp(paths[i], "/go2rtc/api/hls/segment.ts") == 0) {
                safe_strcpy(req.query, "session=test", sizeof(req.query), 0);
            } else {
                req.query[0] = '\0';
            }
            http_response_t res;
            http_response_init(&res);
            TEST_ASSERT_FALSE(go2rtc_proxy_authorize_request(&req, &res));
            if (strcmp(methods[j], "OPTIONS") == 0) {
                char expected_allow[32];
                snprintf(expected_allow, sizeof(expected_allow), "%s, OPTIONS", allowed);
                TEST_ASSERT_EQUAL_INT(204, res.status_code);
                TEST_ASSERT_EQUAL_STRING(expected_allow, find_response_header(&res, "Allow"));
                TEST_ASSERT_EQUAL_STRING(expected_allow,
                                         find_response_header(&res, "Access-Control-Allow-Methods"));
            } else {
                TEST_ASSERT_EQUAL_INT(405, res.status_code);
                TEST_ASSERT_EQUAL_STRING(allowed, find_response_header(&res, "Allow"));
            }
            http_response_free(&res);
        }
    }
}

/* ================================================================
 * main
 * ================================================================ */

void test_percent_encoded_source_cannot_authorize_a_shorter_camera(void) {
    stream_config_t camera = {0};
    memset(camera.name, 'a', 85);
    strcpy(camera.url, "rtsp://test/live");
    camera.enabled = true;
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&camera));
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name(camera.name, &camera));
    stream_config_t restricted = camera;
    restricted.camera_uuid[0] = '\0';
    strcat(restricted.name, "restricted");
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&restricted));
    int64_t version, next_version, user_id;
    authorization_role_t role = {0};
    strcpy(role.name, "Encoded camera regression");
    role.action_mask = authorization_action_bit(AUTHZ_LIVE_VIEW) |
                       authorization_action_bit(AUTHZ_SNAPSHOT_CREATE);
    TEST_ASSERT_EQUAL_INT(0, db_authorization_get_policy_version(&version));
    TEST_ASSERT_EQUAL_INT(0, db_authorization_role_create(&role, version, &next_version));
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_user("encodedviewer", "password123", NULL,
                                               USER_ROLE_VIEWER, true, &user_id));
    authorization_grant_input_t grant = {0};
    strcpy(grant.role_uuid, role.uuid);
    strcpy(grant.scope_type, "selector");
    snprintf(grant.selector_json, sizeof(grant.selector_json),
             "{\"version\":1,\"expression\":{\"op\":\"camera_uuid\",\"values\":[\"%s\"]}}",
             camera.camera_uuid);
    TEST_ASSERT_EQUAL_INT(0, db_authorization_get_policy_version(&version));
    TEST_ASSERT_EQUAL_INT(0, db_authorization_replace_user_policy(user_id, "policy", &grant, 1,
                                                                 version, &next_version));
    char token[64];
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_session(user_id, "192.0.2.40", "TestAgent", 3600,
                                                   token, sizeof(token)));
    http_request_t req;
    http_request_init(&req);
    strcpy(req.client_ip, "192.0.2.40");
    add_session_cookie(&req, token);
    const char *paths[] = {"/go2rtc/api/frame.jpeg", "/go2rtc/api/stream.m3u8",
                           "/go2rtc/api/ws", "/go2rtc/api/webrtc"};
    for (int i = 0; i < 4; i++) {
        strcpy(req.path, paths[i]);
        strcpy(req.method_str, i == 3 ? "POST" : "GET");
        strcpy(req.query_string, "src=");
        for (int j = 0; j < 85; j++) strcat(req.query_string, "%61");
        http_response_t res;
        http_response_init(&res);
        TEST_ASSERT_TRUE(go2rtc_proxy_authorize_request(&req, &res));
        // Old code authorized the first 255 encoded bytes (85 decoded 'a's)
        // while forwarding the complete restricted camera name to go2rtc.
        strcat(req.query_string, "restricted");
        TEST_ASSERT_FALSE(go2rtc_proxy_authorize_request(&req, &res));
        TEST_ASSERT_EQUAL_INT(403, res.status_code);
        http_response_free(&res);
        http_response_init(&res);
        snprintf(req.query_string, sizeof(req.query_string), "src=%s&src=%s", camera.name, restricted.name);
        TEST_ASSERT_FALSE(go2rtc_proxy_authorize_request(&req, &res));
        TEST_ASSERT_EQUAL_INT(400, res.status_code);
        http_response_free(&res);
    }
    TEST_ASSERT_EQUAL_INT(0, delete_stream_config_internal(camera.name, true));
    TEST_ASSERT_EQUAL_INT(0, delete_stream_config_internal(restricted.name, true));
}

int main(void) {
    int rc;
    char test_db_path[] = "/tmp/lightnvr_test_httpd_utils.XXXXXX";
    int db_fd = mkstemp(test_db_path);
    if (db_fd < 0) {
        perror("mkstemp for test DB failed");
        return 1;
    }
    close(db_fd);

    rc = init_database(test_db_path);
    if (rc != 0) {
        fprintf(stderr, "init_database failed: %d\n", rc);
        unlink(test_db_path);
        return 1;
    }

    rc = db_auth_init();
    if (rc != 0) {
        fprintf(stderr, "db_auth_init failed: %d\n", rc);
        shutdown_database();
        unlink(test_db_path);
        return 1;
    }

    UNITY_BEGIN();
    RUN_TEST(test_parse_json_valid_body);
    RUN_TEST(test_parse_json_valid_body_without_nul_terminator);
    RUN_TEST(test_parse_json_ignores_bytes_beyond_body_len);
    RUN_TEST(test_parse_json_rejects_truncated_body);
    RUN_TEST(test_parse_json_invalid_body_returns_null);
    RUN_TEST(test_parse_json_null_request_returns_null);
    RUN_TEST(test_parse_json_empty_body_returns_null);
    RUN_TEST(test_basic_auth_valid_credentials);
    RUN_TEST(test_basic_auth_no_header_returns_error);
    RUN_TEST(test_basic_auth_wrong_scheme_returns_error);
    RUN_TEST(test_basic_auth_null_params_returns_error);
    RUN_TEST(test_get_api_key_prefers_x_api_key_header);
    RUN_TEST(test_get_api_key_supports_bearer_token);
    RUN_TEST(test_get_api_key_returns_error_when_missing);
    RUN_TEST(test_get_effective_client_ip_uses_peer_by_default);
    RUN_TEST(test_get_effective_client_ip_uses_forwarded_for_from_trusted_proxy);
    RUN_TEST(test_get_effective_client_ip_uses_forwarded_for_from_comma_separated_trusted_proxies);
    RUN_TEST(test_get_effective_client_ip_ignores_forwarded_for_from_untrusted_proxy);
    RUN_TEST(test_get_effective_client_ip_stops_at_untrusted_intermediary);
    RUN_TEST(test_get_session_token_valid_cookie);
    RUN_TEST(test_get_session_token_cookie_with_other_fields);
    RUN_TEST(test_get_session_token_no_cookie_header_returns_error);
    RUN_TEST(test_get_session_token_no_session_key_returns_error);
    RUN_TEST(test_get_cookie_value_extracts_named_cookie);
    RUN_TEST(test_get_cookie_value_returns_error_for_missing_cookie);
    RUN_TEST(test_auth_cookie_helpers_add_and_clear_expected_headers);
    RUN_TEST(test_auth_cookies_are_secure_only_while_https_is_on);
    RUN_TEST(test_trusted_device_cookie_helpers_honor_lifetime_setting);
    RUN_TEST(test_is_demo_mode_false_by_default);
    RUN_TEST(test_is_demo_mode_true_when_set);
    RUN_TEST(test_get_authenticated_user_auth_disabled_returns_admin);
    RUN_TEST(test_get_authenticated_user_null_params_returns_zero);
    RUN_TEST(test_get_authenticated_user_allows_basic_auth_from_allowed_ip);
    RUN_TEST(test_get_authenticated_user_rejects_basic_auth_from_disallowed_ip);
    RUN_TEST(test_get_authenticated_user_rejects_session_from_disallowed_ip);
    RUN_TEST(test_get_authenticated_user_allows_api_key_from_trusted_forwarded_ip);
    RUN_TEST(test_get_authenticated_user_rejects_api_key_with_spoofed_forwarded_ip_from_untrusted_proxy);
    RUN_TEST(test_required_password_change_restricts_password_auth_but_not_api_keys_or_demo);
    RUN_TEST(test_forced_password_handler_verifies_current_password_clears_flag_and_session);
    RUN_TEST(test_login_enforces_mfa_before_required_password_change_and_verify_recovers_it);
    RUN_TEST(test_check_admin_privileges_auth_disabled_returns_one);
    RUN_TEST(test_check_admin_privileges_no_auth_returns_zero);
    RUN_TEST(test_check_admin_privileges_admin_user_returns_one);
    RUN_TEST(test_check_admin_privileges_non_admin_user_returns_zero_and_403);
    RUN_TEST(test_sanitize_attachment_filename_removes_path_and_header_bytes);
    RUN_TEST(test_go2rtc_hls_session_is_ip_bound_when_auth_is_disabled_and_followups_do_not_use_filename_as_camera);
    RUN_TEST(test_go2rtc_proxy_only_intercepts_supported_http_paths);
    RUN_TEST(test_go2rtc_proxy_rejects_traversal_with_a_valid_viewer_hls_session);
    RUN_TEST(test_webrtc_proxy_rejects_publishing_and_ambiguous_sources);
    RUN_TEST(test_go2rtc_proxy_enforces_registered_methods_even_for_admins);
    RUN_TEST(test_percent_encoded_source_cannot_authorize_a_shorter_camera);
    int result = UNITY_END();
    shutdown_database();
    unlink(test_db_path);
    return result;
}
