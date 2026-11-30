/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#ifndef LIGHTNVR_STORAGE_MIGRATION_H
#define LIGHTNVR_STORAGE_MIGRATION_H

#include "database/db_storage_migrations.h"

/* Start/stop the single bounded-concurrency migration worker. */
int storage_migration_worker_start(void);
void storage_migration_worker_shutdown(void);
void storage_migration_worker_wake(void);

/* Process one due job synchronously. Primarily useful for deterministic tests. */
int storage_migration_process_one(void);

/* Remove a filesystem move source only when its persisted inode and checksum
 * still match. Used by both migration cleanup and the deletion ledger. */
int storage_migration_remove_verified_source(
    const storage_migration_job_t *job, const char *source_path,
    char error[STORAGE_MIGRATION_ERROR_MAX], bool *file_removed);

#endif /* LIGHTNVR_STORAGE_MIGRATION_H */
