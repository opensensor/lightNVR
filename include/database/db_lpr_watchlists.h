/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

/*
 * Protected LPR watchlists (allow/deny).
 *
 * Plates are stored exactly like lpr_reads: an HMAC-SHA256 blind index
 * (plate_exact_hmac) for matching and AES-256-GCM ciphertext for at-rest
 * protection. The AAD convention mirrors lpr_reads ("<id>|<time>|<domain>"):
 *   "<list_uuid>|<created_at_ms>|lpr_watchlist_entry"
 * Plaintext plates never touch the database, the logs, the audit trail, or
 * the event bus; only the HMAC fingerprint (lpr_crypto_fingerprint) is
 * disclosed to callers and events.
 *
 * v1 semantics: both kinds are ALERT-ONLY. A match emits
 * io.lightnvr.recognition.plate_watchlist_match.v1; nothing is blocked,
 * queued, or diverted. 'kind' is a routing label for downstream consumers.
 */

#ifndef LIGHTNVR_DB_LPR_WATCHLISTS_H
#define LIGHTNVR_DB_LPR_WATCHLISTS_H

#include <stddef.h>
#include <stdint.h>

#define LPR_WATCHLIST_UUID_SIZE 37
#define LPR_WATCHLIST_NAME_MAX 128
#define LPR_WATCHLIST_LABEL_MAX 128
#define LPR_WATCHLIST_KIND_MAX 6 /* "allow" | "deny" */
#define LPR_WATCHLIST_MATCH_MAX 32
#define LPR_FINGERPRINT_HEX_SIZE 65

typedef struct {
    char uuid[LPR_WATCHLIST_UUID_SIZE];
    char name[LPR_WATCHLIST_NAME_MAX + 1];
    char kind[LPR_WATCHLIST_KIND_MAX + 1];
    char created_by[64];
    int64_t created_at; /* epoch milliseconds */
    uint32_t entry_count;
} lpr_watchlist_t;

typedef struct {
    char list_uuid[LPR_WATCHLIST_UUID_SIZE];
    char list_name[LPR_WATCHLIST_NAME_MAX + 1];
    char kind[LPR_WATCHLIST_KIND_MAX + 1];
    char fingerprint[LPR_FINGERPRINT_HEX_SIZE]; /* HMAC fingerprint of the plate, hex */
} lpr_watchlist_match_t;

/**
 * Create a watchlist. kind must be "allow" or "deny"; name 1..128 bytes.
 * Returns 0 on success, -1 on invalid input or storage failure.
 */
int db_lpr_watchlist_create(const char *name, const char *kind,
                            const char *created_by,
                            char uuid_out[LPR_WATCHLIST_UUID_SIZE]);

/**
 * Delete a watchlist and (by FK cascade) its entries.
 * Returns 0 on success, 1 if not found, -1 on error.
 */
int db_lpr_watchlist_delete(const char *uuid);

/** Fetch one list. Returns 0 on success, -1 if missing/invalid. */
int db_lpr_watchlist_get(const char *uuid, lpr_watchlist_t *out);

/**
 * List all watchlists (entry_count included), ordered by created_at then uuid.
 * Returns 0 on success, -1 on error. *count is the number written.
 */
int db_lpr_watchlists_list(lpr_watchlist_t *out, size_t capacity,
                           size_t *count);

/**
 * Add a plate (canonicalized inside) to a list. Returns 0 on success,
 * 1 if the list does not exist, 2 if the plate is already on the list,
 * -1 on error. On success writes the entry uuid and the plate fingerprint
 * (hex) for audit use; plaintext is never returned.
 */
int db_lpr_watchlist_entry_add(const char *list_uuid, const char *plate,
                               const char *label,
                               char entry_uuid_out[LPR_WATCHLIST_UUID_SIZE],
                               char fingerprint_hex[LPR_FINGERPRINT_HEX_SIZE]);

/**
 * Remove an entry from a list. Returns 0 on success, 1 if not found,
 * -1 on error. On success writes the removed entry's fingerprint (hex) for
 * audit use (derived by decrypting then immediately wiping plaintext).
 */
int db_lpr_watchlist_entry_remove(const char *list_uuid,
                                  const char *entry_uuid,
                                  char fingerprint_hex[LPR_FINGERPRINT_HEX_SIZE]);

/**
 * Match a canonical plate against all entries. Fills up to capacity matches
 * (each carries the list's uuid/name/kind plus the plate fingerprint hex).
 * Returns 0 on success (*match_count lists how many entries matched, capped
 * at capacity), -1 on error (e.g. crypto key unavailable).
 */
int db_lpr_watchlist_match(const char *canonical_plate,
                           lpr_watchlist_match_t *matches, size_t capacity,
                           size_t *match_count,
                           char fingerprint_hex[LPR_FINGERPRINT_HEX_SIZE]);

#endif
