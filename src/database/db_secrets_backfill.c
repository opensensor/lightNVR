/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#define _POSIX_C_SOURCE 200809L
#define _GNU_SOURCE

#include "database/db_secrets_backfill.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <sqlite3.h>

#include <cjson/cJSON.h>

#include "core/config.h"
#include "core/logger.h"
#include "database/db_core.h"
#include "database/db_system_settings.h"
#include "utils/memory.h"
#include "utils/secrets_crypto.h"

/* The AAD for every backfilled column is "table.column". */
typedef struct {
    const char *table;
    const char *column;
} secrets_target_t;

static const secrets_target_t SECRETS_TARGETS[] = {
    { "streams", "url" },
    { "streams", "sub_stream_url" },
    { "streams", "publish_url" },
    { "streams", "detection_url" },
    { "streams", "go2rtc_source_override" },
    { "streams", "onvif_password" },
    { "users", "totp_secret" },
    { "event_destinations", "password" },
    { "event_destinations", "webhook_secret" },
};
#define SECRETS_TARGET_COUNT (sizeof(SECRETS_TARGETS) / sizeof(SECRETS_TARGETS[0]))

#define MARKER_KEY "secrets_backfill_version"
#define BLOCKED_KEY "secrets_backfill_blocked"
#define DECRYPT_DONE_KEY "secrets_decrypt_done"

static void target_name(const secrets_target_t *t, char *out, size_t out_len) {
    snprintf(out, out_len, "%s.%s", t->table, t->column);
}

/* ----------------------------------------------------------------------- */
/* Marker (system_settings.secrets_backfill_version)                       */
/*                                                                         */
/* Shape: {"complete": false, "targets": {"streams.url": <rowid>, ...}}    */
/* Written inside the same transaction as each batch so a crash cannot     */
/* advance the marker past committed rows.                                  */
/* ----------------------------------------------------------------------- */

static cJSON *marker_load(sqlite3 *db) {
    const char *sql = "SELECT value FROM system_settings WHERE key = '" MARKER_KEY "';";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) return NULL;
    cJSON *root = NULL;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        const char *value = (const char *)sqlite3_column_text(stmt, 0);
        if (value) root = cJSON_Parse(value);
    }
    sqlite3_finalize(stmt);
    return root;
}

static cJSON *marker_targets(cJSON *root) {
    if (!root) {
        root = cJSON_CreateObject();
        if (!root) return NULL;
        cJSON *targets = cJSON_CreateObject();
        if (!targets) { cJSON_Delete(root); return NULL; }
        cJSON_AddBoolToObject(root, "complete", 0);
        cJSON_AddItemToObject(root, "targets", targets);
        return root;
    }
    cJSON *targets = cJSON_GetObjectItemCaseSensitive(root, "targets");
    if (!cJSON_IsObject(targets)) {
        targets = cJSON_CreateObject();
        if (!targets) return root; /* keep root; caller will see no targets */
        cJSON_AddItemToObject(root, "targets", targets);
    }
    return root;
}

/* Persist marker inside an open transaction on db. Returns 0 on success. */
static int marker_save(sqlite3 *db, cJSON *root) {
    char *printed = cJSON_PrintUnformatted(root);
    if (!printed) return -1;
    const char *sql =
        "INSERT INTO system_settings (key, value, updated_at) VALUES ('" MARKER_KEY "', ?, strftime('%s','now')) "
        "ON CONFLICT(key) DO UPDATE SET value = excluded.value, updated_at = excluded.updated_at;";
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, printed, -1, SQLITE_TRANSIENT);
        rc = sqlite3_step(stmt) == SQLITE_DONE ? SQLITE_OK : SQLITE_ERROR;
    }
    sqlite3_finalize(stmt);
    free(printed);
    return rc == SQLITE_OK ? 0 : -1;
}

