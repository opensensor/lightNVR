/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#ifndef LIGHTNVR_STORAGE_S3_H
#define LIGHTNVR_STORAGE_S3_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include "database/db_storage_targets.h"

/* All transport work is bounded and performed outside database/capture locks.
 * Errors are normalized and never contain URLs, credentials or response bodies. */
typedef bool (*storage_transfer_cancel_fn)(void *context);
typedef struct {
    storage_transfer_cancel_fn cancelled;
    void *context;
    uint64_t bandwidth_bps;
    const char *job_uuid; /* Optional durable multipart journal owner. */
} storage_transfer_control_t;

enum { STORAGE_S3_OK = 0, STORAGE_S3_ERROR = -1,
       STORAGE_S3_MISSING = -2, STORAGE_S3_CANCELLED = -3,
       STORAGE_S3_CONFLICT = -4 };

bool storage_s3_validate(const storage_target_t *target, char *error, size_t length);
int storage_s3_probe(storage_target_t *target, bool write_test);
int storage_s3_read_range(const storage_target_t *target, const char *key,
                          uint64_t offset, size_t length, uint64_t total_size,
                          const char *expected_etag, void *buffer,
                          const storage_transfer_control_t *control,
                          char error[STORAGE_TARGET_ERROR_MAX]);
int storage_s3_stat(const storage_target_t *target, const char *key,
                    uint64_t *size, char error[STORAGE_TARGET_ERROR_MAX]);
int storage_s3_stat_etag(const storage_target_t *target, const char *key,
                         uint64_t *size, char etag[192],
                         char error[STORAGE_TARGET_ERROR_MAX]);
int storage_s3_upload(const storage_target_t *target, const char *key,
                      const char *path, const char *checksum,
                      const storage_transfer_control_t *control,
                      char error[STORAGE_TARGET_ERROR_MAX]);
/* Atomically reject an upload when the destination key already exists. */
int storage_s3_upload_if_absent(const storage_target_t *target, const char *key,
                                const char *path, const char *checksum,
                                const storage_transfer_control_t *control,
                                char error[STORAGE_TARGET_ERROR_MAX]);
int storage_s3_download(const storage_target_t *target, const char *key,
                        const char *path, uint64_t expected_size,
                        const char *expected_checksum,
                        const storage_transfer_control_t *control,
                        char error[STORAGE_TARGET_ERROR_MAX]);
/* Called after exclusive creation and before downloading. A nonzero result
 * aborts the transfer and identity-checks cleanup of the new staging file. */
typedef int (*storage_s3_staging_created_fn)(int fd, void *context);
/* On success, transfer ownership of a descriptor for the exact staging inode
 * created by the downloader. The caller closes it. */
int storage_s3_download_with_fd(const storage_target_t *target, const char *key,
                                const char *path, uint64_t expected_size,
                                const char *expected_checksum,
                                const storage_transfer_control_t *control,
                                storage_s3_staging_created_fn on_created,
                                void *created_context,
                                int *owned_fd,
                                char error[STORAGE_TARGET_ERROR_MAX]);
int storage_s3_verify(const storage_target_t *target, const char *key,
                      uint64_t size, const char *checksum,
                      const storage_transfer_control_t *control,
                      char error[STORAGE_TARGET_ERROR_MAX]);
int storage_s3_abort_upload(const storage_target_t *target, const char *key,
                            const char *upload_id, char error[STORAGE_TARGET_ERROR_MAX]);
/* Query an existing multipart upload without changing its state. */
int storage_s3_upload_status(const storage_target_t *target, const char *key,
                             const char *upload_id, char error[STORAGE_TARGET_ERROR_MAX]);
int storage_s3_delete(const storage_target_t *target, const char *key,
                      char error[STORAGE_TARGET_ERROR_MAX]);
int storage_s3_delete_if_match(const storage_target_t *target, const char *key,
                               const char *etag, char error[STORAGE_TARGET_ERROR_MAX]);

#endif
