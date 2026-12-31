-- Protected LPR watchlists: allow/deny plates matched on every protected
-- read. Plates are stored exactly like lpr_reads: HMAC-SHA256 blind index
-- (plate_exact_hmac) plus AES-256-GCM ciphertext (plate_ciphertext/nonce/tag)
-- keyed by LIGHTNVR_LPR_MASTER_KEY_HEX. Plaintext plates are never persisted.
--
-- v1 semantics: BOTH kinds are alert-only. A match emits
-- io.lightnvr.recognition.plate_watchlist_match.v1 and never blocks, queues,
-- or diverts a read. 'kind' is a routing label for downstream consumers.

-- migrate:up

CREATE TABLE lpr_watchlists (
    uuid TEXT PRIMARY KEY,
    name TEXT NOT NULL CHECK (length(name) BETWEEN 1 AND 128),
    kind TEXT NOT NULL CHECK (kind IN ('allow', 'deny')),
    created_by TEXT,
    created_at INTEGER NOT NULL
);

CREATE TABLE lpr_watchlist_entries (
    uuid TEXT PRIMARY KEY,
    list_uuid TEXT NOT NULL REFERENCES lpr_watchlists(uuid) ON DELETE CASCADE,
    plate_exact_hmac BLOB NOT NULL CHECK (length(plate_exact_hmac) = 32),
    plate_ciphertext BLOB NOT NULL,
    plate_nonce BLOB NOT NULL CHECK (length(plate_nonce) = 12),
    plate_tag BLOB NOT NULL CHECK (length(plate_tag) = 16),
    label TEXT,
    created_at INTEGER NOT NULL
);

CREATE INDEX idx_lpr_watchlist_entries_hmac
ON lpr_watchlist_entries(plate_exact_hmac);

CREATE INDEX idx_lpr_watchlist_entries_list
ON lpr_watchlist_entries(list_uuid);

-- migrate:down

DROP INDEX IF EXISTS idx_lpr_watchlist_entries_list;
DROP INDEX IF EXISTS idx_lpr_watchlist_entries_hmac;
DROP TABLE IF EXISTS lpr_watchlist_entries;
DROP TABLE IF EXISTS lpr_watchlists;