static void marker_set_target(cJSON *root, const char *name, long long rowid) {
    if (!root) return;
    cJSON *targets = cJSON_GetObjectItemCaseSensitive(root, "targets");
    if (!cJSON_IsObject(targets)) return;
    cJSON *old = cJSON_DetachItemFromObjectCaseSensitive(targets, name);
    if (old) cJSON_Delete(old);
    cJSON_AddNumberToObject(targets, name, (double)rowid);
}

/* ----------------------------------------------------------------------- */
/* Scanning                                                                 */
/* ----------------------------------------------------------------------- */

static int scan_handle(sqlite3 *db, db_secrets_scan_result_t *out) {
    memset(out, 0, sizeof(*out));
    out->tables_csv[0] = '\0';
    size_t csv_used = 0;

    for (size_t i = 0; i < SECRETS_TARGET_COUNT; i++) {
        char tname[64];
        target_name(&SECRETS_TARGETS[i], tname, sizeof(tname));
        char enc_query[256], plain_query[256];
        snprintf(enc_query, sizeof(enc_query),
                 "SELECT count(*) FROM %s WHERE %s IS NOT NULL AND substr(%s,1,7) = 'enc:v1:';",
                 SECRETS_TARGETS[i].table, SECRETS_TARGETS[i].column, SECRETS_TARGETS[i].column);
        snprintf(plain_query, sizeof(plain_query),
                 "SELECT count(*) FROM %s WHERE %s IS NOT NULL AND %s != '' AND substr(%s,1,7) != 'enc:v1:';",
                 SECRETS_TARGETS[i].table, SECRETS_TARGETS[i].column,
                 SECRETS_TARGETS[i].column, SECRETS_TARGETS[i].column);

        sqlite3_stmt *stmt = NULL;
        int enc = 0, plain = 0;
        if (sqlite3_prepare_v2(db, enc_query, -1, &stmt, NULL) == SQLITE_OK) {
            if (sqlite3_step(stmt) == SQLITE_ROW) enc = sqlite3_column_int(stmt, 0);
            sqlite3_finalize(stmt);
        } else {
            /* Table/column missing (e.g. older DB): skip silently. */
            sqlite3_finalize(stmt);
            continue;
        }
        stmt = NULL;
        if (sqlite3_prepare_v2(db, plain_query, -1, &stmt, NULL) == SQLITE_OK) {
            if (sqlite3_step(stmt) == SQLITE_ROW) plain = sqlite3_column_int(stmt, 0);
            sqlite3_finalize(stmt);
        } else {
            sqlite3_finalize(stmt);
            continue;
        }

        out->encrypted_count += enc;
        out->plaintext_count += plain;
        if (enc > 0) {
            size_t need = strlen(tname) + (csv_used ? 1 : 0) + 1;
            if (csv_used + need <= sizeof(out->tables_csv)) {
                if (csv_used) out->tables_csv[csv_used++] = ',';
                memcpy(out->tables_csv + csv_used, tname, strlen(tname) + 1);
                csv_used += strlen(tname);
            }
        }
    }
    return 0;
}

int db_secrets_scan_file(const char *db_path, db_secrets_scan_result_t *out) {
    if (!db_path || !out) return -1;
    sqlite3 *db = NULL;
    int rc = sqlite3_open_v2(db_path, &db,
                             SQLITE_OPEN_READONLY | SQLITE_OPEN_PRIVATECACHE,
                             NULL);
    if (rc != SQLITE_OK) {
        log_error("secrets scan: cannot open %s: %s", db_path,
                  db ? sqlite3_errmsg(db) : sqlite3_errstr(rc));
        if (db) sqlite3_close(db);
        return -1;
    }
    sqlite3_busy_timeout(db, 2000);
    int result = scan_handle(db, out);
    sqlite3_close(db);
    return result;
}

/* ----------------------------------------------------------------------- */
/* Backfill                                                                 */
/* ----------------------------------------------------------------------- */

