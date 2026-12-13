/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2025-2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

/**
 * @file api_handlers_system_go2rtc.c
 * @brief Implementation of go2rtc system information retrieval
 */

#include "web/api_handlers_system.h"
#include "web/request_response.h"
#include "web/httpd_utils.h"
#include "video/go2rtc/go2rtc_process.h"
#include "utils/yaml_redact.h"
#include "database/db_system_settings.h"
#include "core/config.h"
#define LOG_COMPONENT "SystemAPI"
#include "core/logger.h"
#include <cjson/cJSON.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <errno.h>

/**
 * @brief Get memory usage of go2rtc process
 *
 * @param memory_usage Pointer to store memory usage in bytes
 * @return true when memory usage is known, including zero when the optional
 *         go2rtc process is not running; false when usage could not be inspected
 */
bool get_go2rtc_memory_usage(unsigned long long *memory_usage) {
    if (!memory_usage) {
        return false;
    }

    // Initialize to 0
    *memory_usage = 0;

    // Observability must not wait behind a long-running go2rtc restart or
    // reconfiguration. Use the verified PID when it is immediately available
    // and report memory as unavailable while the lifecycle is busy.
    int pid = -1;
    if (!go2rtc_process_try_get_pid(&pid)) {
        log_debug("go2rtc lifecycle busy; memory usage temporarily unavailable");
        return false;
    }
    if (pid <= 0) {
        /* go2rtc is an optional build/runtime component.  When it is absent,
         * its RSS contribution is known to be zero rather than unavailable. */
        log_debug("No go2rtc process found (PID: %d); memory usage is zero", pid);
        return true;
    }

    // Get memory usage from /proc/{pid}/status
    char status_path[64];
    snprintf(status_path, sizeof(status_path), "/proc/%d/status", pid);

    FILE *status_file = fopen(status_path, "r");
    if (!status_file) {
        log_error("Failed to open %s: %s", status_path, strerror(errno));
        return false;
    }

    char line[256];
    unsigned long vm_rss = 0;

    while (fgets(line, sizeof(line), status_file)) {
        if (strncmp(line, "VmRSS:", 6) == 0) {
            // VmRSS is in kB - actual physical memory used
            char *endptr;
            vm_rss = strtoul(line + 6, &endptr, 10);
            break;
        }
    }

    fclose(status_file);

    // Convert kB to bytes
    *memory_usage = vm_rss * 1024;

    log_debug("go2rtc memory usage (PID %d): %llu bytes", pid, *memory_usage);
    return true;
}

/* ------------------------------------------------------------------
 * T7 — effective-config preview
 * ------------------------------------------------------------------ */

/* Hard cap on how much YAML we'll read+redact+serialize per file.  Matches
 * the T5 override save cap (64 KB) plus headroom for the much larger base
 * file (per-stream entries can grow); 1 MB is well above realistic and
 * keeps malicious inputs from blowing the response. */
#define EFFECTIVE_CONFIG_FILE_CAP (1024 * 1024)

/**
 * Read a file completely into a heap buffer (NUL-terminated).
 *
 * Returns 1 on success, 0 on missing-file (ENOENT), -1 on any other error.
 * On success @p out is malloc'd and @p out_len is set; caller frees.
 */
static int read_file_alloc(const char *path, char **out, size_t *out_len)
{
    *out = NULL;
    *out_len = 0;

    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        if (errno == ENOENT) return 0;
        log_warn("effective-config: open %s failed: %s", path, strerror(errno));
        return -1;
    }

    struct stat st;
    if (fstat(fd, &st) != 0) {
        log_warn("effective-config: fstat %s failed: %s", path, strerror(errno));
        close(fd);
        return -1;
    }
    if ((size_t)st.st_size > EFFECTIVE_CONFIG_FILE_CAP) {
        log_warn("effective-config: %s is %lld bytes (cap %d) — refusing",
                 path, (long long)st.st_size, EFFECTIVE_CONFIG_FILE_CAP);
        close(fd);
        return -1;
    }

    char *buf = malloc((size_t)st.st_size + 1);
    if (!buf) {
        close(fd);
        return -1;
    }

    size_t total = 0;
    while (total < (size_t)st.st_size) {
        ssize_t n = read(fd, buf + total, (size_t)st.st_size - total);
        if (n < 0) {
            if (errno == EINTR) continue;
            log_warn("effective-config: read %s failed: %s",
                     path, strerror(errno));
            free(buf);
            close(fd);
            return -1;
        }
        if (n == 0) break;  /* EOF before expected size — handle below */
        total += (size_t)n;
    }
    close(fd);

    /* Detect truncation (file shrank or was rotated mid-read).  Returning
     * a partial buffer would silently render an incomplete YAML preview
     * that the operator might mistake for the real effective config. */
    if (total != (size_t)st.st_size) {
        log_warn("effective-config: %s shrank during read (got %zu of %lld) — "
                 "refusing to return truncated content",
                 path, total, (long long)st.st_size);
        free(buf);
        return -1;
    }

    buf[total] = '\0';
    *out = buf;
    *out_len = total;
    return 1;
}

