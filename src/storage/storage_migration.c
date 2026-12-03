/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#define _GNU_SOURCE
#define _POSIX_C_SOURCE 200809L

#include "storage/storage_migration.h"

#include <errno.h>
#include <dirent.h>
#include <fcntl.h>
#include <libgen.h>
#include <mbedtls/sha256.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/syscall.h>
#endif

#ifndef NAME_MAX
#define NAME_MAX 255
#endif

#include "core/logger.h"
#include "core/path_utils.h"
#include "database/db_storage_lifecycle.h"
#include "database/db_core.h"
#include <sqlite3.h>
#include "database/db_storage_migrations.h"
#include "database/db_storage_targets.h"
#include "storage/storage_target_health.h"
#include "storage/storage_s3.h"
#include "storage/storage_deletion.h"
#include "storage/storage_source.h"
#include "utils/strings.h"
#include "utils/uuid.h"

#define MIGRATION_COPY_BUFFER (256U * 1024U)
#define MIGRATION_PROGRESS_INTERVAL (4ULL * 1024ULL * 1024ULL)

typedef struct {
    pthread_mutex_t mutex;
    pthread_cond_t condition;
    pthread_t thread;
    pthread_t maintenance_thread;
    bool running;
    bool stopping;
    bool exited;
} migration_worker_control_t;

static migration_worker_control_t worker = {
    .mutex = PTHREAD_MUTEX_INITIALIZER,
    .condition = PTHREAD_COND_INITIALIZER,
    .running = false,
    .stopping = false,
    .exited = true,
};
/* A migration can run for hours after the database claim transaction ends.
 * Hold this process and database-file lock for the entire transfer so startup
 * recovery in another process cannot mistake it for an abandoned claim. */
static pthread_mutex_t migration_process_mutex = PTHREAD_MUTEX_INITIALIZER;
static atomic_bool stop_requested = false;

static bool migration_cancel_requested(const storage_migration_job_t *job) {
    return job && db_storage_migration_cancel_requested(job->uuid);
}

static bool transfer_cancelled(void *context) {
    return atomic_load(&stop_requested) || migration_cancel_requested(context);
}

static int throttle_copy(const storage_migration_job_t *job,
                         const struct timespec *started, uint64_t copied) {
    if (!job || job->bandwidth_limit_bps == 0 || !started) return 0;
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) return 0;
    long double expected_ns =
        ((long double)copied * 1000000000.0L) /
        (long double)job->bandwidth_limit_bps;
    int64_t elapsed_ns =
        (int64_t)(now.tv_sec - started->tv_sec) * 1000000000LL +
        (int64_t)(now.tv_nsec - started->tv_nsec);
    if (expected_ns <= (long double)elapsed_ns) return 0;
    int64_t wait_ns = (int64_t)(expected_ns - (long double)elapsed_ns);
    const int64_t max_sleep_slice_ns = 100000000LL; /* 100 ms */
    while (wait_ns > 0) {
        if (atomic_load(&stop_requested)) return -1;
        if (migration_cancel_requested(job)) return 1;

        int64_t slice_ns = wait_ns > max_sleep_slice_ns ? max_sleep_slice_ns : wait_ns;
        struct timespec delay = {
            .tv_sec = slice_ns / 1000000000LL,
            .tv_nsec = slice_ns % 1000000000LL,
        };

        while (nanosleep(&delay, &delay) != 0) {
            if (errno != EINTR) return -1;
            if (atomic_load(&stop_requested)) return -1;
            if (migration_cancel_requested(job)) return 1;
        }

        wait_ns -= slice_ns;
    }
    return migration_cancel_requested(job) ? 1 : 0;
}

static void set_error(char error[STORAGE_MIGRATION_ERROR_MAX],
                      const char *operation, const char *path) {
    int saved_errno = errno;
    snprintf(error, STORAGE_MIGRATION_ERROR_MAX, "%s%s%s: %s",
             operation, path ? " " : "", path ? path : "",
             strerror(saved_errno));
}

static void digest_hex(const unsigned char digest[32],
                       char output[STORAGE_MIGRATION_CHECKSUM_MAX]) {
    static const char symbols[] = "0123456789abcdef";
    for (size_t index = 0; index < 32; index++) {
        output[index * 2] = symbols[digest[index] >> 4];
        output[index * 2 + 1] = symbols[digest[index] & 0x0f];
    }
    output[64] = '\0';
}

static int finish_digest(mbedtls_sha256_context *context,
                         char output[STORAGE_MIGRATION_CHECKSUM_MAX]) {
    unsigned char digest[32];
    int result = mbedtls_sha256_finish(context, digest);
    mbedtls_sha256_free(context);
    if (result != 0) return -1;
    digest_hex(digest, output);
    return 0;
}

static int sha256_descriptor(int descriptor, const char *path, uint64_t *size,
    const storage_migration_job_t *job,
    char checksum[STORAGE_MIGRATION_CHECKSUM_MAX], char error[STORAGE_MIGRATION_ERROR_MAX]) {
    if (lseek(descriptor, 0, SEEK_SET) < 0) { set_error(error, "Cannot seek", path); return -1; }
    struct stat status;
    if (fstat(descriptor, &status) != 0) {
        set_error(error, "Not a readable regular file", path);
        return -1;
    }
    if (!S_ISREG(status.st_mode) || status.st_size < 0) {
        errno = EINVAL;
        set_error(error, "Not a readable regular file", path);
        return -1;
    }
    mbedtls_sha256_context context;
    mbedtls_sha256_init(&context);
    if (mbedtls_sha256_starts(&context, 0) != 0) {
        mbedtls_sha256_free(&context);
        safe_strcpy(error, "Could not initialize SHA-256",
                    STORAGE_MIGRATION_ERROR_MAX, 0);
        return -1;
    }
    unsigned char *buffer = malloc(MIGRATION_COPY_BUFFER);
    if (!buffer) {
        mbedtls_sha256_free(&context);
        safe_strcpy(error, "Out of memory while verifying recording",
                    STORAGE_MIGRATION_ERROR_MAX, 0);
        return -1;
    }
    uint64_t total = 0;
    int result = 0;
    for (;;) {
        if (atomic_load(&stop_requested) || migration_cancel_requested(job)) {
            safe_strcpy(error, atomic_load(&stop_requested) ?
                        "Migration worker is shutting down" : "Cancelled by operator",
                        STORAGE_MIGRATION_ERROR_MAX, 0);
            result = migration_cancel_requested(job) ? -3 : -1;
            break;
        }
        ssize_t count = read(descriptor, buffer, MIGRATION_COPY_BUFFER);
        if (count == 0) break;
        if (count < 0) {
            if (errno == EINTR) continue;
            set_error(error, "Cannot read", path);
            result = -1;
            break;
        }
        if (mbedtls_sha256_update(&context, buffer, (size_t)count) != 0) {
            safe_strcpy(error, "SHA-256 update failed",
                        STORAGE_MIGRATION_ERROR_MAX, 0);
            result = -1;
            break;
        }
        total += (uint64_t)count;
    }
    free(buffer);
    if (result == 0 && finish_digest(&context, checksum) != 0) {
        safe_strcpy(error, "Could not finish SHA-256",
                    STORAGE_MIGRATION_ERROR_MAX, 0);
        result = -1;
    } else if (result != 0) {
        mbedtls_sha256_free(&context);
    }
    if (result == 0 && size) *size = total;
    return result;
}

static int validate_bound_source(const storage_migration_job_t *job,
                                 const struct stat *status, const char *path,
                                 char error[STORAGE_MIGRATION_ERROR_MAX]) {
    if (!job || strcmp(job->operation, "move") != 0) return 0;
    if (!job->source_identity_known ||
        (uint64_t)status->st_dev != job->source_dev ||
        (uint64_t)status->st_ino != job->source_ino ||
        status->st_ctim.tv_sec != job->source_ctime_sec ||
        status->st_ctim.tv_nsec != job->source_ctime_nsec) {
        errno = ESTALE;
        set_error(error, "Source changed since migration binding", path);
        return -2;
    }
    return 0;
}

static int sha256_file(const char *path, uint64_t *size,
    const storage_migration_job_t *job, bool bound_source,
    char checksum[STORAGE_MIGRATION_CHECKSUM_MAX], char error[STORAGE_MIGRATION_ERROR_MAX]) {
    int descriptor = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (descriptor < 0) { set_error(error, "Cannot open", path); return -1; }
    int result = 0;
    bool verify_stability = false;
    struct stat pre_hash_status;
    if (bound_source && job &&
        (!strcmp(job->operation, "move") || !strcmp(job->operation, "copy"))) {
        struct stat status;
        if (fstat(descriptor, &status) != 0) {
            set_error(error, "Cannot stat source", path);
            result = -1;
        } else if (!S_ISREG(status.st_mode)) {
            errno = EINVAL;
            set_error(error, "Source is not a regular file", path);
            result = -1;
        } else {
            if (!strcmp(job->operation, "move")) {
                result = validate_bound_source(job, &status, path, error);
            }
            if (result == 0) {
                pre_hash_status = status;
                verify_stability = true;
            }
        }
    }
    if (result == 0) {
        result = sha256_descriptor(descriptor, path, size, job, checksum, error);
        if (result == 0 && verify_stability) {
            struct stat post_hash_status;
            if (fstat(descriptor, &post_hash_status) != 0) {
                set_error(error, "Cannot stat source after hashing", path);
                result = -1;
            } else if ((uint64_t)post_hash_status.st_size != (uint64_t)pre_hash_status.st_size ||
                       post_hash_status.st_mtim.tv_sec != pre_hash_status.st_mtim.tv_sec ||
                       post_hash_status.st_mtim.tv_nsec != pre_hash_status.st_mtim.tv_nsec ||
                       post_hash_status.st_ctim.tv_sec != pre_hash_status.st_ctim.tv_sec ||
                       post_hash_status.st_ctim.tv_nsec != pre_hash_status.st_ctim.tv_nsec) {
                errno = ESTALE;
                set_error(error, "Source changed during hashing", path);
                result = -1;
            }
        }
    }
    close(descriptor);
    return result;
}