/* Encrypt all remaining plaintext values of one target column, in batches of
 * SECRETS_BACKFILL_BATCH_ROWS. The progress marker is updated inside the
 * same transaction as each batch. Returns number of values encrypted, or
 * -1 on error (batch rolled back, marker untouched). */
static int backfill_target_encrypt(sqlite3 *db, const secrets_target_t *target,
                                   cJSON *marker, int *counts) {
    char name[64];
    target_name(target, name, sizeof(name));
    // A previous run may have processed rows since rewritten without a key.
    // Resume by selecting only plaintext, including rows below the old marker.
    long long last = 0;
    int total = 0;

    char select_sql[512];
    snprintf(select_sql, sizeof(select_sql),
             "SELECT rowid, %s FROM %s WHERE rowid > ?1 AND %s IS NOT NULL AND %s != '' "
             "AND substr(%s,1,7) != 'enc:v1:' ORDER BY rowid LIMIT %d;",
             target->column, target->table, target->column,
             target->column, target->column, SECRETS_BACKFILL_BATCH_ROWS);

    char update_sql[512];
    snprintf(update_sql, sizeof(update_sql),
             "UPDATE %s SET %s = ?1 WHERE rowid = ?2;",
             target->table, target->column);

    for (;;) {
        sqlite3_stmt *sel = NULL;
        if (sqlite3_prepare_v2(db, select_sql, -1, &sel, NULL) != SQLITE_OK) {
            log_error("secrets backfill: prepare failed for %s: %s",
                      name, sqlite3_errmsg(db));
            return -1;
        }
        sqlite3_bind_int64(sel, 1, (sqlite3_int64)last);

        long long rowids[SECRETS_BACKFILL_BATCH_ROWS];
        char *values[SECRETS_BACKFILL_BATCH_ROWS];
        int n = 0;
        while (n < SECRETS_BACKFILL_BATCH_ROWS && sqlite3_step(sel) == SQLITE_ROW) {
            rowids[n] = sqlite3_column_int64(sel, 0);
            const char *text = (const char *)sqlite3_column_text(sel, 1);
            values[n] = text ? strdup(text) : NULL;
            if (!values[n]) {
                log_error("secrets backfill: out of memory copying %s row %lld",
                          name, rowids[n]);
                sqlite3_finalize(sel);
                for (int i = 0; i < n; i++) free(values[i]);
                return -1;
            }
            n++;
        }
        sqlite3_finalize(sel);
        if (n == 0) break;

        if (sqlite3_exec(db, "BEGIN", NULL, NULL, NULL) != SQLITE_OK) {
            for (int i = 0; i < n; i++) free(values[i]);
            log_error("secrets backfill: failed to begin transaction for %s", name);
            return -1;
        }

        int batch_ok = 1;
        for (int i = 0; i < n; i++) {
            size_t src_len = strlen(values[i]);
            size_t out_size = secrets_encrypted_string_size(src_len);
            if (out_size == 0) { batch_ok = 0; break; }
            char *encrypted = malloc(out_size);
            if (!encrypted) { batch_ok = 0; break; }
            if (secrets_encrypt_string(encrypted, out_size, values[i], name) != 0) {
                free(encrypted);
                batch_ok = 0;
                break;
            }
            sqlite3_stmt *upd = NULL;
            if (sqlite3_prepare_v2(db, update_sql, -1, &upd, NULL) != SQLITE_OK) {
                free(encrypted);
                batch_ok = 0;
                break;
            }
            sqlite3_bind_text(upd, 1, encrypted, -1, SQLITE_TRANSIENT);
            sqlite3_bind_int64(upd, 2, (sqlite3_int64)rowids[i]);
            int step = sqlite3_step(upd);
            sqlite3_finalize(upd);
            free(encrypted);
            secure_zero_memory(values[i], strlen(values[i]));
            free(values[i]);
            values[i] = NULL;
            if (step != SQLITE_DONE) { batch_ok = 0; }
            if (!batch_ok) break;
        }
        /* Advance the marker to the largest rowid in this batch, inside the
         * same transaction, so a crash cannot lose committed rows. */
        if (batch_ok) {
            marker_set_target(marker, name, rowids[n - 1]);
            if (marker_save(db, marker) != 0) batch_ok = 0;
        }
        if (!batch_ok) {
            sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
            for (int i = 0; i < n; i++) { free(values[i]); }
            log_error("secrets backfill: failed to encrypt batch for %s (rolled back)", name);
            return -1;
        }
        if (sqlite3_exec(db, "COMMIT", NULL, NULL, NULL) != SQLITE_OK) {
            sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
            for (int i = 0; i < n; i++) free(values[i]);
            log_error("secrets backfill: commit failed for %s (rolled back)", name);
            return -1;
        }
        total += n;
        last = rowids[n - 1];
        for (int i = 0; i < n; i++) free(values[i]);
        if (n < SECRETS_BACKFILL_BATCH_ROWS) break;
    }

    if (counts) counts[0] = total;
    return total;
}