/* Adds a "<file>: <error message>" entry to the warnings array. */
static void add_warning(cJSON *warnings, const char *fmt, ...)
{
    char msg[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    cJSON_AddItemToArray(warnings, cJSON_CreateString(msg));
}

void handle_get_system_go2rtc_effective_config(const http_request_t *req,
                                                http_response_t *res)
{
    log_info("Handling GET /api/system/go2rtc/effective-config");

    if (!httpd_authorize_global_action(req, res, AUTHZ_SYSTEM_ADMIN)) {
        return;
    }

    cJSON *root = cJSON_CreateObject();
    cJSON *warnings = cJSON_CreateArray();
    if (!root || !warnings) {
        cJSON_Delete(root);
        cJSON_Delete(warnings);
        http_response_set_json_error(res, 500, "Out of memory");
        return;
    }

    const char *base_path = go2rtc_process_get_config_path();
    const char *override_path = go2rtc_process_get_override_path();
    int initialized = (base_path != NULL);

    cJSON_AddBoolToObject(root, "go2rtc_initialized", initialized);
    cJSON_AddBoolToObject(root, "redaction_available",
                          yaml_redact_is_available());

    /* Track whether each file was actually read so merged_source_order
     * reflects what go2rtc would have loaded — not just what files we tried.
     * The previous always-["go2rtc.yaml","override.yaml"] shape misled the
     * UI into "override applied" even when the override didn't exist. */
    bool base_loaded = false;
    bool override_loaded = false;

    /* Base */
    char *base_yaml = NULL;
    size_t base_len = 0;
    if (base_path) {
        int rc = read_file_alloc(base_path, &base_yaml, &base_len);
        if (rc == 1) {
            base_loaded = true;
        } else if (rc == 0) {
            add_warning(warnings,
                        "go2rtc.yaml not present at %s (go2rtc not started yet?)",
                        base_path);
        } else if (rc < 0) {
            add_warning(warnings,
                        "failed to read go2rtc.yaml at %s — see server log",
                        base_path);
        }
    } else {
        add_warning(warnings,
                    "go2rtc process manager not initialized; base config unavailable");
    }

    char *base_redacted = NULL;
    if (base_yaml) {
        size_t out_len = 0;
        base_redacted = yaml_redact_alloc(base_yaml, base_len, &out_len);
        if (!base_redacted) {
            /* Fail closed: returning raw YAML on redaction failure would
             * defeat this endpoint's redaction guarantee — base.yaml
             * contains stream URLs and may include credentials. */
            add_warning(warnings,
                        "redaction failed for base config — content omitted");
            cJSON_AddStringToObject(root, "base", "[REDACTION_FAILED]");
        } else {
            cJSON_AddStringToObject(root, "base", base_redacted);
        }
    } else {
        cJSON_AddStringToObject(root, "base", "");
    }

    /* Override — may legitimately not exist if the user hasn't set one. */
    char *override_yaml = NULL;
    size_t override_len = 0;
    if (override_path) {
        int rc = read_file_alloc(override_path, &override_yaml, &override_len);
        if (rc == 1) {
            override_loaded = true;
        } else if (rc < 0) {
            add_warning(warnings,
                        "failed to read override.yaml at %s — see server log",
                        override_path);
        }
        /* rc == 0 (ENOENT) is normal — no user override configured. */
    }

    char *override_redacted = NULL;
    if (override_yaml) {
        size_t out_len = 0;
        override_redacted = yaml_redact_alloc(override_yaml, override_len,
                                              &out_len);
        if (!override_redacted) {
            /* Fail closed: override.yaml is explicitly user-supplied and
             * the most likely place to find credentials (passwords, ICE
             * creds, RTSP userinfo). Never return raw on redaction failure. */
            add_warning(warnings,
                        "redaction failed for override — content omitted");
            cJSON_AddStringToObject(root, "override", "[REDACTION_FAILED]");
        } else {
            cJSON_AddStringToObject(root, "override", override_redacted);
        }
    } else {
        cJSON_AddStringToObject(root, "override", "");
    }

    /* merged_source_order reflects what was actually loaded — empty array
     * if nothing was readable, just ["go2rtc.yaml"] when no override exists,
     * etc.  Plus an explicit override_in_use boolean for callers that want
     * a one-shot signal without parsing the array. */
    char listener_policy[512];
    bool managed_policy = go2rtc_process_get_listener_policy(listener_policy, sizeof(listener_policy));
    cJSON_AddStringToObject(root, "managed_listener_policy", listener_policy);
    if (managed_policy) {
        add_warning(warnings, "Managed listener policy is applied after overrides: %s", listener_policy);
    } else {
        add_warning(warnings, "No managed listener policy recorded. External go2rtc services must restrict their own HTTP and RTSP listeners.");
    }
    if (g_config.go2rtc_direct_playback) {
        bool playback_override = override_path && access(override_path, R_OK) == 0;
        if (!go2rtc_direct_playback_ports_ok(playback_override)) {
            add_warning(warnings,
                        "go2rtc_direct_playback is enabled but the playback listener ports are invalid or "
                        "conflict with managed, web or WebRTC ports; the playback listeners will not start. "
                        "WebRTC streaming is unaffected.");
        }
    }
    cJSON *order = cJSON_CreateArray();
    if (order) {
        if (base_loaded) {
            cJSON_AddItemToArray(order, cJSON_CreateString("go2rtc.yaml"));
        }
        if (override_loaded) {
            cJSON_AddItemToArray(order, cJSON_CreateString("override.yaml"));
        }
        if (managed_policy) {
            cJSON_AddItemToArray(order, cJSON_CreateString("managed_listener_policy"));
        }
        cJSON_AddItemToObject(root, "merged_source_order", order);
    }
    cJSON_AddBoolToObject(root, "override_in_use", override_loaded);

    cJSON_AddItemToObject(root, "warnings", warnings);

    char *body = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    free(base_yaml);
    free(base_redacted);
    free(override_yaml);
    free(override_redacted);
    if (!body) {
        http_response_set_json_error(res, 500, "Out of memory");
        return;
    }

    http_response_set_json(res, 200, body);
    free(body);
}

/* ------------------------------------------------------------------
 * Override-status diagnostic
 * ------------------------------------------------------------------
 *
 * Issue #394 gave us the prototype symptom report: "my override YAML
 * has no effect, and the Effective Config modal shows override.yaml =
 * (none)."  Diagnosing it from the outside required shell access to
 * the container + knowing which log lines to grep.  This endpoint
 * reports the state of every link in the chain so the failure is
 * visible from the UI alone.
 *
 * The response deliberately carries SIZES ONLY (plus a byte-equality
 * bool), never content, so it's safe to expose without the redaction
 * pass the effective-config endpoint needs.
 */

/* Errors are returned explicitly: cleanup and later JSON allocations may
 * change errno, and semantic failures do not set errno at all. */
static int try_read_file(const char *path, char **out, size_t *out_len, int *read_error)
{
    *out = NULL;
    *out_len = 0;
    *read_error = 0;
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) {
        if (errno == ENOENT) return 0;
        *read_error = errno;
        return -1;
    }
    struct stat st;
    if (fstat(fd, &st) != 0) {
        *read_error = errno;
        close(fd);
        return -1;
    }
    if (!S_ISREG(st.st_mode) || st.st_size < 0 ||
        (uintmax_t)st.st_size > EFFECTIVE_CONFIG_FILE_CAP) {
        *read_error = !S_ISREG(st.st_mode) ? EINVAL : st.st_size < 0 ? EIO : EFBIG;
        close(fd);
        return -1;
    }
    char *buf = malloc((size_t)st.st_size + 1);
    if (!buf) { *read_error = ENOMEM; close(fd); return -1; }
    size_t total = 0;
    while (total < (size_t)st.st_size) {
        ssize_t n = read(fd, buf + total, (size_t)st.st_size - total);
        if (n < 0) {
            if (errno == EINTR) continue;
            *read_error = errno;
            free(buf); close(fd); return -1;
        }
        if (n == 0) break;
        total += (size_t)n;
    }
    if (close(fd) != 0) { *read_error = errno; free(buf); return -1; }
    if (total != (size_t)st.st_size) { *read_error = EIO; free(buf); return -1; }
    buf[total] = '\0';
    *out = buf;
    *out_len = total;
    return 1;
}

