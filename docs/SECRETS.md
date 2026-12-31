# Secrets at Rest (SECRETS.md)

LightNVR stores credentials for cameras and services in its SQLite database.
With a configured key those values are encrypted with AES-256-GCM before they ever
touch the database file. This document explains how the key is managed, what
happens at backup/restore time, what breaks, and how to recover.

## What is encrypted

The following columns are encrypted at rest when a key is configured
(values keep the same meaning on read; encryption/decryption is transparent
to the code paths that use them):

| Column | Holds |
| --- | --- |
| `streams.url` | primary stream URL (may embed credentials, e.g. `rtsp://user:pass@host/`) |
| `streams.sub_stream_url` | low-bitrate dashboard stream URL |
| `streams.publish_url` | publish/push URL for the stream |
| `streams.detection_url` | detection/analysis endpoint URL |
| `streams.go2rtc_source_override` | free-form go2rtc source override |
| `streams.onvif_password` | ONVIF camera password |
| `event_destinations.webhook_secret` | Webhook signing secret. Remains encrypted during downgrade because older versions lack webhook support. |
| `users.totp_secret` | TOTP (MFA) shared secret |
| `event_destinations.password` | MQTT destination password |

Ciphertext carries the sentinel prefix `enc:v1:` followed by
base64(nonce ‖ ciphertext ‖ tag). The additional authenticated data (AAD) is
the literal string `table.column` (e.g. `streams.url`), so a ciphertext copied
into another column or column alias will not decrypt. There is no KDF and no
key rotation support (by design); the key encrypts only small secret columns.

Values written before this change are plaintext. At startup, after migrations
run and before the HTTP server starts accepting traffic, LightNVR runs a
resumable backfill that encrypts any remaining plaintext values in place:

- Batched at 200 rows per transaction.
- Progress is tracked in `system_settings.secrets_backfill_version` (JSON,
  `{"complete": bool, "targets": {"streams.url": <last-rowid>, ...}}`).
  The marker is updated inside the same transaction as each batch, so a crash
  or power loss mid-batch resumes cleanly on the next boot; already-encrypted
  rows (sentinel present) are always skipped, so a re-run is a no-op.
- The startup log prints a one-line summary (count per column, or
  "nothing to backfill").

If no key is available at startup the backfill does **not** fail the boot
(that would turn a missing key file into an outage). Instead it logs a
prominent warning naming every column that still holds plaintext and records
`system_settings.secrets_backfill_blocked = 1`. Admin tooling can surface this
marker; the plaintext values are still readable by the application. Set the
key and restart to complete the backfill (the marker is cleared to `0` once
the run completes).

## Key custody

Two sources, checked in this order:

1. `LIGHTNVR_SECRETS_KEY_HEX` — environment variable, exactly 64 hex
   characters (32 bytes). A malformed value is a fatal config error at
   startup (same as other fatal config validation). Unset is fine.
2. `secrets_key_file` from `[security]` in `lightnvr.ini` (default
   `/etc/lightnvr/secrets.key`). The file must contain exactly 64 hex
   characters (optionally one trailing newline) and **must be mode 0600**.
   Anything else (wrong mode, wrong length, not a regular file) is rejected;
   the key is not used. `secrets_crypto_available()` returns false then.

Generate a key with:

```sh
openssl rand -hex 32 > /etc/lightnvr/secrets.key
chmod 0600 /etc/lightnvr/secrets.key
```

Or via the environment: `LIGHTNVR_SECRETS_KEY_HEX=$(openssl rand -hex 32)`.

Treat the key as a host secret: back it up separately from the database
backups, store it outside the host's config management when practical, and
never commit it. Without it, every encrypted column is unrecoverable.

`secrets_crypto_key_fingerprint()` (SHA-256 of the raw key) is used only to
record *which* key made a backup (see the sidecar below); it is not a
secret itself, but it is also not useful without the key.

## Backup behavior

`backup_database()` refuses to produce a backup when the database contains
`enc:v1:` values and no secrets key is available. The error is explicit:

> backup aborted: database contains encrypted secrets but no key
> (LIGHTNVR_SECRETS_KEY_HEX or secrets_key_file); a keyless backup would be
> unrestorable by other hosts — refusing

A plaintext database (nothing encrypted yet) backs up as before — the
operator's choice. When a backup succeeds **and** it contains encrypted
values, a sidecar file `<backup>.secrets` is written next to it:

```json
{"created":"2026-12-30T12:00:00Z","key_fingerprint":"<64 hex chars>","tables_encrypted":["streams.url","users.totp_secret"]}
```

The sidecar is mode 0600. It is metadata only; it contains no key material.

## Restore behavior

`restore_database_from_backup()` performs a preflight before touching
anything:

1. **Sidecar present** (`<backup>.secrets`):
   - No key available → **refused**, even if the backup would otherwise be
     fine. Refusal message names the sidecar and how to proceed.
   - Key available but its fingerprint differs from the sidecar → **refused**
     (the backup was made with a different key).
   - Key available and fingerprint matches → restore proceeds normally.
2. **No sidecar, but the backup file contains `enc:v1:` values**:
   - No key available → **refused**.
   - Key available → restore proceeds (fingerprint cannot be verified; a
     warning is logged).
3. **No sidecar and no encrypted values** (plaintext backup): restores
   without any key requirement.
4. **Operator override**: `LIGHTNVR_RESTORE_WITHOUT_KEY=1` forces the restore
   to proceed in the refusal cases above, with a loud warning. Use it when
   you knowingly accept that the encrypted columns will remain unreadable
   after the restore (e.g. you plan to re-enter all credentials).

An unreadable or unparseable sidecar is treated as a refusal (override
applies), never silently ignored.

