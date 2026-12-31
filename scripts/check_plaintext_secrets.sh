#!/bin/bash
# check_plaintext_secrets.sh — scan a LightNVR SQLite database for secrets
# that should have been encrypted at rest (enc:v1:) but are still plaintext.
#
# Usage:
#   scripts/check_plaintext_secrets.sh [path/to/lightnvr.db]
#
# Default DB path: /var/lib/lightnvr/data/database/lightnvr.db
#
# Checks:
#   1. URLs with userinfo (scheme://user[:pass]@host) stored in plaintext in
#      streams.url, streams.sub_stream_url, streams.publish_url,
#      streams.detection_url, streams.go2rtc_source_override.
#      Heuristic: '://' ... '@' (userinfo) outside an enc:v1: value.
#   2. Non-empty, non-enc:v1: values in the secret columns that the G2
#      backfill encrypts: streams.onvif_password, users.totp_secret,
#      event_destinations.password, event_destinations.webhook_secret.
#
# Intended to run AFTER the in-app backfill (or on a fresh, fully-encrypted
# database). Exits 0 when clean, 1 when findings are reported, 2 on error.
# Never prints secret material — only table, column and rowid.

set -u

DB="${1:-/var/lib/lightnvr/data/database/lightnvr.db}"

if ! command -v sqlite3 >/dev/null 2>&1; then
    echo "check_plaintext_secrets: sqlite3 not found in PATH" >&2
    exit 2
fi
if [ ! -f "$DB" ]; then
    echo "check_plaintext_secrets: database not found: $DB" >&2
    exit 2
fi

findings=0

table_exists() {
    sqlite3 "$DB" "SELECT 1 FROM sqlite_master WHERE type='table' AND name='$1' LIMIT 1;" 2>/dev/null | grep -q 1
}

column_exists() {
    sqlite3 "$DB" "PRAGMA table_info($1);" 2>/dev/null | cut -d'|' -f2 | grep -qx "$2"
}

report_count() {
    local table="$1" column="$2" count="$3" reason="$4"
    if [ "$count" -gt 0 ]; then
        echo "FAIL: ${table}.${column}: ${count} row(s) with ${reason}"
        findings=$((findings + count))
    fi
}

# --- Check 1: plaintext URLs with userinfo (heuristic) -------------------
for spec in "streams|url" "streams|sub_stream_url" "streams|publish_url" \
            "streams|detection_url" "streams|go2rtc_source_override"; do
    table="${spec%%|*}"; column="${spec##*|}"
    if ! table_exists "$table" || ! column_exists "$table" "$column"; then
        echo "note: ${table}.${column} not present (skipped)"
        continue
    fi
    count=$(sqlite3 -readonly "$DB" "SELECT COUNT(*) FROM ${table}
        WHERE ${column} IS NOT NULL
          AND substr(${column}, 1, 7) != 'enc:v1:'
          AND ${column} GLOB '*://*@*';" 2>/dev/null)
    report_count "$table" "$column" "${count:-0}" "plaintext userinfo in URL"
done

# --- Check 2: secret columns that must be enc:v1: or empty ----------------
for spec in "streams|onvif_password" "users|totp_secret" \
            "event_destinations|password" "event_destinations|webhook_secret"; do
    table="${spec%%|*}"; column="${spec##*|}"
    if ! table_exists "$table" || ! column_exists "$table" "$column"; then
        echo "note: ${table}.${column} not present (skipped)"
        continue
    fi
    count=$(sqlite3 -readonly "$DB" "SELECT COUNT(*) FROM ${table}
        WHERE ${column} IS NOT NULL
          AND trim(${column}) != ''
          AND substr(${column}, 1, 7) != 'enc:v1:';" 2>/dev/null)
    report_count "$table" "$column" "${count:-0}" "non-encrypted secret value"
done

if [ "$findings" -gt 0 ]; then
    echo ""
    echo "check_plaintext_secrets: ${findings} plaintext secret(s) found in ${DB}"
    echo "Run the LightNVR secrets backfill (startup with a valid secrets key) or re-enter the affected credentials."
    exit 1
fi

echo "check_plaintext_secrets: OK - no plaintext secrets found in ${DB}"
exit 0