void handle_get_system_go2rtc_override_status(const http_request_t *req,
                                               http_response_t *res)
{
    log_info("Handling GET /api/system/go2rtc/override-status");

    if (!httpd_authorize_global_action(req, res, AUTHZ_SYSTEM_ADMIN)) {
        return;
    }

    cJSON *root = cJSON_CreateObject();
    if (!root) {
        http_response_set_json_error(res, 500, "Out of memory");
        return;
    }

    const char *override_path = go2rtc_process_get_override_path();
    cJSON_AddStringToObject(root, "expected_file_path",
                            override_path ? override_path : "");

    /* DB-side state. */
    char *db_content = NULL;
    size_t db_len = 0;
    int db_rc = db_get_system_setting_alloc("go2rtc_config_override",
                                            &db_content, &db_len);
    bool db_has_content = (db_rc == 0 && db_content && db_len > 0);
    cJSON_AddNumberToObject(root, "db_bytes",
                            (double)(db_has_content ? db_len : 0));

    /* Disk-side state. */
    char *file_content = NULL;
    size_t file_len = 0;
    int file_errno = 0;
    int file_rc = override_path
                      ? try_read_file(override_path, &file_content, &file_len, &file_errno)
                      : -1;
    bool file_present = (file_rc == 1);
    cJSON_AddBoolToObject(root, "file_present", file_present);
    cJSON_AddNumberToObject(root, "file_bytes",
                            (double)(file_present ? (long)file_len : -1L));
    if (file_rc < 0) {
        const char *file_error =
            !override_path ? "no override path"
                           : strerror(file_errno);
        cJSON_AddStringToObject(root, "file_read_error", file_error);
    }

    /* Byte-for-byte equality between what the DB holds and what got
     * written.  Mismatch points at a stale file OR a failed regeneration
     * between the last save and now — the key diagnostic for "I saved
     * but nothing changed." */
    bool content_matches = false;
    if (db_has_content && file_present && db_len == file_len) {
        content_matches = (memcmp(db_content, file_content, db_len) == 0);
    } else if (!db_has_content && file_rc == 0) {
        /* Both empty/absent is a coherent "no override" state. */
        content_matches = true;
    }
    cJSON_AddBoolToObject(root, "content_matches", content_matches);

    /* Quarantine state (T4b + T14).  If `disabled_reason` is non-empty,
     * go2rtc_process_generate_override_file() short-circuits and
     * unlinks override.yaml — which is exactly the #394 symptom. */
    char *reason = NULL;
    size_t reason_len = 0;
    int rc_reason = db_get_system_setting_alloc(
        "go2rtc_config_override_disabled_reason", &reason, &reason_len);
    bool quarantine_active = (rc_reason == 0 && reason && reason_len > 0);
    cJSON_AddBoolToObject(root, "quarantine_active", quarantine_active);
    if (quarantine_active) {
        cJSON_AddStringToObject(root, "quarantine_reason", reason);
    }
    free(reason);

    char *quar_copy = NULL;
    size_t quar_copy_len = 0;
    int rc_quar = db_get_system_setting_alloc(
        "go2rtc_config_override_quarantined", &quar_copy, &quar_copy_len);
    bool has_quar_copy = (rc_quar == 0 && quar_copy && quar_copy_len > 0);
    cJSON_AddNumberToObject(root, "quarantined_copy_bytes",
                            (double)(has_quar_copy ? quar_copy_len : 0));
    free(quar_copy);

    char *validated = NULL;
    size_t validated_len = 0;
    int rc_v = db_get_system_setting_alloc(
        "go2rtc_override_validated_version", &validated, &validated_len);
    if (rc_v == 0 && validated) {
        cJSON_AddStringToObject(root, "validated_version", validated);
    } else {
        cJSON_AddStringToObject(root, "validated_version", "");
    }
    free(validated);

    /* Runtime state — is there actually a go2rtc to consume the
     * override? A busy lifecycle means "not observable right now", which is
     * not the same as "not running": reporting it as stopped would tell the
     * operator the override is dead during the very restart that applies it.
     * process_state_known lets the client distinguish the two. */
    int pid = -1;
    bool pid_known = go2rtc_process_try_get_pid(&pid);
    if (!pid_known) {
        log_debug("go2rtc lifecycle busy; runtime state temporarily unavailable");
    }
    cJSON_AddBoolToObject(root, "process_state_known", pid_known);
    cJSON_AddBoolToObject(root, "process_running", pid > 0);
    cJSON_AddNumberToObject(root, "process_pid", pid > 0 ? (double)pid : 0);

    free(db_content);
    free(file_content);

    char *body = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!body) {
        http_response_set_json_error(res, 500, "Out of memory");
        return;
    }
    http_response_set_json(res, 200, body);
    free(body);
}