Note on automatic recovery: if the database fails integrity checks at
startup, LightNVR attempts to restore from the most recent backup. If the
restore is refused for lack of a key, LightNVR continues with a fresh empty
database, as it would for any other failed restore. Set
`LIGHTNVR_RESTORE_WITHOUT_KEY=1` in the environment for that one run if you
want the restore to proceed instead.

## Re-entry after key loss

There is no recovery tool for the key itself; the encryption is not
escrowed. If the key is lost:

1. Restore the most recent backup you have (it is ciphertext without the key;
   see "Restore behavior" for override).
2. Re-enter every secret: camera URLs, ONVIF passwords, destination
   passwords, TOTP secrets.
3. For **TOTP**: a lost TOTP secret means users can no longer generate
   valid MFA codes. Each affected user must re-enroll TOTP (disable and
   re-enable MFA) — there is no shared-secret recovery path. Admin recovery
   codes, if enabled, are the unblock path for login.

Plan key custody accordingly: keep the key in a secret manager (or at least a
0600 file) with an independent backup, and record it in your runbook.

## Downgrade path (one-shot)

To convert an encrypted database back to plaintext (e.g. rolling back to a
build before this change), set in `[security]`:

```ini
secrets_decrypt_on_start = true
```

At the next startup the backfill decrypts the legacy columns, leaving webhook signing secrets encrypted. The operation is
logged loudly (`secrets downgrade: DECRYPTED N value(s) ...`). On success the
marker `system_settings.secrets_decrypt_done = 1` is written and the log tells
you to remove the flag. If the key is missing the downgrade **fails closed**:
nothing is decrypted, the flag stays, and the encrypted values remain
intact.

Remove `secrets_decrypt_on_start` from `lightnvr.ini` afterwards. Leaving it
in place re-runs the (now no-op) decrypt pass on every start.

## Runtime decryption (point of use)

Every read site that hands a stored secret to a consumer decrypts in memory,
in place, via `secrets_decrypt_if_encrypted()`
(`src/utils/secrets_crypto.c`):

- A stored value with the `enc:v1:` sentinel is decrypted with the AAD
  `table.column` (e.g. `streams.url`). A wrong key, missing key, wrong AAD or
  corrupted payload fails authentication.
- A value without the sentinel (rows written before the backfill ran) is
  passed through verbatim, so a mixed database works during migration.
- On decryption failure the value cannot be used: consumers fail closed.
  The stream struct carries only the sentinel. Updates that receive the
  sentinel preserve the complete ciphertext in SQLite. The log identifies
  the affected column without printing its value.

  - refuse to register the stream with go2rtc (log line names the stream),
    skip the RTMP publish/override YAML emission, and never pass ciphertext
    to go2rtc's process args or YAML config,
  - skip the secondary detection stream,
  - emit empty values from the streams API (`GET /api/streams` and the
    single-stream endpoints never serialize ciphertext; `onvif_password`
    stays omitted unless `expose_sensitive_config` is set, and then the
    decrypted plaintext is emitted — or an empty string when undecryptable),
  - hide the fleet address (`db_fleet_query`),
  - write empty cells instead of ciphertext in CSV exports,
  - fail TOTP verification and enrollment (login is refused, never bypassed),
  - fail MQTT destination connection (`db_event_destination_get_password`
    returns an error, the client does not connect).

When the key is available, encryption errors abort the write. If the key
is unavailable, legacy stream, TOTP and MQTT fields can still be written
in plaintext with a warning. Provision the key and restart to backfill
those values. Webhook signing secrets require a key.

Default CSV exports remove URL userinfo, queries and fragments and omit ONVIF
credentials. Re-importing a matching redacted URL preserves the stored URL
even if other fields change. An administrator can explicitly request full
URLs and credentials. If a requested password cannot be decrypted, the
export leaves its cell empty and reports `# credentials_omitted: key unavailable`.

## Verifying a database: `scripts/check_plaintext_secrets.sh`

Run the checker against any database file (default
`/var/lib/lightnvr/data/database/lightnvr.db`):

```sh
scripts/check_plaintext_secrets.sh /path/to/lightnvr.db
```

It exits 0 when the database is clean, 1 when findings are reported (it
prints table.column and row counts — never secret material), and 2 when the
database is missing or unreadable. It flags:

- `streams.url`, `sub_stream_url`, `publish_url`, `detection_url`,
  `go2rtc_source_override` containing `://…@` userinfo without the
  `enc:v1:` sentinel (heuristic — URLs carrying credentials should be
  encrypted), and
- any non-empty, non-`enc:v1:` value in `streams.onvif_password`,
  `users.totp_secret`, `event_destinations.password`,
  `event_destinations.webhook_secret`.

Run it after the backfill completes, and wire it into CI or a pre-deploy
check. Findings mean either the backfill has not run (start LightNVR with a
valid secrets key) or a write path bypassed encryption.

## go2rtc and plaintext at runtime

Encryption at rest does not mean go2rtc never sees plaintext. LightNVR writes
`go2rtc.yaml` from the *decrypted* stream definitions, so the URL (and any
embedded credentials) exists in plaintext in that generated file and in the
go2rtc child process's memory for as long as the process runs. Treat the
go2rtc config file like a secret: default location is mode 0600, and it is
regenerated from the database on every start, so the database remains the
single source of truth. There is no window where ciphertext is handed to
go2rtc and none where plaintext persists anywhere else.

## Markers in system_settings

| Key | Meaning |
| --- | --- |
| `secrets_backfill_version` | JSON progress meter for the backfill (`{"complete":bool,"targets":{...}}`) |
| `secrets_backfill_blocked` | `1` = last run could not encrypt (no key); `0` = clear |
| `secrets_decrypt_done` | `1` = the one-shot downgrade ran to completion |
