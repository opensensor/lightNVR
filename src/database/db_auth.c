/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2025-2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#define _GNU_SOURCE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdatomic.h>
#include <pthread.h>
#include <time.h>
#include <sqlite3.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <ctype.h>
#include <unistd.h>
#include <sys/time.h>
#include <arpa/inet.h>

#include "database/db_auth.h"
#include "database/db_system_settings.h"
#include "core/totp.h"
#include "database/db_authorization.h"
#include "database/db_core.h"
#include "database/db_schema_cache.h"  // For cached_column_exists
#include "core/logger.h"
#include "core/config.h"
#include "utils/strings.h"
#include "utils/setup_token.h"
#include "utils/secrets_crypto.h"

// For password hashing
#include <mbedtls/sha256.h>
#include <mbedtls/md.h>
#include <mbedtls/entropy.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/pkcs5.h>
#include <mbedtls/platform_util.h>

// Salt length for password hashing
#define SALT_LENGTH 16
#define SHA256_DIGEST_LENGTH 32

// Default session expiry time (7 days)
#define DEFAULT_SESSION_EXPIRY 604800

// Default trusted device expiry time (30 days)
#define DEFAULT_TRUSTED_DEVICE_EXPIRY 2592000

// Role names
static const char *role_names[] = {
    "admin",
    "user",
    "viewer",
    "api"
};

static int default_session_absolute_expiry_seconds(void) {
    int64_t seconds = (int64_t)g_config.auth_absolute_timeout_hours * 3600;
    if (seconds <= 0) {
        return DEFAULT_SESSION_EXPIRY;
    }
    if (seconds > INT32_MAX) {
        return INT32_MAX;
    }
    return (int)seconds;
}

static int default_session_idle_expiry_seconds(void) {
    int64_t seconds = (int64_t)g_config.auth_timeout_hours * 3600;
    if (seconds <= 0) {
        return DEFAULT_SESSION_EXPIRY;
    }
    if (seconds > INT32_MAX) {
        return INT32_MAX;
    }
    return (int)seconds;
}

static int default_trusted_device_expiry_seconds(void) {
    int64_t seconds = (int64_t)g_config.trusted_device_days * 86400;
    if (seconds <= 0) {
        return DEFAULT_TRUSTED_DEVICE_EXPIRY;
    }
    if (seconds > INT32_MAX) {
        return INT32_MAX;
    }
    return (int)seconds;
}

static bool should_refresh_session_tracking(time_t now, time_t last_activity_at, time_t idle_expires_at) {
    const time_t refresh_interval = 60;

    if (last_activity_at <= 0) {
        return true;
    }
    if (now - last_activity_at >= refresh_interval) {
        return true;
    }
    if (idle_expires_at <= now + refresh_interval) {
        return true;
    }

    return false;
}

static bool tracking_value_differs(const char *stored_value, const char *current_value) {
    if (!current_value) {
        return false;
    }

    const char *normalized_stored = stored_value ? stored_value : "";
    return strcmp(normalized_stored, current_value) != 0;
}

static int parse_cidr_entry(const char *cidr, int *family, unsigned char *network, int *prefix_len) {
    if (!cidr || !family || !network || !prefix_len) {
        return -1;
    }

    char entry[INET6_ADDRSTRLEN + 5];
    if (strlen(cidr) >= sizeof(entry)) {
        return -1;
    }
    safe_strcpy(entry, cidr, sizeof(entry), 0);

    char *trimmed = trim_ascii_whitespace(entry);
    if (!trimmed || trimmed[0] == '\0') {
        return -1;
    }

    char *slash = strrchr(trimmed, '/');
    char *address = NULL; /* assigned in if/else below */
    long prefix = -1;

    if (slash) {
        if (slash == trimmed || slash[1] == '\0') {
            return -1;
        }

        *slash = '\0';
        address = trim_ascii_whitespace(trimmed);
        char *prefix_text = trim_ascii_whitespace(slash + 1);
        if (!address || address[0] == '\0' || !prefix_text || prefix_text[0] == '\0') {
            return -1;
        }

        char *endptr = NULL;
        prefix = strtol(prefix_text, &endptr, 10);
        if (endptr == prefix_text || *endptr != '\0') {
            return -1;
        }
    } else {
        address = trim_ascii_whitespace(trimmed);
        if (!address || address[0] == '\0') {
            return -1;
        }
    }

    if (inet_pton(AF_INET, address, network) == 1) {
        if (!slash) {
            prefix = 32;
        } else if (prefix < 0 || prefix > 32) {
            return -1;
        }
        *family = AF_INET;
        *prefix_len = (int)prefix;
        return 0;
    }

    if (inet_pton(AF_INET6, address, network) == 1) {
        if (!slash) {
            prefix = 128;
        } else if (prefix < 0 || prefix > 128) {
            return -1;
        }
        *family = AF_INET6;
        *prefix_len = (int)prefix;
        return 0;
    }

    return -1;
}

static int normalize_allowed_login_cidrs(const char *allowed_login_cidrs,
                                         char *normalized,
                                         size_t normalized_size,
                                         bool *has_entries) {
    if (!normalized || normalized_size == 0 || !has_entries) {
        return -1;
    }

    normalized[0] = '\0';
    *has_entries = false;

    if (!allowed_login_cidrs) {
        return 0;
    }

    if (strlen(allowed_login_cidrs) >= USER_ALLOWED_LOGIN_CIDRS_MAX) {
        return -1;
    }

    char input[USER_ALLOWED_LOGIN_CIDRS_MAX];
    safe_strcpy(input, allowed_login_cidrs, sizeof(input), 0);

    char *saveptr = NULL;
    for (char *token = strtok_r(input, ",\n", &saveptr);
         token != NULL;
         token = strtok_r(NULL, ",\n", &saveptr)) {
        char *trimmed = trim_ascii_whitespace(token);
        if (!trimmed || trimmed[0] == '\0') {
            continue;
        }

        int family = 0;
        int prefix_len = 0;
        unsigned char network[sizeof(struct in6_addr)] = {0};
        if (parse_cidr_entry(trimmed, &family, network, &prefix_len) != 0) {
            (void)family;
            (void)prefix_len;
            return -1;
        }

        char address_text[INET6_ADDRSTRLEN] = {0};
        if (!inet_ntop(family, network, address_text, sizeof(address_text))) {
            return -1;
        }

        char normalized_entry[INET6_ADDRSTRLEN + 5] = {0};
        int written = snprintf(normalized_entry, sizeof(normalized_entry), "%s/%d", address_text, prefix_len);
        if (written < 0 || (size_t)written >= sizeof(normalized_entry)) {
            return -1;
        }

        size_t current_len = strlen(normalized);
        size_t token_len = (size_t)written;
        size_t separator_len = *has_entries ? 1 : 0;
        if (current_len + separator_len + token_len + 1 > normalized_size) {
            return -1;
        }

        if (*has_entries) {
            normalized[current_len++] = '\n';
            normalized[current_len] = '\0';
        }

        memcpy(normalized + current_len, normalized_entry, token_len + 1);
        *has_entries = true;
    }

    return 0;
}

static bool ip_matches_cidr(const char *client_ip, const char *cidr) {
    if (!client_ip || !cidr) {
        return false;
    }

    unsigned char ip[sizeof(struct in6_addr)] = {0};
    int ip_family = 0;
    if (inet_pton(AF_INET, client_ip, ip) == 1) {
        ip_family = AF_INET;
    } else if (inet_pton(AF_INET6, client_ip, ip) == 1) {
        ip_family = AF_INET6;
    } else {
        return false;
    }

    unsigned char network[sizeof(struct in6_addr)] = {0};
    int cidr_family = 0;
    int prefix_len = 0;
    if (parse_cidr_entry(cidr, &cidr_family, network, &prefix_len) != 0 || cidr_family != ip_family) {
        return false;
    }

    int full_bytes = prefix_len / 8;
    int remaining_bits = prefix_len % 8;
    if (full_bytes > 0 && memcmp(ip, network, (size_t)full_bytes) != 0) {
        return false;
    }

    if (remaining_bits == 0) {
        return true;
    }

    unsigned char mask = (unsigned char)(0xFFu << (8 - remaining_bits));
    return (ip[full_bytes] & mask) == (network[full_bytes] & mask);
}

static int prepare_user_lookup_stmt(sqlite3 *db, const char *where_clause, sqlite3_stmt **stmt) {
    if (!db || !where_clause || !stmt) {
        return SQLITE_MISUSE;
    }

    bool has_totp = cached_column_exists("users", "totp_enabled");
    bool has_allowed_login_cidrs = cached_column_exists("users", "allowed_login_cidrs");
    bool has_authorization_mode = cached_column_exists("users", "authorization_mode");
    bool has_must_change_password = cached_column_exists("users", "must_change_password");

    char sql[768];
    int written = snprintf(sql, sizeof(sql),
                           "SELECT id, username, email, role, api_key, created_at, "
                           "updated_at, last_login, is_active, password_change_locked, %s, %s, %s, %s "
                           "FROM users %s;",
                           has_must_change_password ? "must_change_password" : "0",
                           has_totp ? "totp_enabled" : "0",
                           has_allowed_login_cidrs ? "allowed_login_cidrs" : "NULL",
                           has_authorization_mode ? "authorization_mode" : "'legacy'",
                           where_clause);
    if (written < 0 || (size_t)written >= sizeof(sql)) {
        return SQLITE_TOOBIG;
    }

    return sqlite3_prepare_v2(db, sql, -1, stmt, NULL);
}

static void populate_user_from_stmt(sqlite3_stmt *stmt, user_t *user) {
    memset(user, 0, sizeof(*user));

    user->id = sqlite3_column_int64(stmt, 0);
    safe_strcpy(user->username, (const char *)sqlite3_column_text(stmt, 1), sizeof(user->username), 0);

    const char *email = (const char *)sqlite3_column_text(stmt, 2);
    if (email) {
        safe_strcpy(user->email, email, sizeof(user->email), 0);
    }

    user->role = (user_role_t)sqlite3_column_int(stmt, 3);

    const char *api_key = (const char *)sqlite3_column_text(stmt, 4);
    if (api_key) {
        safe_strcpy(user->api_key, api_key, sizeof(user->api_key), 0);
    }

    user->created_at = sqlite3_column_int64(stmt, 5);
    user->updated_at = sqlite3_column_int64(stmt, 6);
    user->last_login = sqlite3_column_int64(stmt, 7);
    user->is_active = sqlite3_column_int(stmt, 8) != 0;
    user->password_change_locked = sqlite3_column_int(stmt, 9) != 0;
    user->must_change_password = sqlite3_column_int(stmt, 10) != 0;
    user->totp_enabled = sqlite3_column_int(stmt, 11) != 0;

    const char *allowed_login_cidrs = (const char *)sqlite3_column_text(stmt, 12);
    if (allowed_login_cidrs && allowed_login_cidrs[0] != '\0') {
        safe_strcpy(user->allowed_login_cidrs, allowed_login_cidrs, sizeof(user->allowed_login_cidrs), 0);
        user->has_login_cidr_restriction = true;
    }

    const char *authorization_mode = (const char *)sqlite3_column_text(stmt, 13);
    safe_strcpy(user->authorization_mode,
                authorization_mode ? authorization_mode : "legacy",
                sizeof(user->authorization_mode), 0);
}

/**
 * Generate a random string
 *
 * @param buffer Buffer to store the random string
 * @param length Length of the random string
 * @return 0 on success, non-zero on failure
 */
static int generate_random_string(char *buffer, size_t length) {
    const char charset[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";

    // Initialize mbedTLS entropy and random number generator
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context ctr_drbg;

    mbedtls_entropy_init(&entropy);
    mbedtls_ctr_drbg_init(&ctr_drbg);

    // Seed the random number generator
    if (mbedtls_ctr_drbg_seed(&ctr_drbg, mbedtls_entropy_func, &entropy,
                              (const unsigned char *)"lightnvr", 8) != 0) {
        log_error("Failed to seed random number generator");
        mbedtls_ctr_drbg_free(&ctr_drbg);
        mbedtls_entropy_free(&entropy);
        return -1;
    }

    // Generate random bytes
    unsigned char random_bytes[length];
    if (mbedtls_ctr_drbg_random(&ctr_drbg, random_bytes, length) != 0) {
        log_error("Failed to generate random bytes");
        mbedtls_ctr_drbg_free(&ctr_drbg);
        mbedtls_entropy_free(&entropy);
        return -1;
    }

    // Convert to alphanumeric characters
    for (size_t i = 0; i < length; i++) {
        buffer[i] = charset[random_bytes[i] % (sizeof(charset) - 1)];
    }

    buffer[length] = '\0';

    // Clean up
    mbedtls_ctr_drbg_free(&ctr_drbg);
    mbedtls_entropy_free(&entropy);

    return 0;
}

/**
 * Hash a password with a salt using PBKDF2
 *
 * @param password Password to hash
 * @param salt Salt to use for hashing
 * @param salt_length Length of the salt
 * @param hash Buffer to store the hash
 * @param hash_length Length of the hash buffer
 * @return 0 on success, non-zero on failure
 */
static int hash_password(const char *password, const unsigned char *salt, size_t salt_length,
                        unsigned char *hash, size_t hash_length) {
    // Use mbedTLS to implement PBKDF2 with SHA-256
    mbedtls_md_context_t ctx;
    const mbedtls_md_info_t *md_info;

    mbedtls_md_init(&ctx);
    md_info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);

    if (md_info == NULL) {
        log_error("Failed to get SHA-256 info");
        return -1;
    }

    if (mbedtls_md_setup(&ctx, md_info, 1) != 0) {
        log_error("Failed to set up message digest context");
        mbedtls_md_free(&ctx);
        return -1;
    }

    // Perform PBKDF2 key derivation
    if (mbedtls_pkcs5_pbkdf2_hmac(&ctx,
                                 (const unsigned char *)password, strlen(password),
                                 salt, salt_length,
                                 10000, // iterations
                                 hash_length, hash) != 0) {
        log_error("Failed to hash password");
        mbedtls_md_free(&ctx);
        return -1;
    }

    mbedtls_md_free(&ctx);
    return 0;
}