static int backfill_encrypt_all(sqlite3 *db) {
    db_secrets_scan_result_t scan;
    /* Count what is still plaintext to drive the blocked-marker decision. */
    if (scan_handle(db, &scan) != 0) return -1;
    if (scan.plaintext_count == 0) {
        /* Ensure complete marker + clear blocked flag. */
        cJSON *marker = marker_load(db);
        marker = marker_targets(marker);
        if (marker) {
            cJSON_DeleteItemFromObjectCaseSensitive(marker, "complete");
            cJSON_AddBoolToObject(marker, "complete", 1);
            marker_save(db, marker); /* outside tx is fine; idempotent */
            cJSON_Delete(marker);
        }
        db_set_system_setting(BLOCKED_KEY, "0");
        log_info("secrets backfill: nothing to backfill (no plaintext secrets)");
        return 0;
    }

    if (!secrets_crypto_available()) {
        db_set_system_setting(BLOCKED_KEY, "1");
        log_error("secrets backfill BLOCKED: secret key unavailable (LIGHTNVR_SECRETS_KEY_HEX or secrets_key_file). "
                  "Plaintext values remain in: %s (%d value(s)). "
                  "Set the key and restart to encrypt them.",
                  scan.tables_csv[0] ? scan.tables_csv : "(unknown)", scan.plaintext_count);
        /* List the exact columns holding plaintext. */
        for (size_t i = 0; i < SECRETS_TARGET_COUNT; i++) {
            char tname[64];
            target_name(&SECRETS_TARGETS[i], tname, sizeof(tname));
            char q[256];
            snprintf(q, sizeof(q),
                     "SELECT count(*) FROM %s WHERE %s IS NOT NULL AND %s != '' AND substr(%s,1,7) != 'enc:v1:';",
                     SECRETS_TARGETS[i].table, SECRETS_TARGETS[i].column,
                     SECRETS_TARGETS[i].column, SECRETS_TARGETS[i].column);
            sqlite3_stmt *stmt = NULL;
            if (sqlite3_prepare_v2(db, q, -1, &stmt, NULL) == SQLITE_OK) {
                if (sqlite3_step(stmt) == SQLITE_ROW) {
                    int c = sqlite3_column_int(stmt, 0);
                    if (c > 0) log_error("secrets backfill: %s holds %d plaintext value(s)", tname, c);
                }
                sqlite3_finalize(stmt);
            }
        }
        return 0;
    }

    log_info("secrets backfill: %d plaintext value(s) found; encrypting", scan.plaintext_count);

    cJSON *marker = marker_load(db);
    marker = marker_targets(marker);
    int failed = 0;
    int total = 0;
    char summary[1024] = {0};
    for (size_t i = 0; i < SECRETS_TARGET_COUNT; i++) {
        int count = 0;
        if (backfill_target_encrypt(db, &SECRETS_TARGETS[i], marker, &count) < 0) {
            failed = 1;
            break;
        }
        total += count;
        char tname[64], piece[96];
        target_name(&SECRETS_TARGETS[i], tname, sizeof(tname));
        if (count > 0) {
            snprintf(piece, sizeof(piece), "%s%s=%d", summary[0] ? "," : "", tname, count);
            strncat(summary, piece, sizeof(summary) - strlen(summary) - 1);
        }
    }

    if (!failed) {
        if (marker) {
            cJSON_DeleteItemFromObjectCaseSensitive(marker, "complete");
            cJSON_AddBoolToObject(marker, "complete", 1);
            marker_save(db, marker);
            cJSON_Delete(marker);
        }
        db_set_system_setting(BLOCKED_KEY, "0");
        if (total > 0) {
            log_info("secrets backfill: encrypted %d value(s) at startup (%s)", total, summary);
        } else {
            log_info("secrets backfill: nothing to backfill");
        }
        return 0;
    }

    if (marker) cJSON_Delete(marker);
    db_set_system_setting(BLOCKED_KEY, "1");
    log_error("secrets backfill: failed partway; remaining plaintext values stay until next successful run");
    return -1;
}

