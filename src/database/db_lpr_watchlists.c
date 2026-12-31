/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

/*
 * Protected LPR watchlists. Plates are stored exactly like protected reads:
 * an HMAC-SHA256 blind index plus AES-256-GCM ciphertext. The AAD convention
 * mirrors db_lpr_reads.c ("<id>|<time-ms>|<domain>"):
 *   "<list_uuid>|<created_at_ms>|lpr_watchlist_entry"
 * Plaintext plates never touch the database, logs, audit trail, or events;
 * only the lpr_crypto_fingerprint hex is exposed to callers.
 *
 * v1 semantics: BOTH kinds are ALERT-ONLY. A match emits
 * io.lightnvr.recognition.plate_watchlist_match.v1; nothing is blocked.
 */

#define _POSIX_C_SOURCE 200809L

#include "database/db_lpr_watchlists.h"

#include <sqlite3.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "core/logger.h"
#include "database/db_core.h"
#include "utils/lpr_crypto.h"
#include "video/onvif_event.h"
#include "utils/memory.h"
#include "utils/strings.h"
#include "utils/uuid.h"

static int64_t current_time_ms(void) {
    struct timespec now;
    if (clock_gettime(CLOCK_REALTIME, &now) != 0) return (int64_t)time(NULL) * 1000;
    return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static void digest_hex(const uint8_t digest[LPR_CRYPTO_HMAC_SIZE], char output[65]) {
    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < LPR_CRYPTO_HMAC_SIZE; ++i) {
        output[i * 2] = hex[digest[i] >> 4];
        output[i * 2 + 1] = hex[digest[i] & 0x0f];
    }
    output[64] = '\0';
}

static int make_entry_aad(const char *list_uuid, int64_t created_at_ms,
                          char *output, size_t output_size) {
    int written = snprintf(output, output_size, "%s|%lld|lpr_watchlist_entry",
                           list_uuid, (long long)created_at_ms);
    return written > 0 && (size_t)written < output_size ? written : -1;
}

static bool valid_kind(const char *kind) {
    return kind && (strcmp(kind, "allow") == 0 || strcmp(kind, "deny") == 0);
}

static bool valid_name(const char *name) {
    if (!name) return false;
    size_t length = strnlen(name, LPR_WATCHLIST_NAME_MAX + 1);
    return length >= 1 && length <= LPR_WATCHLIST_NAME_MAX;
}

int db_lpr_watchlist_create(const char *name, const char *kind,
                            const char *created_by,
                            char uuid_out[LPR_WATCHLIST_UUID_SIZE]) {
    if (uuid_out) uuid_out[0] = '\0';
    if (!valid_name(name) || !valid_kind(kind)) return -1;
    if (created_by && strnlen(created_by, 65) > 64) return -1;

    char uuid[LPR_WATCHLIST_UUID_SIZE];
    if (lightnvr_uuid_generate_v4(uuid) != 0) return -1;

    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    if (!db || !mutex) return -1;

    const char *sql =
        "INSERT INTO lpr_watchlists (uuid, name, kind, created_by, created_at) "
        "VALUES (?,?,?,?,?);";
    pthread_mutex_lock(mutex);
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, uuid, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, name, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 3, kind, -1, SQLITE_TRANSIENT);
        if (created_by && created_by[0]) {
            sqlite3_bind_text(stmt, 4, created_by, -1, SQLITE_TRANSIENT);
        } else {
            sqlite3_bind_null(stmt, 4);
        }
        sqlite3_bind_int64(stmt, 5, current_time_ms());
        rc = sqlite3_step(stmt);
    }
    if (stmt) sqlite3_finalize(stmt);
    pthread_mutex_unlock(mutex);

    if (rc != SQLITE_DONE) {
        log_error("Failed to create LPR watchlist: %s", sqlite3_errmsg(db));
        return -1;
    }
    if (uuid_out) snprintf(uuid_out, LPR_WATCHLIST_UUID_SIZE, "%s", uuid);
    return 0;
}

static void copy_sql_text(char *output, size_t size, sqlite3_stmt *stmt, int column) {
    const unsigned char *value = sqlite3_column_text(stmt, column);
    snprintf(output, size, "%s", value ? (const char *)value : "");
}