/**
 * Convert binary data to hexadecimal string
 *
 * @param data Binary data
 * @param data_length Length of the binary data
 * @param hex Buffer to store the hexadecimal string
 * @param hex_length Length of the hex buffer
 * @return 0 on success, non-zero on failure
 */
static int bin_to_hex(const unsigned char *data, size_t data_length,
                     char *hex, size_t hex_length) {
    if (hex_length < data_length * 2 + 1) {
        log_error("Hex buffer too small");
        return -1;
    }

    for (size_t i = 0; i < data_length; i++) {
        snprintf(hex + i * 2, 3, "%02x", data[i]);
    }

    return 0;
}

static int hash_token_identifier(const char *token, char *token_hash, size_t token_hash_size) {
    if (!token || token[0] == '\0') {
        return -1;
    }
    if (!token_hash || token_hash_size < (SHA256_DIGEST_LENGTH * 2 + 1)) {
        log_error("Token hash buffer too small");
        return -1;
    }

    unsigned char digest[SHA256_DIGEST_LENGTH];
    mbedtls_sha256((const unsigned char *)token, strlen(token), digest, 0);

    return bin_to_hex(digest, SHA256_DIGEST_LENGTH, token_hash, token_hash_size);
}

/**
 * Convert hexadecimal string to binary data
 *
 * @param hex Hexadecimal string
 * @param data Buffer to store the binary data
 * @param data_length Length of the data buffer
 * @return 0 on success, non-zero on failure
 */
static int hex_to_bin(const char *hex, unsigned char *data, size_t data_length) {
    size_t hex_length = strlen(hex);

    if (hex_length / 2 > data_length) {
        log_error("Data buffer too small");
        return -1;
    }

    for (size_t i = 0; i < hex_length; i += 2) {
        const char byte[3] = {hex[i], hex[i + 1], '\0'};
        data[i / 2] = (unsigned char)strtol(byte, NULL, 16);
    }

    return 0;
}

/**
 * Check whether any user exists. Shared with the setup gate and the web layer.
 */
static int users_exist_on(sqlite3 *db) {
    if (!db) {
        return -1;
    }
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db, "SELECT 1 FROM users LIMIT 1;", -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare users existence check: %s", sqlite3_errmsg(db));
        return -1;
    }
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc == SQLITE_ROW) {
        return 1;
    }
    if (rc == SQLITE_DONE) {
        return 0;
    }
    log_error("Failed to query users table");
    return -1;
}

int db_auth_users_exist(void) {
    return users_exist_on(get_db_handle());
}

/* -1 until bootstrap has established the state, then 0 or 1. */
static atomic_int g_users_exist = -1;
static pthread_mutex_t g_users_exist_mutex = PTHREAD_MUTEX_INITIALIZER;

/* Call after the change that may have altered the answer has been committed.
 * The mutex keeps the query and the store together, so the last writer always
 * publishes the latest state. */
static void refresh_users_exist(void) {
    pthread_mutex_lock(&g_users_exist_mutex);
    atomic_store(&g_users_exist, db_auth_users_exist());
    pthread_mutex_unlock(&g_users_exist_mutex);
}

/* Inside an open transaction the change may still be rolled back, so publish
 * "unknown" and let readers query until the next committed change. */
static void users_changed(sqlite3 *db) {
    if (sqlite3_get_autocommit(db)) refresh_users_exist();
    else {
        pthread_mutex_lock(&g_users_exist_mutex);
        atomic_store(&g_users_exist, -1);
        pthread_mutex_unlock(&g_users_exist_mutex);
    }
}

int db_auth_users_exist_cached(void) {
    int state = atomic_load(&g_users_exist);
    if (state >= 0) return state;

    /* Unknown after a change inside a transaction, or a read error. Ask through
     * a private connection: the shared one may be held by a slow writer, and it
     * also sees changes that can still be rolled back. */
    sqlite3 *reader = NULL;
    if (db_open_readonly_connection(&reader) != 0) return -1;
    sqlite3_busy_timeout(reader, 1000);
    pthread_mutex_lock(&g_users_exist_mutex);
    /* Keep the answer only if no transaction is open that could change it. */
    sqlite3 *db = get_db_handle();
    bool settled = db && sqlite3_get_autocommit(db);
    state = users_exist_on(reader);
    if (settled && state >= 0) atomic_store(&g_users_exist, state);
    pthread_mutex_unlock(&g_users_exist_mutex);
    db_close_readonly_connection(reader);
    return state;
}

bool db_auth_password_is_common(const char *password) {
    /* Only entries that satisfy the 8-byte minimum matter here. */
    static const char *const common[] = {
        "password", "password1", "password12", "password123", "password1234",
        "passw0rd", "p@ssw0rd", "p@ssword", "12345678", "123456789",
        "1234567890", "87654321", "123123123", "abc12345", "abcd1234",
        "qwerty12", "qwerty123", "qwertyuiop", "1q2w3e4r", "1qaz2wsx",
        "iloveyou", "letmein1", "letmein123", "welcome1", "welcome123",
        "changeme", "changeme1", "changeme123", "default1", "security",
        "admin123", "admin1234", "admin12345", "adminadmin", "administrator",
        "lightnvr", "lightnvr1", "lightnvr123", "camera123", "surveillance",
    };
    if (!password || password[0] == '\0') return true;
    if (strspn(password, (const char[]){password[0], '\0'}) == strlen(password)) return true;
    for (size_t i = 0; i < sizeof(common) / sizeof(common[0]); i++) {
        if (strcasecmp(password, common[i]) == 0) return true;
    }
    return false;
}

/**
 * Whether bootstrap must leave administrators alone. A row named "admin" counts
 * even when disabled or demoted: that is a deliberate operator choice.
 *
 * @return 1 if present, 0 if absent, -1 on error
 */
static int administrator_exists(sqlite3 *db) {
    sqlite3_stmt *stmt = NULL;
    if (!db || sqlite3_prepare_v2(db,
            "SELECT EXISTS(SELECT 1 FROM users WHERE (role = ? AND is_active = 1) "
            "OR username = 'admin');", -1, &stmt, NULL) != SQLITE_OK) {
        log_error("Failed to prepare administrator check");
        return -1;
    }
    sqlite3_bind_int(stmt, 1, USER_ROLE_ADMIN);
    int result = sqlite3_step(stmt) == SQLITE_ROW ? sqlite3_column_int(stmt, 0) : -1;
    sqlite3_finalize(stmt);
    return result;
}

static int issue_setup_token(bool recovery) {
    /* A restored or emptied users table can leave an old wizard flag. With
     * accounts present the install is provisioned, so keep the wizard closed:
     * recovery is offered on the login page instead. */
    if (db_is_setup_complete() != recovery &&
        db_set_system_setting("setup_complete", recovery ? "1" : "0") != 0)
        return -1;
    if (setup_token_active()) {
        log_info("Setup is pending; a setup token was already issued this process lifetime");
        return 0;
    }
    char token[SETUP_TOKEN_STRING_SIZE];
    if (setup_token_generate(token) != 0) {
        log_error("FATAL: could not generate the one-time setup token; "
                  "refusing to create a default administrator credential");
        return -1;
    }
    log_always("********************************************************");
    log_always(recovery
        ? "***  No administrator account - recovery available      ***"
        : "***  Fresh install detected - setup required            ***");
    log_always("***  One-time setup token (valid until restart):       ***");
    log_always("***    %s", token);
    log_always(recovery
        ? "***  Use it at /login.html to create an administrator   ***"
        : "***  Complete setup at / with this token                ***");
    log_always("********************************************************");
    mbedtls_platform_zeroize(token, sizeof(token));
    return 0;
}

/**
 * Initialize the authentication system
 */
static int bootstrap_admin_locked(void) {
    log_info("Initializing authentication system");

    int users_exist = db_auth_users_exist();
    int admin_exists = administrator_exists(get_db_handle());
    if (users_exist < 0 || admin_exists < 0) {
        log_error("Failed to check existing accounts during bootstrap");
        return -1;
    }
    if (admin_exists) {
        // An operator may have renamed the original administrator.
        setup_token_clear();
        return 0;
    }

    // No administrator. Never create one with a guessable credential: without a
    // configured password, issue a one-time setup token that /api/setup/complete
    // exchanges for an account with an operator-chosen password.
    bool use_config_password = g_config.web_password[0] != '\0';
    if (strcmp(g_config.web_password, "admin") == 0) {
        // Older Docker images wrote this value into the persistent config.
        log_warn("Ignoring the legacy default [web] password; remove it from the configuration");
        use_config_password = false;
    }
    if (!use_config_password) return issue_setup_token(users_exist == 1);
    if (db_auth_password_is_common(g_config.web_password))
        log_warn("The configured [web] password is easily guessed; change it after signing in");

    sqlite3 *db = get_db_handle();
    if (!db || sqlite3_exec(db, "BEGIN IMMEDIATE;", NULL, NULL, NULL) != SQLITE_OK) {
        log_error("Failed to begin default administrator creation transaction");
        return -1;
    }

    int64_t admin_user_id = 0;
    int rc = db_auth_create_user("admin", g_config.web_password, NULL, USER_ROLE_ADMIN,
                             true, &admin_user_id);
    if (rc != 0) {
        sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
        log_error("Failed to create default admin user");
        return -1;
    }

    if (sqlite3_exec(db, "COMMIT;", NULL, NULL, NULL) != SQLITE_OK) {
        log_error("Failed to commit default administrator creation: %s",
                  sqlite3_errmsg(db));
        sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
        return -1;
    }

    setup_token_clear();
    log_info("Created administrator with the configured password");
    return 0;
}

int db_auth_complete_setup(const char *token, const char *password, int64_t *admin_id) {
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    if (!db || !mutex || !password || !admin_id) return -1;

    // Serialize competing submissions and keep the token usable on rollback.
    pthread_mutex_lock(mutex);
    int result = -1;
    if (!setup_token_check(token)) {
        result = 1;
    } else if (sqlite3_exec(db, "BEGIN IMMEDIATE", NULL, NULL, NULL) == SQLITE_OK) {
        int admin_exists = administrator_exists(db);
        if (admin_exists == 1) {
            // Another path already provided an administrator; retire the token.
            sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
            setup_token_clear();
            result = 1;
        } else if (admin_exists == 0 &&
            db_auth_create_user("admin", password, NULL, USER_ROLE_ADMIN, true, admin_id) == 0 &&
            db_mark_setup_complete() == 0 &&
            sqlite3_exec(db, "COMMIT", NULL, NULL, NULL) == SQLITE_OK) {
            setup_token_clear();
            result = 0;
        } else {
            sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
        }
    }
    refresh_users_exist();
    /* Give the new administrator the same policy grant bootstrap and the users
     * API provide. The account is already committed and usable, so a failure is
     * not a setup failure; the migration runs again at the next start. */
    if (result == 0 && db_authorization_migrate_legacy_users(NULL) != 0)
        log_error("Could not provision the administrator's policy grant; restart to retry");
    pthread_mutex_unlock(mutex);
    return result;
}

int db_auth_init(void) {
    pthread_mutex_t *mutex = get_db_mutex();
    if (!get_db_handle() || !mutex) return -1;
    // Background storage workers share this connection. Hold the writer mutex
    // throughout bootstrap, including password hashing and the final COMMIT.
    pthread_mutex_lock(mutex);
    int result = bootstrap_admin_locked();
    if (result == 0) refresh_users_exist();
    pthread_mutex_unlock(mutex);
    return result == 0 ? db_authorization_migrate_legacy_users(NULL) : result;
}

/**
 * Create a new user
 */