static int decrypt_all_for_downgrade(sqlite3 *db) {
    if (!secrets_crypto_available()) {
        log_error("secrets downgrade: cannot decrypt — no secrets key available "
                  "(LIGHTNVR_SECRETS_KEY_HEX or secrets_key_file). Leaving values encrypted.");
        return -1;
    }
    int total = 0;
    for (size_t t = 0; t < SECRETS_TARGET_COUNT; t++) {
        const secrets_target_t *target = &SECRETS_TARGETS[t];
        // Webhooks have no legacy plaintext representation.
        if (strcmp(target->column, "webhook_secret") == 0) continue;
        char name[64];
        target_name(target, name, sizeof(name));

        char select_sql[512];
        snprintf(select_sql, sizeof(select_sql),
                 "SELECT rowid, %s FROM %s WHERE substr(%s,1,7) = 'enc:v1:';",
                 target->column, target->table, target->column);
        sqlite3_stmt *sel = NULL;
        if (sqlite3_prepare_v2(db, select_sql, -1, &sel, NULL) != SQLITE_OK) {
            log_error("secrets downgrade: prepare failed for %s: %s", name, sqlite3_errmsg(db));
            return -1;
        }
        for (;;) {
            /* Collect one column-worth of rows, then apply in one transaction. */
            long long rowids[SECRETS_BACKFILL_BATCH_ROWS];
            char *values[SECRETS_BACKFILL_BATCH_ROWS];
            int n = 0;
            while (n < SECRETS_BACKFILL_BATCH_ROWS && sqlite3_step(sel) == SQLITE_ROW) {
                rowids[n] = sqlite3_column_int64(sel, 0);
                const char *text = (const char *)sqlite3_column_text(sel, 1);
                values[n] = text ? strdup(text) : NULL;
                if (!values[n]) { sqlite3_finalize(sel); return -1; }
                n++;
            }
            if (n == 0) break;

            if (sqlite3_exec(db, "BEGIN", NULL, NULL, NULL) != SQLITE_OK) {
                for (int i = 0; i < n; i++) free(values[i]);
                sqlite3_finalize(sel);
                return -1;
            }
            int ok = 1;
            for (int i = 0; i < n && ok; i++) {
                char plain[8192];
                if (secrets_decrypt_string(plain, sizeof(plain), values[i], name) != 0) {
                    log_error("secrets downgrade: failed to decrypt %s rowid %lld", name, rowids[i]);
                    ok = 0;
                    break;
                }
                char update_sql[512];
                snprintf(update_sql, sizeof(update_sql),
                         "UPDATE %s SET %s = ?1 WHERE rowid = ?2;",
                         target->table, target->column);
                sqlite3_stmt *upd = NULL;
                if (sqlite3_prepare_v2(db, update_sql, -1, &upd, NULL) != SQLITE_OK) { ok = 0; break; }
                sqlite3_bind_text(upd, 1, plain, -1, SQLITE_TRANSIENT);
                sqlite3_bind_int64(upd, 2, (sqlite3_int64)rowids[i]);
                int step = sqlite3_step(upd);
                sqlite3_finalize(upd);
                if (step != SQLITE_DONE) ok = 0;
                secure_zero_memory(plain, sizeof(plain));
            }
            if (!ok) {
                sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
                for (int i = 0; i < n; i++) free(values[i]);
                sqlite3_finalize(sel);
                log_error("secrets downgrade: aborted (rolled back batch); plaintext not written for %s", name);
                return -1;
            }
            if (sqlite3_exec(db, "COMMIT", NULL, NULL, NULL) != SQLITE_OK) {
                sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
                for (int i = 0; i < n; i++) free(values[i]);
                sqlite3_finalize(sel);
                return -1;
            }
            total += n;
            for (int i = 0; i < n; i++) free(values[i]);
            if (n < SECRETS_BACKFILL_BATCH_ROWS) break;
        }
        sqlite3_finalize(sel);
    }
    db_set_system_setting(DECRYPT_DONE_KEY, "1");
    log_warn("secrets downgrade: DECRYPTED %d value(s) back to plaintext (secrets_decrypt_on_start). "
             "This is a one-shot migration aid; remove secrets_decrypt_on_start from [security] now.",
             total);
    return 0;
}