static void decode_list(sqlite3_stmt *stmt, lpr_watchlist_t *out, int base) {
    memset(out, 0, sizeof(*out));
    copy_sql_text(out->uuid, sizeof(out->uuid), stmt, base + 0);
    copy_sql_text(out->name, sizeof(out->name), stmt, base + 1);
    copy_sql_text(out->kind, sizeof(out->kind), stmt, base + 2);
    if (sqlite3_column_type(stmt, base + 3) != SQLITE_NULL) {
        copy_sql_text(out->created_by, sizeof(out->created_by), stmt, base + 3);
    }
    out->created_at = sqlite3_column_int64(stmt, base + 4);
    out->entry_count = (uint32_t)sqlite3_column_int(stmt, base + 5);
}

#define LIST_SELECT \
    "SELECT l.uuid, l.name, l.kind, l.created_by, l.created_at, " \
    "(SELECT COUNT(*) FROM lpr_watchlist_entries e WHERE e.list_uuid = l.uuid) " \
    "FROM lpr_watchlists l "

int db_lpr_watchlist_get(const char *uuid, lpr_watchlist_t *out) {
    if (!uuid || !lightnvr_uuid_is_valid(uuid) || !out) return -1;
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    if (!db || !mutex) return -1;

    pthread_mutex_lock(mutex);
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db, LIST_SELECT "WHERE l.uuid = ?;", -1,
                                &stmt, NULL);
    if (rc == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, uuid, -1, SQLITE_TRANSIENT);
        rc = sqlite3_step(stmt);
    }
    if (rc == SQLITE_ROW) {
        decode_list(stmt, out, 0);
    }
    if (stmt) sqlite3_finalize(stmt);
    pthread_mutex_unlock(mutex);
    return rc == SQLITE_ROW ? 0 : -1;
}

int db_lpr_watchlists_list(lpr_watchlist_t *out, size_t capacity,
                           size_t *count) {
    if (!out || capacity == 0 || !count) return -1;
    *count = 0;
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    if (!db || !mutex) return -1;

    pthread_mutex_lock(mutex);
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db, LIST_SELECT "ORDER BY l.created_at, l.uuid;",
                                -1, &stmt, NULL);
    size_t written = 0;
    if (rc == SQLITE_OK) {
        while (written < capacity && (rc = sqlite3_step(stmt)) == SQLITE_ROW) {
            decode_list(stmt, &out[written], 0);
            written++;
        }
    }
    if (stmt) sqlite3_finalize(stmt);
    pthread_mutex_unlock(mutex);
    if (rc != SQLITE_DONE && rc != SQLITE_ROW) return -1;
    *count = written;
    return 0;
}

int db_lpr_watchlist_delete(const char *uuid) {
    if (!uuid || !lightnvr_uuid_is_valid(uuid)) return -1;
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    if (!db || !mutex) return -1;
    pthread_mutex_lock(mutex);
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db, "DELETE FROM lpr_watchlists WHERE uuid = ?;",
                                -1, &stmt, NULL);
    if (rc == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, uuid, -1, SQLITE_TRANSIENT);
        rc = sqlite3_step(stmt);
    }
    int changed = sqlite3_changes(db);
    if (stmt) sqlite3_finalize(stmt);
    pthread_mutex_unlock(mutex);
    if (rc != SQLITE_DONE) return -1;
    return changed == 1 ? 0 : 1;
}