int db_auth_create_user(const char *username, const char *password, const char *email,
                       user_role_t role, bool is_active, int64_t *user_id) {
    if (!username || !password) {
        log_error("Username and password are required");
        return -1;
    }

    sqlite3 *db = get_db_handle();
    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    // Check if the username already exists
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db, "SELECT id FROM users WHERE username = ?;", -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        return -1;
    }

    sqlite3_bind_text(stmt, 1, username, -1, SQLITE_STATIC);

    if (sqlite3_step(stmt) == SQLITE_ROW) {
        log_error("Username already exists: %s", username);
        sqlite3_finalize(stmt);
        return -1;
    }

    sqlite3_finalize(stmt);

    // Generate a salt
    unsigned char salt[SALT_LENGTH];

    // Initialize mbedTLS entropy and random number generator
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context ctr_drbg;

    mbedtls_entropy_init(&entropy);
    mbedtls_ctr_drbg_init(&ctr_drbg);

    // Seed the random number generator
    if (mbedtls_ctr_drbg_seed(&ctr_drbg, mbedtls_entropy_func, &entropy,
                              (const unsigned char *)"lightnvr", 8) != 0) {
        log_error("Failed to seed random number generator");
        mbedtls_ctr_drbg_free(&ctr_drbg);
        mbedtls_entropy_free(&entropy);
        return -1;
    }

    // Generate random bytes for salt
    if (mbedtls_ctr_drbg_random(&ctr_drbg, salt, SALT_LENGTH) != 0) {
        log_error("Failed to generate salt");
        mbedtls_ctr_drbg_free(&ctr_drbg);
        mbedtls_entropy_free(&entropy);
        return -1;
    }

    // Clean up
    mbedtls_ctr_drbg_free(&ctr_drbg);
    mbedtls_entropy_free(&entropy);

    // Convert salt to hex
    char salt_hex[SALT_LENGTH * 2 + 1];
    if (bin_to_hex(salt, SALT_LENGTH, salt_hex, sizeof(salt_hex)) != 0) {
        log_error("Failed to convert salt to hex");
        return -1;
    }

    // Hash the password
    unsigned char hash[SHA256_DIGEST_LENGTH];
    if (hash_password(password, salt, SALT_LENGTH, hash, SHA256_DIGEST_LENGTH) != 0) {
        log_error("Failed to hash password");
        return -1;
    }

    // Convert hash to hex
    char hash_hex[SHA256_DIGEST_LENGTH * 2 + 1];
    if (bin_to_hex(hash, SHA256_DIGEST_LENGTH, hash_hex, sizeof(hash_hex)) != 0) {
        log_error("Failed to convert hash to hex");
        return -1;
    }

    // Get current timestamp
    time_t now = time(NULL);

    // Insert the user
    rc = sqlite3_prepare_v2(db,
                           "INSERT INTO users (username, password_hash, salt, role, email, "
                           "created_at, updated_at, is_active) "
                           "VALUES (?, ?, ?, ?, ?, ?, ?, ?);",
                           -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        return -1;
    }

    sqlite3_bind_text(stmt, 1, username, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 2, hash_hex, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 3, salt_hex, -1, SQLITE_STATIC);
    sqlite3_bind_int(stmt, 4, role);
    sqlite3_bind_text(stmt, 5, email ? email : "", -1, SQLITE_STATIC);
    sqlite3_bind_int64(stmt, 6, now);
    sqlite3_bind_int64(stmt, 7, now);
    sqlite3_bind_int(stmt, 8, is_active ? 1 : 0);

    rc = sqlite3_step(stmt);
    if (rc != SQLITE_DONE) {
        log_error("Failed to insert user: %s", sqlite3_errmsg(db));
        sqlite3_finalize(stmt);
        return -1;
    }

    // Get the user ID
    int64_t id = sqlite3_last_insert_rowid(db);
    if (user_id) {
        *user_id = id;
    }

    sqlite3_finalize(stmt);

    /* Creation cannot change the answer once a user exists. */
    if (atomic_load(&g_users_exist) != 1) users_changed(db);

    log_info("User created successfully: %s (ID: %lld)", username, (long long)id);
    return 0;
}

/**
 * Update a user
 */
int db_auth_update_user(int64_t user_id, const char *username, const char *email, int role, int is_active) {
    sqlite3 *db = get_db_handle();
    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    // Check if the user exists
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db, "SELECT id FROM users WHERE id = ?;", -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        return -1;
    }

    sqlite3_bind_int64(stmt, 1, user_id);

    if (sqlite3_step(stmt) != SQLITE_ROW) {
        log_error("User not found: %lld", (long long)user_id);
        sqlite3_finalize(stmt);
        return -1;
    }

    sqlite3_finalize(stmt);

    if (username) {
        rc = sqlite3_prepare_v2(db, "SELECT id FROM users WHERE username = ? AND id != ?;", -1, &stmt, NULL);
        if (rc != SQLITE_OK) {
            log_error("Failed to prepare username uniqueness check: %s", sqlite3_errmsg(db));
            return -1;
        }

        sqlite3_bind_text(stmt, 1, username, -1, SQLITE_STATIC);
        sqlite3_bind_int64(stmt, 2, user_id);

        if (sqlite3_step(stmt) == SQLITE_ROW) {
            log_warn("Cannot update user %lld: username '%s' already exists", (long long)user_id, username);
            sqlite3_finalize(stmt);
            return -2;
        }

        sqlite3_finalize(stmt);
    }

    // Build the update query
    char query[512] = "UPDATE users SET updated_at = ?";

    if (username) {
        safe_strcat(query, ", username = ?", sizeof(query));
    }

    if (email) {
        safe_strcat(query, ", email = ?", sizeof(query));
    }

    if (role >= 0) {
        safe_strcat(query, ", role = ?", sizeof(query));
    }

    if (is_active >= 0) {
        safe_strcat(query, ", is_active = ?", sizeof(query));
    }

    safe_strcat(query, " WHERE id = ?;", sizeof(query));

    // Prepare the statement
    rc = sqlite3_prepare_v2(db, query, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        return -1;
    }

    // Bind parameters
    time_t now = time(NULL);
    sqlite3_bind_int64(stmt, 1, now);

    int param_index = 2;

    if (username) {
        sqlite3_bind_text(stmt, param_index++, username, -1, SQLITE_STATIC);
    }

    if (email) {
        sqlite3_bind_text(stmt, param_index++, email, -1, SQLITE_STATIC);
    }

    if (role >= 0) {
        sqlite3_bind_int(stmt, param_index++, role);
    }

    if (is_active >= 0) {
        sqlite3_bind_int(stmt, param_index++, is_active ? 1 : 0);
    }

    sqlite3_bind_int64(stmt, param_index, user_id);

    // Execute the statement
    rc = sqlite3_step(stmt);
    if (rc != SQLITE_DONE) {
        log_error("Failed to update user: %s", sqlite3_errmsg(db));
        sqlite3_finalize(stmt);
        return -1;
    }

    sqlite3_finalize(stmt);

    log_info("User updated successfully: %lld", (long long)user_id);
    return 0;
}

static sqlite3 *lock_auth_database(void);
static void unlock_auth_database(sqlite3 *db);
static int identity_source_allowed_locked(sqlite3 *db, int64_t user_id, const char *ip);
static int change_password_locked(int64_t user_id, const char *new_password);

/* Caller holds the application/connection locks and a transaction. */
static int revoke_credentials_locked(sqlite3 *db, int64_t user_id, const char *keep_session) {
    const char *statements[] = {
        "DELETE FROM sessions WHERE user_id=?1 AND (?2 IS NULL OR token<>?2 OR mfa_pending=1);",
        "DELETE FROM trusted_devices WHERE user_id=?1;"
    };
    for (size_t i = 0; i < sizeof(statements) / sizeof(statements[0]); ++i) {
        sqlite3_stmt *stmt = NULL;
        if (sqlite3_prepare_v2(db, statements[i], -1, &stmt, NULL) != SQLITE_OK) return -1;
        sqlite3_bind_int64(stmt, 1, user_id);
        if (i == 0) {
            if (keep_session && *keep_session) sqlite3_bind_text(stmt, 2, keep_session, -1, SQLITE_STATIC);
            else sqlite3_bind_null(stmt, 2);
        }
        int rc = sqlite3_step(stmt);
        sqlite3_finalize(stmt);
        if (rc != SQLITE_DONE) return -1;
    }
    return 0;
}

int db_auth_update_user_account(int64_t user_id, const char *username,
                                const char *email, int role, int is_active,
                                const char *password, bool set_login_cidrs,
                                const char *allowed_login_cidrs) {
    char normalized[USER_ALLOWED_LOGIN_CIDRS_MAX] = {0};
    bool has_entries = false;
    // Resolve schema/cache work before taking the connection mutex: schema
    // probes may acquire their own mutex before accessing the database.
    if (set_login_cidrs &&
        (!cached_column_exists("users", "allowed_login_cidrs") ||
         normalize_allowed_login_cidrs(allowed_login_cidrs, normalized,
                                       sizeof(normalized), &has_entries) != 0)) {
        return -1;
    }

    pthread_mutex_t *mutex = get_db_mutex();
    pthread_mutex_lock(mutex);
    sqlite3 *db = get_db_handle();
    if (!db) {
        pthread_mutex_unlock(mutex);
        return -1;
    }
    // Other legacy helpers use the shared connection without get_db_mutex().
    // Hold SQLite's recursive connection mutex too, so their statements cannot
    // join this transaction between our individual updates.
    sqlite3_mutex *connection_mutex = sqlite3_db_mutex(db);
    sqlite3_mutex_enter(connection_mutex);
    int rc = -1;
    if (sqlite3_exec(db, "BEGIN IMMEDIATE;", NULL, NULL, NULL) != SQLITE_OK) {
        goto done;
    }
    rc = db_auth_update_user(user_id, username, email, role, is_active);
    if (rc == 0 && set_login_cidrs) {
        sqlite3_stmt *stmt = NULL;
        rc = -1;
        if (sqlite3_prepare_v2(db,
                "UPDATE users SET allowed_login_cidrs = ? WHERE id = ?;",
                -1, &stmt, NULL) == SQLITE_OK) {
            if (has_entries) sqlite3_bind_text(stmt, 1, normalized, -1, SQLITE_TRANSIENT);
            else sqlite3_bind_null(stmt, 1);
            sqlite3_bind_int64(stmt, 2, user_id);
            if (sqlite3_step(stmt) == SQLITE_DONE) rc = 0;
        }
        sqlite3_finalize(stmt);
    }
    if (rc == 0 && password) {
        int password_rc = change_password_locked(user_id, password);
        rc = password_rc == -2 ? -3 : (password_rc == 0 ? 0 : -1);
    }
    if (rc == 0 && (password || is_active == 0)) {
        rc = revoke_credentials_locked(db, user_id, NULL);
    }
    if (rc == 0 && sqlite3_exec(db, "COMMIT;", NULL, NULL, NULL) != SQLITE_OK) rc = -1;
    if (rc != 0) sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
done:
    sqlite3_mutex_leave(connection_mutex);
    pthread_mutex_unlock(mutex);
    return rc;
}

/**
 * Change a user's password
 */
static int change_password_locked(int64_t user_id, const char *new_password) {
    if (!new_password) {
        log_error("New password is required");
        return -1;
    }

    sqlite3 *db = get_db_handle();
    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    // Check if the user exists and if password changes are locked
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(
        db,
        "SELECT id, password_change_locked, must_change_password FROM users WHERE id = ?;",
        -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        return -1;
    }

    sqlite3_bind_int64(stmt, 1, user_id);

    if (sqlite3_step(stmt) != SQLITE_ROW) {
        log_error("User not found: %lld", (long long)user_id);
        sqlite3_finalize(stmt);
        return -1;
    }

    // Check if password changes are locked for this user
    bool password_locked = sqlite3_column_int(stmt, 1) != 0;
    if (password_locked) {
        log_warn("Password changes are locked for user: %lld", (long long)user_id);
        sqlite3_finalize(stmt);
        return -2; // Special error code for locked password
    }

    bool must_change_password = sqlite3_column_int(stmt, 2) != 0;
    if (must_change_password && strcmp(new_password, "admin") == 0) {
        log_warn("Default password cannot satisfy required password change for user: %lld",
                 (long long)user_id);
        sqlite3_finalize(stmt);
        return -3;
    }

    sqlite3_finalize(stmt);

    // Generate a new salt
    unsigned char salt[SALT_LENGTH];

    // Initialize mbedTLS entropy and random number generator
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context ctr_drbg;

    mbedtls_entropy_init(&entropy);
    mbedtls_ctr_drbg_init(&ctr_drbg);

    // Seed the random number generator
    if (mbedtls_ctr_drbg_seed(&ctr_drbg, mbedtls_entropy_func, &entropy,
                              (const unsigned char *)"lightnvr", 8) != 0) {
        log_error("Failed to seed random number generator");
        mbedtls_ctr_drbg_free(&ctr_drbg);
        mbedtls_entropy_free(&entropy);
        return -1;
    }

    // Generate random bytes for salt
    if (mbedtls_ctr_drbg_random(&ctr_drbg, salt, SALT_LENGTH) != 0) {
        log_error("Failed to generate salt");
        mbedtls_ctr_drbg_free(&ctr_drbg);
        mbedtls_entropy_free(&entropy);
        return -1;
    }

    // Clean up
    mbedtls_ctr_drbg_free(&ctr_drbg);
    mbedtls_entropy_free(&entropy);

    // Convert salt to hex
    char salt_hex[SALT_LENGTH * 2 + 1];
    if (bin_to_hex(salt, SALT_LENGTH, salt_hex, sizeof(salt_hex)) != 0) {
        log_error("Failed to convert salt to hex");
        return -1;
    }

    // Hash the password
    unsigned char hash[SHA256_DIGEST_LENGTH];
    if (hash_password(new_password, salt, SALT_LENGTH, hash, SHA256_DIGEST_LENGTH) != 0) {
        log_error("Failed to hash password");
        return -1;
    }

    // Convert hash to hex
    char hash_hex[SHA256_DIGEST_LENGTH * 2 + 1];
    if (bin_to_hex(hash, SHA256_DIGEST_LENGTH, hash_hex, sizeof(hash_hex)) != 0) {
        log_error("Failed to convert hash to hex");
        return -1;
    }

    // Update the password
    rc = sqlite3_prepare_v2(db,
                           "UPDATE users SET password_hash = ?, salt = ?, updated_at = ?, "
                           "must_change_password = 0 "
                           "WHERE id = ?;",
                           -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        return -1;
    }

    time_t now = time(NULL);
    sqlite3_bind_text(stmt, 1, hash_hex, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 2, salt_hex, -1, SQLITE_STATIC);
    sqlite3_bind_int64(stmt, 3, now);
    sqlite3_bind_int64(stmt, 4, user_id);

    rc = sqlite3_step(stmt);
    if (rc != SQLITE_DONE) {
        log_error("Failed to update password: %s", sqlite3_errmsg(db));
        sqlite3_finalize(stmt);
        return -1;
    }

    sqlite3_finalize(stmt);

    return 0;
}