int db_secrets_backfill_run_startup(void) {
    sqlite3 *db = get_db_handle();
    if (!db) {
        log_error("secrets backfill: no database handle; skipping");
        return -1;
    }

    if (g_config.secrets_decrypt_on_start) {
        return decrypt_all_for_downgrade(db);
    }
    return backfill_encrypt_all(db);
}

/* ----------------------------------------------------------------------- */
/* Backup/restore preflight                                                 */
/* ----------------------------------------------------------------------- */

static void hex_encode(const uint8_t *in, size_t in_len, char *out, size_t out_len) {
    static const char hex[] = "0123456789abcdef";
    size_t need = in_len * 2 + 1;
    if (out_len < need) { if (out_len) out[0] = '\0'; return; }
    for (size_t i = 0; i < in_len; i++) {
        out[i * 2] = hex[in[i] >> 4];
        out[i * 2 + 1] = hex[in[i] & 0x0f];
    }
    out[in_len * 2] = '\0';
}

static void current_fingerprint_hex(char *out, size_t out_len) {
    out[0] = '\0';
    uint8_t fp[SECRETS_CRYPTO_FINGERPRINT_SIZE];
    if (secrets_crypto_key_fingerprint(fp, sizeof(fp)) == 0) {
        hex_encode(fp, sizeof(fp), out, out_len);
    }
    secure_zero_memory(fp, sizeof(fp));
}

int db_secrets_backup_preflight(const char *source_path,
                                char *fingerprint_hex, size_t fingerprint_hex_len,
                                char *tables_csv, size_t tables_csv_len) {
    if (fingerprint_hex && fingerprint_hex_len > 0) fingerprint_hex[0] = '\0';
    if (tables_csv && tables_csv_len > 0) tables_csv[0] = '\0';

    db_secrets_scan_result_t scan;
    if (db_secrets_scan_file(source_path, &scan) != 0) {
        log_error("backup aborted: unable to scan %s for encrypted secrets; refusing to back up a database we cannot inspect",
                  source_path);
        return -1;
    }

    if (scan.encrypted_count > 0 && !secrets_crypto_available()) {
        log_error("backup aborted: database contains encrypted secrets but no key (LIGHTNVR_SECRETS_KEY_HEX or secrets_key_file); a keyless backup would be unrestorable by other hosts - refusing (encrypted columns: %s)",
                  scan.tables_csv);
        return -1;
    }

    if (fingerprint_hex && fingerprint_hex_len > 0) {
        current_fingerprint_hex(fingerprint_hex, fingerprint_hex_len);
    }
    if (tables_csv && tables_csv_len > 0) {
        snprintf(tables_csv, tables_csv_len, "%s", scan.tables_csv);
    }
    return 0;
}