int db_lpr_watchlist_entry_add(const char *list_uuid, const char *plate,
                               const char *label,
                               char entry_uuid_out[LPR_WATCHLIST_UUID_SIZE],
                               char fingerprint_hex[LPR_FINGERPRINT_HEX_SIZE]) {
    if (entry_uuid_out) entry_uuid_out[0] = '\0';
    if (fingerprint_hex) fingerprint_hex[0] = '\0';
    if (!list_uuid || !lightnvr_uuid_is_valid(list_uuid) || !plate ||
        !plate[0]) return -1;
    if (label && strnlen(label, LPR_WATCHLIST_LABEL_MAX + 1) >
                    LPR_WATCHLIST_LABEL_MAX) return -1;

    char canonical[ONVIF_LPR_PLATE_MAX];
    if (lpr_canonicalize_plate(plate, canonical, sizeof(canonical)) < 0)
        return -1;

    uint8_t blind_index[LPR_CRYPTO_HMAC_SIZE] = {0};
    uint8_t fingerprint[LPR_CRYPTO_HMAC_SIZE] = {0};
    if (lpr_crypto_blind_index(canonical, blind_index) != 0 ||
        lpr_crypto_fingerprint(canonical, strlen(canonical), fingerprint) != 0) {
        secure_zero_memory(canonical, sizeof(canonical));
        secure_zero_memory(blind_index, sizeof(blind_index));
        secure_zero_memory(fingerprint, sizeof(fingerprint));
        return -1;
    }
    char fingerprint_hex_buf[LPR_FINGERPRINT_HEX_SIZE];
    digest_hex(fingerprint, fingerprint_hex_buf);
    secure_zero_memory(fingerprint, sizeof(fingerprint));

    char entry_uuid[LPR_WATCHLIST_UUID_SIZE];
    if (lightnvr_uuid_generate_v4(entry_uuid) != 0) {
        secure_zero_memory(canonical, sizeof(canonical));
        secure_zero_memory(blind_index, sizeof(blind_index));
        return -1;
    }
    int64_t created_at = current_time_ms();

    char aad[256];
    if (make_entry_aad(list_uuid, created_at, aad, sizeof(aad)) < 0) {
        secure_zero_memory(canonical, sizeof(canonical));
        secure_zero_memory(blind_index, sizeof(blind_index));
        return -1;
    }

    uint8_t nonce[LPR_CRYPTO_NONCE_SIZE] = {0};
    uint8_t ciphertext[ONVIF_LPR_PLATE_MAX] = {0};
    uint8_t tag[LPR_CRYPTO_TAG_SIZE] = {0};
    size_t ciphertext_len = 0;
    int encrypt_ok = lpr_crypto_encrypt(canonical, aad, strlen(aad), nonce,
                                        ciphertext, sizeof(ciphertext),
                                        &ciphertext_len, tag) == 0;
    secure_zero_memory(canonical, sizeof(canonical));
    if (!encrypt_ok) {
        secure_zero_memory(blind_index, sizeof(blind_index));
        return -1;
    }

    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    if (!db || !mutex) {
        secure_zero_memory(blind_index, sizeof(blind_index));
        return -1;
    }

    pthread_mutex_lock(mutex);

    /* The list must exist. */
    sqlite3_stmt *check = NULL;
    int rc = sqlite3_prepare_v2(db,
        "SELECT 1 FROM lpr_watchlists WHERE uuid = ?;", -1, &check, NULL);
    if (rc == SQLITE_OK) {
        sqlite3_bind_text(check, 1, list_uuid, -1, SQLITE_TRANSIENT);
        rc = sqlite3_step(check);
    }
    bool list_exists = rc == SQLITE_ROW;
    if (check) sqlite3_finalize(check);
    if (!list_exists) {
        pthread_mutex_unlock(mutex);
        secure_zero_memory(blind_index, sizeof(blind_index));
        return 1;
    }

    /* Reject a duplicate plate on the same list. */
    sqlite3_stmt *dupe = NULL;
    rc = sqlite3_prepare_v2(db,
        "SELECT 1 FROM lpr_watchlist_entries "
        "WHERE list_uuid = ? AND plate_exact_hmac = ?;", -1, &dupe, NULL);
    if (rc == SQLITE_OK) {
        sqlite3_bind_text(dupe, 1, list_uuid, -1, SQLITE_TRANSIENT);
        sqlite3_bind_blob(dupe, 2, blind_index, sizeof(blind_index),
                          SQLITE_TRANSIENT);
        rc = sqlite3_step(dupe);
    }
    bool duplicate = rc == SQLITE_ROW;
    if (dupe) sqlite3_finalize(dupe);
    if (duplicate) {
        pthread_mutex_unlock(mutex);
        secure_zero_memory(blind_index, sizeof(blind_index));
        secure_zero_memory(nonce, sizeof(nonce));
        secure_zero_memory(ciphertext, sizeof(ciphertext));
        secure_zero_memory(tag, sizeof(tag));
        return 2;
    }

    rc = SQLITE_ERROR;
    sqlite3_stmt *stmt = NULL;
    const char *sql =
        "INSERT INTO lpr_watchlist_entries "
        "(uuid, list_uuid, plate_exact_hmac, plate_ciphertext, plate_nonce, "
        " plate_tag, label, created_at) "
        "VALUES (?,?,?,?,?,?,?,?);";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, entry_uuid, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, list_uuid, -1, SQLITE_TRANSIENT);
        sqlite3_bind_blob(stmt, 3, blind_index, sizeof(blind_index),
                          SQLITE_TRANSIENT);
        sqlite3_bind_blob(stmt, 4, ciphertext, (int)ciphertext_len,
                          SQLITE_TRANSIENT);
        sqlite3_bind_blob(stmt, 5, nonce, sizeof(nonce), SQLITE_TRANSIENT);
        sqlite3_bind_blob(stmt, 6, tag, sizeof(tag), SQLITE_TRANSIENT);
        if (label && label[0]) sqlite3_bind_text(stmt, 7, label, -1,
                                                 SQLITE_TRANSIENT);
        else sqlite3_bind_null(stmt, 7);
        sqlite3_bind_int64(stmt, 8, created_at);
        rc = sqlite3_step(stmt);
    }
    if (stmt) sqlite3_finalize(stmt);
    pthread_mutex_unlock(mutex);

    secure_zero_memory(blind_index, sizeof(blind_index));
    secure_zero_memory(nonce, sizeof(nonce));
    secure_zero_memory(ciphertext, sizeof(ciphertext));
    secure_zero_memory(tag, sizeof(tag));

    if (rc != SQLITE_DONE) {
        log_error("Failed to add LPR watchlist entry: %s", sqlite3_errmsg(db));
        return -1;
    }
    if (entry_uuid_out) snprintf(entry_uuid_out, LPR_WATCHLIST_UUID_SIZE, "%s",
                                 entry_uuid);
    if (fingerprint_hex) memcpy(fingerprint_hex, fingerprint_hex_buf,
                                LPR_FINGERPRINT_HEX_SIZE);
    return 0;
}

