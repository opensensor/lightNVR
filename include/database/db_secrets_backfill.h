/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#ifndef DB_SECRETS_BACKFILL_H
#define DB_SECRETS_BACKFILL_H

#include <stddef.h>

/**
 * @file db_secrets_backfill.h
 * @brief Resumable startup backfill of secrets columns to AES-256-GCM.
 *
 * At startup (after migrations, before the HTTP server starts) this module
 * encrypts any plaintext values in the credential columns listed below with
 * secrets_encrypt_string(), using "table.column" as the AAD. Progress is
 * tracked in the system_settings key "secrets_backfill_version" as a JSON
 * object; each batch of up to 200 rows commits with its progress marker in
 * the same transaction, so a crash mid-batch resumes cleanly and re-running
 * is a no-op (rows already carrying the "enc:v1:" sentinel are skipped).
 *
 * When no secrets key is available (secrets_crypto_available() == 0) the
 * backfill does not fail startup: it logs a prominent warning naming every
 * column that still holds plaintext and records system_settings
 * "secrets_backfill_blocked=1" so the admin UI/CLI can surface it. It never
 * crashes the process.
 *
 * One-shot downgrade: setting [security] secrets_decrypt_on_start = true in
 * the config runs the reverse pass instead (decrypt every enc:v1: value back
 * to plaintext, logged loudly, marker "secrets_decrypt_done=1" on success).
 * That is intended as a one-shot migration aid; remove the flag afterwards.
 */

/* Target columns, in processing order. "table.column" doubles as the AAD. */
#define SECRETS_BACKFILL_BATCH_ROWS 200

/**
 * Run the startup secrets backfill (or the downgrade pass when
 * g_config.secrets_decrypt_on_start is set). Safe to call exactly once at
 * startup; internally idempotent. Always non-fatal: returns 0 on success or
 * graceful no-op, -1 on internal error (logged). Callers should not abort
 * startup on a non-zero return.
 */
int db_secrets_backfill_run_startup(void);

/**
 * Scan a (possibly foreign) database file read-only and count values in the
 * backfill target columns. Returns 0 on success; -1 when the file cannot be
 * opened/read as SQLite. Each output may be NULL.
 *
 * tables_csv receives a comma-separated list of "table.column" entries that
 * contain at least one enc:v1: value (empty string when none). buf must be
 * large enough; truncation is safe (NUL-terminated).
 */
typedef struct {
    int encrypted_count;  /* total values carrying the enc:v1: sentinel */
    int plaintext_count;  /* total non-empty values without the sentinel */
    char tables_csv[1024];/* "table.column,..." entries with enc:v1: values */
} db_secrets_scan_result_t;

int db_secrets_scan_file(const char *db_path, db_secrets_scan_result_t *out);

/**
 * Backup preflight for backup_database(). Returns 0 when the backup may
 * proceed, -1 when it must abort (enc:v1: values present but no secrets key
 * available -- the caller must not produce a keyless backup of encrypted
 * data). Fills fingerprint_hex (65 bytes when key available, else empty)
 * and tables_csv with the encrypted columns found. Either may be NULL.
 */
int db_secrets_backup_preflight(const char *source_path,
                                char *fingerprint_hex, size_t fingerprint_hex_len,
                                char *tables_csv, size_t tables_csv_len);

/**
 * Restore preflight for restore_database_from_backup(). Returns 0 when the
 * restore may proceed, -1 when it must refuse:
 *   - "<backup_path>.secrets" sidecar exists and the key is missing or its
 *     fingerprint does not match, or
 *   - no sidecar but the backup contains enc:v1: values and the key is
 *     missing.
 * LIGHTNVR_RESTORE_WITHOUT_KEY=1 overrides both refusals with a loud warning.
 */
int db_secrets_restore_preflight(const char *backup_path);

/**
 * Write the "<backup_path>.secrets" sidecar describing a backup that was
 * just published. Never fatal; logs a warning on failure.
 */
void db_secrets_write_backup_sidecar(const char *backup_path,
                                     const char *tables_csv);

#endif /* DB_SECRETS_BACKFILL_H */