static int write_all(int descriptor, const unsigned char *buffer,
                     size_t length) {
    size_t offset = 0;
    while (offset < length) {
        ssize_t written = write(descriptor, buffer + offset, length - offset);
        if (written < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (written == 0) {
            errno = EIO;
            return -1;
        }
        offset += (size_t)written;
    }
    return 0;
}

static int verified_existing_destination(
    const storage_migration_job_t *job,
    const char *source_path, const char *destination_path,
    uint64_t *bytes_total, char checksum[STORAGE_MIGRATION_CHECKSUM_MAX],
    char error[STORAGE_MIGRATION_ERROR_MAX]) {
    struct stat destination_status;
    if (lstat(destination_path, &destination_status) != 0) {
        if (errno == ENOENT) return 0;
        set_error(error, "Cannot inspect destination", destination_path);
        return -1;
    }
    if (!S_ISREG(destination_status.st_mode)) {
        safe_strcpy(error, "Destination exists and is not a regular file",
                    STORAGE_MIGRATION_ERROR_MAX, 0);
        return -2;
    }
    char source_checksum[STORAGE_MIGRATION_CHECKSUM_MAX];
    uint64_t source_size = 0;
    int hash_result = sha256_file(source_path, &source_size, job, true, source_checksum, error);
    if (hash_result != 0) return hash_result;
    *bytes_total = source_size;
    safe_strcpy(checksum, source_checksum,
                STORAGE_MIGRATION_CHECKSUM_MAX, 0);
    return 1;
}

typedef struct {
    int fd;
    int parent;
    struct stat identity;
    struct stat parent_identity;
    char parent_path[MAX_PATH_LENGTH];
    char leaf[MAX_PATH_LENGTH];
} migration_publication_t;

static bool same_inode(const struct stat *a, const struct stat *b) {
    return a->st_dev == b->st_dev && a->st_ino == b->st_ino;
}

static bool same_verified_file(const struct stat *a, const struct stat *b) {
    return same_inode(a, b) && S_ISREG(b->st_mode) && a->st_size == b->st_size &&
        a->st_mtim.tv_sec == b->st_mtim.tv_sec && a->st_mtim.tv_nsec == b->st_mtim.tv_nsec;
}

/* Rename changes ctime on many filesystems. Compare it only between snapshots
 * taken in the same pathname phase, where it detects same-size edits that
 * restore mtime before the next verification. */
static bool same_verified_file_unchanged(const struct stat *a, const struct stat *b) {
    return same_verified_file(a, b) &&
        a->st_ctim.tv_sec == b->st_ctim.tv_sec &&
        a->st_ctim.tv_nsec == b->st_ctim.tv_nsec;
}

static void release_publication(migration_publication_t *publication) {
    if (publication->fd >= 0) close(publication->fd);
    if (publication->parent >= 0) close(publication->parent);
    publication->fd = publication->parent = -1;
}

/* This is a precommit snapshot, not an atomic filesystem/SQLite transaction.
 * Held descriptors also cannot exclude writers that already have the inode open. */
static bool publication_still_verified(const migration_publication_t *publication) {
    if (publication->fd < 0) return true; /* Other transfer paths are unchanged. */
    struct stat held, named, parent;
    return fstat(publication->fd, &held) == 0 &&
        same_verified_file_unchanged(&publication->identity, &held) &&
        fstatat(publication->parent, publication->leaf, &named, AT_SYMLINK_NOFOLLOW) == 0 &&
        same_verified_file_unchanged(&publication->identity, &named) &&
        lstat(publication->parent_path, &parent) == 0 &&
        same_inode(&publication->parent_identity, &parent);
}

static int verify_cleanup_publication(const storage_migration_job_t *job, void *context) {
    (void)job;
    return publication_still_verified((const migration_publication_t *)context) ? 0 : -1;
}

static int verify_cleanup_s3_destination(const storage_migration_job_t *job, void *context) {
    storage_target_t *target = context;
    storage_transfer_control_t control = {.cancelled = transfer_cancelled, .context = (void *)job,
                                          .bandwidth_bps = job->bandwidth_limit_bps};
    char error[STORAGE_TARGET_ERROR_MAX] = {0};
    return storage_s3_verify(target, job->destination_object_key, job->bytes_total,
                             job->checksum, &control, error);
}

/* A matching pre-existing destination is not owned by this job, but its
 * identity still has to be held and checked before committing the catalog. */
static int bind_existing_destination(const storage_migration_job_t *job,
                                     const char *destination_path,
                                     uint64_t expected_size,
                                     const char *expected_checksum,
                                     migration_publication_t *publication,
                                     char error[STORAGE_MIGRATION_ERROR_MAX]) {
    char parent_path[MAX_PATH_LENGTH];
    safe_strcpy(parent_path, destination_path, sizeof(parent_path), 0);
    char *parent_name = dirname(parent_path);
    const char *leaf = strrchr(destination_path, '/');
    leaf = leaf ? leaf + 1 : destination_path;
    int parent = open(parent_name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (parent < 0) {
        set_error(error, "Cannot open existing destination parent", parent_name);
        return -1;
    }
    int fd = openat(parent, leaf, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    struct stat before, after, named, parent_identity, parent_named;
    uint64_t size = 0;
    char checksum[STORAGE_MIGRATION_CHECKSUM_MAX];
    int result = -1;
    if (fd < 0 || fstat(fd, &before) != 0 ||
        fstat(parent, &parent_identity) != 0) {
        set_error(error, "Cannot bind existing destination", destination_path);
        goto done;
    }
    if (!S_ISREG(before.st_mode)) {
        errno = EINVAL;
        set_error(error, "Existing destination is not a regular file", destination_path);
        result = -2;
        goto done;
    }
    result = sha256_descriptor(fd, destination_path, &size, job, checksum, error);
    if (result != 0)
        goto done;
    if (size != expected_size || strcmp(checksum, expected_checksum) != 0) {
        safe_strcpy(error, "Existing destination changed after verification",
                    STORAGE_MIGRATION_ERROR_MAX, 0);
        result = -2;
        goto done;
    }
    if (fstat(fd, &after) != 0 ||
        fstatat(parent, leaf, &named, AT_SYMLINK_NOFOLLOW) != 0 ||
        lstat(parent_name, &parent_named) != 0) {
        set_error(error, "Cannot inspect existing destination identity", destination_path);
        result = -1;
        goto done;
    }
    if (!same_verified_file_unchanged(&before, &after) ||
        !same_verified_file_unchanged(&after, &named) ||
        !same_inode(&parent_identity, &parent_named)) {
        safe_strcpy(error, "Existing destination identity changed after verification",
                    STORAGE_MIGRATION_ERROR_MAX, 0);
        result = -2;
        goto done;
    }
    if (fsync(fd) != 0) {
        set_error(error, "Cannot sync existing destination file", destination_path);
        result = -1;
        goto done;
    }
    if (fsync(parent) != 0) {
        set_error(error, "Cannot sync existing destination parent", parent_name);
        result = -1;
        goto done;
    }
    publication->fd = fd;
    publication->parent = parent;
    publication->identity = after;
    publication->parent_identity = parent_identity;
    safe_strcpy(publication->parent_path, parent_name,
                sizeof(publication->parent_path), 0);
    safe_strcpy(publication->leaf, leaf, sizeof(publication->leaf), 0);
    return 0;
done:
    if (fd >= 0) close(fd);
    close(parent);
    return result;
}

static int move_migration_noreplace(int from, const char *old_name,
                                    int to, const char *new_name) {
#if defined(__linux__) && defined(SYS_renameat2)
    if ((int)syscall(SYS_renameat2, from, old_name, to, new_name, 1U) == 0) {
        return 0;
    }
    if (!(errno == ENOSYS || errno == EINVAL || errno == EOPNOTSUPP)) {
        return -1;
    }
#endif

    /* Avoid link+unlink emulation: it is not atomic and can unlink another
     * writer's file if old_name is replaced between operations. */
    errno = ENOTSUP;
    return -1;
}

/* Reclaim only the inode recorded at O_EXCL creation. The no-replace move
 * removes the attacker-writable pathname before the final identity check. */
static int remove_owned_staging(const storage_migration_job_t *job,
                                char error[STORAGE_MIGRATION_ERROR_MAX]) {
    if (!job->staging_path[0]) return 0;
    char parent_path[MAX_PATH_LENGTH];
    safe_strcpy(parent_path, job->staging_path, sizeof(parent_path), 0);
    char *parent_name = dirname(parent_path);
    const char *leaf = strrchr(job->staging_path, '/');
    leaf = leaf ? leaf + 1 : job->staging_path;
    int parent = open(parent_name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (parent < 0) { set_error(error, "Cannot inspect staging parent", parent_name); return -1; }
    int fd = openat(parent, leaf, O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0 && errno == ENOENT) {
        int dfd = dup(parent);
        DIR *dir = dfd >= 0 ? fdopendir(dfd) : NULL;
        if (!dir) {
            if (dfd >= 0) close(dfd);
            close(parent);
            set_error(error, "Cannot inspect private staging cleanup directories", parent_name);
            return -1;
        }
        bool recovered = false, scan_failed = false, scan_pending = false;
        char cursor[64] = {0};
        if (db_storage_migration_legacy_scan_cursor(job, NULL, cursor) != DB_STORAGE_MIGRATION_OK) {
            closedir(dir);
            close(parent);
            safe_strcpy(error, "Cannot read legacy staging scan cursor", STORAGE_MIGRATION_ERROR_MAX, 0);
            return -1;
        }
        char reclaim_prefix[128];
        int reclaim_prefix_len = snprintf(reclaim_prefix, sizeof(reclaim_prefix),
                                          ".migration-reclaim-%s-", job->uuid);
        if (reclaim_prefix_len <= 0 || (size_t)reclaim_prefix_len >= sizeof(reclaim_prefix)) {
            closedir(dir);
            close(parent);
            set_error(error, "Cannot build private staging reclaim prefix", job->uuid);
            return -1;
        }
        char staging_marker[LIGHTNVR_UUID_STRING_SIZE + 16];
        int marker_len = snprintf(staging_marker, sizeof(staging_marker),
                                  ".migration-%s", job->uuid);
        const char *marker = marker_len > 0 && (size_t)marker_len < sizeof(staging_marker)
            ? strstr(leaf, staging_marker) : NULL;
        char publish_prefix[MAX_PATH_LENGTH];
        int publish_prefix_len = marker && marker != leaf
            ? snprintf(publish_prefix, sizeof(publish_prefix),
                       "%.*s.migration-%s.publish-", (int)(marker - leaf), leaf, job->uuid)
            : -1;
        /* Old staging paths included the destination basename. Continue
         * recovering their publish directories after upgrading. */
        const char *destination_leaf = strrchr(job->destination_object_key, '/');
        destination_leaf = destination_leaf ? destination_leaf + 1 : job->destination_object_key;
        char old_publish_prefix[MAX_PATH_LENGTH];
        int old_publish_prefix_len = snprintf(old_publish_prefix, sizeof(old_publish_prefix),
                                              "%s.migration-%s.publish-", destination_leaf, job->uuid);
        if (old_publish_prefix_len <= 0 || (size_t)old_publish_prefix_len >= sizeof(old_publish_prefix)) {
            closedir(dir);
            close(parent);
            set_error(error, "Cannot build legacy publish prefix", job->uuid);
            return -1;
        }
        if (publish_prefix_len >= (int)sizeof(publish_prefix)) {
            closedir(dir);
            close(parent);
            set_error(error, "Cannot build private staging publish prefix", job->uuid);
            return -1;
        }
        char short_publish_prefix[128];
        int short_publish_prefix_len = snprintf(short_publish_prefix,
            sizeof(short_publish_prefix), "migration-%s.publish-", job->uuid);
        if (short_publish_prefix_len <= 0 ||
            (size_t)short_publish_prefix_len >= sizeof(short_publish_prefix)) {
            closedir(dir);
            close(parent);
            set_error(error, "Cannot build short private staging publish prefix", job->uuid);
            return -1;
        }
        /* Inspect all job-scoped names before legacy names. For legacy names,
         * retain only the next lexical page, so each retry makes progress. */
        for (int phase = 0; phase < 2 && !recovered && !scan_failed; ++phase) {
            char names[128][NAME_MAX + 1];
            size_t count = 0;
            bool more = false;
            rewinddir(dir);
            struct dirent *entry;
            errno = 0;
            while ((entry = readdir(dir)) != NULL) {
                const char *name = entry->d_name;
                bool legacy = strncmp(name, ".migration-reclaim-", 19) == 0 &&
                    strlen(name) == 19 + LIGHTNVR_UUID_STRING_SIZE - 1 &&
                    lightnvr_uuid_is_valid(name + 19);
                bool scoped = strncmp(name, reclaim_prefix, (size_t)reclaim_prefix_len) == 0 ||
                    (publish_prefix_len > 0 &&
                     strncmp(name, publish_prefix, (size_t)publish_prefix_len) == 0) ||
                    strncmp(name, short_publish_prefix, (size_t)short_publish_prefix_len) == 0 ||
                    strncmp(name, old_publish_prefix, (size_t)old_publish_prefix_len) == 0;
                if ((phase == 0 && !scoped) || (phase == 1 && (!legacy || strcmp(name, cursor) <= 0)))
                    continue;
                if (strlen(name) >= sizeof(names[0])) { scan_failed = true; break; }
                size_t at = 0;
                while (at < count && strcmp(names[at], name) < 0) ++at;
                if (at >= 128) { more = true; continue; }
                if (count == 128) more = true;
                else ++count;
                for (size_t i = count - 1; i > at; --i) strcpy(names[i], names[i - 1]);
                strcpy(names[at], name);
            }
            if (errno != 0) scan_failed = true;
            if (scan_failed) break;
            for (size_t index = 0; index < count && !recovered && !scan_failed; ++index) {
            const char *name = names[index];
            bool legacy = phase == 1;
            bool publish_match = (publish_prefix_len > 0 &&
                strncmp(name, publish_prefix, (size_t)publish_prefix_len) == 0) ||
                strncmp(name, short_publish_prefix, (size_t)short_publish_prefix_len) == 0 ||
                strncmp(name, old_publish_prefix, (size_t)old_publish_prefix_len) == 0;
            const char *artifact = publish_match ? "verified" : "owned";
            int priv = openat(parent, name,
                              O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
            if (priv < 0) { scan_failed = true; break; }
            struct stat private_named, private_held, artifact_named, held;
            bool private_ok = fstatat(parent, name, &private_named,
                                      AT_SYMLINK_NOFOLLOW) == 0 &&
                fstat(priv, &private_held) == 0 &&
                same_inode(&private_named, &private_held) &&
                private_held.st_uid == geteuid() &&
                (private_held.st_mode & 0777) == 0700;
            int artifact_fd = private_ok ? openat(priv, artifact,
                O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC) : -1;
            if (!private_ok) scan_failed = true;
            if (private_ok && artifact_fd < 0 && errno != ENOENT) scan_failed = true;
            bool artifact_ok = artifact_fd >= 0 && fstat(artifact_fd, &held) == 0 &&
                fstatat(priv, artifact, &artifact_named, AT_SYMLINK_NOFOLLOW) == 0 &&
                S_ISREG(held.st_mode) && same_inode(&held, &artifact_named);
            if (artifact_fd >= 0 && !artifact_ok) scan_failed = true;
            if (!legacy && artifact_ok &&
                ((uint64_t)held.st_dev != job->staging_dev ||
                 (uint64_t)held.st_ino != job->staging_ino)) scan_failed = true;
            if (artifact_ok && (uint64_t)held.st_dev == job->staging_dev &&
                (uint64_t)held.st_ino == job->staging_ino) {
                recovered = true;
                if (unlinkat(priv, artifact, 0) != 0) scan_failed = true;
            } else if (private_ok && artifact_fd < 0 && errno == ENOENT && !legacy) {
                /* The artifact is already absent in this directory; this alone does not
                 * prove recovery for the recorded staging inode. Clean up this
                 * empty private directory if possible, but continue scanning. */
                if (fsync(priv) != 0 || fsync(parent) != 0 ||
                    fstatat(parent, name, &private_named, AT_SYMLINK_NOFOLLOW) != 0 ||
                    !same_inode(&private_named, &private_held) ||
                    unlinkat(parent, name, AT_REMOVEDIR) != 0 ||
                    fsync(parent) != 0)
                    scan_failed = true;
            }
            if (recovered && !scan_failed &&
                (fsync(priv) != 0 || fsync(parent) != 0 ||
                 fstatat(parent, name, &private_named, AT_SYMLINK_NOFOLLOW) != 0 ||
                 !same_inode(&private_named, &private_held) ||
                 unlinkat(parent, name, AT_REMOVEDIR) != 0 ||
                 fsync(parent) != 0 ||
                 db_storage_migration_clear_staging(job->uuid, job->staging_path,
                     job->staging_dev, job->staging_ino) != DB_STORAGE_MIGRATION_OK))
                scan_failed = true;
            if (artifact_fd >= 0) close(artifact_fd);
            close(priv);
            }
            if (!recovered && !scan_failed && more) {
                if (phase == 0) {
                    /* Every inspected scoped entry was removed if it was
                     * empty. Retry the remaining names before legacy scan. */
                    scan_pending = true;
                } else if (db_storage_migration_legacy_scan_cursor(job, names[count - 1], cursor) !=
                           DB_STORAGE_MIGRATION_OK) {
                    scan_failed = true;
                } else {
                    scan_pending = true;
                }
            }
            if (scan_pending) break;
        }
        closedir(dir);
        if (scan_failed) {
            close(parent);
            safe_strcpy(error, "Private staging cleanup could not be completed",
                        STORAGE_MIGRATION_ERROR_MAX, 0);
            return -1;
        }
        if (recovered) { close(parent); return 0; }
        if (scan_pending) {
            close(parent);
            safe_strcpy(error, "Legacy staging scan continues on next retry",
                        STORAGE_MIGRATION_ERROR_MAX, 0);
            return -4;
        }
        int clear_result = fsync(parent) == 0 &&
            db_storage_migration_clear_staging(job->uuid, job->staging_path,
                job->staging_dev, job->staging_ino) == DB_STORAGE_MIGRATION_OK ? 0 : -1;
        close(parent);
        return clear_result;
    }
    struct stat held, named;
    if (fd < 0 || fstat(fd, &held) != 0 || !S_ISREG(held.st_mode) ||
        (uint64_t)held.st_dev != job->staging_dev ||
        (uint64_t)held.st_ino != job->staging_ino ||
        fstatat(parent, leaf, &named, AT_SYMLINK_NOFOLLOW) != 0 ||
        !same_inode(&held, &named)) {
        safe_strcpy(error, "Staging identity changed; retained",
                    STORAGE_MIGRATION_ERROR_MAX, 0);
        if (fd >= 0) close(fd);
        close(parent);
        return -1;
    }
    char private_name[96], nonce[LIGHTNVR_UUID_STRING_SIZE];
    if (lightnvr_uuid_generate_v4(nonce) != 0 ||
        snprintf(private_name, sizeof(private_name), ".migration-reclaim-%s-%s",
                 job->uuid, nonce) >= (int)sizeof(private_name) ||
        mkdirat(parent, private_name, 0700) != 0) {
        set_error(error, "Cannot create private staging cleanup directory", parent_name);
        close(fd); close(parent); return -1;
    }
    struct stat private_identity, private_opened;
    if (fstatat(parent, private_name, &private_identity, AT_SYMLINK_NOFOLLOW) != 0 ||
        !S_ISDIR(private_identity.st_mode) ||
        private_identity.st_uid != geteuid() ||
        (private_identity.st_mode & 0777) != 0700) {
        close(fd); close(parent); return -1;
    }
    int private_fd = openat(parent, private_name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (private_fd < 0 || fstat(private_fd, &private_opened) != 0 ||
        !same_inode(&private_identity, &private_opened)) {
        if (private_fd >= 0) close(private_fd);
        close(fd); close(parent); return -1;
    }
    int result = -1;
    bool moved = false;
    if (private_fd >= 0 && move_migration_noreplace(parent, leaf, private_fd, "owned") == 0) {
        moved = true;
        if (fstatat(private_fd, "owned", &named, AT_SYMLINK_NOFOLLOW) == 0 &&
            fstat(fd, &held) == 0 && S_ISREG(named.st_mode) &&
            (uint64_t)named.st_dev == job->staging_dev &&
            (uint64_t)named.st_ino == job->staging_ino &&
            same_inode(&held, &named) &&
            unlinkat(private_fd, "owned", 0) == 0) {
            moved = false;
            if (fsync(private_fd) == 0 && fsync(parent) == 0) {
                result = 0;
            }
        }
    }
    if (moved && move_migration_noreplace(private_fd, "owned", parent, leaf) == 0) {
        moved = false;
        if (fsync(private_fd) != 0 || fsync(parent) != 0) result = -1;
    }
    if (moved) safe_strcpy(error, "Staging cleanup artifact retained in private directory",
                           STORAGE_MIGRATION_ERROR_MAX, 0);
    if (!moved && (fstatat(parent, private_name, &private_opened, AT_SYMLINK_NOFOLLOW) != 0 ||
                   !same_inode(&private_identity, &private_opened) ||
                   unlinkat(parent, private_name, AT_REMOVEDIR) != 0 ||
                   fsync(parent) != 0)) result = -1;
    if (result == 0 && db_storage_migration_clear_staging(job->uuid, job->staging_path,
        job->staging_dev, job->staging_ino) != DB_STORAGE_MIGRATION_OK) result = -1;
    if (private_fd >= 0) close(private_fd);
    close(fd); close(parent);
    return result;
}

/* Bind the pathname to the already verified descriptor inside an owned private
 * directory. Restore without replacing anything on failure; preserve and log
 * the private entry when restoration is impossible. */
static int publish_verified_temporary(int descriptor, const struct stat *verified,
    const char *temporary, const char *destination, const storage_migration_job_t *job,
    uint64_t expected_size, const char *expected_checksum,
    migration_publication_t *publication,
    char error[STORAGE_MIGRATION_ERROR_MAX]) {
    char parent_path[MAX_PATH_LENGTH], private_name[MAX_PATH_LENGTH] = {0};
    safe_strcpy(parent_path, destination, sizeof(parent_path), 0);
    char *parent_name = dirname(parent_path);
    const char *destination_leaf = strrchr(destination, '/');
    destination_leaf = destination_leaf ? destination_leaf + 1 : destination;
    const char *temporary_leaf = strrchr(temporary, '/');
    temporary_leaf = temporary_leaf ? temporary_leaf + 1 : temporary;
    int parent = open(parent_name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    int private_fd = -1, result = -1;
    bool private_created = false, identity_known = false, retained = false;
    struct stat directory_identity, current, parent_identity;
    if (parent < 0 || fstat(parent, &parent_identity) != 0) goto finish;
    for (unsigned attempt = 0; attempt < 4; ++attempt) {
        char uuid[LIGHTNVR_UUID_STRING_SIZE];
        if (lightnvr_uuid_generate_v4(uuid) != 0) goto finish;
        int length = snprintf(private_name, sizeof(private_name), "migration-%s.publish-%s",
                              job->uuid, uuid);
        if (length < 0 || (size_t)length >= sizeof(private_name)) { errno = ENAMETOOLONG; goto finish; }
        if (mkdirat(parent, private_name, 0700) == 0) { private_created = true; break; }
        if (errno != EEXIST) goto finish;
    }
    if (!private_created || fstatat(parent, private_name, &directory_identity, AT_SYMLINK_NOFOLLOW) != 0)
        goto finish;
    identity_known = true;
    if (!S_ISDIR(directory_identity.st_mode) || directory_identity.st_uid != geteuid() ||
        (directory_identity.st_mode & 0777) != 0700) { errno = EPERM; goto finish; }
    private_fd = openat(parent, private_name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (private_fd < 0 || fstat(private_fd, &current) != 0 || !same_inode(&directory_identity, &current))
        goto finish;
    if (move_migration_noreplace(parent, temporary_leaf, private_fd, "verified") != 0) goto finish;
    retained = true;
    if (fstatat(private_fd, "verified", &current, AT_SYMLINK_NOFOLLOW) != 0 ||
        !same_verified_file(verified, &current)) {
        safe_strcpy(error, "Temporary identity changed after verification; retained", STORAGE_MIGRATION_ERROR_MAX, 0);
        result = -2;
        goto restore;
    }
    uint64_t published_size = 0;
    char published_checksum[STORAGE_MIGRATION_CHECKSUM_MAX];
    struct stat rehashed;
    int hash_result = sha256_descriptor(descriptor, temporary, &published_size, job,
                                        published_checksum, error);
    if (hash_result != 0) {
        result = hash_result;
        goto restore;
    }
    if (fstat(descriptor, &rehashed) != 0) {
        set_error(error, "Cannot recheck verified temporary", temporary);
        result = -1;
        goto restore;
    }
    if (published_size != expected_size ||
        strcmp(published_checksum, expected_checksum) != 0 ||
        !same_verified_file_unchanged(&current, &rehashed)) {
        safe_strcpy(error, "Verified temporary content changed before publication",
                    STORAGE_MIGRATION_ERROR_MAX, 0);
        result = -2;
        goto restore;
    }
    if (move_migration_noreplace(private_fd, "verified", parent, destination_leaf) != 0) {
        if (errno == EEXIST) {
            safe_strcpy(error, "Destination appeared while migration was copying", STORAGE_MIGRATION_ERROR_MAX, 0);
            result = -2;
        } else set_error(error, "Cannot publish verified destination", destination);
        goto restore;
    }
    if (fsync(private_fd) != 0) {
        set_error(error, "Cannot sync private staging directory after publication", temporary);
        goto finish;
    }
    if (fsync(parent) != 0) {
        set_error(error, "Cannot sync published destination directory", destination);
        goto finish;
    }
    retained = false;
    struct stat published_before_hash;
    if (fstat(descriptor, &published_before_hash) != 0) {
        set_error(error, "Cannot snapshot published destination before final verification", destination);
        goto finish;
    }
    hash_result = sha256_descriptor(descriptor, temporary, &published_size, job,
                                    published_checksum, error);
    struct stat published_identity;
    if (hash_result != 0 ||
        published_size != expected_size ||
        strcmp(published_checksum, expected_checksum) != 0 ||
        fstat(descriptor, &published_identity) != 0 ||
        !same_verified_file_unchanged(&published_before_hash, &published_identity) ||
        !same_verified_file(verified, &published_identity)) {
        if (hash_result == 0)
            safe_strcpy(error, "Published destination changed during final verification",
                        STORAGE_MIGRATION_ERROR_MAX, 0);
        result = hash_result == -3 ? -3 : -1;
        goto finish;
    }
    publication->fd = descriptor;
    publication->parent = parent;
    publication->identity = published_identity;
    publication->parent_identity = parent_identity;
    safe_strcpy(publication->parent_path, parent_name, sizeof(publication->parent_path), 0);
    safe_strcpy(publication->leaf, destination_leaf, sizeof(publication->leaf), 0);
    result = 0;
    goto finish;
restore:
    if (move_migration_noreplace(private_fd, "verified", parent, temporary_leaf) == 0) retained = false;
finish:
    if (result != 0 && !error[0]) set_error(error, "Cannot bind verified temporary", temporary);
    if (private_created) {
        /* Best effort, empty-directory-only removal. A parent entry can still
         * change after this check; no recursive deletion is performed. */
        if (retained || !identity_known ||
            fstatat(parent, private_name, &current, AT_SYMLINK_NOFOLLOW) != 0 ||
            !same_inode(&directory_identity, &current) ||
            unlinkat(parent, private_name, AT_REMOVEDIR) != 0)
            log_warn("Migration private artifact retained for inspection: %s/%s", parent_name, private_name);
    }
    if (private_fd >= 0) close(private_fd);
    if (result != 0 && parent >= 0) close(parent);
    return result;
}

static int migration_staging_path(const char *destination, const char *job_uuid,
                                  const char *attempt_uuid, char *path, size_t path_size) {
    const char *slash = strrchr(destination, '/');
    if (!slash || !lightnvr_uuid_is_valid(job_uuid) ||
        (attempt_uuid && !lightnvr_uuid_is_valid(attempt_uuid))) return -1;
    int length = snprintf(path, path_size, "%.*s/.migration-%s%s%s.part",
        (int)(slash - destination), destination, job_uuid,
        attempt_uuid ? "." : "", attempt_uuid ? attempt_uuid : "");
    return length > 0 && (size_t)length < path_size ? 0 : -1;
}

static int copy_and_verify(
    storage_migration_job_t *job, const char *source_path,
    const char *destination_path, migration_publication_t *publication,
    char checksum[STORAGE_MIGRATION_CHECKSUM_MAX],
    char error[STORAGE_MIGRATION_ERROR_MAX]) {
    int staging_result = remove_owned_staging(job, error);
    if (staging_result != 0) return staging_result;
    job->staging_path[0] = '\0';
    int existing = verified_existing_destination(
        job, source_path, destination_path, &job->bytes_total, checksum, error);
    if (existing != 0) {
        if (existing < 0) return existing;
        return bind_existing_destination(job, destination_path, job->bytes_total,
                                         checksum, publication, error);
    }

    char temporary_path[MAX_PATH_LENGTH];
    if (migration_staging_path(destination_path, job->uuid, NULL,
                               temporary_path, sizeof(temporary_path)) != 0) {
        safe_strcpy(error, "Destination path is too long for migration",
                    STORAGE_MIGRATION_ERROR_MAX, 0);
        return -2;
    }
    if (ensure_path(temporary_path) != 0) {
        set_error(error, "Cannot create destination directory for",
                  destination_path);
        return -1;
    }
    int source = open(source_path,
                      O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (source < 0) {
        set_error(error, "Cannot open source", source_path);
        return -1;
    }
    struct stat source_status;
    if (fstat(source, &source_status) != 0) {
        set_error(error, "Cannot stat source", source_path);
        close(source);
        return -1;
    }
    if (!S_ISREG(source_status.st_mode) || source_status.st_size < 0) {
        errno = EINVAL;
        set_error(error, "Source is not a complete regular file", source_path);
        close(source);
        return -2;
    }
    int source_identity = validate_bound_source(job, &source_status, source_path, error);
    if (source_identity != 0) {
        close(source);
        return source_identity;
    }
    int destination = -1;
    for (unsigned int attempt = 0; attempt < 8; ++attempt) {
        destination = open(temporary_path,
                           O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW,
                           source_status.st_mode & 0777);
        if (destination >= 0 || errno != EEXIST) break;
        log_warn("Unowned migration temporary retained for inspection: %s", temporary_path);
        char attempt_uuid[LIGHTNVR_UUID_STRING_SIZE];
        if (lightnvr_uuid_generate_v4(attempt_uuid) != 0) break;
        if (migration_staging_path(destination_path, job->uuid, attempt_uuid,
                                   temporary_path, sizeof(temporary_path)) != 0) {
            errno = ENAMETOOLONG;
            break;
        }
    }
    if (destination < 0) {
        set_error(error, "Cannot create temporary destination",
                  temporary_path);
        close(source);
        return -1;
    }
    struct stat staging_identity;
    int staging_stat = -1;
    for (unsigned int stat_attempt = 0; stat_attempt < 3; ++stat_attempt) {
        staging_stat = fstat(destination, &staging_identity);
        if (staging_stat == 0) {
            break;
        }
    }
    if (staging_stat != 0 ||
        db_storage_migration_bind_staging(job->uuid, temporary_path,
            (uint64_t)staging_identity.st_dev,
            (uint64_t)staging_identity.st_ino) != DB_STORAGE_MIGRATION_OK) {
        if (staging_stat == 0) {
            storage_migration_job_t unbound = *job;
            safe_strcpy(unbound.staging_path, temporary_path,
                        sizeof(unbound.staging_path), 0);
            unbound.staging_dev = (uint64_t)staging_identity.st_dev;
            unbound.staging_ino = (uint64_t)staging_identity.st_ino;
            remove_owned_staging(&unbound, error);
        }
        safe_strcpy(error, "Cannot persist staging file ownership",
                    STORAGE_MIGRATION_ERROR_MAX, 0);
        close(destination);
        close(source);
        return -1;
    }
    safe_strcpy(job->staging_path, temporary_path, sizeof(job->staging_path), 0);
    job->staging_dev = (uint64_t)staging_identity.st_dev;
    job->staging_ino = (uint64_t)staging_identity.st_ino;
    unsigned char *buffer = malloc(MIGRATION_COPY_BUFFER);
    if (!buffer) {
        safe_strcpy(error, "Out of memory while copying recording",
                    STORAGE_MIGRATION_ERROR_MAX, 0);
        close(destination);
        close(source);
        return -1;
    }
    mbedtls_sha256_context context;
    mbedtls_sha256_init(&context);
    if (mbedtls_sha256_starts(&context, 0) != 0) {
        safe_strcpy(error, "Could not initialize SHA-256",
                    STORAGE_MIGRATION_ERROR_MAX, 0);
        mbedtls_sha256_free(&context);
        free(buffer);
        close(destination);
        close(source);
        return -1;
    }
    uint64_t copied = 0;
    uint64_t reported = 0;
    int result = 0;
    struct timespec copy_started;
    clock_gettime(CLOCK_MONOTONIC, &copy_started);
    for (;;) {
        if (atomic_load(&stop_requested)) {
            safe_strcpy(error, "Migration worker is shutting down",
                        STORAGE_MIGRATION_ERROR_MAX, 0);
            result = -1;
            break;
        }
        if (migration_cancel_requested(job)) {
            safe_strcpy(error, "Cancelled by operator",
                        STORAGE_MIGRATION_ERROR_MAX, 0);
            result = -3;
            break;
        }
        ssize_t count = read(source, buffer, MIGRATION_COPY_BUFFER);
        if (count == 0) break;
        if (count < 0) {
            if (errno == EINTR) continue;
            set_error(error, "Cannot read source", source_path);
            result = -1;
            break;
        }
        if (write_all(destination, buffer, (size_t)count) != 0) {
            set_error(error, "Cannot write temporary destination",
                      temporary_path);
            result = -1;
            break;
        }
        if (mbedtls_sha256_update(&context, buffer, (size_t)count) != 0) {
            safe_strcpy(error, "SHA-256 update failed",
                        STORAGE_MIGRATION_ERROR_MAX, 0);
            result = -1;
            break;
        }
        copied += (uint64_t)count;
        int throttled = throttle_copy(job, &copy_started, copied);
        if (throttled != 0) {
            safe_strcpy(error, throttled > 0 ? "Cancelled by operator" :
                        "Migration worker is shutting down",
                        STORAGE_MIGRATION_ERROR_MAX, 0);
            result = throttled > 0 ? -3 : -1;
            break;
        }
        if (copied - reported >= MIGRATION_PROGRESS_INTERVAL) {
            if (db_storage_migration_update_progress(
                    job->uuid, "copying", copied,
                    (uint64_t)source_status.st_size) !=
                DB_STORAGE_MIGRATION_OK) {
                safe_strcpy(error, "Could not persist migration progress",
                            STORAGE_MIGRATION_ERROR_MAX, 0);
                result = -1;
                break;
            }
            reported = copied;
        }
    }
    if (result == 0 && fsync(destination) != 0) {
        set_error(error, "Cannot sync temporary destination", temporary_path);
        result = -1;
    }
    if (result == 0) {
        struct stat source_status_final;
        if (fstat(source, &source_status_final) != 0) {
            set_error(error, "Cannot stat source after copy", source_path);
            result = -1;
        } else if (source_status_final.st_dev != source_status.st_dev ||
                   source_status_final.st_ino != source_status.st_ino ||
                   source_status_final.st_size != source_status.st_size ||
                   source_status_final.st_mtim.tv_sec != source_status.st_mtim.tv_sec ||
                   source_status_final.st_mtim.tv_nsec != source_status.st_mtim.tv_nsec ||
                   source_status_final.st_ctim.tv_sec != source_status.st_ctim.tv_sec ||
                   source_status_final.st_ctim.tv_nsec != source_status.st_ctim.tv_nsec ||
                   copied != (uint64_t)source_status.st_size ||
                   copied != (uint64_t)source_status_final.st_size) {
            safe_strcpy(error, "Source changed during copy",
                        STORAGE_MIGRATION_ERROR_MAX, 0);
            result = -1;
        }
    }
    free(buffer);
    close(source);
    char source_checksum[STORAGE_MIGRATION_CHECKSUM_MAX];
    if (result == 0 && finish_digest(&context, source_checksum) != 0) {
        safe_strcpy(error, "Could not finish source SHA-256",
                    STORAGE_MIGRATION_ERROR_MAX, 0);
        result = -1;
    } else if (result != 0) {
        mbedtls_sha256_free(&context);
    }
    if (result != 0) {
        close(destination);
        remove_owned_staging(job, error);
        return result;
    }

    job->bytes_total = copied;
    if (db_storage_migration_update_progress(
            job->uuid, "verifying", copied, copied) !=
        DB_STORAGE_MIGRATION_OK) {
        safe_strcpy(error, "Could not persist verification state",
                    STORAGE_MIGRATION_ERROR_MAX, 0);
        close(destination);
        return -1;
    }
    uint64_t destination_size = 0;
    char destination_checksum[STORAGE_MIGRATION_CHECKSUM_MAX];
    struct stat verified, after_verification;
    if (fstat(destination, &verified) != 0) {
        set_error(error, "Cannot stat destination before verification", temporary_path);
        close(destination);
        return -1;
    }
    int verify_result = sha256_descriptor(destination, temporary_path, &destination_size, job,
                                          destination_checksum, error);
    if (verify_result != 0) {
        close(destination);
        return verify_result == -3 ? -3 : -1;
    }
    if (fstat(destination, &after_verification) != 0) {
        set_error(error, "Cannot stat destination after verification", temporary_path);
        close(destination);
        return -1;
    }
    if (!same_verified_file_unchanged(&verified, &after_verification)) {
        safe_strcpy(error, "Destination changed during verification",
                    STORAGE_MIGRATION_ERROR_MAX, 0);
        close(destination);
        return -1;
    }
    if (destination_size != copied ||
        strcmp(source_checksum, destination_checksum) != 0) {
        safe_strcpy(error, "Destination checksum verification failed",
                    STORAGE_MIGRATION_ERROR_MAX, 0);
        close(destination);
        return -1;
    }
    if (migration_cancel_requested(job)) {
        safe_strcpy(error, "Cancelled by operator",
                    STORAGE_MIGRATION_ERROR_MAX, 0);
        close(destination);
        return -3;
    }
    result = publish_verified_temporary(destination, &verified, temporary_path,
                                        destination_path, job, copied,
                                        source_checksum, publication, error);
    if (result != 0) {
        close(destination);
        remove_owned_staging(job, error);
        return result;
    }
    if (db_storage_migration_clear_staging(job->uuid, job->staging_path,
            job->staging_dev, job->staging_ino) != DB_STORAGE_MIGRATION_OK) {
        safe_strcpy(error, "Could not clear published staging ownership",
                    STORAGE_MIGRATION_ERROR_MAX, 0);
        release_publication(publication);
        return -1;
    }
    job->staging_path[0] = '\0';
    safe_strcpy(checksum, source_checksum,
                STORAGE_MIGRATION_CHECKSUM_MAX, 0);
    return 0;
}

static int destination_retained(const storage_migration_job_t *job) {
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    if (!db || !mutex) return -1;
    pthread_mutex_lock(mutex);
    sqlite3_stmt *stmt = NULL;
    int retained = -1; // Database uncertainty cannot authorize removal.
    if (sqlite3_prepare_v2(db, "SELECT 1 FROM recordings WHERE storage_target_uuid=?1 AND object_key=?2 "
        "UNION ALL SELECT 1 FROM storage_recording_copies WHERE target_uuid=?1 AND object_key=?2 LIMIT 1;",
        -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, job->destination_target_uuid, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, job->destination_object_key, -1, SQLITE_TRANSIENT);
        int rc = sqlite3_step(stmt);
        retained = rc == SQLITE_ROW ? 1 : (rc == SQLITE_DONE ? 0 : -1);
    }
    if (stmt) sqlite3_finalize(stmt);
    pthread_mutex_unlock(mutex);
    return retained;
}

/* A crash after staging the source can leave its verified inode outside the
 * original pathname. Distinguish that case from a source removed elsewhere. */
static int staged_source_exists(int parent, const char *job_uuid) {
    char prefix[LIGHTNVR_UUID_STRING_SIZE + 24];
    int length = snprintf(prefix, sizeof(prefix), ".migration-delete-%s-", job_uuid);
    if (length < 0 || (size_t)length >= sizeof(prefix)) return -1;
    int scan_fd = dup(parent);
    if (scan_fd < 0) return -1;
    DIR *directory = fdopendir(scan_fd);
    if (!directory) { close(scan_fd); return -1; }
    int result = 0;
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(directory);
        if (!entry) { if (errno) result = -1; break; }
        if (strncmp(entry->d_name, prefix, (size_t)length) != 0) continue;
        int private_fd = openat(parent, entry->d_name,
                                O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (private_fd < 0) { result = -1; break; }
        struct stat artifact;
        int found = fstatat(private_fd, "verified", &artifact, AT_SYMLINK_NOFOLLOW);
        int saved_errno = errno;
        close(private_fd);
        if (found == 0) { result = 1; break; }
        if (saved_errno != ENOENT) { result = -1; break; }
    }
    closedir(directory);
    return result;
}

typedef struct {
    uint64_t magic, dev, ino;
    int64_t previous_sec, previous_nsec, restored_sec, restored_nsec;
} restored_source_marker_t;

#define RESTORED_SOURCE_MARKER_MAGIC UINT64_C(0x4c4e56525253544f)

/* A failed database refresh must leave the observed post-rename identity on
 * disk. The private directory is job scoped and survives a process restart. */
static int persist_restored_source_marker(int private_fd, int parent,
    const storage_migration_job_t *job, const struct stat *restored) {
    restored_source_marker_t marker = {
        .magic = RESTORED_SOURCE_MARKER_MAGIC,
        .dev = (uint64_t)restored->st_dev,
        .ino = (uint64_t)restored->st_ino,
        .previous_sec = job->source_ctime_sec,
        .previous_nsec = job->source_ctime_nsec,
        .restored_sec = restored->st_ctim.tv_sec,
        .restored_nsec = restored->st_ctim.tv_nsec,
    };
    int fd = openat(private_fd, "restored-identity", O_WRONLY | O_CREAT | O_EXCL |
                    O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) return -1;
    int result = write_all(fd, (const unsigned char *)&marker, sizeof(marker));
    if (result == 0) result = fsync(fd);
    if (close(fd) != 0) result = -1;
    if (result == 0) result = fsync(private_fd);
    if (result == 0) result = fsync(parent);
    return result;
}

static int recover_restored_source_identity(int parent,
    const storage_migration_job_t *job, const struct stat *source,
    int64_t *recovered_sec, int64_t *recovered_nsec) {
    char prefix[LIGHTNVR_UUID_STRING_SIZE + 24];
    int length = snprintf(prefix, sizeof(prefix), ".migration-delete-%s-", job->uuid);
    if (length < 0 || (size_t)length >= sizeof(prefix)) return -1;
    int scan_fd = dup(parent);
    if (scan_fd < 0) return -1;
    DIR *directory = fdopendir(scan_fd);
    if (!directory) { close(scan_fd); return -1; }
    int result = 0;
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(directory);
        if (!entry) { if (errno) result = -1; break; }
        if (strncmp(entry->d_name, prefix, (size_t)length) != 0) continue;
        int private_fd = openat(parent, entry->d_name,
                                O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (private_fd < 0) { result = -1; break; }
        struct stat dir_status, marker_status;
        if (fstat(private_fd, &dir_status) != 0 ||
            dir_status.st_uid != geteuid() || (dir_status.st_mode & 0777) != 0700) {
            close(private_fd);
            result = -1;
            break;
        }
        int fd = openat(private_fd, "restored-identity",
                        O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
        if (fd < 0 && errno == ENOENT) { close(private_fd); continue; }
        restored_source_marker_t marker;
        bool marker_readable = fd >= 0 &&
            fstat(fd, &marker_status) == 0 && S_ISREG(marker_status.st_mode) &&
            marker_status.st_uid == geteuid() && marker_status.st_size == (off_t)sizeof(marker) &&
            read(fd, &marker, sizeof(marker)) == (ssize_t)sizeof(marker);
        if (fd >= 0) close(fd);
        if (!marker_readable || marker.magic != RESTORED_SOURCE_MARKER_MAGIC) {
            close(private_fd);
            result = -1;
            break;
        }
        bool marker_matches =
            marker.dev == (uint64_t)source->st_dev && marker.ino == (uint64_t)source->st_ino &&
            marker.previous_sec == job->source_ctime_sec &&
            marker.previous_nsec == job->source_ctime_nsec &&
            marker.restored_sec == source->st_ctim.tv_sec &&
            marker.restored_nsec == source->st_ctim.tv_nsec;
        if (!marker_matches) { close(private_fd); continue; }
        if (db_storage_migration_refresh_source_ctime(job,
                marker.restored_sec, marker.restored_nsec) != DB_STORAGE_MIGRATION_OK) {
            close(private_fd);
            result = -1;
            break;
        }
        *recovered_sec = marker.restored_sec;
        *recovered_nsec = marker.restored_nsec;
        if (unlinkat(private_fd, "restored-identity", 0) != 0 ||
            fsync(private_fd) != 0 ||
            unlinkat(parent, entry->d_name, AT_REMOVEDIR) != 0 || fsync(parent) != 0)
            log_warn("Restored source identity marker retained for cleanup: %s", entry->d_name);
        close(private_fd);
        result = 1;
        break;
    }
    closedir(directory);
    return result;
}

/* Keep the verified inode open while moving its directory entry out of the
 * recording namespace. Only the entry inside our private directory can be
 * removed; a replacement at the original path is never unlinked. */
int storage_migration_remove_verified_source(const storage_migration_job_t *job,
    int (*verify_destination)(const storage_migration_job_t *job, void *ctx),
    void *verify_destination_ctx,
                                             const char *source_path,
                                             char error[STORAGE_MIGRATION_ERROR_MAX],
                                             storage_migration_source_cleanup_t *cleanup) {
    if (cleanup) memset(cleanup, 0, sizeof(*cleanup));
    char parent_path[MAX_PATH_LENGTH], private_name[MAX_PATH_LENGTH];
    safe_strcpy(parent_path, source_path, sizeof(parent_path), 0);
    char *parent_name = dirname(parent_path);
    const char *leaf = strrchr(source_path, '/');
    leaf = leaf ? leaf + 1 : source_path;
    int parent = open(parent_name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (parent < 0) { set_error(error, "Cannot open source parent", parent_name); return -1; }
    int source = -1, private_fd = -1, result = -1;
    bool private_created = false, private_identity_known = false, retained = false;
    struct stat before, after, named, parent_identity, parent_named, private_identity;
    uint64_t bytes = 0;
    char hash[STORAGE_MIGRATION_CHECKSUM_MAX];

    if (fstat(parent, &parent_identity) != 0 ||
        lstat(parent_name, &parent_named) != 0 ||
        !same_inode(&parent_identity, &parent_named)) {
        set_error(error, "Source parent identity changed", parent_name);
        goto done;
    }
    source = openat(parent, leaf, O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
    if (source < 0) {
        if (errno == ENOENT) {
            int staged = staged_source_exists(parent, job->uuid);
            if (staged == 0) {
                if (fsync(parent) != 0) {
                    set_error(error, "Cannot sync source parent directory", parent_name);
                    goto done;
                }
                result = 0;
                goto done;
            }
            safe_strcpy(error, staged > 0 ?
                "Source retained in private cleanup directory; manual verification required" :
                "Cannot inspect private source cleanup directories",
                STORAGE_MIGRATION_ERROR_MAX, 0);
            goto done;
        }
        set_error(error, "Cannot open source", source_path);
        goto done;
    }
    if (!job->source_identity_known) {
        safe_strcpy(error, "Source identity was not recorded; manual cleanup required",
                    STORAGE_MIGRATION_ERROR_MAX, 0);
        goto done;
    }
    if (fstat(source, &before) != 0 || !S_ISREG(before.st_mode) ||
        (uint64_t)before.st_dev != job->source_dev ||
        (uint64_t)before.st_ino != job->source_ino) {
        safe_strcpy(error, "Source identity/content changed before cleanup",
                    STORAGE_MIGRATION_ERROR_MAX, 0);
        goto done;
    }
    storage_migration_job_t recovered_job;
    if (before.st_ctim.tv_sec != job->source_ctime_sec ||
        before.st_ctim.tv_nsec != job->source_ctime_nsec) {
        int64_t recovered_sec = 0, recovered_nsec = 0;
        if (recover_restored_source_identity(parent, job, &before,
                &recovered_sec, &recovered_nsec) != 1) {
            safe_strcpy(error, "Source identity/content changed before cleanup",
                        STORAGE_MIGRATION_ERROR_MAX, 0);
            goto done;
        }
        recovered_job = *job;
        recovered_job.source_ctime_sec = recovered_sec;
        recovered_job.source_ctime_nsec = recovered_nsec;
        job = &recovered_job;
    }
    if (
        fstatat(parent, leaf, &named, AT_SYMLINK_NOFOLLOW) != 0 ||
        !same_verified_file_unchanged(&before, &named)) {
        safe_strcpy(error, "Source identity/content changed before cleanup",
                    STORAGE_MIGRATION_ERROR_MAX, 0);
        goto done;
    }

    char uuid[LIGHTNVR_UUID_STRING_SIZE];
    if (lightnvr_uuid_generate_v4(uuid) != 0) goto done;
    int length = snprintf(private_name, sizeof(private_name), ".migration-delete-%s-%s",
                          job->uuid, uuid);
    if (length < 0 || (size_t)length >= sizeof(private_name) ||
        mkdirat(parent, private_name, 0700) != 0) {
        set_error(error, "Cannot create source cleanup directory", source_path);
        goto done;
    }
    private_created = true;
    if (fstatat(parent, private_name, &private_identity, AT_SYMLINK_NOFOLLOW) != 0)
        goto done;
    private_identity_known = true;
    if (!S_ISDIR(private_identity.st_mode) ||
        private_identity.st_uid != geteuid() ||
        (private_identity.st_mode & 0777) != 0700) goto done;
    private_fd = openat(parent, private_name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (private_fd < 0 || fstat(private_fd, &named) != 0 ||
        !same_inode(&private_identity, &named)) goto done;

    if (move_migration_noreplace(parent, leaf, private_fd, "verified") != 0) {
        set_error(error, "Cannot stage verified source", source_path);
        goto done;
    }
    retained = true;
    if (fstatat(private_fd, "verified", &named, AT_SYMLINK_NOFOLLOW) != 0 ||
        fstat(source, &after) != 0 ||
        !same_verified_file(&before, &named) ||
        !same_verified_file_unchanged(&named, &after)) {
        safe_strcpy(error, "Moved source identity changed; retained",
                    STORAGE_MIGRATION_ERROR_MAX, 0);
        goto restore;
    }
    if (sha256_descriptor(source, source_path, &bytes, job, hash, error) != 0 ||
        bytes != job->bytes_total || strcmp(hash, job->checksum) != 0 ||
        fstat(source, &after) != 0 ||
        !same_verified_file_unchanged(&named, &after)) {
        safe_strcpy(error, "Moved source content changed; retained",
                    STORAGE_MIGRATION_ERROR_MAX, 0);
        goto restore;
    }
    if (verify_destination && verify_destination(job, verify_destination_ctx) != 0) {
        safe_strcpy(error, "Destination changed before source removal; retained",
                    STORAGE_MIGRATION_ERROR_MAX, 0);
        goto restore;
    }
    if (fstat(source, &after) != 0 ||
        !same_verified_file_unchanged(&named, &after)) {
        safe_strcpy(error, "Moved source changed after destination verification; retained",
                    STORAGE_MIGRATION_ERROR_MAX, 0);
        goto restore;
    }
    if (unlinkat(private_fd, "verified", 0) != 0) {
        set_error(error, "Cannot remove verified source", source_path);
        goto restore;
    }
    if (cleanup) cleanup->file_removed = true;
    retained = false;
    result = fsync(private_fd) == 0 && fsync(parent) == 0 ? 0 : -1;
    goto done;

restore:
    if (move_migration_noreplace(private_fd, "verified", parent, leaf) == 0) {
        struct stat restored_after;
        retained = false;
        if (fstat(source, &after) == 0 &&
            fstatat(parent, leaf, &restored_after, AT_SYMLINK_NOFOLLOW) == 0 &&
            same_verified_file(&before, &after) &&
            same_verified_file_unchanged(&after, &restored_after)) {
            /* Rename may change ctime. Preserve the observed restored identity
             * for retry, then persist only after the restored directory entry
             * is durable and still names our inode. */
            if (cleanup) {
                cleanup->source_restored = true;
                cleanup->restored_ctime_sec = restored_after.st_ctim.tv_sec;
                cleanup->restored_ctime_nsec = restored_after.st_ctim.tv_nsec;
            }
            if (fsync(parent) != 0) {
                if (db_storage_migration_refresh_source_ctime(job,
                    restored_after.st_ctim.tv_sec,
                    restored_after.st_ctim.tv_nsec) != DB_STORAGE_MIGRATION_OK) {
                    if (!cleanup) {
                        if (persist_restored_source_marker(private_fd, parent, job,
                                &restored_after) != 0)
                            log_warn("Could not persist restored source identity marker: %s", source_path);
                        retained = true;
                        safe_strcpy(error,
                                    "Restored source identity persistence failed; retry cleanup",
                                    STORAGE_MIGRATION_ERROR_MAX, 0);
                        result = -1;
                        goto done;
                    }
                    log_warn("Restored source identity could not be persisted: %s", source_path);
                }
                safe_strcpy(error, "Restored source directory sync failed; retry cleanup",
                            STORAGE_MIGRATION_ERROR_MAX, 0);
                result = -1;
                goto done;
            }
            if (db_storage_migration_refresh_source_ctime(job,
                restored_after.st_ctim.tv_sec,
                restored_after.st_ctim.tv_nsec) != DB_STORAGE_MIGRATION_OK) {
                if (!cleanup) {
                    if (persist_restored_source_marker(private_fd, parent, job,
                            &restored_after) != 0)
                        log_warn("Could not persist restored source identity marker: %s", source_path);
                    retained = true;
                    safe_strcpy(error,
                                "Restored source identity persistence failed; retry cleanup",
                                STORAGE_MIGRATION_ERROR_MAX, 0);
                    result = -1;
                    goto done;
                }
                log_warn("Restored source identity could not be persisted: %s", source_path);
            }
        } else {
            log_warn("Restored source identity verification failed: %s", source_path);
        }
    }
done:
    if (private_created && !retained) {
        struct stat current;
        if (!private_identity_known ||
            fstatat(parent, private_name, &current, AT_SYMLINK_NOFOLLOW) != 0 ||
            !same_inode(&private_identity, &current) ||
            unlinkat(parent, private_name, AT_REMOVEDIR) != 0)
            log_warn("Source cleanup directory retained: %s/%s", parent_name, private_name);
    }
    if (retained)
        log_warn("Source cleanup artifact retained in private directory: %s/%s",
                 parent_name, private_name);
    if (private_fd >= 0) close(private_fd);
    if (source >= 0) close(source);
    close(parent);
    return result;
}

static int verify_destination_file_bound(const storage_migration_job_t *job,
                                         const storage_target_t *destination,
                                         migration_publication_t *publication,
                                         char error[STORAGE_MIGRATION_ERROR_MAX]) {
    char path[MAX_PATH_LENGTH];
    if (!db_storage_target_mount_guard_active(destination) ||
        db_storage_target_resolve_path(destination->uuid, job->destination_object_key, path) != 0) {
        safe_strcpy(error, "Committed destination path is unavailable",
                    STORAGE_MIGRATION_ERROR_MAX, 0);
        return -1;
    }
    if (!job->destination_identity_known) {
        safe_strcpy(error, "Committed destination identity was not recorded",
                    STORAGE_MIGRATION_ERROR_MAX, 0);
        return -2;
    }
    int result = bind_existing_destination(job, path, job->bytes_total, job->checksum,
                                           publication, error);
    if (result != 0) return result;
    const struct stat *identity = &publication->identity;
    if ((uint64_t)identity->st_dev != job->destination_dev ||
        (uint64_t)identity->st_ino != job->destination_ino ||
        identity->st_ctim.tv_sec != job->destination_ctime_sec ||
        identity->st_ctim.tv_nsec != job->destination_ctime_nsec) {
        safe_strcpy(error, "Committed destination identity changed before cleanup",
                    STORAGE_MIGRATION_ERROR_MAX, 0);
        release_publication(publication);
        return -2;
    }
    return 0;
}

static int finish_cleanup(storage_migration_job_t *job, const char *source_path,
                          migration_publication_t *committed_publication) {
    if (storage_source_has_lease(job->recording_id)) {
        db_storage_migration_defer_cleanup(job, "Source cleanup waits for active recording readers");
        return -1;
    }
    storage_target_t destination, source;
    char error[STORAGE_MIGRATION_ERROR_MAX] = {0};
    migration_publication_t rebound_publication = {.fd = -1, .parent = -1};
    migration_publication_t *destination_publication =
        committed_publication && committed_publication->fd >= 0
            ? committed_publication : &rebound_publication;
    storage_transfer_control_t destination_verify_control = {.cancelled = transfer_cancelled, .context = job,
                                                             .bandwidth_bps = job->bandwidth_limit_bps};
    bool destination_is_s3 = false;
    int verified = -1;
    if (destination_retained(job) == 1 &&
        storage_target_probe_and_publish(job->destination_target_uuid, false, &destination) == DB_STORAGE_TARGET_OK) {
        if (!strcmp(destination.target_type, "s3")) {
            destination_is_s3 = true;
            verified = storage_s3_verify(&destination, job->destination_object_key, job->bytes_total,
                                         job->checksum, &destination_verify_control, error);
        } else if (destination_publication == committed_publication ||
                   verify_destination_file_bound(job, &destination,
                                                 destination_publication, error) == 0) {
            verified = 0;
        }
    }
    if (verified != 0 || db_storage_target_get(job->source_target_uuid, &source) != DB_STORAGE_TARGET_OK) {
        release_publication(&rebound_publication);
        db_storage_migration_defer_cleanup(job, "Source retained: committed destination cannot be verified");
        return -1;
    }
    if (!publication_still_verified(destination_publication)) {
        release_publication(&rebound_publication);
        db_storage_migration_defer_cleanup(job, "Source retained: committed destination identity changed");
        return -1;
    }
    int removed;
    if (!strcmp(source.target_type, "s3")) {
        if (!job->source_etag[0]) {
            safe_strcpy(error, "Source retained: migration has no source ETag",
                        sizeof(error), 0);
            removed = -1;
        } else if (storage_s3_probe(&source, false) == 0) {
            if (!destination_is_s3 && !publication_still_verified(destination_publication)) {
                release_publication(&rebound_publication);
                db_storage_migration_defer_cleanup(job,
                    "Source retained: committed destination identity changed during source probe");
                return -1;
            } else if (destination_is_s3 &&
                       storage_s3_verify(&destination, job->destination_object_key, job->bytes_total,
                                         job->checksum, &destination_verify_control, error) != 0) {
                release_publication(&rebound_publication);
                db_storage_migration_defer_cleanup(
                    job, "Source retained: committed S3 destination cannot be reverified after source probe");
                return -1;
            }
            removed = storage_s3_delete_if_match(&source, job->source_object_key,
                                                  job->source_etag, error);
        } else {
            removed = -1;
        }
    } else {
        char resolved_source_path[MAX_PATH_LENGTH];
        if (!db_storage_target_mount_guard_active(&source) ||
            db_storage_target_resolve_path(source.uuid, job->source_object_key, resolved_source_path) != 0 ||
            strcmp(resolved_source_path, source_path) != 0) {
            release_publication(&rebound_publication);
            db_storage_migration_defer_cleanup(job, "Source retained: source mount or path changed");
            return -1;
        }
        removed = storage_migration_remove_verified_source(
            job,
            destination_is_s3 ? verify_cleanup_s3_destination : verify_cleanup_publication,
            destination_is_s3 ? (void *)&destination : (void *)destination_publication,
            source_path, error, NULL);
    }
    release_publication(&rebound_publication);
    if (removed != 0) {
        db_storage_migration_defer_cleanup(job, error[0] ? error :
            "Verified destination committed; source cleanup failed");
        return -1;
    }
    return db_storage_migration_complete_cleanup(job->uuid) == DB_STORAGE_MIGRATION_OK ? 0 : -1;
}

/* One worker owns transfers and cleanup. Keep failed/cancelled destinations in
 * the journal until every unpublished artifact has been removed. */
static void cleanup_abandoned(void) {
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    if (!db || !mutex) return;
    char uuid[37] = {0}, upload[1024] = {0};
    pthread_mutex_lock(mutex);
    /* No unpublished artifact exists for these cancelled interrupted jobs.
     * The transfer lock guarantees their former worker has exited. */
    sqlite3_exec(db, "UPDATE storage_migration_jobs SET state='cancelled',"
        "next_attempt_at=0,updated_at=strftime('%s','now'),revision=revision+1 "
        "WHERE cancel_requested=1 AND artifacts_cleaned=1 "
        "AND state IN('copying','verifying','committing');",
        NULL, NULL, NULL);
    sqlite3_stmt *stmt = NULL;
    const char *sql = "SELECT uuid,upload_id FROM storage_migration_jobs WHERE "
        "next_attempt_at<=strftime('%s','now') AND ((artifacts_cleaned=0 AND "
        "(state IN('failed','cancelled') OR (cancel_requested=1 AND state IN('copying','verifying','committing')))) "
        "OR (state='completed' AND upload_id<>'')) ORDER BY updated_at LIMIT 1;";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) == SQLITE_OK && sqlite3_step(stmt) == SQLITE_ROW) {
        safe_strcpy(uuid, (const char *)sqlite3_column_text(stmt, 0), sizeof(uuid), 0);
        safe_strcpy(upload, (const char *)sqlite3_column_text(stmt, 1), sizeof(upload), 0);
    }
    if (stmt) sqlite3_finalize(stmt);
    pthread_mutex_unlock(mutex);
    if (!*uuid) return;
    storage_migration_job_t job;
    storage_target_t target;
    int result = -1;
    bool staging_cleanup_failed = false;
    char error[256] = {0}, path[MAX_PATH_LENGTH];
    if (db_storage_migration_get(uuid, &job) == DB_STORAGE_MIGRATION_OK &&
        db_storage_target_get(job.destination_target_uuid, &target) == DB_STORAGE_TARGET_OK) {
        staging_cleanup_failed = remove_owned_staging(&job, error) != 0;
        int retained = destination_retained(&job);
        if (!strcmp(target.target_type, "s3")) {
            result = storage_s3_probe(&target, false);
            if (!result) result = storage_s3_abort_upload(&target, job.destination_object_key, upload, error);
            if (!result && retained <= 0) {
                uint64_t remote_size = 0;
                int found = storage_s3_stat(&target, job.destination_object_key,
                                            &remote_size, error);
                if (retained < 0 || found != STORAGE_S3_MISSING) {
                    safe_strcpy(error, "Final destination retained: migration ownership is not recorded",
                                sizeof(error), 0);
                    log_warn("Unowned migration destination retained for inspection: %s",
                             job.destination_object_key);
                    result = -1;
                }
            }
        } else if (db_storage_target_mount_guard_active(&target) &&
                   !db_storage_target_resolve_path(target.uuid, job.destination_object_key, path)) {
            struct stat status;
            if (retained < 0) {
                safe_strcpy(error, "Cannot establish destination ownership; retained",
                            sizeof(error), 0);
                result = -1;
            } else if (retained > 0) {
                result = 0;
            } else if (lstat(path, &status) != 0) {
                result = errno == ENOENT ? 0 : -1;
                if (result != 0)
                    safe_strcpy(error, "Cannot inspect unowned destination; retained",
                                sizeof(error), 0);
            } else {
                /* A failed/cancelled job does not prove it published this
                 * pathname. Preserve unknown objects, even matching bytes. */
                safe_strcpy(error, "Final destination retained: migration ownership is not recorded",
                            sizeof(error), 0);
                log_warn("Unowned migration destination retained for inspection: %s", path);
                result = -1;
            }
            /* Job-derived names do not persist inode ownership. Inspect all
             * attempt names, including retry artifacts, but never reclaim them. */
            char old_prefix[MAX_PATH_LENGTH];
            const char *destination_leaf = strrchr(path, '/');
            destination_leaf = destination_leaf ? destination_leaf + 1 : path;
            int old_length = snprintf(old_prefix, sizeof(old_prefix), "%s.migration-%s",
                                      destination_leaf, uuid);
            if (old_length <= 0 || (size_t)old_length >= sizeof(old_prefix)) {
                result = -1;
            } else {
                char short_prefix[LIGHTNVR_UUID_STRING_SIZE + 16];
                int short_length = snprintf(short_prefix, sizeof(short_prefix),
                                            ".migration-%s", uuid);
                char parent_path[MAX_PATH_LENGTH];
                safe_strcpy(parent_path, path, sizeof(parent_path), 0);
                char *parent_name = dirname(parent_path);
                DIR *directory = short_length > 0 && (size_t)short_length < sizeof(short_prefix)
                    ? opendir(parent_name) : NULL;
                if (!directory) {
                    if (short_length <= 0 || (size_t)short_length >= sizeof(short_prefix) ||
                        errno != ENOENT) result = -1;
                } else {
                    struct dirent *entry;
                    errno = 0;
                    while ((entry = readdir(directory))) {
                        bool old_attempt = !strncmp(entry->d_name, old_prefix, (size_t)old_length) &&
                            entry->d_name[old_length] == '.';
                        bool short_attempt = !strncmp(entry->d_name, short_prefix,
                                                       (size_t)short_length) &&
                            entry->d_name[short_length] == '.';
                        if (old_attempt || short_attempt) {
                            safe_strcpy(error, "Temporary destination retained: migration ownership is not recorded",
                                        sizeof(error), 0);
                            log_warn("Unowned migration attempt retained for inspection: %s/%s",
                                     parent_name, entry->d_name);
                            result = -1;
                        }
                        errno = 0;
                    }
                    if (errno != 0) result = -1;
                    closedir(directory);
                }
            }
        }
    }
    if (staging_cleanup_failed) result = -1;
    pthread_mutex_lock(mutex);
    stmt = NULL;
    sql = result == 0 ?
        "UPDATE storage_migration_jobs SET artifacts_cleaned=1,upload_id='',upload_parts='',"
        "state=CASE WHEN cancel_requested=1 THEN 'cancelled' ELSE state END WHERE uuid=?;" :
        "UPDATE storage_migration_jobs SET next_attempt_at=strftime('%s','now')+60,"
        "last_error=? WHERE uuid=?;";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        int parameter = 1;
        if (result != 0)
            sqlite3_bind_text(stmt, parameter++, error[0] ? error :
                              "Unpublished transfer artifacts await cleanup", -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, parameter, uuid, -1, SQLITE_TRANSIENT);
        sqlite3_step(stmt);
    }
    if (stmt) sqlite3_finalize(stmt);
    pthread_mutex_unlock(mutex);
}

typedef struct {
    storage_migration_job_t *job;
    const char *path;
    char *error;
    struct stat identity;
    bool bound;
} restore_staging_binding_t;

static int bind_restore_staging(int fd, void *context) {
    restore_staging_binding_t *binding = context;
    if (fstat(fd, &binding->identity) != 0 ||
        db_storage_migration_bind_staging(binding->job->uuid, binding->path,
            (uint64_t)binding->identity.st_dev,
            (uint64_t)binding->identity.st_ino) != DB_STORAGE_MIGRATION_OK) {
        safe_strcpy(binding->error, "Cannot persist restore staging ownership",
                    STORAGE_MIGRATION_ERROR_MAX, 0);
        return -1;
    }
    safe_strcpy(binding->job->staging_path, binding->path,
                sizeof(binding->job->staging_path), 0);
    binding->job->staging_dev = (uint64_t)binding->identity.st_dev;
    binding->job->staging_ino = (uint64_t)binding->identity.st_ino;
    binding->bound = true;
    return 0;
}

static int restore_to_filesystem(storage_migration_job_t *job, const storage_target_t *source,
                                 const storage_target_t *destination, const char *path,
                                 migration_publication_t *publication,
                                 char checksum[65], char error[256]) {
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    pthread_mutex_lock(mutex);
    sqlite3_stmt *stmt = NULL;
    checksum[0] = 0;
    if (sqlite3_prepare_v2(db, "SELECT archive_checksum FROM recordings WHERE id=?1 "
        "AND storage_target_uuid=?2 AND object_key=?3 AND deletion_pending=0;", -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(stmt, 1, (sqlite3_int64)job->recording_id);
        sqlite3_bind_text(stmt, 2, job->source_target_uuid, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 3, job->source_object_key, -1, SQLITE_TRANSIENT);
        if (sqlite3_step(stmt) == SQLITE_ROW)
            safe_strcpy(checksum, (const char *)sqlite3_column_text(stmt, 0), 65, 0);
    }
    if (stmt) sqlite3_finalize(stmt);
    pthread_mutex_unlock(mutex);
    if (strlen(checksum) != 64) { safe_strcpy(error, "Archive source identity changed or has no checksum", 256, 0); return -2; }
    struct stat info;
    if (lstat(path, &info) == 0) {
        int staging_result = remove_owned_staging(job, error);
        if (staging_result != 0) return staging_result;
        return bind_existing_destination(job, path, job->bytes_total, checksum, publication, error);
    }
    if (errno != ENOENT) return -1;
    if (destination->available_bytes <= destination->reserve_bytes ||
        job->bytes_total > destination->available_bytes - destination->reserve_bytes) {
        safe_strcpy(error, "Restore would exceed destination free-space reserve", 256, 0); return -1;
    }
    int staging_result = remove_owned_staging(job, error);
    if (staging_result != 0) return staging_result;
    char temporary[MAX_PATH_LENGTH];
    char attempt_uuid[LIGHTNVR_UUID_STRING_SIZE];
    if (lightnvr_uuid_generate_v4(attempt_uuid) != 0) return -1;
    if (migration_staging_path(path, job->uuid, attempt_uuid,
                               temporary, sizeof(temporary)) != 0 ||
        ensure_path(temporary) != 0) return -1;
    storage_transfer_control_t control = {.cancelled = transfer_cancelled, .context = job,
                                          .bandwidth_bps = job->bandwidth_limit_bps};
    int temp_fd = -1;
    restore_staging_binding_t binding = {
        .job = job, .path = temporary, .error = error,
    };
    int result = storage_s3_download_with_fd(source, job->source_object_key, temporary,
                                             job->bytes_total, checksum, &control,
                                             bind_restore_staging, &binding, &temp_fd, error);
    if (result != 0) {
        if (binding.bound) {
            char cleanup_error[STORAGE_MIGRATION_ERROR_MAX] = {0};
            if (remove_owned_staging(job, cleanup_error) != 0)
                safe_strcpy(error, cleanup_error, STORAGE_MIGRATION_ERROR_MAX, 0);
        }
        return result;
    }
    struct stat temp_fd_stat;
    if (fstat(temp_fd, &temp_fd_stat) != 0 ||
        !S_ISREG(temp_fd_stat.st_mode) ||
        !same_inode(&binding.identity, &temp_fd_stat)) {
        safe_strcpy(error, "Restore staging identity changed during download",
                    STORAGE_MIGRATION_ERROR_MAX, 0);
        close(temp_fd);
        return -1;
    }

    if (migration_cancel_requested(job)) {
        safe_strcpy(error, "Cancelled by operator", STORAGE_MIGRATION_ERROR_MAX, 0);
        result = -3;
    } else if (atomic_load(&stop_requested)) {
        safe_strcpy(error, "Migration worker is shutting down", STORAGE_MIGRATION_ERROR_MAX, 0);
        result = -1;
    }
    if (!result) {
        struct stat temp_fd_stat_after;
        uint64_t verified_bytes = 0;
        char verified_hash[65];
        int verify_result = sha256_descriptor(temp_fd, temporary, &verified_bytes,
                                              job, verified_hash, error);
        if (verify_result != 0) {
            result = (verify_result == -3) ? -3 : -1;
        } else if (verified_bytes != job->bytes_total ||
                   strcmp(verified_hash, checksum) != 0) {
            safe_strcpy(error, "Restore staging checksum or size changed",
                        STORAGE_MIGRATION_ERROR_MAX, 0);
            result = -2;
        } else if (fstat(temp_fd, &temp_fd_stat_after) != 0) {
            set_error(error, "Cannot stat restore staging after verification", temporary);
            result = -1;
        } else if (!same_verified_file_unchanged(&temp_fd_stat, &temp_fd_stat_after)) {
            safe_strcpy(error, "Restore staging identity changed after verification",
                        STORAGE_MIGRATION_ERROR_MAX, 0);
            result = -2;
        }
    }
    if (!result)
        result = publish_verified_temporary(temp_fd, &temp_fd_stat, temporary,
                                            path, job, job->bytes_total,
                                            checksum, publication, error);
    if (result != 0) {
        close(temp_fd);
        /* The recorded inode is reclaimed through the identity-checked path.
         * A replacement at the pathname is retained. */
        (void)remove_owned_staging(job, error);
    } else if (db_storage_migration_clear_staging(job->uuid, temporary,
                   job->staging_dev, job->staging_ino) != DB_STORAGE_MIGRATION_OK) {
        safe_strcpy(error, "Cannot clear published restore staging ownership", 256, 0);
        result = -1;
    }
    return result;
}

static int process_one_exclusive(void) {
    const char *read_only = getenv("LIGHTNVR_STORAGE_READ_ONLY");
    if (read_only && !strcmp(read_only, "1")) return 0;
    cleanup_abandoned();
    storage_migration_job_t job;
    int claimed = db_storage_migration_claim_interrupted(&job);
    if (claimed == 0) claimed = db_storage_migration_claim_due(&job);
    if (claimed <= 0) return claimed;

    storage_target_t destination_target;
    if (db_storage_target_get(job.destination_target_uuid, &destination_target) != DB_STORAGE_TARGET_OK) {
        db_storage_migration_record_failure(&job, "Destination target no longer exists", false);
        return 1;
    }
    storage_target_t source_target;
    if (db_storage_target_get(job.source_target_uuid, &source_target) != DB_STORAGE_TARGET_OK) {
        db_storage_migration_record_failure(&job, "Source target no longer exists", false);
        return 1;
    }
    bool object_source = !strcmp(source_target.target_type, "s3");
    bool object_destination = strcmp(destination_target.target_type, "s3") == 0;
    char source_path[MAX_PATH_LENGTH] = {0};
    char destination_path[MAX_PATH_LENGTH] = {0};
    if (!object_source && !db_storage_target_mount_guard_active(&source_target)) {
        if (!strcmp(job.state, "cleanup_pending"))
            db_storage_migration_defer_cleanup(&job, "Source mount is unavailable");
        else db_storage_migration_record_failure(&job, "Source mount is unavailable", true);
        return 1;
    }
    if ((!object_source && db_storage_target_resolve_path(job.source_target_uuid,
                                       job.source_object_key,
                                       source_path) != 0) ||
        (!object_destination && db_storage_target_resolve_path(job.destination_target_uuid,
                                       job.destination_object_key,
                                       destination_path) != 0)) {
        db_storage_migration_record_failure(
            &job, "Storage target identity no longer resolves", false);
        return 1;
    }
    if (strcmp(job.state, "cleanup_pending") == 0) {
        finish_cleanup(&job, source_path, NULL);
        return 1;
    }
    char source_etag_before[192] = {0};
    if (object_source && !strcmp(job.operation, "move")) {
        uint64_t source_size_before = 0;
        char source_error[STORAGE_MIGRATION_ERROR_MAX] = {0};
        if (storage_s3_stat_etag(&source_target, job.source_object_key,
                                 &source_size_before, source_etag_before, source_error) != STORAGE_S3_OK) {
            db_storage_migration_record_failure(
                &job,
                source_error[0] ? source_error : "Failed to stat archive source before migration",
                true);
            return 1;
        }
        if (job.source_etag[0] && strcmp(job.source_etag, source_etag_before)) {
            db_storage_migration_record_failure(&job, "Archive source identity changed before migration", false);
            return 1;
        }
    }
    if (!object_source && !strcmp(job.operation, "move")) {
        struct stat original_source_identity;
        if (lstat(source_path, &original_source_identity) != 0 ||
            !S_ISREG(original_source_identity.st_mode)) {
            db_storage_migration_record_failure(&job, "Source is not a regular file", true);
            return 1;
        }
        if (db_storage_migration_bind_source_identity(job.uuid,
                (uint64_t)original_source_identity.st_dev,
                (uint64_t)original_source_identity.st_ino,
                original_source_identity.st_ctim.tv_sec,
                original_source_identity.st_ctim.tv_nsec, &job) != DB_STORAGE_MIGRATION_OK) {
            db_storage_migration_record_failure(&job, "Source identity changed before migration", false);
            return 1;
        }
    }

    if (storage_target_probe_and_publish(job.destination_target_uuid, false,
                                         &destination_target) !=
            DB_STORAGE_TARGET_OK ||
        !destination_target.enabled ||
        !db_storage_target_mount_guard_active(&destination_target)) {
        db_storage_migration_record_failure(
            &job, "Destination target is unavailable", true);
        return 1;
    }

    char checksum[STORAGE_MIGRATION_CHECKSUM_MAX];
    char error[STORAGE_MIGRATION_ERROR_MAX] = {0};
    int copied;
    migration_publication_t publication = {.fd = -1, .parent = -1};
    if (object_source && object_destination) {
        int resolved = storage_source_resolve(job.recording_id, source_path, error);
        if (resolved != STORAGE_SOURCE_READY) {
            // The bounded retrieval worker also supplies verified restore/drain sources.
            if (resolved == STORAGE_SOURCE_PREPARING) db_storage_migration_defer_source(job.uuid);
            else db_storage_migration_record_failure(&job, error, true);
            return 1;
        }
    }
    bool retained_destination = destination_retained(&job);
    if (object_destination) {
        storage_transfer_control_t control = {
            .cancelled = transfer_cancelled, .context = &job,
            .bandwidth_bps = job.bandwidth_limit_bps, .job_uuid = job.uuid,
        };
        copied = sha256_file(source_path, &job.bytes_total, &job, !object_source, checksum, error);
        uint64_t remote_size = 0;
        if (copied == 0) {
            int found = storage_s3_stat(&destination_target, job.destination_object_key, &remote_size, error);
            if (found == STORAGE_S3_OK) {
                copied = remote_size == job.bytes_total ?
                    storage_s3_verify(&destination_target, job.destination_object_key,
                                      job.bytes_total, checksum, &control, error) : STORAGE_S3_CONFLICT;
                // Do not delete on conflict without explicit persisted ownership
                // and object-version preconditions. Treat uncertain ownership as
                // a hard conflict and leave the existing object untouched.
                if (copied == STORAGE_S3_CONFLICT) {
                    found = STORAGE_S3_OK;
                }
            } else if (found != STORAGE_S3_MISSING) copied = -1;
            if (!copied && found == STORAGE_S3_MISSING) {
                copied = storage_s3_upload_if_absent(&destination_target, job.destination_object_key,
                                                     source_path, checksum, &control, error);
            }
        }
        if (copied == 0) {
            db_storage_migration_update_progress(job.uuid, "verifying", job.bytes_total, job.bytes_total);
            copied = storage_s3_verify(&destination_target, job.destination_object_key,
                                       job.bytes_total, checksum, &control, error);
        }
    } else if (object_source) {
        copied = restore_to_filesystem(&job, &source_target, &destination_target,
                                       destination_path, &publication, checksum, error);
    } else {
        copied = copy_and_verify(&job, source_path, destination_path, &publication, checksum, error);
    }
    if (copied == 0 && source_etag_before[0]) {
        char source_etag_after[192] = {0};
        uint64_t source_size_after = 0;
        storage_transfer_control_t control = {
            .cancelled = transfer_cancelled, .context = &job,
            .bandwidth_bps = job.bandwidth_limit_bps,
        };
        if (storage_s3_stat_etag(&source_target, job.source_object_key,
                                 &source_size_after, source_etag_after, error) != STORAGE_S3_OK) {
            safe_strcpy(error, "Failed to re-check archive source identity after migration",
                        sizeof(error), 0);
            copied = -1;
        } else if (source_size_after != job.bytes_total ||
                   strcmp(source_etag_before, source_etag_after)) {
            safe_strcpy(error, "Archive source identity/content changed during migration",
                        sizeof(error), 0);
            copied = -2;
        } else {
            int verify_result = storage_s3_verify(&source_target, job.source_object_key,
                                                  job.bytes_total, checksum, &control, error);
            if (verify_result != STORAGE_S3_OK) {
                if (migration_cancel_requested(&job)) {
                    safe_strcpy(error, "Migration cancelled during archive source verification",
                                sizeof(error), 0);
                    copied = -3;
                } else if (verify_result == STORAGE_S3_CONFLICT) {
                    safe_strcpy(error, "Archive source verification conflict; source content does not match expected identity",
                                sizeof(error), 0);
                    copied = -2;
                } else {
                    safe_strcpy(error, "Archive source verification failed; will retry",
                                sizeof(error), 0);
                    copied = -1;
                }
            } else if (db_storage_migration_bind_source_etag(job.uuid, source_etag_before,
                                                              &job) != DB_STORAGE_MIGRATION_OK) {
                safe_strcpy(error, "Failed to persist archive source identity binding",
                            sizeof(error), 0);
                copied = -1;
            }
        }
    }
    if (copied != 0) {
        if (copied == -4) {
            db_storage_migration_defer_source(job.uuid);
            release_publication(&publication);
            return 1;
        }
        if (copied == -3) {
            db_storage_migration_mark_cancelled(job.uuid, &job);
            release_publication(&publication);
            return 1;
        }
        db_storage_migration_record_failure(&job, error[0] ? error :
                                             "Recording copy failed",
                                             copied != -2);
        release_publication(&publication);
        return 1;
    }
    if (migration_cancel_requested(&job)) {
        if (retained_destination) {
            db_storage_migration_mark_cancelled(job.uuid, &job);
            release_publication(&publication);
            return 1;
        }
        if (object_destination) {
            log_warn("Cancelled object destination retained to avoid deleting unowned object: %s",
                     job.destination_object_key);
        } else log_warn("Cancelled filesystem destination retained for inspection: %s", destination_path);
        db_storage_migration_mark_cancelled(job.uuid, &job);
        release_publication(&publication);
        return 1;
    }
    if (db_storage_migration_update_progress(
            job.uuid, "committing", job.bytes_total, job.bytes_total) !=
        DB_STORAGE_MIGRATION_OK) {
        db_storage_migration_record_failure(
            &job, "Could not persist commit state", true);
        release_publication(&publication);
        return 1;
    }
    if (storage_target_probe_and_publish(job.destination_target_uuid, false,
                                         &destination_target) !=
            DB_STORAGE_TARGET_OK ||
        !destination_target.enabled ||
        !db_storage_target_mount_guard_active(&destination_target)) {
        db_storage_migration_record_failure(
            &job, "Destination target became unavailable before commit", true);
        release_publication(&publication);
        return 1;
    }
    if (!object_source && !db_storage_target_mount_guard_active(&source_target)) {
        db_storage_migration_record_failure(&job, "Source mount became unavailable before commit", true);
        release_publication(&publication);
        return 1;
    }
    if (object_destination) {
        storage_transfer_control_t final_verify_control = {
            .cancelled = transfer_cancelled, .context = &job,
            .bandwidth_bps = job.bandwidth_limit_bps,
        };
        int object_verified = storage_s3_verify(&destination_target,
            job.destination_object_key, job.bytes_total, checksum,
            &final_verify_control, error);
        if (object_verified != STORAGE_S3_OK) {
            if (migration_cancel_requested(&job)) {
                db_storage_migration_mark_cancelled(job.uuid, &job);
            } else if (object_verified == STORAGE_S3_CANCELLED) {
                db_storage_migration_record_failure(
                    &job,
                    error[0] ? error : "Final verification interrupted; retrying later",
                    true);
            } else {
                db_storage_migration_record_failure(&job,
                    error[0] ? error : "Published destination could not be reverified before commit",
                    object_verified != STORAGE_S3_CONFLICT);
            }
            release_publication(&publication);
            return 1;
        }
    } else if (!publication_still_verified(&publication)) {
        if (migration_cancel_requested(&job))
            db_storage_migration_mark_cancelled(job.uuid, &job);
        else
            db_storage_migration_record_failure(&job,
                "Published destination identity changed before commit; retained", false);
        release_publication(&publication);
        return 1;
    }
    if (!object_destination && !strcmp(job.operation, "move")) {
        if (publication.fd < 0) {
            db_storage_migration_record_failure(&job,
                "Verified destination identity is unavailable before commit", true);
            release_publication(&publication);
            return 1;
        }
        job.destination_identity_known = true;
        job.destination_dev = (uint64_t)publication.identity.st_dev;
        job.destination_ino = (uint64_t)publication.identity.st_ino;
        job.destination_ctime_sec = publication.identity.st_ctim.tv_sec;
        job.destination_ctime_nsec = publication.identity.st_ctim.tv_nsec;
    }
    db_storage_migration_result_t committed = strcmp(job.operation, "copy") == 0
        ? db_storage_migration_commit_copy(&job, checksum)
        : db_storage_migration_commit_location(&job, destination_path, checksum);
    if (committed != DB_STORAGE_MIGRATION_OK) {
        if (!retained_destination && object_destination) {
            log_warn("Uncommitted archive destination retained for inspection: %s",
                     job.destination_object_key);
        } else if (!retained_destination && publication.fd < 0) {
            log_warn("Uncommitted filesystem destination retained for inspection: %s",
                     destination_path);
        } else if (!retained_destination)
            log_warn("Uncommitted filesystem destination retained for inspection: %s", destination_path);
        if (migration_cancel_requested(&job)) {
            db_storage_migration_mark_cancelled(job.uuid, &job);
        } else if (committed == DB_STORAGE_MIGRATION_SOURCE_CHANGED) {
            db_storage_migration_record_failure(
                &job, "Recording location changed before migration commit",
                false);
        } else {
            db_storage_migration_record_failure(
                &job, "Could not atomically commit recording location", true);
        }
        release_publication(&publication);
        return 1;
    }
    if (strcmp(job.operation, "move") == 0) {
        safe_strcpy(job.checksum, checksum, sizeof(job.checksum), 0);
        finish_cleanup(&job, source_path, &publication);
    } else {
        log_info("Storage replication %s completed for recording %llu",
                 job.uuid, (unsigned long long)job.recording_id);
    }
    release_publication(&publication);
    return 1;
}

int storage_migration_process_one(void) {
    const char *read_only = getenv("LIGHTNVR_STORAGE_READ_ONLY");
    if (read_only && !strcmp(read_only, "1")) return 0;
    int lock_result = pthread_mutex_trylock(&migration_process_mutex);
    if (lock_result != 0) return lock_result == EBUSY ? 0 : -1;

    sqlite3 *db = get_db_handle();
    const char *db_path = db ? sqlite3_db_filename(db, "main") : NULL;
    char lock_path[MAX_PATH_LENGTH];
    int length = db_path ? snprintf(lock_path, sizeof(lock_path), "%s.migration-worker.lock", db_path) : -1;
    if (length < 0 || (size_t)length >= sizeof(lock_path)) {
        pthread_mutex_unlock(&migration_process_mutex);
        return -1;
    }
    int lock_fd = open(lock_path, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    struct stat lock_stat;
    if (lock_fd < 0 || fstat(lock_fd, &lock_stat) != 0 || !S_ISREG(lock_stat.st_mode)) {
        if (lock_fd >= 0) close(lock_fd);
        pthread_mutex_unlock(&migration_process_mutex);
        return -1;
    }
    if (flock(lock_fd, LOCK_EX | LOCK_NB) != 0) {
        int saved_errno = errno;
        close(lock_fd);
        pthread_mutex_unlock(&migration_process_mutex);
        return saved_errno == EWOULDBLOCK ? 0 : -1;
    }
    int result = process_one_exclusive();
    flock(lock_fd, LOCK_UN);
    close(lock_fd);
    pthread_mutex_unlock(&migration_process_mutex);
    return result;
}

static void *maintenance_worker_main(void *unused) {
    (void)unused;
    log_set_thread_context("StorageMaintenance", NULL);
    time_t last_lifecycle_check = 0;
    time_t last_archive_budget_check = 0;
    for (;;) {
        pthread_mutex_lock(&worker.mutex);
        bool running = worker.running;
        pthread_mutex_unlock(&worker.mutex);
        if (!running) break;

        int deletion_result = storage_deletion_process_one();
        time_t now = time(NULL);
        if (now - last_archive_budget_check >= 10) {
            last_archive_budget_check = now;
            db_storage_lifecycle_enforce_archive_budgets(128);
        }
        if (now - last_lifecycle_check >= 60) {
            last_lifecycle_check = now;
            // Object stores have no statvfs heartbeat. Probe periodically even
            // when their last outage prevented any new job from being queued.
            int total = db_storage_target_count();
            storage_target_t *targets = total > 0 && total <= STORAGE_TARGET_MAX_COUNT ? calloc((size_t)total, sizeof(*targets)) : NULL;
            if (targets) {
                int count = db_storage_target_list(targets, total);
                for (int i = 0; i < count && !atomic_load(&stop_requested); i++)
                    if (targets[i].enabled && !strcmp(targets[i].target_type, "s3"))
                        storage_target_probe_and_publish(targets[i].uuid, false, &targets[i]);
                free(targets);
            }
            db_storage_lifecycle_expire(32);
            int scheduled = db_storage_lifecycle_schedule(16);
            int violations = db_storage_lifecycle_reconcile();
            if (scheduled > 0) {
                log_info("Scheduled %d policy-driven storage lifecycle job(s)",
                         scheduled);
            } else if (scheduled < 0 || violations < 0) {
                log_warn("Could not refresh storage lifecycle policy state");
            }
        }

        pthread_mutex_lock(&worker.mutex);
        if (worker.running) {
            struct timespec deadline;
            clock_gettime(CLOCK_REALTIME, &deadline);
            deadline.tv_sec += deletion_result < 0 ? 5 : 1;
            pthread_cond_timedwait(&worker.condition, &worker.mutex,
                                   &deadline);
        }
        pthread_mutex_unlock(&worker.mutex);
    }
    return NULL;
}

static void *migration_worker_main(void *unused) {
    (void)unused;
    log_set_thread_context("StorageMigration", NULL);
    for (;;) {
        pthread_mutex_lock(&worker.mutex);
        bool running = worker.running;
        pthread_mutex_unlock(&worker.mutex);
        if (!running) break;
        int result = storage_migration_process_one();
        if (result > 0) continue;
        pthread_mutex_lock(&worker.mutex);
        if (worker.running) {
            struct timespec deadline;
            clock_gettime(CLOCK_REALTIME, &deadline);
            deadline.tv_sec += result < 0 ? 5 : 1;
            pthread_cond_timedwait(&worker.condition, &worker.mutex,
                                   &deadline);
        }
        pthread_mutex_unlock(&worker.mutex);
    }
    pthread_mutex_lock(&worker.mutex);
    worker.exited = true;
    pthread_mutex_unlock(&worker.mutex);
    return NULL;
}

int storage_migration_worker_start(void) {
    pthread_mutex_lock(&worker.mutex);
    while (worker.stopping)
        pthread_cond_wait(&worker.condition, &worker.mutex);
    if (worker.running) {
        pthread_mutex_unlock(&worker.mutex);
        return 0;
    }
    atomic_store(&stop_requested, false);
    worker.running = true;
    worker.exited = false;
    if (pthread_create(&worker.thread, NULL, migration_worker_main, NULL) != 0) {
        worker.running = false;
        worker.exited = true;
        pthread_mutex_unlock(&worker.mutex);
        return -1;
    }
    if (pthread_create(&worker.maintenance_thread, NULL, maintenance_worker_main, NULL) != 0) {
        worker.stopping = true;
        atomic_store(&stop_requested, true);
        worker.running = false;
        pthread_cond_broadcast(&worker.condition);
        pthread_t migration_thread = worker.thread;
        pthread_mutex_unlock(&worker.mutex);
        pthread_join(migration_thread, NULL);
        pthread_mutex_lock(&worker.mutex);
        worker.stopping = false;
        worker.exited = true;
        pthread_cond_broadcast(&worker.condition);
        pthread_mutex_unlock(&worker.mutex);
        return -1;
    }
    pthread_mutex_unlock(&worker.mutex);
    log_info("Durable storage migration worker started");
    return 0;
}

void storage_migration_worker_wake(void) {
    pthread_mutex_lock(&worker.mutex);
    pthread_cond_broadcast(&worker.condition);
    pthread_mutex_unlock(&worker.mutex);
}

void storage_migration_worker_shutdown(void) {
    pthread_mutex_lock(&worker.mutex);
    while (worker.stopping)
        pthread_cond_wait(&worker.condition, &worker.mutex);
    if (!worker.running) {
        pthread_mutex_unlock(&worker.mutex);
        return;
    }
    worker.stopping = true;
    pthread_t thread_to_join = worker.thread;
    pthread_t maintenance_thread_to_join = worker.maintenance_thread;
    atomic_store(&stop_requested, true);
    worker.running = false;
    pthread_cond_broadcast(&worker.condition);
    pthread_mutex_unlock(&worker.mutex);
    pthread_join(thread_to_join, NULL);
    pthread_join(maintenance_thread_to_join, NULL);
    pthread_mutex_lock(&worker.mutex);
    worker.stopping = false;
    worker.exited = true;
    pthread_cond_broadcast(&worker.condition);
    pthread_mutex_unlock(&worker.mutex);
    log_info("Durable storage migration worker stopped");
}