int db_lpr_watchlist_entry_remove(const char *list_uuid,
                                  const char *entry_uuid,
                                  char fingerprint_hex[LPR_FINGERPRINT_HEX_SIZE]) {
    if (fingerprint_hex) fingerprint_hex[0] = '\0';
    if (!list_uuid || !lightnvr_uuid_is_valid(list_uuid) ||
        !entry_uuid || !lightnvr_uuid_is_valid(entry_uuid)) return -1;

    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    if (!db || !mutex) return -1;

    pthread_mutex_lock(mutex);
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(
        db,
        "SELECT plate_nonce, plate_ciphertext, plate_tag, created_at "
        "FROM lpr_watchlist_entries WHERE uuid = ? AND list_uuid = ?;",
        -1, &stmt, NULL);
    if (rc == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, entry_uuid, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, list_uuid, -1, SQLITE_TRANSIENT);
        rc = sqlite3_step(stmt);
    }
    if (rc != SQLITE_ROW) {
        if (stmt) sqlite3_finalize(stmt);
        pthread_mutex_unlock(mutex);
        return rc == SQLITE_DONE ? 1 : -1;
    }
    const uint8_t *nonce = sqlite3_column_blob(stmt, 0);
    int nonce_len = sqlite3_column_bytes(stmt, 0);
    const uint8_t *ciphertext = sqlite3_column_blob(stmt, 1);
    int ciphertext_len = sqlite3_column_bytes(stmt, 1);
    const uint8_t *tag = sqlite3_column_blob(stmt, 2);
    int tag_len = sqlite3_column_bytes(stmt, 2);
    int64_t created_at = sqlite3_column_int64(stmt, 3);

    char aad[256];
    char fingerprint_buf[LPR_FINGERPRINT_HEX_SIZE] = {0};
    bool decrypted = false;
    if (nonce && nonce_len == LPR_CRYPTO_NONCE_SIZE && ciphertext &&
        ciphertext_len > 0 && tag && tag_len == LPR_CRYPTO_TAG_SIZE &&
        make_entry_aad(list_uuid, created_at, aad, sizeof(aad)) >= 0) {
        char plaintext[ONVIF_LPR_PLATE_MAX] = {0};
        if (lpr_crypto_decrypt(ciphertext, (size_t)ciphertext_len, aad,
                               strlen(aad), nonce, tag, plaintext,
                               sizeof(plaintext)) == 0) {
            uint8_t fp[LPR_CRYPTO_HMAC_SIZE];
            if (lpr_crypto_fingerprint(plaintext, strlen(plaintext), fp) == 0) {
                digest_hex(fp, fingerprint_buf);
                secure_zero_memory(fp, sizeof(fp));
                decrypted = true;
            }
        }
        secure_zero_memory(plaintext, sizeof(plaintext));
    }
    if (stmt) sqlite3_finalize(stmt);

    int removed = -1;
    if (sqlite3_prepare_v2(db,
                           "DELETE FROM lpr_watchlist_entries "
                           "WHERE uuid = ? AND list_uuid = ?;",
                           -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, entry_uuid, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, list_uuid, -1, SQLITE_TRANSIENT);
        rc = sqlite3_step(stmt);
        removed = (rc == SQLITE_DONE && sqlite3_changes(db) == 1) ? 0 : -1;
    }
    if (stmt) sqlite3_finalize(stmt);
    pthread_mutex_unlock(mutex);

    if (removed == 0 && fingerprint_hex && decrypted) {
        memcpy(fingerprint_hex, fingerprint_buf, LPR_FINGERPRINT_HEX_SIZE);
    }
    return removed;
}