static int restore_override_requested(void) {
    const char *v = getenv("LIGHTNVR_RESTORE_WITHOUT_KEY");
    return v && strcmp(v, "1") == 0;
}

int db_secrets_restore_preflight(const char *backup_path) {
    char sidecar[PATH_MAX];
    snprintf(sidecar, sizeof(sidecar), "%s.secrets", backup_path);

    struct stat st;
    bool sidecar_exists = (stat(sidecar, &st) == 0);
    bool key_ok = secrets_crypto_available() != 0;
    bool override = restore_override_requested();

    if (sidecar_exists) {
        FILE *f = fopen(sidecar, "r");
        char buf[4096];
        size_t n = 0;
        cJSON *json = NULL;
        bool parsed = false;
        if (f) {
            n = fread(buf, 1, sizeof(buf) - 1, f);
            fclose(f);
            buf[n] = '\0';
            json = cJSON_Parse(buf);
            parsed = (json != NULL);
        }
        if (!parsed) {
            /* A sidecar we cannot read/verify must not be waved through. */
            if (override) {
                log_warn("restore: LIGHTNVR_RESTORE_WITHOUT_KEY=1 set; proceeding despite unreadable sidecar %s",
                         sidecar);
                return 0;
            }
            log_error("restore refused: sidecar %s exists but cannot be parsed; refusing to restore. "
                      "Set LIGHTNVR_RESTORE_WITHOUT_KEY=1 to proceed knowingly.",
                      sidecar);
            return -1;
        }
        const char *expected_fp = NULL;
        cJSON *fp = cJSON_GetObjectItemCaseSensitive(json, "key_fingerprint");
        if (cJSON_IsString(fp) && fp->valuestring && fp->valuestring[0]) {
            expected_fp = fp->valuestring;
        }

        if (!key_ok) {
            if (override) {
                log_warn("restore: LIGHTNVR_RESTORE_WITHOUT_KEY=1 set; proceeding WITHOUT the secrets key "
                         "despite sidecar %s (encrypted columns will remain unreadable)", sidecar);
                cJSON_Delete(json);
                return 0;
            }
            log_error("restore refused: %s records a secrets key fingerprint, but no key is available "
                      "(LIGHTNVR_SECRETS_KEY_HEX or secrets_key_file). Refusing to restore: "
                      "encrypted secrets would be unreadable. Set the key, or LIGHTNVR_RESTORE_WITHOUT_KEY=1 to proceed knowingly.",
                      sidecar);
            cJSON_Delete(json);
            return -1;
        }
        if (expected_fp) {
            char actual[65];
            current_fingerprint_hex(actual, sizeof(actual));
            if (strlen(expected_fp) != 64 || strcmp(actual, expected_fp) != 0) {
                if (override) {
                    log_warn("restore: key fingerprint does not match %s but LIGHTNVR_RESTORE_WITHOUT_KEY=1 is set; proceeding knowingly",
                             sidecar);
                    cJSON_Delete(json);
                    return 0;
                }
                log_error("restore refused: key fingerprint mismatch with %s (backup was made with a different secrets key). "
                          "Restore with the original key, or set LIGHTNVR_RESTORE_WITHOUT_KEY=1 to proceed knowingly.",
                          sidecar);
                cJSON_Delete(json);
                return -1;
            }
        } else {
            log_warn("restore: missing key_fingerprint in %s", sidecar);
            cJSON_Delete(json);
            return override ? 0 : -1;
        }
        cJSON_Delete(json);
        return 0;
    }

    /* No sidecar: decide from the backup contents itself. */
    db_secrets_scan_result_t scan;
    if (db_secrets_scan_file(backup_path, &scan) != 0) {
        log_error("restore refused: unable to inspect %s for encrypted secrets", backup_path);
        return -1;
    }
    if (scan.encrypted_count > 0) {
        if (!key_ok) {
            if (override) {
                log_warn("restore: LIGHTNVR_RESTORE_WITHOUT_KEY=1 set; restoring %s (%d encrypted value(s) in %s) without a key - encrypted secrets will be unreadable",
                         backup_path, scan.encrypted_count, scan.tables_csv);
                return 0;
            }
            log_error("restore refused: %s contains encrypted secrets (%s) but no key is available "
                      "(LIGHTNVR_SECRETS_KEY_HEX or secrets_key_file). Refusing to restore: secrets would be unreadable. "
                      "Set the key, or LIGHTNVR_RESTORE_WITHOUT_KEY=1 to proceed knowingly.",
                      backup_path, scan.tables_csv);
            return -1;
        }
        log_warn("restore: %s has no .secrets sidecar; proceeding with local key (fingerprint unverifiable) (encrypted columns: %s)",
                 backup_path, scan.tables_csv);
    }
    return 0;
}