int db_auth_change_password_verified(int64_t user_id, const char *new_password,
                                     const char *old_password) {
    if (!new_password) return -1;
    sqlite3 *db = lock_auth_database();
    if (!db) return -1;
    int result = -1;
    if (sqlite3_exec(db, "BEGIN IMMEDIATE", NULL, NULL, NULL) != SQLITE_OK) goto done;
    if (old_password && db_auth_verify_password(user_id, old_password) != 0) {
        result = -4;
    } else {
        result = change_password_locked(user_id, new_password);
        if (result == 0) result = revoke_credentials_locked(db, user_id, NULL);
    }
    if (result == 0 && sqlite3_exec(db, "COMMIT", NULL, NULL, NULL) != SQLITE_OK) result = -1;
    if (result != 0) sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
done:
    unlock_auth_database(db);
    if (result == 0) log_info("Password changed and browser credentials revoked for user: %lld", (long long)user_id);
    return result;
}

int db_auth_change_password(int64_t user_id, const char *new_password) {
    return db_auth_change_password_verified(user_id, new_password, NULL);
}

/**
 * Delete a user
 */
int db_auth_delete_user(int64_t user_id) {
    sqlite3 *db = get_db_handle();
    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    // Check if the user exists
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db, "SELECT id FROM users WHERE id = ?;", -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        return -1;
    }

    sqlite3_bind_int64(stmt, 1, user_id);

    if (sqlite3_step(stmt) != SQLITE_ROW) {
        log_error("User not found: %lld", (long long)user_id);
        sqlite3_finalize(stmt);
        return -1;
    }

    sqlite3_finalize(stmt);

    // Delete the user
    rc = sqlite3_prepare_v2(db, "DELETE FROM users WHERE id = ?;", -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        return -1;
    }

    sqlite3_bind_int64(stmt, 1, user_id);

    rc = sqlite3_step(stmt);
    if (rc != SQLITE_DONE) {
        log_error("Failed to delete user: %s", sqlite3_errmsg(db));
        sqlite3_finalize(stmt);
        return -1;
    }

    sqlite3_finalize(stmt);

    users_changed(db);
    log_info("User deleted successfully: %lld", (long long)user_id);
    return 0;
}

/**
 * Get a user by ID
 */
int db_auth_get_user_by_id(int64_t user_id, user_t *user) {
    if (!user) {
        log_error("User pointer is NULL");
        return -1;
    }

    /* Request-gate lookup: read a private WAL snapshot so an authenticated
     * request never waits behind a long statement on the shared handle. */
    sqlite3 *db = NULL;
    if (db_open_readonly_connection(&db) != 0) {
        log_error("Database not initialized");
        return -1;
    }

    sqlite3_stmt *stmt;
    int rc = prepare_user_lookup_stmt(db, "WHERE id = ?", &stmt);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        db_close_readonly_connection(db);
        return -1;
    }

    sqlite3_bind_int64(stmt, 1, user_id);

    if (sqlite3_step(stmt) != SQLITE_ROW) {
        log_error("User not found: %lld", (long long)user_id);
        sqlite3_finalize(stmt);
        db_close_readonly_connection(db);
        return -1;
    }

    populate_user_from_stmt(stmt, user);

    sqlite3_finalize(stmt);
    db_close_readonly_connection(db);

    return 0;
}

/**
 * Get a user by username
 */
int db_auth_get_user_by_username(const char *username, user_t *user) {
    if (!username || !user) {
        log_error("Username and user pointer are required");
        return -1;
    }

    sqlite3 *db = get_db_handle();
    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    sqlite3_stmt *stmt;
    int rc = prepare_user_lookup_stmt(db, "WHERE username = ?", &stmt);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        return -1;
    }

    sqlite3_bind_text(stmt, 1, username, -1, SQLITE_STATIC);

    if (sqlite3_step(stmt) != SQLITE_ROW) {
        log_debug("User not found: %s", username);
        sqlite3_finalize(stmt);
        return -1;
    }

    populate_user_from_stmt(stmt, user);

    sqlite3_finalize(stmt);

    return 0;
}

/**
 * Get a user by API key
 */
int db_auth_get_user_by_api_key(const char *api_key, user_t *user) {
    if (!api_key || !user) {
        log_error("API key and user pointer are required");
        return -1;
    }

    /* Request-gate lookup on a private read-only WAL snapshot (see
     * db_auth_get_user_by_id). */
    sqlite3 *db = NULL;
    if (db_open_readonly_connection(&db) != 0) {
        log_error("Database not initialized");
        return -1;
    }

    sqlite3_stmt *stmt;
    int rc = prepare_user_lookup_stmt(db, "WHERE api_key = ?", &stmt);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        db_close_readonly_connection(db);
        return -1;
    }

    sqlite3_bind_text(stmt, 1, api_key, -1, SQLITE_STATIC);

    if (sqlite3_step(stmt) != SQLITE_ROW) {
        log_debug("User not found for API key");
        sqlite3_finalize(stmt);
        db_close_readonly_connection(db);
        return -1;
    }

    populate_user_from_stmt(stmt, user);

    sqlite3_finalize(stmt);
    db_close_readonly_connection(db);

    return 0;
}

/**
 * Generate a new API key for a user
 */
int db_auth_generate_api_key(int64_t user_id, char *api_key, size_t api_key_size) {
    if (!api_key || api_key_size < 33) {
        log_error("API key buffer is too small");
        return -1;
    }

    sqlite3 *db = get_db_handle();
    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    // Check if the user exists
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db, "SELECT id FROM users WHERE id = ?;", -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        return -1;
    }

    sqlite3_bind_int64(stmt, 1, user_id);

    if (sqlite3_step(stmt) != SQLITE_ROW) {
        log_error("User not found: %lld", (long long)user_id);
        sqlite3_finalize(stmt);
        return -1;
    }

    sqlite3_finalize(stmt);

    // Generate a random API key
    if (generate_random_string(api_key, 32) != 0) {
        log_error("Failed to generate API key");
        return -1;
    }

    // Update the user
    rc = sqlite3_prepare_v2(db,
                           "UPDATE users SET api_key = ?, updated_at = ? WHERE id = ?;",
                           -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        return -1;
    }

    time_t now = time(NULL);
    sqlite3_bind_text(stmt, 1, api_key, -1, SQLITE_STATIC);
    sqlite3_bind_int64(stmt, 2, now);
    sqlite3_bind_int64(stmt, 3, user_id);

    rc = sqlite3_step(stmt);
    if (rc != SQLITE_DONE) {
        log_error("Failed to update API key: %s", sqlite3_errmsg(db));
        sqlite3_finalize(stmt);
        return -1;
    }

    sqlite3_finalize(stmt);

    log_info("API key generated successfully for user: %lld", (long long)user_id);
    return 0;
}

/**
 * Authenticate a user with username and password
 */
int db_auth_authenticate(const char *username, const char *password, int64_t *user_id) {
    if (!username || !password) {
        log_error("Username and password are required");
        return -1;
    }

    sqlite3 *db = get_db_handle();
    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    // Query the user
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
                               "SELECT id, password_hash, salt, is_active FROM users WHERE username = ?;",
                               -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        return -1;
    }

    sqlite3_bind_text(stmt, 1, username, -1, SQLITE_STATIC);

    if (sqlite3_step(stmt) != SQLITE_ROW) {
        log_warn("Authentication failed: User not found: %s", username);
        sqlite3_finalize(stmt);
        return -1;
    }

    // Check if the user is active
    int is_active = sqlite3_column_int(stmt, 3);
    if (!is_active) {
        log_warn("Authentication failed: User is inactive: %s", username);
        sqlite3_finalize(stmt);
        return -1;
    }

    // Get the password hash and salt
    const char *hash_hex = (const char *)sqlite3_column_text(stmt, 1);
    const char *salt_hex = (const char *)sqlite3_column_text(stmt, 2);

    if (!hash_hex || !salt_hex) {
        log_error("Authentication failed: Invalid password hash or salt for user: %s", username);
        sqlite3_finalize(stmt);
        return -1;
    }

    // Convert salt from hex to binary
    unsigned char salt[SALT_LENGTH];
    if (hex_to_bin(salt_hex, salt, SALT_LENGTH) != 0) {
        log_error("Authentication failed: Failed to convert salt from hex for user: %s", username);
        sqlite3_finalize(stmt);
        return -1;
    }

    // Hash the provided password
    unsigned char hash[SHA256_DIGEST_LENGTH];
    if (hash_password(password, salt, SALT_LENGTH, hash, SHA256_DIGEST_LENGTH) != 0) {
        log_error("Authentication failed: Failed to hash password for user: %s", username);
        sqlite3_finalize(stmt);
        return -1;
    }

    // Convert hash to hex
    char computed_hash_hex[SHA256_DIGEST_LENGTH * 2 + 1];
    if (bin_to_hex(hash, SHA256_DIGEST_LENGTH, computed_hash_hex, sizeof(computed_hash_hex)) != 0) {
        log_error("Authentication failed: Failed to convert hash to hex for user: %s", username);
        sqlite3_finalize(stmt);
        return -1;
    }

    // Compare the hashes
    if (strcmp(hash_hex, computed_hash_hex) != 0) {
        log_warn("Authentication failed: Invalid password for user: %s", username);
        sqlite3_finalize(stmt);
        return -1;
    }

    // Authentication successful
    int64_t id = sqlite3_column_int64(stmt, 0);
    if (user_id) {
        *user_id = id;
    }

    // Update last login time
    sqlite3_finalize(stmt);

    rc = sqlite3_prepare_v2(db,
                           "UPDATE users SET last_login = ? WHERE id = ?;",
                           -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        // Still return success since authentication was successful
        return 0;
    }

    time_t now = time(NULL);
    sqlite3_bind_int64(stmt, 1, now);
    sqlite3_bind_int64(stmt, 2, id);

    rc = sqlite3_step(stmt);
    if (rc != SQLITE_DONE) {
        log_error("Failed to update last login time: %s", sqlite3_errmsg(db));
        // Still return success since authentication was successful
    }

    sqlite3_finalize(stmt);

    log_info("Authentication successful for user: %s (ID: %lld)", username, (long long)id);
    return 0;
}

/**
 * Verify a password for a specific user ID
 */
int db_auth_verify_password(int64_t user_id, const char *password) {
    if (!password) {
        log_error("Password is required");
        return -1;
    }

    sqlite3 *db = get_db_handle();
    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    // Query the user
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
                               "SELECT password_hash, salt, is_active FROM users WHERE id = ?;",
                               -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        return -1;
    }

    sqlite3_bind_int64(stmt, 1, user_id);

    if (sqlite3_step(stmt) != SQLITE_ROW) {
        log_warn("Password verification failed: User not found: %lld", (long long)user_id);
        sqlite3_finalize(stmt);
        return -1;
    }

    // Check if the user is active
    int is_active = sqlite3_column_int(stmt, 2);
    if (!is_active) {
        log_warn("Password verification failed: User is inactive: %lld", (long long)user_id);
        sqlite3_finalize(stmt);
        return -1;
    }

    // Get the password hash and salt
    const char *hash_hex = (const char *)sqlite3_column_text(stmt, 0);
    const char *salt_hex = (const char *)sqlite3_column_text(stmt, 1);

    if (!hash_hex || !salt_hex) {
        log_error("Password verification failed: Invalid password hash or salt for user: %lld", (long long)user_id);
        sqlite3_finalize(stmt);
        return -1;
    }

    // Convert salt from hex to binary
    unsigned char salt[SALT_LENGTH];
    if (hex_to_bin(salt_hex, salt, SALT_LENGTH) != 0) {
        log_error("Password verification failed: Failed to convert salt from hex for user: %lld", (long long)user_id);
        sqlite3_finalize(stmt);
        return -1;
    }

    // Hash the provided password
    unsigned char hash[SHA256_DIGEST_LENGTH];
    if (hash_password(password, salt, SALT_LENGTH, hash, SHA256_DIGEST_LENGTH) != 0) {
        log_error("Password verification failed: Failed to hash password for user: %lld", (long long)user_id);
        sqlite3_finalize(stmt);
        return -1;
    }

    // Convert hash to hex
    char computed_hash_hex[SHA256_DIGEST_LENGTH * 2 + 1];
    if (bin_to_hex(hash, SHA256_DIGEST_LENGTH, computed_hash_hex, sizeof(computed_hash_hex)) != 0) {
        log_error("Password verification failed: Failed to convert hash to hex for user: %lld", (long long)user_id);
        sqlite3_finalize(stmt);
        return -1;
    }

    // Compare the hashes
    if (strcmp(hash_hex, computed_hash_hex) != 0) {
        log_warn("Password verification failed: Invalid password for user: %lld", (long long)user_id);
        sqlite3_finalize(stmt);
        return -1;
    }

    sqlite3_finalize(stmt);

    log_debug("Password verification successful for user: %lld", (long long)user_id);
    return 0;
}

/**
 * Set the password change lock status for a user
 */
int db_auth_set_password_lock(int64_t user_id, bool locked) {
    sqlite3 *db = get_db_handle();
    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    // Update the password_change_locked field
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
                               "UPDATE users SET password_change_locked = ?, updated_at = ? WHERE id = ?;",
                               -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        return -1;
    }

    time_t now = time(NULL);
    sqlite3_bind_int(stmt, 1, locked ? 1 : 0);
    sqlite3_bind_int64(stmt, 2, now);
    sqlite3_bind_int64(stmt, 3, user_id);

    rc = sqlite3_step(stmt);
    if (rc != SQLITE_DONE) {
        log_error("Failed to update password lock status: %s", sqlite3_errmsg(db));
        sqlite3_finalize(stmt);
        return -1;
    }

    sqlite3_finalize(stmt);

    log_info("Password lock status updated for user: %lld (locked: %d)", (long long)user_id, locked);
    return 0;
}

