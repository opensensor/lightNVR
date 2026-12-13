/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2025-2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

/**
 * @file go2rtc_process.h
 * @brief Module for managing the go2rtc process lifecycle
 */

#ifndef GO2RTC_PROCESS_H
#define GO2RTC_PROCESS_H

#include <stdbool.h>
#include <stddef.h>

/* go2rtc_parse_external_candidates() lives in utils so builds without
 * go2rtc (ENABLE_GO2RTC=OFF) can still validate the setting. */
#include "utils/webrtc_candidates.h"

/**
 * @brief Initialize the go2rtc process manager
 * 
 * @param binary_path Path to the go2rtc binary
 * @param config_dir Directory to store go2rtc configuration files
 * @param api_port Port for the go2rtc HTTP API (used for service detection)
 * @return true if initialization was successful, false otherwise
 */
bool go2rtc_process_init(const char *binary_path, const char *config_dir, int api_port);

/**
 * @brief Start the go2rtc process
 * 
 * @param api_port Port for the go2rtc HTTP API
 * @return true if process started successfully, false otherwise
 */
bool go2rtc_process_start(int api_port);

/**
 * @brief Stop the go2rtc process
 * 
 * @return true if process stopped successfully, false otherwise
 */
bool go2rtc_process_stop(void);

/**
 * @brief Check if the go2rtc process is running
 * 
 * @return true if process is running, false otherwise
 */
bool go2rtc_process_is_running(void);

/**
 * @brief Generate a go2rtc configuration file based on system settings
 *
 * After the T2 refactor this emits ONLY the lightNVR-owned sections
 * (`api`, `rtsp`, `webrtc`, `ffmpeg` defaults, and `streams` with per-stream
 * overrides). The global user override from `system_settings.go2rtc_config_override`
 * is NO LONGER appended here — it is written to a separate override file by
 * go2rtc_process_generate_override_file() and passed to go2rtc via a second
 * `--config` argument.
 *
 * @param config_path Path where the configuration file should be written
 * @param api_port Port for the go2rtc HTTP API
 * @return true if configuration was generated successfully, false otherwise
 */
bool go2rtc_process_generate_config(const char *config_path, int api_port);

/**
 * @brief Write the user config override to a standalone YAML file.
 *
 * Reads `go2rtc_config_override` from `db_system_settings` and writes it to
 * @p override_path with mode 0600 (fsynced). If the DB value is empty or
 * absent, any existing file at @p override_path is removed AND verified
 * gone via stat(); failure to remove a stale file is a hard error so a
 * stale override is never passed to go2rtc.
 *
 * Honors the T4b crash-loop quarantine: when
 * `go2rtc_config_override_disabled_reason` is non-empty in the DB, the
 * override is treated as absent (and any existing file is removed) until
 * the operator clears the quarantine via a successful settings save.
 *
 * Also enforces the 64 KB save-path cap defensively, in case the DB was
 * edited out-of-band: oversize values are treated as absent and logged.
 *
 * @param override_path Filesystem path where the override YAML should be written.
 * @return 0 on success (file written or confirmed absent), -1 on failure.
 */
int go2rtc_process_generate_override_file(const char *override_path);

/**
 * @brief Return the path to the user override file, or NULL when the
 *        process manager is not initialized.
 *
 * The path is `<config_dir>/override.yaml` and is allocated during
 * go2rtc_process_init().  The override file at this path is materialized
 * by go2rtc_process_generate_override_file() and read by go2rtc as the
 * second `--config` argument.
 *
 * @return Pointer to a stable internal string, or NULL when uninitialized.
 */
const char *go2rtc_process_get_override_path(void);

/**
 * @brief Validate the configured direct-playback listener ports.
 *
 * Reports whether the managed go2rtc can start its playback listeners given
 * the current go2rtc configuration. Mirrors the rule applied at launch and is
 * used to surface a warning in the effective-config endpoint when the
 * listeners will not come up.
 *
 * @param have_override true when a user override file is present; the fork
 *                      binds ICE before the playback listeners in that case,
 *                      so an ICE/playback port overlap is tolerated.
 * @return true when the configured playback listener ports are usable
 */
bool go2rtc_direct_playback_ports_ok(bool have_override);

/** Copy the final listener policy used by the managed child. Returns false
 * when no managed launch is recorded (including external services), or the
 * output buffer is too small. The policy contains no credentials. */
bool go2rtc_process_get_listener_policy(char *policy, size_t capacity);