int db_lpr_watchlist_match(const char *canonical_plate,
                           lpr_watchlist_match_t *matches, size_t capacity,
                           size_t *match_count,
                           char fingerprint_hex[LPR_FINGERPRINT_HEX_SIZE]) {
    if (fingerprint_hex) fingerprint_hex[0] = '\0';
    if (!canonical_plate || !canonical_plate[0] || !matches || capacity == 0 ||
        !match_count) return -1;
    *match_count = 0;
    if (!lpr_crypto_key_available()) return -1;

    uint8_t blind_index[LPR_CRYPTO_HMAC_SIZE];
    uint8_t fingerprint[LPR_CRYPTO_HMAC_SIZE];
    if (lpr_crypto_blind_index(canonical_plate, blind_index) != 0 ||
        lpr_crypto_fingerprint(canonical_plate, strlen(canonical_plate),
                               fingerprint) != 0) {
        secure_zero_memory(blind_index, sizeof(blind_index));
        return -1;
    }
    char fp_hex[LPR_FINGERPRINT_HEX_SIZE];
    digest_hex(fingerprint, fp_hex);
    secure_zero_memory(fingerprint, sizeof(fingerprint));

    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    if (!db || !mutex) {
        secure_zero_memory(blind_index, sizeof(blind_index));
        return -1;
    }

    pthread_mutex_lock(mutex);
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(
        db,
        "SELECT DISTINCT l.uuid, l.name, l.kind "
        "FROM lpr_watchlist_entries e "
        "JOIN lpr_watchlists l ON l.uuid = e.list_uuid "
        "WHERE e.plate_exact_hmac = ?;",
        -1, &stmt, NULL);
    size_t count = 0;
    if (rc == SQLITE_OK) {
        sqlite3_bind_blob(stmt, 1, blind_index, sizeof(blind_index),
                          SQLITE_TRANSIENT);
        while (count < capacity && (rc = sqlite3_step(stmt)) == SQLITE_ROW) {
            lpr_watchlist_match_t *match = &matches[count];
            memset(match, 0, sizeof(*match));
            copy_sql_text(match->list_uuid, sizeof(match->list_uuid), stmt, 0);
            copy_sql_text(match->list_name, sizeof(match->list_name), stmt, 1);
            copy_sql_text(match->kind, sizeof(match->kind), stmt, 2);
            memcpy(match->fingerprint, fp_hex, sizeof(match->fingerprint));
            count++;
        }
    }
    if (stmt) sqlite3_finalize(stmt);
    pthread_mutex_unlock(mutex);
    secure_zero_memory(blind_index, sizeof(blind_index));

    if (rc != SQLITE_DONE && rc != SQLITE_ROW) return -1;
    *match_count = count;
    if (fingerprint_hex) memcpy(fingerprint_hex, fp_hex, sizeof(fp_hex));
    return 0;
}