/**
 * Create a new session for a user
 */
int db_auth_create_session(int64_t user_id, const char *ip_address, const char *user_agent,
                          int expiry_seconds, char *token, size_t token_size) {
    if (!token || token_size < 33) {
        log_error("Token buffer is too small");
        return -1;
    }

    sqlite3 *db = get_db_handle();
    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    // Check if the user exists
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db, "SELECT id FROM users WHERE id = ?;", -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        return -1;
    }

    sqlite3_bind_int64(stmt, 1, user_id);

    if (sqlite3_step(stmt) != SQLITE_ROW) {
        log_error("User not found: %lld", (long long)user_id);
        sqlite3_finalize(stmt);
        return -1;
    }

    sqlite3_finalize(stmt);

    // Generate a random token
    if (generate_random_string(token, 32) != 0) {
        log_error("Failed to generate session token");
        return -1;
    }

    // Get current timestamp
    time_t now = time(NULL);

    // Calculate idle and absolute expiry times.
    int absolute_expiry = expiry_seconds > 0 ? expiry_seconds : default_session_absolute_expiry_seconds();
    int idle_expiry = expiry_seconds > 0 ? expiry_seconds : default_session_idle_expiry_seconds();
    time_t expires_at = now + absolute_expiry;
    time_t idle_expires_at = now + idle_expiry;

    // Some deployments may not yet have the optional ip_address/user_agent columns
    // (e.g., databases created before the 0018_add_session_tracking migration).
    // Use cached_column_exists to build a compatible INSERT that only references
    // columns that actually exist, so login still works on older schemas.
    bool has_ip_column = cached_column_exists("sessions", "ip_address");
    bool has_ua_column = cached_column_exists("sessions", "user_agent");
    bool has_last_activity_column = cached_column_exists("sessions", "last_activity_at");
    bool has_idle_expires_column = cached_column_exists("sessions", "idle_expires_at");

    const char *sql = NULL;
    if (has_ip_column && has_ua_column && has_last_activity_column && has_idle_expires_column) {
        sql = "INSERT INTO sessions (user_id, token, created_at, last_activity_at, idle_expires_at, expires_at, ip_address, user_agent) "
              "VALUES (?, ?, ?, ?, ?, ?, ?, ?);";
    } else if (has_ip_column && has_ua_column) {
        sql = "INSERT INTO sessions (user_id, token, created_at, expires_at, ip_address, user_agent) "
              "VALUES (?, ?, ?, ?, ?, ?);";
    } else if (has_ip_column && !has_ua_column) {
        sql = "INSERT INTO sessions (user_id, token, created_at, expires_at, ip_address) "
              "VALUES (?, ?, ?, ?, ?);";
    } else if (!has_ip_column && has_ua_column) {
        sql = "INSERT INTO sessions (user_id, token, created_at, expires_at, user_agent) "
              "VALUES (?, ?, ?, ?, ?);";
    } else {
        sql = "INSERT INTO sessions (user_id, token, created_at, expires_at) "
              "VALUES (?, ?, ?, ?);";
    }

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare session insert statement: %s", sqlite3_errmsg(db));
        return -1;
    }

    int param_index = 1;
    sqlite3_bind_int64(stmt, param_index++, user_id);
    sqlite3_bind_text(stmt, param_index++, token, -1, SQLITE_STATIC);
    sqlite3_bind_int64(stmt, param_index++, now);
    if (has_last_activity_column && has_idle_expires_column) {
        sqlite3_bind_int64(stmt, param_index++, now);
        sqlite3_bind_int64(stmt, param_index++, idle_expires_at);
    }
    sqlite3_bind_int64(stmt, param_index++, expires_at);

    if (has_ip_column) {
        sqlite3_bind_text(stmt, param_index++, ip_address ? ip_address : "", -1, SQLITE_STATIC);
    }

    if (has_ua_column) {
        sqlite3_bind_text(stmt, param_index++, user_agent ? user_agent : "", -1, SQLITE_STATIC);
    }

    rc = sqlite3_step(stmt);
    if (rc != SQLITE_DONE) {
        log_error("Failed to insert session: %s", sqlite3_errmsg(db));
        sqlite3_finalize(stmt);
        return -1;
    }

    sqlite3_finalize(stmt);

    log_info("Session created successfully for user: %lld", (long long)user_id);
    return 0;
}

/* The connection mutex also excludes legacy helpers that do not take the
 * application mutex, preventing them from joining this short transaction. */
static sqlite3 *lock_auth_database(void) {
    pthread_mutex_lock(get_db_mutex());
    sqlite3 *db = get_db_handle();
    if (!db) { pthread_mutex_unlock(get_db_mutex()); return NULL; }
    sqlite3_mutex_enter(sqlite3_db_mutex(db));
    return db;
}
static void unlock_auth_database(sqlite3 *db) {
    sqlite3_mutex_leave(sqlite3_db_mutex(db));
    pthread_mutex_unlock(get_db_mutex());
}

int db_auth_create_mfa_challenge_verified(int64_t user_id, const char *password, const char *ip_address,
                                const char *user_agent, char *token, size_t token_size) {
    if (token && token_size) token[0] = '\0';
    if (!token || token_size < 33 || generate_random_string(token, 32) != 0) return -1;
    sqlite3 *db = lock_auth_database();
    if (!db) { token[0] = '\0'; return -1; }
    sqlite3_stmt *stmt = NULL;
    int result = DB_AUTH_IDENTITY_ERROR;
    if (sqlite3_exec(db, "BEGIN IMMEDIATE", NULL, NULL, NULL) != SQLITE_OK) goto done;
    result = identity_source_allowed_locked(db, user_id, ip_address);
    if (result == 0 && password && db_auth_verify_password(user_id, password) != 0)
        result = DB_AUTH_IDENTITY_INVALID;
    if (result != 0) goto rollback;
    result = DB_AUTH_IDENTITY_ERROR;
    const char *sql = "INSERT INTO sessions (user_id, token, created_at, last_activity_at, "
        "idle_expires_at, expires_at, ip_address, user_agent, mfa_pending, mfa_attempts) "
        "SELECT id, ?1, ?2, ?2, ?2 + 300, ?2 + 300, ?3, ?4, 1, 0 "
        "FROM users WHERE id = ?5 AND is_active = 1 AND totp_enabled = 1;";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, token, -1, SQLITE_STATIC);
        sqlite3_bind_int64(stmt, 2, time(NULL));
        sqlite3_bind_text(stmt, 3, ip_address ? ip_address : "", -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 4, user_agent ? user_agent : "", -1, SQLITE_STATIC);
        sqlite3_bind_int64(stmt, 5, user_id);
        if (sqlite3_step(stmt) == SQLITE_DONE && sqlite3_changes(db) == 1) result = 0;
    }
    sqlite3_finalize(stmt); stmt = NULL;
    if (result == 0 && sqlite3_exec(db, "COMMIT", NULL, NULL, NULL) == SQLITE_OK) goto done;
    if (result == 0) result = DB_AUTH_IDENTITY_ERROR;
rollback:
    sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
done:
    sqlite3_finalize(stmt);
    unlock_auth_database(db);
    if (result != 0) token[0] = '\0';
    return result;
}

int db_auth_create_mfa_challenge(int64_t user_id, const char *ip_address,
                                const char *user_agent, char *token, size_t token_size) {
    return db_auth_create_mfa_challenge_verified(user_id, NULL, ip_address, user_agent, token, token_size);
}

int db_auth_validate_mfa_challenge(const char *token, int64_t *user_id,
                                  const char *ip_address, const char *user_agent) {
    if (!token || strnlen(token, 33) != 32 || !user_id) return -1;
    sqlite3 *db = lock_auth_database();
    if (!db) return -1;
    sqlite3_stmt *stmt = NULL;
    int result = -1;
    if (sqlite3_exec(db, "BEGIN IMMEDIATE;", NULL, NULL, NULL) != SQLITE_OK) goto done;
    const char *sql = "SELECT s.id, s.user_id FROM sessions s JOIN users u ON u.id = s.user_id "
        "WHERE s.token = ? AND s.mfa_pending = 1 AND s.mfa_attempts < 5 "
        "AND s.expires_at > ? AND u.is_active = 1 AND u.totp_enabled = 1 "
        "AND s.ip_address = ? AND s.user_agent = ?;";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) goto rollback;
    sqlite3_bind_text(stmt, 1, token, -1, SQLITE_STATIC);
    sqlite3_bind_int64(stmt, 2, time(NULL));
    sqlite3_bind_text(stmt, 3, ip_address ? ip_address : "", -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 4, user_agent ? user_agent : "", -1, SQLITE_STATIC);
    if (sqlite3_step(stmt) != SQLITE_ROW) goto rollback;
    int64_t id = sqlite3_column_int64(stmt, 0);
    int64_t owner = sqlite3_column_int64(stmt, 1);
    sqlite3_finalize(stmt);
    stmt = NULL;
    if (sqlite3_prepare_v2(db, "UPDATE sessions SET mfa_attempts = mfa_attempts + 1 WHERE id = ?;",
                           -1, &stmt, NULL) != SQLITE_OK) goto rollback;
    sqlite3_bind_int64(stmt, 1, id);
    if (sqlite3_step(stmt) != SQLITE_DONE || sqlite3_changes(db) != 1) goto rollback;
    sqlite3_finalize(stmt);
    stmt = NULL;
    if (sqlite3_exec(db, "COMMIT;", NULL, NULL, NULL) != SQLITE_OK) goto rollback;
    *user_id = owner;
    result = 0;
    goto done;
rollback:
    sqlite3_finalize(stmt);
    stmt = NULL;
    sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
done:
    sqlite3_finalize(stmt);
    unlock_auth_database(db);
    return result;
}

int db_auth_consume_mfa_challenge(const char *token, int64_t user_id) {
    if (!token || strnlen(token, 33) != 32) return -1;
    sqlite3 *db = lock_auth_database();
    if (!db) return -1;
    sqlite3_stmt *stmt = NULL;
    int result = -1;
    const char *sql = "DELETE FROM sessions WHERE token = ? AND user_id = ? "
        "AND mfa_pending = 1 AND mfa_attempts BETWEEN 1 AND 5 AND expires_at > ? "
        "AND user_id IN (SELECT id FROM users WHERE is_active = 1 AND totp_enabled = 1);";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, token, -1, SQLITE_STATIC);
        sqlite3_bind_int64(stmt, 2, user_id);
        sqlite3_bind_int64(stmt, 3, time(NULL));
        if (sqlite3_step(stmt) == SQLITE_DONE && sqlite3_changes(db) == 1) result = 0;
    }
    sqlite3_finalize(stmt);
    unlock_auth_database(db);
    return result;
}

/**
 * Validate a session token
 */