/**
 * @brief Return the path to the lightNVR-generated base config, or NULL when
 *        the process manager is not initialized.
 *
 * Used by the T7 effective-config preview so it can read the exact bytes
 * go2rtc was started with.  Pointer ownership stays with this module and
 * remains valid until go2rtc_process_cleanup().
 */
const char *go2rtc_process_get_config_path(void);

/**
 * @brief One-time validation of the existing user override on startup (T14).
 *
 * The first time lightNVR boots after this release lands, we run the
 * stored `go2rtc_config_override` through the same validator the settings
 * POST handler uses.  If it fails — most commonly because of an old
 * append-era duplicate-key shape — the value is COPIED to a sibling
 * setting `go2rtc_config_override_quarantined`, the live setting is
 * CLEARED, and `go2rtc_config_override_disabled_reason` is populated
 * (this is what the UI banner reads — same field as T4b's runtime
 * quarantine).  `go2rtc_override_validated_version` is written separately
 * as the per-release idempotence marker so subsequent boots short-circuit.
 *
 * Idempotent: subsequent boots see the marker and short-circuit.  No-op
 * when the live override is empty or already valid.
 */
void go2rtc_process_validate_existing_override_on_upgrade(void);

/**
 * @brief Clear any active override quarantine (T4b).
 *
 * If a prior crash loop quarantined the user override (renamed
 * `override.yaml` → `override.quarantined.yaml` and stored a reason in the
 * DB), this removes the quarantined file and clears the DB reason setting
 * so the next start re-applies whatever override is currently configured.
 *
 * Idempotent — safe to call when no quarantine exists.  Intended to be
 * called by the settings handler after a successful save of
 * `go2rtc_config_override`.
 */
void go2rtc_process_clear_override_quarantine(void);

/**
 * @brief Generate <config_dir>/go2rtc.yaml from the currently loaded settings.
 *
 * This initializes the go2rtc process manager just long enough to write the
 * startup configuration file, then cleans up without starting go2rtc.
 *
 * @param binary_path Path to the go2rtc binary, or NULL to resolve automatically
 * @param config_dir Directory where go2rtc.yaml should be written
 * @param api_port Port for the go2rtc HTTP API
 * @return true if the startup config was generated successfully, false otherwise
 */
bool go2rtc_process_generate_startup_config(const char *binary_path,
                                            const char *config_dir,
                                            int api_port);

/**
 * @brief Clean up resources used by the go2rtc process manager
 */
void go2rtc_process_cleanup(void);

/**
 * @brief Get the RTSP port used by go2rtc
 *
 * @return int The RTSP port
 */
int go2rtc_process_get_rtsp_port(void);

/**
 * @brief Get the PID of the go2rtc process
 *
 * @return pid_t The process ID, or -1 if not running
 */
int go2rtc_process_get_pid(void);

/**
 * @brief Best-effort non-blocking lookup of the go2rtc process PID.
 *
 * Unlike go2rtc_process_get_pid(), this function never waits for an active
 * lifecycle operation. It is intended for observability endpoints where a
 * temporarily unavailable PID is preferable to blocking the request.
 *
 * @param pid Receives the verified PID, or -1 when no process is running.
 * @return true when the lookup ran, false when the lifecycle was busy or the
 *         output pointer was invalid.
 */
bool go2rtc_process_try_get_pid(int *pid);

/**
 * @brief Probe a candidate go2rtc binary by running `<path> --version`.
 *
 * Spawns @p path with argument "--version" and reads up to 4 KB of its
 * standard output.  Returns 1 when the child exits 0 within 2 seconds AND
 * the collected stdout contains the substring "go2rtc version ".  Otherwise
 * returns 0.  The child is always waited for and its pipe FDs closed before
 * the call returns (no zombies).
 *
 * Exposed primarily for unit testing of the Docker binary-detection hardening
 * in T8.  Safe to call from production code as an opaque "is this really a
 * go2rtc binary?" oracle.
 *
 * @param path            Absolute or PATH-resolvable binary path.  Must be
 *                        executable by the current process.
 * @param version_out     Optional buffer to receive the matched version line
 *                        (first line of stdout that contained the signature).
 *                        May be NULL to discard.
 * @param version_out_sz  Size of @p version_out, including space for the NUL
 *                        terminator.  Ignored when @p version_out is NULL.
 * @return 1 on successful match, 0 on any failure (exec error, non-zero exit,
 *         timeout, or signature mismatch).
 */
int go2rtc_process_probe_version(const char *path,
                                 char *version_out,
                                 size_t version_out_sz);

#endif /* GO2RTC_PROCESS_H */