void db_secrets_write_backup_sidecar(const char *backup_path, const char *tables_csv) {
    /* Only write a sidecar when the backup actually carries encrypted values;
     * a plaintext backup must remain restorable without any key. */
    if (!tables_csv || tables_csv[0] == '\0') {
        char stale[PATH_MAX];
        int n = snprintf(stale, sizeof(stale), "%s.secrets", backup_path);
        if (n > 0 && (size_t)n < sizeof(stale) && unlink(stale) != 0 && errno != ENOENT)
            log_warn("backup: could not remove obsolete secrets sidecar: %s", strerror(errno));
        return;
    }
    char fingerprint[65];
    current_fingerprint_hex(fingerprint, sizeof(fingerprint));

    char created[32];
    time_t now = time(NULL);
    struct tm tm_now;
    gmtime_r(&now, &tm_now);
    strftime(created, sizeof(created), "%Y-%m-%dT%H:%M:%SZ", &tm_now);

    /* Build tables_encrypted array. */
    char tables_json[1024] = "[]";
    if (tables_csv && tables_csv[0]) {
        cJSON *arr = cJSON_CreateArray();
        const char *p = tables_csv;
        while (*p) {
            const char *comma = strchr(p, ',');
            size_t len = comma ? (size_t)(comma - p) : strlen(p);
            char col[128];
            if (len >= sizeof(col)) len = sizeof(col) - 1;
            memcpy(col, p, len);
            col[len] = '\0';
            cJSON_AddItemToArray(arr, cJSON_CreateString(col));
            p = comma ? comma + 1 : p + len;
            if (!comma) break;
        }
        char *printed = cJSON_PrintUnformatted(arr);
        if (printed) {
            snprintf(tables_json, sizeof(tables_json), "%s", printed);
            free(printed);
        }
        cJSON_Delete(arr);
    }

    char json[2048];
    snprintf(json, sizeof(json),
             "{\"created\":\"%s\",\"key_fingerprint\":\"%s\",\"tables_encrypted\":%s}\n",
             created, fingerprint, tables_json);

    char sidecar[PATH_MAX];
    snprintf(sidecar, sizeof(sidecar), "%s.secrets", backup_path);
    FILE *f = fopen(sidecar, "w");
    if (!f) {
        log_warn("backup sidecar: cannot write %s: %s", sidecar, strerror(errno));
        return;
    }
    fputs(json, f);
    fclose(f);
    /* Restrict to owner-only: the sidecar reveals which columns are encrypted. */
    if (chmod(sidecar, 0600) != 0) {
        log_warn("backup sidecar: chmod 0600 failed for %s", sidecar);
    }
}