int db_auth_validate_session_with_context(const char *token, int64_t *user_id,
                                          const char *ip_address, const char *user_agent) {
    if (!token) {
        log_error("Token is required");
        return -1;
    }

    /* The shared handle is only used for the (throttled) tracking UPDATE
     * below; every read runs on a private read-only WAL snapshot so the
     * request gate never waits behind a long retention statement. */
    sqlite3 *db = get_db_handle();
    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    bool has_idle_expires_column = cached_column_exists("sessions", "idle_expires_at");
    bool has_last_activity_column = cached_column_exists("sessions", "last_activity_at");
    bool has_ip_column = cached_column_exists("sessions", "ip_address");
    bool has_ua_column = cached_column_exists("sessions", "user_agent");
    bool has_tracking_columns = has_idle_expires_column && has_last_activity_column;

    /*
     * One SELECT fetches the session, its owner's active flag and the stored
     * client context, so a session check costs exactly one snapshot read.
     * Column positions are fixed regardless of schema vintage:
     *   0 id, 1 user_id, 2 expires_at, 3 idle_expires_at, 4 last_activity_at,
     *   5 is_active, 6 ip_address, 7 user_agent
     */
    /* The MFA discriminator is mandatory: a missing/broken schema must fail
     * closed, never fall back to accepting pending rows as sessions. */
    char sql[512];
    int select_written = snprintf(sql, sizeof(sql),
                           "SELECT s.id, s.user_id, s.expires_at, %s, %s, u.is_active, %s, %s "
                           "FROM sessions s "
                           "JOIN users u ON s.user_id = u.id "
                           "WHERE s.token = ? AND s.mfa_pending = 0;",
                           has_idle_expires_column ? "s.idle_expires_at" : "s.expires_at",
                           has_tracking_columns ? "COALESCE(s.last_activity_at, s.created_at)" : "0",
                           has_ip_column ? "COALESCE(s.ip_address, '')" : "''",
                           has_ua_column ? "COALESCE(s.user_agent, '')" : "''");
    if (select_written < 0 || (size_t)select_written >= sizeof(sql)) {
        log_error("Failed to build session lookup SQL");
        return -1;
    }

    sqlite3 *ro = NULL;
    if (db_open_readonly_connection(&ro) != 0) {
        log_error("Database not initialized");
        return -1;
    }

    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(ro, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(ro));
        db_close_readonly_connection(ro);
        return -1;
    }

    sqlite3_bind_text(stmt, 1, token, -1, SQLITE_STATIC);

    if (sqlite3_step(stmt) != SQLITE_ROW) {
        log_debug("Session not found for token");
        sqlite3_finalize(stmt);
        db_close_readonly_connection(ro);
        return -1;
    }

    int64_t session_id = sqlite3_column_int64(stmt, 0);
    int64_t id = sqlite3_column_int64(stmt, 1);
    time_t expires_at = sqlite3_column_int64(stmt, 2);
    time_t idle_expires_at = has_idle_expires_column ? sqlite3_column_int64(stmt, 3) : expires_at;
    time_t last_activity_at = has_tracking_columns ? sqlite3_column_int64(stmt, 4) : 0;
    int is_active = sqlite3_column_int(stmt, 5);
    const char *stored_ip = (const char *)sqlite3_column_text(stmt, 6);
    const char *stored_ua = (const char *)sqlite3_column_text(stmt, 7);
    bool update_ip = has_ip_column && tracking_value_differs(stored_ip, ip_address);
    bool update_ua = has_ua_column && tracking_value_differs(stored_ua, user_agent);

    sqlite3_finalize(stmt);
    db_close_readonly_connection(ro);

    time_t now = time(NULL);

    // Check if the session has expired
    if (now > expires_at || now > idle_expires_at) {
        log_debug("Session has expired");
        return -1;
    }

    // Check if the user is active
    if (!is_active) {
        log_debug("User is inactive");
        return -1;
    }

    // Session is valid
    if (user_id) {
        *user_id = id;
    }

    /*
     * Tracking write-back, on the shared handle. It is already throttled:
     * last_activity_at/idle_expires_at are only rewritten when the stored
     * activity is >= 60 s old (or the idle deadline is within 60 s), and the
     * client IP / user agent only when they actually changed. A steady stream
     * of authenticated requests therefore costs one UPDATE per minute per
     * session, not one per request.
     */
    bool refresh_tracking = has_tracking_columns && should_refresh_session_tracking(now, last_activity_at, idle_expires_at);
    if (refresh_tracking || update_ip || update_ua) {
        time_t new_idle_expires_at = now + default_session_idle_expiry_seconds();
        if (new_idle_expires_at > expires_at) {
            new_idle_expires_at = expires_at;
        }

        char update_sql[256] = "UPDATE sessions SET ";
        size_t sql_len = strlen(update_sql);
        bool need_comma = false;
        if (refresh_tracking) {
            int written = snprintf(update_sql + sql_len, sizeof(update_sql) - sql_len,
                                   "%slast_activity_at = ?, idle_expires_at = ?",
                                   need_comma ? ", " : "");
            if (written < 0 || (size_t)written >= sizeof(update_sql) - sql_len) {
                log_warn("Failed to build session refresh SQL for session %lld", (long long)session_id);
                return 0;
            }
            sql_len += (size_t)written;
            need_comma = true;
        }
        if (update_ip) {
            int written = snprintf(update_sql + sql_len, sizeof(update_sql) - sql_len,
                                   "%sip_address = ?", need_comma ? ", " : "");
            if (written < 0 || (size_t)written >= sizeof(update_sql) - sql_len) {
                log_warn("Failed to build session IP refresh SQL for session %lld", (long long)session_id);
                return 0;
            }
            sql_len += (size_t)written;
            need_comma = true;
        }
        if (update_ua) {
            int written = snprintf(update_sql + sql_len, sizeof(update_sql) - sql_len,
                                   "%suser_agent = ?", need_comma ? ", " : "");
            if (written < 0 || (size_t)written >= sizeof(update_sql) - sql_len) {
                log_warn("Failed to build session user-agent refresh SQL for session %lld", (long long)session_id);
                return 0;
            }
            sql_len += (size_t)written;
        }
        int written = snprintf(update_sql + sql_len, sizeof(update_sql) - sql_len, " WHERE id = ?;");
        if (written < 0 || (size_t)written >= sizeof(update_sql) - sql_len) {
            log_warn("Failed to finalize session refresh SQL for session %lld", (long long)session_id);
            return 0;
        }

        rc = sqlite3_prepare_v2(db, update_sql, -1, &stmt, NULL);
        if (rc == SQLITE_OK) {
            int param = 1;
            if (refresh_tracking) {
                sqlite3_bind_int64(stmt, param++, now);
                sqlite3_bind_int64(stmt, param++, new_idle_expires_at);
            }
            if (update_ip) {
                sqlite3_bind_text(stmt, param++, ip_address ? ip_address : "", -1, SQLITE_STATIC);
            }
            if (update_ua) {
                sqlite3_bind_text(stmt, param++, user_agent ? user_agent : "", -1, SQLITE_STATIC);
            }
            sqlite3_bind_int64(stmt, param, session_id);
            if (sqlite3_step(stmt) != SQLITE_DONE) {
                log_warn("Failed to refresh tracking for session %lld: %s",
                         (long long)session_id, sqlite3_errmsg(db));
            }
            sqlite3_finalize(stmt);
        } else {
            log_warn("Failed to prepare tracking refresh for session %lld: %s",
                     (long long)session_id, sqlite3_errmsg(db));
        }
    }

    return 0;
}

int db_auth_validate_session(const char *token, int64_t *user_id) {
    return db_auth_validate_session_with_context(token, user_id, NULL, NULL);
}

/**
 * Delete a session
 */
int db_auth_delete_session(const char *token) {
    if (!token) {
        log_error("Token is required");
        return -1;
    }

    sqlite3 *db = get_db_handle();
    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    // Delete the session
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db, "DELETE FROM sessions WHERE token = ?;", -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        return -1;
    }

    sqlite3_bind_text(stmt, 1, token, -1, SQLITE_STATIC);

    rc = sqlite3_step(stmt);
    if (rc != SQLITE_DONE) {
        log_error("Failed to delete session: %s", sqlite3_errmsg(db));
        sqlite3_finalize(stmt);
        return -1;
    }

    sqlite3_finalize(stmt);

    log_info("Session deleted successfully");
    return 0;
}

/**
 * Delete all sessions for a user
 */
int db_auth_delete_user_sessions(int64_t user_id) {
    sqlite3 *db = get_db_handle();
    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    // Delete the sessions
    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db, "DELETE FROM sessions WHERE user_id = ?;", -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        return -1;
    }

    sqlite3_bind_int64(stmt, 1, user_id);

    rc = sqlite3_step(stmt);
    if (rc != SQLITE_DONE) {
        log_error("Failed to delete sessions: %s", sqlite3_errmsg(db));
        sqlite3_finalize(stmt);
        return -1;
    }

    sqlite3_finalize(stmt);

    log_info("Sessions deleted successfully for user: %lld", (long long)user_id);
    return 0;
}

/**
 * Clean up expired sessions
 */
int db_auth_cleanup_sessions(void) {
    sqlite3 *db = get_db_handle();
    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    // Delete expired or idle-expired sessions
    sqlite3_stmt *stmt;
    const char *sql = cached_column_exists("sessions", "idle_expires_at")
        ? "DELETE FROM sessions WHERE expires_at < ? OR idle_expires_at < ?;"
        : "DELETE FROM sessions WHERE expires_at < ?;";
    int rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        return -1;
    }

    time_t now = time(NULL);
    sqlite3_bind_int64(stmt, 1, now);
    if (cached_column_exists("sessions", "idle_expires_at")) {
        sqlite3_bind_int64(stmt, 2, now);
    }

    rc = sqlite3_step(stmt);
    if (rc != SQLITE_DONE) {
        log_error("Failed to delete expired sessions: %s", sqlite3_errmsg(db));
        sqlite3_finalize(stmt);
        return -1;
    }

    int deleted = sqlite3_changes(db);
    sqlite3_finalize(stmt);

    log_info("Cleaned up %d expired sessions", deleted);

    rc = sqlite3_prepare_v2(db, "DELETE FROM trusted_devices WHERE expires_at < ?;", -1, &stmt, NULL);
    if (rc == SQLITE_OK) {
        sqlite3_bind_int64(stmt, 1, now);
        if (sqlite3_step(stmt) != SQLITE_DONE) {
            log_warn("Failed to clean up expired trusted devices: %s", sqlite3_errmsg(db));
        }
        sqlite3_finalize(stmt);
    }

    return deleted;
}

int db_auth_list_user_sessions(int64_t user_id, session_t *sessions, int max_count) {
    if (!sessions || max_count <= 0) {
        return 0;
    }

    sqlite3 *db = get_db_handle();
    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    bool has_idle_expires_column = cached_column_exists("sessions", "idle_expires_at");
    bool has_last_activity_column = cached_column_exists("sessions", "last_activity_at");
    time_t now = time(NULL);

    char sql[768];
    snprintf(sql, sizeof(sql),
        "SELECT id, user_id, token, created_at, %s, %s, expires_at, "
        "COALESCE(ip_address, ''), COALESCE(user_agent, '') "
        "FROM sessions WHERE user_id = ? AND mfa_pending = 0 AND expires_at >= ? %s "
        "ORDER BY %s DESC, id DESC LIMIT ?;",
        has_last_activity_column ? "COALESCE(last_activity_at, created_at)" : "created_at",
        has_idle_expires_column ? "COALESCE(idle_expires_at, expires_at)" : "expires_at",
        has_idle_expires_column ? "AND (idle_expires_at IS NULL OR idle_expires_at >= ?)" : "",
        has_last_activity_column ? "COALESCE(last_activity_at, created_at)" : "created_at");

    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        return -1;
    }

    int param = 1;
    sqlite3_bind_int64(stmt, param++, user_id);
    sqlite3_bind_int64(stmt, param++, now);
    if (has_idle_expires_column) {
        sqlite3_bind_int64(stmt, param++, now);
    }
    sqlite3_bind_int(stmt, param, max_count);

    int count = 0;
    while (count < max_count && (rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        session_t *session = &sessions[count++];
        memset(session, 0, sizeof(*session));
        session->id = sqlite3_column_int64(stmt, 0);
        session->user_id = sqlite3_column_int64(stmt, 1);
        const char *token = (const char *)sqlite3_column_text(stmt, 2);
        const char *ip = (const char *)sqlite3_column_text(stmt, 7);
        const char *ua = (const char *)sqlite3_column_text(stmt, 8);
        if (token) safe_strcpy(session->token, token, sizeof(session->token), 0);
        if (ip) safe_strcpy(session->ip_address, ip, sizeof(session->ip_address), 0);
        if (ua) safe_strcpy(session->user_agent, ua, sizeof(session->user_agent), 0);
        session->created_at = sqlite3_column_int64(stmt, 3);
        session->last_activity_at = sqlite3_column_int64(stmt, 4);
        session->idle_expires_at = sqlite3_column_int64(stmt, 5);
        session->expires_at = sqlite3_column_int64(stmt, 6);
    }

    sqlite3_finalize(stmt);
    return (rc == SQLITE_DONE || (rc == SQLITE_ROW && count == max_count)) ? count : -1;
}

/* DELETE RETURNING keeps ownership, removal and cookie identity in one statement.
 * Never infer the current credential from a bounded, time-ordered list. */
static int revoke_owned_credential(int64_t owner, int64_t id, const char *current_token,
                                    bool *deleted_current, bool trusted_device) {
    if (!deleted_current) return -1;
    *deleted_current = false;
    if (owner <= 0 || id <= 0) return 1;
    sqlite3 *db = lock_auth_database();
    if (!db) return -1;
    const char *sql = trusted_device
        ? "DELETE FROM trusted_devices WHERE user_id = ? AND id = ? RETURNING token;"
        : "DELETE FROM sessions WHERE user_id = ? AND id = ? AND mfa_pending = 0 RETURNING token;";
    sqlite3_stmt *stmt = NULL;
    int result = -1;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(stmt, 1, owner);
        sqlite3_bind_int64(stmt, 2, id);
        int rc = sqlite3_step(stmt);
        if (rc == SQLITE_DONE) result = 1;
        else if (rc == SQLITE_ROW) {
            const char *removed_token = (const char *)sqlite3_column_text(stmt, 0);
            bool matched = current_token && *current_token && removed_token &&
                           strcmp(current_token, removed_token) == 0;
            if (sqlite3_step(stmt) == SQLITE_DONE) {
                *deleted_current = matched;
                result = 0;
            }
        }
    }
    sqlite3_finalize(stmt);
    unlock_auth_database(db);
    return result;
}

int db_auth_revoke_session(int64_t user_id, int64_t session_id,
                           const char *current_token, bool *deleted_current) {
    return revoke_owned_credential(user_id, session_id, current_token, deleted_current, false);
}

int db_auth_revoke_trusted_device(int64_t user_id, int64_t device_id,
                                  const char *current_token, bool *deleted_current) {
    return revoke_owned_credential(user_id, device_id, current_token, deleted_current, true);
}

int db_auth_delete_session_by_id(int64_t user_id, int64_t session_id) {
    sqlite3 *db = get_db_handle();
    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
                               "DELETE FROM sessions WHERE id = ? AND user_id = ?;",
                               -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        return -1;
    }

    sqlite3_bind_int64(stmt, 1, session_id);
    sqlite3_bind_int64(stmt, 2, user_id);
    rc = sqlite3_step(stmt);
    int changes = (rc == SQLITE_DONE) ? sqlite3_changes(db) : 0;
    sqlite3_finalize(stmt);
    return (rc == SQLITE_DONE && changes > 0) ? 0 : -1;
}

int db_auth_create_trusted_device(int64_t user_id, const char *ip_address, const char *user_agent,
                                  int expiry_seconds, char *token, size_t token_size) {
    if (!token || token_size < 33) {
        log_error("Token buffer is too small");
        return -1;
    }

    sqlite3 *db = get_db_handle();
    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    if (generate_random_string(token, 32) != 0) {
        return -1;
    }

    char token_hash[SHA256_DIGEST_LENGTH * 2 + 1];
    if (hash_token_identifier(token, token_hash, sizeof(token_hash)) != 0) {
        return -1;
    }

    time_t now = time(NULL);
    int lifetime = expiry_seconds > 0 ? expiry_seconds : default_trusted_device_expiry_seconds();

    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
                               "INSERT INTO trusted_devices (user_id, token, ip_address, user_agent, created_at, last_used_at, expires_at) "
                               "VALUES (?, ?, ?, ?, ?, ?, ?);",
                               -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        return -1;
    }

    sqlite3_bind_int64(stmt, 1, user_id);
    sqlite3_bind_text(stmt, 2, token_hash, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, ip_address ? ip_address : "", -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 4, user_agent ? user_agent : "", -1, SQLITE_STATIC);
    sqlite3_bind_int64(stmt, 5, now);
    sqlite3_bind_int64(stmt, 6, now);
    sqlite3_bind_int64(stmt, 7, now + lifetime);

    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

static int lookup_trusted_device(sqlite3 *db, int64_t user_id, const char *token,
                                 int64_t *trusted_id, time_t *expires_at) {
    if (!db || !token || token[0] == '\0') {
        return -1;
    }

    char token_hash[SHA256_DIGEST_LENGTH * 2 + 1];
    if (hash_token_identifier(token, token_hash, sizeof(token_hash)) != 0) {
        return -1;
    }

    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
                               "SELECT id, expires_at FROM trusted_devices WHERE user_id = ? AND token = ?;",
                               -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        return -1;
    }

    sqlite3_bind_int64(stmt, 1, user_id);
    sqlite3_bind_text(stmt, 2, token_hash, -1, SQLITE_TRANSIENT);

    if (sqlite3_step(stmt) != SQLITE_ROW) {
        sqlite3_finalize(stmt);
        return -1;
    }

    if (trusted_id) {
        *trusted_id = sqlite3_column_int64(stmt, 0);
    }
    if (expires_at) {
        *expires_at = sqlite3_column_int64(stmt, 1);
    }
    sqlite3_finalize(stmt);
    return 0;
}

int db_auth_get_trusted_device_id(int64_t user_id, const char *token, int64_t *trusted_device_id) {
    sqlite3 *db = get_db_handle();
    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    int64_t resolved_id = 0;
    time_t expires_at = 0;
    if (lookup_trusted_device(db, user_id, token, &resolved_id, &expires_at) != 0) {
        return -1;
    }

    if (time(NULL) > expires_at) {
        db_auth_delete_trusted_device_by_id(user_id, resolved_id);
        return -1;
    }

    if (trusted_device_id) {
        *trusted_device_id = resolved_id;
    }

    return 0;
}

int db_auth_validate_trusted_device(int64_t user_id, const char *token) {
    if (!token || token[0] == '\0') {
        return -1;
    }

    sqlite3 *db = get_db_handle();
    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    int64_t trusted_id = 0;
    if (db_auth_get_trusted_device_id(user_id, token, &trusted_id) != 0) {
        return -1;
    }

    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
                           "UPDATE trusted_devices SET last_used_at = ? WHERE id = ?;",
                           -1, &stmt, NULL);
    if (rc == SQLITE_OK) {
        sqlite3_bind_int64(stmt, 1, time(NULL));
        sqlite3_bind_int64(stmt, 2, trusted_id);
        sqlite3_step(stmt);
        sqlite3_finalize(stmt);
    }

    return 0;
}

int db_auth_list_trusted_devices(int64_t user_id, trusted_device_t *devices, int max_count) {
    if (!devices || max_count <= 0) {
        return 0;
    }

    sqlite3 *db = get_db_handle();
    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    time_t now = time(NULL);

    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
                               "SELECT id, user_id, created_at, COALESCE(last_used_at, created_at), expires_at, "
                               "COALESCE(ip_address, ''), COALESCE(user_agent, '') "
                               "FROM trusted_devices WHERE user_id = ? AND expires_at >= ? "
                               "ORDER BY COALESCE(last_used_at, created_at) DESC, id DESC LIMIT ?;",
                               -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        return -1;
    }

    sqlite3_bind_int64(stmt, 1, user_id);
    sqlite3_bind_int64(stmt, 2, now);
    sqlite3_bind_int(stmt, 3, max_count);

    int count = 0;
    while (count < max_count && (rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        trusted_device_t *device = &devices[count++];
        memset(device, 0, sizeof(*device));
        device->id = sqlite3_column_int64(stmt, 0);
        device->user_id = sqlite3_column_int64(stmt, 1);
        const char *ip = (const char *)sqlite3_column_text(stmt, 5);
        const char *ua = (const char *)sqlite3_column_text(stmt, 6);
        if (ip) safe_strcpy(device->ip_address, ip, sizeof(device->ip_address), 0);
        if (ua) safe_strcpy(device->user_agent, ua, sizeof(device->user_agent), 0);
        device->created_at = sqlite3_column_int64(stmt, 2);
        device->last_used_at = sqlite3_column_int64(stmt, 3);
        device->expires_at = sqlite3_column_int64(stmt, 4);
    }

    sqlite3_finalize(stmt);
    return (rc == SQLITE_DONE || (rc == SQLITE_ROW && count == max_count)) ? count : -1;
}

int db_auth_delete_trusted_device_by_id(int64_t user_id, int64_t trusted_device_id) {
    sqlite3 *db = get_db_handle();
    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
                               "DELETE FROM trusted_devices WHERE id = ? AND user_id = ?;",
                               -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        return -1;
    }

    sqlite3_bind_int64(stmt, 1, trusted_device_id);
    sqlite3_bind_int64(stmt, 2, user_id);
    rc = sqlite3_step(stmt);
    int changes = (rc == SQLITE_DONE) ? sqlite3_changes(db) : 0;
    sqlite3_finalize(stmt);
    return (rc == SQLITE_DONE && changes > 0) ? 0 : -1;
}

/**
 * Get the role name for a role ID
 */
const char *db_auth_get_role_name(user_role_t role) {
    if (role < 0 || role >= sizeof(role_names) / sizeof(role_names[0])) {
        return "unknown";
    }

    return role_names[role];
}

/**
 * Get the role ID for a role name
 */
int db_auth_get_role_id(const char *role_name) {
    if (!role_name) {
        return -1;
    }

    for (size_t i = 0; i < sizeof(role_names) / sizeof(role_names[0]); i++) {
        if (strcmp(role_names[i], role_name) == 0) {
            return (int)i;
        }
    }

    return -1;
}


/* ========== TOTP MFA Database Functions ========== */

/**
 * Get TOTP info for a user
 */
int db_auth_get_totp_info(int64_t user_id, char *secret, size_t secret_size, bool *enabled) {
    if (!secret || !enabled || secret_size == 0) {
        log_error("Invalid parameters for db_auth_get_totp_info");
        return -1;
    }

    secret[0] = '\0';
    *enabled = false;

    sqlite3 *db = get_db_handle();
    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    /* Check if TOTP columns exist */
    if (!cached_column_exists("users", "totp_secret") ||
        !cached_column_exists("users", "totp_enabled")) {
        log_debug("TOTP columns not yet available in users table");
        return -1;
    }

    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
        "SELECT totp_secret, totp_enabled FROM users WHERE id = ?;",
        -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare TOTP query: %s", sqlite3_errmsg(db));
        return -1;
    }

    sqlite3_bind_int64(stmt, 1, user_id);

    if (sqlite3_step(stmt) != SQLITE_ROW) {
        sqlite3_finalize(stmt);
        return -1;
    }

    const char *db_secret = (const char *)sqlite3_column_text(stmt, 0);
    *enabled = sqlite3_column_int(stmt, 1) != 0;
    if (db_secret && db_secret[0] != '\0') {
        if (secrets_decrypt_if_encrypted(secret, secret_size, db_secret,
                                         "users.totp_secret") != 0) {
            /* Fail closed: leave the secret empty so verification cannot
             * succeed, but keep *enabled accurate so callers still enforce
             * the MFA challenge instead of letting the user skip it. */
            log_error("totp: cannot decrypt stored secret for user %lld (secrets key missing or wrong)",
                      (long long)user_id);
            secret[0] = '\0';
        }
    }
    sqlite3_finalize(stmt);

    return 0;
}

/**
 * Set or clear the TOTP secret for a user
 */
int db_auth_set_totp_secret(int64_t user_id, const char *secret) {
    if (!secret || !*secret) return db_auth_disable_totp(user_id, NULL);
    /* Encrypt at rest. With no secrets key available, store plaintext with a
     * loud warning (matches the backfill's no-key behavior); with a key, a
     * ciphertext value is stored and the plaintext never reaches the database. */
    char encrypted_secret[256];
    const char *secret_to_store = secret;
    if (secrets_crypto_available()) {
        if (secrets_encrypt_string(encrypted_secret, sizeof(encrypted_secret),
                                   secret, "users.totp_secret") != 0) {
            log_error("totp: failed to encrypt new secret for user %lld; refusing to store it",
                      (long long)user_id);
            return DB_AUTH_IDENTITY_ERROR;
        }
        secret_to_store = encrypted_secret;
    } else {
        log_warn("totp: secrets key unavailable; storing TOTP secret unencrypted");
    }
    sqlite3 *db = lock_auth_database();
    if (!db) return DB_AUTH_IDENTITY_ERROR;
    sqlite3_stmt *stmt = NULL;
    int result = DB_AUTH_IDENTITY_ERROR;
    if (sqlite3_prepare_v2(db,
        "UPDATE users SET totp_secret=?1,updated_at=?2,totp_setup_expires_at=?2+600,totp_last_used_step=-1 "
        "WHERE id=?3 AND totp_enabled=0;", -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, secret_to_store, -1, SQLITE_STATIC);
        sqlite3_bind_int64(stmt, 2, time(NULL));
        sqlite3_bind_int64(stmt, 3, user_id);
        if (sqlite3_step(stmt) == SQLITE_DONE)
            result = sqlite3_changes(db) == 1 ? 0 : DB_AUTH_IDENTITY_CONFLICT;
    }
    sqlite3_finalize(stmt);
    unlock_auth_database(db);
    return result;
}

/**
 * Enable or disable TOTP for a user
 */
int db_auth_enable_totp(int64_t user_id, bool enabled) {
    sqlite3 *db = get_db_handle();
    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    if (!cached_column_exists("users", "totp_enabled")) {
        log_error("totp_enabled column not available");
        return -1;
    }

    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
        "UPDATE users SET totp_enabled = ?, updated_at = ? WHERE id = ?;",
        -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare TOTP enable update: %s", sqlite3_errmsg(db));
        return -1;
    }

    sqlite3_bind_int(stmt, 1, enabled ? 1 : 0);
    sqlite3_bind_int64(stmt, 2, (int64_t)time(NULL));
    sqlite3_bind_int64(stmt, 3, user_id);

    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);

    if (rc != SQLITE_DONE) {
        log_error("Failed to update TOTP enabled: %s", sqlite3_errmsg(db));
        return -1;
    }

    log_info("TOTP %s for user %lld", enabled ? "enabled" : "disabled", (long long)user_id);
    return 0;
}

int db_auth_validate_allowed_login_cidrs(const char *allowed_login_cidrs) {
    char normalized[USER_ALLOWED_LOGIN_CIDRS_MAX] = {0};
    bool has_entries = false;
    return normalize_allowed_login_cidrs(allowed_login_cidrs, normalized, sizeof(normalized), &has_entries);
}

int db_auth_set_allowed_login_cidrs(int64_t user_id, const char *allowed_login_cidrs) {
    sqlite3 *db = get_db_handle();
    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    if (!cached_column_exists("users", "allowed_login_cidrs")) {
        log_error("allowed_login_cidrs column not available");
        return -1;
    }

    char normalized[USER_ALLOWED_LOGIN_CIDRS_MAX] = {0};
    bool has_entries = false;
    if (normalize_allowed_login_cidrs(allowed_login_cidrs, normalized, sizeof(normalized), &has_entries) != 0) {
        log_error("Invalid allowed_login_cidrs value for user %lld", (long long)user_id);
        return -1;
    }

    sqlite3_stmt *stmt;
    int rc = sqlite3_prepare_v2(db,
        "UPDATE users SET allowed_login_cidrs = ?, updated_at = ? WHERE id = ?;",
        -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare allowed_login_cidrs update: %s", sqlite3_errmsg(db));
        return -1;
    }

    if (has_entries) {
        sqlite3_bind_text(stmt, 1, normalized, -1, SQLITE_TRANSIENT);
    } else {
        sqlite3_bind_null(stmt, 1);
    }
    sqlite3_bind_int64(stmt, 2, (int64_t)time(NULL));
    sqlite3_bind_int64(stmt, 3, user_id);

    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);

    if (rc != SQLITE_DONE) {
        log_error("Failed to update allowed_login_cidrs: %s", sqlite3_errmsg(db));
        return -1;
    }

    log_info("allowed_login_cidrs updated for user %lld: %s", (long long)user_id,
             has_entries ? normalized : "(unrestricted)");
    return 0;
}

bool db_auth_ip_allowed_for_user(const user_t *user, const char *client_ip) {
    if (!user) {
        return false;
    }

    if (!user->has_login_cidr_restriction) {
        return true;
    }

    if (!client_ip || client_ip[0] == '\0') {
        return false;
    }

    char cidr_list[USER_ALLOWED_LOGIN_CIDRS_MAX];
    safe_strcpy(cidr_list, user->allowed_login_cidrs, USER_ALLOWED_LOGIN_CIDRS_MAX, 0);

    char *saveptr = NULL;
    for (char *token = strtok_r(cidr_list, ",\n", &saveptr);
         token != NULL;
         token = strtok_r(NULL, ",\n", &saveptr)) {
        char *trimmed = trim_ascii_whitespace(token);
        if (!trimmed || trimmed[0] == '\0') {
            continue;
        }
        if (ip_matches_cidr(client_ip, trimmed)) {
            return true;
        }
    }

    return false;
}

/* F1c credential transitions: every public operation holds both connection and
 * application locks, and commits verification/replay state with its effects. */
static int finish_identity_transaction(sqlite3 *db, int result) {
    if (result != DB_AUTH_IDENTITY_ERROR &&
        sqlite3_exec(db, "COMMIT", NULL, NULL, NULL) != SQLITE_OK)
        result = DB_AUTH_IDENTITY_ERROR;
    if (result == DB_AUTH_IDENTITY_ERROR) sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
    return result;
}

static int identity_source_allowed_locked(sqlite3 *db, int64_t user_id, const char *ip) {
    sqlite3_stmt *stmt = NULL;
    int result = DB_AUTH_IDENTITY_ERROR;
    if (sqlite3_prepare_v2(db, "SELECT is_active,allowed_login_cidrs FROM users WHERE id=?",
                         -1, &stmt, NULL) != SQLITE_OK) return result;
    sqlite3_bind_int64(stmt, 1, user_id);
    int step = sqlite3_step(stmt);
    if (step == SQLITE_ROW) {
        user_t user = {.id = user_id};
        const char *cidrs = (const char *)sqlite3_column_text(stmt, 1);
        if (cidrs && strlen(cidrs) >= sizeof(user.allowed_login_cidrs)) {
            result = DB_AUTH_IDENTITY_INVALID;
        } else {
            if (cidrs) safe_strcpy(user.allowed_login_cidrs, cidrs, sizeof(user.allowed_login_cidrs), 0);
            user.has_login_cidr_restriction = cidrs && *cidrs;
            result = sqlite3_column_int(stmt, 0) && db_auth_ip_allowed_for_user(&user, ip)
                ? 0 : DB_AUTH_IDENTITY_INVALID;
        }
    } else if (step == SQLITE_DONE) result = DB_AUTH_IDENTITY_INVALID;
    sqlite3_finalize(stmt);
    return result;
}

/* No schema-cache calls under the connection mutex: startup migrations provide
 * this schema, and a missing security column must fail closed. */
static int insert_identity_session_locked(sqlite3 *db, int64_t user_id,
        const char *ip, const char *agent, char token[33]) {
    if (generate_random_string(token, 32) != 0) return DB_AUTH_IDENTITY_ERROR;
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db,
        "INSERT INTO sessions(user_id,token,created_at,last_activity_at,idle_expires_at,expires_at,ip_address,user_agent,mfa_pending,mfa_attempts) "
        "VALUES(?1,?2,?3,?3,?4,?5,?6,?7,0,0)", -1, &stmt, NULL) != SQLITE_OK)
        return DB_AUTH_IDENTITY_ERROR;
    int64_t now = time(NULL), expires = now + default_session_absolute_expiry_seconds();
    int64_t idle = now + default_session_idle_expiry_seconds();
    sqlite3_bind_int64(stmt, 1, user_id);
    sqlite3_bind_text(stmt, 2, token, -1, SQLITE_STATIC);
    sqlite3_bind_int64(stmt, 3, now);
    sqlite3_bind_int64(stmt, 4, idle < expires ? idle : expires);
    sqlite3_bind_int64(stmt, 5, expires);
    sqlite3_bind_text(stmt, 6, ip ? ip : "", -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 7, agent ? agent : "", -1, SQLITE_STATIC);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : DB_AUTH_IDENTITY_ERROR;
}

/* A failed or replayed OTP increments the shared account window; a successful
 * OTP consumes its time step. The caller commits these changes even on INVALID.
 * New challenges, password success and repeated setup do not clear the bucket. */
static int check_account_totp_locked(sqlite3 *db, int64_t user_id, const char *code,
                                    bool enrollment) {
    sqlite3_stmt *stmt = NULL;
    int result = DB_AUTH_IDENTITY_ERROR;
    const char *sql = "SELECT totp_secret,totp_enabled,totp_last_used_step,totp_failed_attempts,"
        "totp_window_started_at,totp_setup_expires_at,is_active FROM users WHERE id=?";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) return result;
    sqlite3_bind_int64(stmt, 1, user_id);
    int step = sqlite3_step(stmt);
    if (step != SQLITE_ROW) {
        sqlite3_finalize(stmt);
        return step == SQLITE_DONE ? DB_AUTH_IDENTITY_INVALID : result;
    }
    char secret[128] = {0};
    const char *stored = (const char *)sqlite3_column_text(stmt, 0);
    bool enabled = sqlite3_column_int(stmt, 1) != 0;
    int64_t last = sqlite3_column_int64(stmt, 2);
    int64_t attempts = sqlite3_column_int64(stmt, 3);
    int64_t started = sqlite3_column_int64(stmt, 4);
    int64_t setup_expiry = sqlite3_column_int64(stmt, 5);
    bool active = sqlite3_column_int(stmt, 6) != 0;
    bool valid_secret = stored && *stored;
    if (valid_secret) {
        if (secrets_decrypt_if_encrypted(secret, sizeof(secret), stored,
                                         "users.totp_secret") != 0) {
            log_error("totp: cannot decrypt stored secret for user %lld; verification fails closed",
                      (long long)user_id);
            valid_secret = false;
            secret[0] = '\0';
        }
    }
    sqlite3_finalize(stmt); stmt = NULL;
    int64_t now = time(NULL);
    if (now < 0) return result;
    if (!active || !valid_secret || (enrollment ? enabled || setup_expiry <= now : !enabled))
        return DB_AUTH_IDENTITY_CONFLICT;
    int window = g_config.login_rate_limit_window_seconds >= 10 ? g_config.login_rate_limit_window_seconds : 300;
    int limit = g_config.login_rate_limit_max_attempts > 0 ? g_config.login_rate_limit_max_attempts : 5;
    if (started <= now - window) { started = now; attempts = 0; }
    if (g_config.login_rate_limit_enabled && attempts >= limit) return DB_AUTH_IDENTITY_LIMITED;
    int64_t matched = -1;
    bool accepted = totp_match_step(secret, code, (time_t)now, &matched) == 0 && matched > last;
    if (accepted) {
        sql = "UPDATE users SET totp_last_used_step=?2,totp_failed_attempts=0,totp_window_started_at=0,"
              "totp_enabled=1,totp_setup_expires_at=0,updated_at=?3 WHERE id=?1";
    } else {
        sql = "UPDATE users SET totp_failed_attempts=?2,totp_window_started_at=?3 WHERE id=?1";
    }
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) return result;
    sqlite3_bind_int64(stmt, 1, user_id);
    sqlite3_bind_int64(stmt, 2, accepted ? matched : attempts < INT64_MAX ? attempts + 1 : attempts);
    sqlite3_bind_int64(stmt, 3, accepted ? now : started);
    if (sqlite3_step(stmt) == SQLITE_DONE && sqlite3_changes(db) == 1)
        result = accepted ? 0 : DB_AUTH_IDENTITY_INVALID;
    sqlite3_finalize(stmt);
    return result;
}

int db_auth_verify_totp_enrollment(int64_t user_id, const char *code, const char *keep_session) {
    sqlite3 *db = lock_auth_database();
    if (!db) return DB_AUTH_IDENTITY_ERROR;
    int result = DB_AUTH_IDENTITY_ERROR;
    if (sqlite3_exec(db, "BEGIN IMMEDIATE", NULL, NULL, NULL) != SQLITE_OK) goto done;
    result = check_account_totp_locked(db, user_id, code, true);
    if (result == 0 && revoke_credentials_locked(db, user_id, keep_session) != 0)
        result = DB_AUTH_IDENTITY_ERROR;
    result = finish_identity_transaction(db, result);
done:
    unlock_auth_database(db);
    return result;
}

int db_auth_disable_totp(int64_t user_id, const char *keep_session) {
    sqlite3 *db = lock_auth_database();
    if (!db) return DB_AUTH_IDENTITY_ERROR;
    sqlite3_stmt *stmt = NULL;
    int result = DB_AUTH_IDENTITY_ERROR;
    if (sqlite3_exec(db, "BEGIN IMMEDIATE", NULL, NULL, NULL) != SQLITE_OK) goto done;
    if (sqlite3_prepare_v2(db, "UPDATE users SET totp_secret=NULL,totp_enabled=0,"
        "totp_last_used_step=-1,totp_setup_expires_at=0,totp_failed_attempts=0,totp_window_started_at=0,"
        "updated_at=? WHERE id=?", -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(stmt, 1, time(NULL));
        sqlite3_bind_int64(stmt, 2, user_id);
        if (sqlite3_step(stmt) == SQLITE_DONE && sqlite3_changes(db) == 1)
            result = revoke_credentials_locked(db, user_id, keep_session);
    }
    sqlite3_finalize(stmt);
    result = finish_identity_transaction(db, result);
done:
    unlock_auth_database(db);
    return result;
}

int db_auth_complete_totp_login(int64_t user_id, const char *code,
        const char *challenge, const char *password, const char *ip, const char *agent,
        int trusted_seconds, char session[33], char trusted[33]) {
    if (session) session[0] = '\0';
    if (trusted) trusted[0] = '\0';
    if (!session || !trusted || (!challenge == !password)) return DB_AUTH_IDENTITY_ERROR;
    sqlite3 *db = lock_auth_database();
    if (!db) return DB_AUTH_IDENTITY_ERROR;
    sqlite3_stmt *stmt = NULL;
    int result = DB_AUTH_IDENTITY_ERROR;
    if (sqlite3_exec(db, "BEGIN IMMEDIATE", NULL, NULL, NULL) != SQLITE_OK) goto done;
    result = identity_source_allowed_locked(db, user_id, ip);
    if (result != 0) goto finish;
    if (challenge) {
        const char *sql = "SELECT id FROM sessions WHERE token=?1 AND user_id=?2 AND mfa_pending=1 "
            "AND mfa_attempts BETWEEN 1 AND 5 AND expires_at>?3 AND ip_address=?4 AND user_agent=?5";
        if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) { result = -1; goto finish; }
        sqlite3_bind_text(stmt, 1, challenge, -1, SQLITE_STATIC);
        sqlite3_bind_int64(stmt, 2, user_id);
        sqlite3_bind_int64(stmt, 3, time(NULL));
        sqlite3_bind_text(stmt, 4, ip ? ip : "", -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 5, agent ? agent : "", -1, SQLITE_STATIC);
        int step = sqlite3_step(stmt);
        result = step == SQLITE_ROW ? 0 : step == SQLITE_DONE ? DB_AUTH_IDENTITY_INVALID : DB_AUTH_IDENTITY_ERROR;
        sqlite3_finalize(stmt); stmt = NULL;
        if (result != 0) goto finish;
    } else if (db_auth_verify_password(user_id, password) != 0) {
        result = DB_AUTH_IDENTITY_INVALID; goto finish;
    }
    result = check_account_totp_locked(db, user_id, code, false);
    if (result != 0) goto finish;
    if (challenge) {
        if (sqlite3_prepare_v2(db, "DELETE FROM sessions WHERE token=? AND user_id=? AND mfa_pending=1",
                             -1, &stmt, NULL) != SQLITE_OK) { result = -1; goto finish; }
        sqlite3_bind_text(stmt, 1, challenge, -1, SQLITE_STATIC);
        sqlite3_bind_int64(stmt, 2, user_id);
        result = sqlite3_step(stmt) == SQLITE_DONE && sqlite3_changes(db) == 1 ? 0 : -1;
        sqlite3_finalize(stmt); stmt = NULL;
        if (result != 0) goto finish;
    }
    result = insert_identity_session_locked(db, user_id, ip, agent, session);
    if (result == 0 && trusted_seconds > 0)
        result = db_auth_create_trusted_device(user_id, ip, agent, trusted_seconds, trusted, 33);
finish:
    result = finish_identity_transaction(db, result);
done:
    sqlite3_finalize(stmt);
    unlock_auth_database(db);
    if (result != 0) session[0] = trusted[0] = '\0';
    return result;
}

int db_auth_create_password_session(int64_t user_id, const char *password,
        const char *trusted_token, const char *ip, const char *agent, char session[33]) {
    if (session) session[0] = '\0';
    if (!session || !password) return DB_AUTH_IDENTITY_ERROR;
    sqlite3 *db = lock_auth_database();
    if (!db) return DB_AUTH_IDENTITY_ERROR;
    int result = DB_AUTH_IDENTITY_ERROR;
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_exec(db, "BEGIN IMMEDIATE", NULL, NULL, NULL) != SQLITE_OK) goto done;
    result = identity_source_allowed_locked(db, user_id, ip);
    if (result != 0) goto finish;
    if (db_auth_verify_password(user_id, password) != 0) { result = DB_AUTH_IDENTITY_INVALID; goto finish; }
    if (sqlite3_prepare_v2(db, "SELECT totp_enabled FROM users WHERE id=?", -1, &stmt, NULL) != SQLITE_OK) { result = -1; goto finish; }
    sqlite3_bind_int64(stmt, 1, user_id);
    if (sqlite3_step(stmt) != SQLITE_ROW) { result = -1; goto finish; }
    bool needs_mfa = sqlite3_column_int(stmt, 0) != 0;
    sqlite3_finalize(stmt); stmt = NULL;
    if (needs_mfa && (!trusted_token || !*trusted_token || db_auth_validate_trusted_device(user_id, trusted_token) != 0)) {
        result = DB_AUTH_IDENTITY_INVALID; goto finish;
    }
    result = insert_identity_session_locked(db, user_id, ip, agent, session);
finish:
    sqlite3_finalize(stmt); stmt = NULL;
    result = finish_identity_transaction(db, result);
done:
    sqlite3_finalize(stmt);
    unlock_auth_database(db);
    if (result != 0) session[0] = '\0';
    return result;
}
