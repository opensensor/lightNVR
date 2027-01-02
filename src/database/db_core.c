/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2025-2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#define _GNU_SOURCE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/time.h>
#include <dirent.h>
#include <sqlite3.h>
#include <pthread.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <errno.h>
#include <libgen.h>
#include <stdbool.h>
#include <fcntl.h>
#include <limits.h>
#ifdef __linux__
#include <sys/syscall.h>
#endif

#include "database/db_core.h"
#include "database/db_schema.h"
#include "database/db_migrations.h"
#include "database/db_backup.h"
#include "database/db_camera_tags.h"
#include "core/config.h"
#include "core/logger.h"
#include "core/path_utils.h"
#include "core/shutdown_coordinator.h"
#include "utils/strings.h"
#include "utils/uuid.h"

// Database handle
static sqlite3 *db = NULL;

// Stream replacement holds this mutex for its transaction and calls stream
// helpers that also lock it. Keep the transaction exclusive across those calls.
static pthread_mutex_t db_mutex;
static pthread_once_t db_mutex_once = PTHREAD_ONCE_INIT;

static void init_db_mutex(void) {
    pthread_mutexattr_t attr;
    if (pthread_mutexattr_init(&attr) != 0 ||
        pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE) != 0 ||
        pthread_mutex_init(&db_mutex, &attr) != 0) {
        abort();
    }
    pthread_mutexattr_destroy(&attr);
}

// Database path for backup/recovery operations
static char db_file_path[PATH_MAX] = {0};

// Backup file path
static char db_backup_path[PATH_MAX] = {0};

// Last backup time.
//
// Both timestamps are shared between the main loop (scheduling decision),
// the scheduled-backup worker thread (completion) and shutdown_database()
// (final-backup decision), so every access goes through
// scheduled_backup_lock.
static time_t last_backup_time = 0;
static time_t last_scheduled_backup_finished = 0;

/*
 * Scheduled-backup worker.
 *
 * The main loop still decides *when* a scheduled cycle is due (see
 * maybe_run_scheduled_database_backup()), but the cycle itself -- a full
 * copy plus verification that takes minutes on a multi-gigabyte database --
 * runs on this dedicated thread so it no longer stalls the main loop's
 * service self-healing and audit persistence for the duration.  One cycle
 * at a time: while scheduled_backup_in_flight is set the scheduler does not
 * start another.  The thread is joinable so shutdown_database() can wait
 * for it (bounded) before closing the global handle.
 */
static pthread_mutex_t scheduled_backup_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t scheduled_backup_cond;
static pthread_once_t scheduled_backup_cond_once = PTHREAD_ONCE_INIT;
static clockid_t scheduled_backup_cond_clock = CLOCK_REALTIME;
static pthread_t scheduled_backup_thread;
// scheduled_backup_thread holds a thread nobody has joined or detached yet.
static bool scheduled_backup_thread_joinable = false;
// A cycle is running on the worker.
static bool scheduled_backup_in_flight = false;
// A bounded wait gave up on the running cycle (see db_scheduled_backup_wait_idle()).
static bool scheduled_backup_abandoned = false;
// shutdown_database() has run: no new cycle until init_database_ex() succeeds.
static bool scheduled_backup_draining = false;

/* Test-only seam: lets tests drive the scheduler state machine with a cycle
 * that blocks or fails on demand.  The override receives the real cycle so
 * it can still delegate to it.  Not declared in the public header (production
 * code has no business swapping the backup out at runtime); the test file
 * declares it `extern` instead. */
typedef int (*scheduled_backup_cycle_fn)(int (*real_cycle)(void));
static scheduled_backup_cycle_fn scheduled_backup_cycle_override = NULL;

void db_scheduled_backup_set_cycle_fn_for_testing(scheduled_backup_cycle_fn fn) {
    scheduled_backup_cycle_override = fn;
}

// Flag to indicate if WAL mode is enabled
static bool wal_mode_enabled = false;

// Flags this database was initialized with (see db_init_flags_t). Retained so
// shutdown_database() knows whether the caller opted out of the exit backup.
static unsigned db_init_flags = DB_INIT_DEFAULT;

// No longer tracking prepared statements - each function is responsible for finalizing its own statements

static int sync_path_if_exists(const char *path) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        if (errno == ENOENT) {
            return 0;
        }
        log_error("Failed to open path for sync: %s (%s)", path, strerror(errno));
        return -1;
    }

    if (fsync(fd) != 0) {
        log_error("Failed to fsync path: %s (%s)", path, strerror(errno));
        close(fd);
        return -1;
    }

    close(fd);
    return 0;
}

static int sync_parent_directory(const char *path) {
    char path_copy[PATH_MAX];
    if (snprintf(path_copy, sizeof(path_copy), "%s", path) >= (int)sizeof(path_copy)) {
        log_error("Path too long while syncing parent directory: %s", path);
        return -1;
    }

    char *dir_name = dirname(path_copy);
    int dir_fd = open(dir_name, O_RDONLY | O_DIRECTORY);
    if (dir_fd < 0) {
        log_error("Failed to open parent directory for sync: %s (%s)", dir_name, strerror(errno));
        return -1;
    }

    if (fsync(dir_fd) != 0) {
        log_error("Failed to fsync parent directory: %s (%s)", dir_name, strerror(errno));
        close(dir_fd);
        return -1;
    }

    close(dir_fd);
    return 0;
}

static int get_backup_directory(char *backup_dir, size_t backup_dir_size) {
    if (snprintf(backup_dir, backup_dir_size, "%s.backups", db_file_path) >= (int)backup_dir_size) {
        log_error("Backup directory path is too long for database %s", db_file_path);
        return -1;
    }

    if (mkdir_recursive(backup_dir) != 0) {
        log_error("Failed to create backup directory: %s", backup_dir);
        return -1;
    }

    int directory_fd = open(backup_dir, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (directory_fd < 0) return -1;
    int private_result = fchmod(directory_fd, 0700);
    close(directory_fd);
    if (private_result != 0) {
        log_error("Cannot restrict database backup directory permissions");
        return -1;
    }

    return 0;
}

static int build_timestamped_backup_path(const char *backup_dir, char *backup_path, size_t backup_path_size) {
    time_t now = time(NULL);
    struct tm utc_tm;
    char timestamp[32];

    if (!gmtime_r(&now, &utc_tm)) {
        log_error("Failed to format backup timestamp");
        return -1;
    }

    if (strftime(timestamp, sizeof(timestamp), "%Y%m%dT%H%M%SZ", &utc_tm) == 0) {
        log_error("Failed to build backup timestamp string");
        return -1;
    }

    for (int suffix = 0; suffix < 100; suffix++) {
        int written = (suffix == 0)
            ? snprintf(backup_path, backup_path_size, "%s/%s.sqlite3", backup_dir, timestamp)
            : snprintf(backup_path, backup_path_size, "%s/%s-%d.sqlite3", backup_dir, timestamp, suffix);
        if (written < 0 || written >= (int)backup_path_size) {
            log_error("Backup file path is too long for directory %s", backup_dir);
            return -1;
        }
        if (access(backup_path, F_OK) != 0) {
            return 0;
        }
    }

    log_error("Failed to generate a unique backup filename in %s", backup_dir);
    return -1;
}

static bool has_suffix(const char *value, const char *suffix) {
    size_t value_len = strlen(value);
    size_t suffix_len = strlen(suffix);
    return value_len >= suffix_len &&
           strcmp(value + value_len - suffix_len, suffix) == 0;
}

static bool is_temporary_backup_artifact(const char *name) {
    return has_suffix(name, ".sqlite3.tmp") ||
           has_suffix(name, ".sqlite3.tmp-wal") ||
           has_suffix(name, ".sqlite3.tmp-shm") ||
           has_suffix(name, ".sqlite3.tmp-journal");
}

/*
 * A container can be killed while sqlite3_backup() is writing or verifying a
 * timestamped backup.  The normal error path removes that temporary database,
 * but SIGKILL gives it no chance to run and multi-gigabyte .tmp files then
 * accumulate forever.  No live backup exists while the database is being
 * initialized, so startup is the safe point to remove artifacts left by a
 * previous process.
 */
typedef struct {
    int fd;
    char name[64];
    struct stat identity;
    bool identity_known;
} backup_cleanup_quarantine_t;

static bool same_backup_inode(const struct stat *left, const struct stat *right) {
    return left->st_dev == right->st_dev && left->st_ino == right->st_ino;
}

static bool private_backup_directory(const struct stat *info) {
    return S_ISDIR(info->st_mode) && info->st_uid == geteuid() &&
           (info->st_mode & 0777) == 0700;
}

static void report_backup_quarantine(const char *backup_dir,
                                     const backup_cleanup_quarantine_t *quarantine,
                                     const char *name) {
    char actual[PATH_MAX], descriptor[64];
    ssize_t length = -1;
    if (quarantine->fd >= 0) {
        snprintf(descriptor, sizeof(descriptor), "/proc/self/fd/%d", quarantine->fd);
        length = readlink(descriptor, actual, sizeof(actual) - 1);
    }
    if (length >= 0) {
        actual[length] = '\0';
        log_warn("Retained backup cleanup quarantine: %s/%s", actual, name);
    } else {
        log_warn("Retained backup cleanup quarantine: %s/%s/%s "
                 "(parent may have moved; directory device=%ju inode=%ju)",
                 backup_dir, quarantine->name, name,
                 (uintmax_t)quarantine->identity.st_dev,
                 (uintmax_t)quarantine->identity.st_ino);
    }
}

/* Best-effort identity check before nonrecursive empty-directory removal.
 * A mutable parent can still replace the name between this check and rmdir;
 * AT_REMOVEDIR cannot delete files/nonempty directories. File deletion below
 * instead uses the held private directory. Never recurse into crash leftovers. */
static int finish_backup_quarantine(int parent, const char *backup_dir,
                                    backup_cleanup_quarantine_t *quarantine,
                                    bool retained, const char *name) {
    int result = 0;
    if (quarantine->name[0]) {
        struct stat current;
        if (retained || !quarantine->identity_known ||
            fstatat(parent, quarantine->name, &current, AT_SYMLINK_NOFOLLOW) != 0 ||
            !same_backup_inode(&current, &quarantine->identity) ||
            !private_backup_directory(&current) ||
            unlinkat(parent, quarantine->name, AT_REMOVEDIR) != 0) {
            report_backup_quarantine(backup_dir, quarantine, name);
            result = -1;
        }
    }
    if (quarantine->fd >= 0) close(quarantine->fd);
    quarantine->fd = -1;
    return result;
}

static int create_backup_quarantine(int parent,
                                    backup_cleanup_quarantine_t *quarantine) {
    memset(quarantine, 0, sizeof(*quarantine));
    quarantine->fd = -1;
    for (unsigned attempt = 0; attempt < 4; attempt++) {
        char uuid[LIGHTNVR_UUID_STRING_SIZE];
        if (lightnvr_uuid_generate_v4(uuid) != 0) return -1;
        snprintf(quarantine->name, sizeof(quarantine->name), ".cleanup-%s", uuid);
        if (mkdirat(parent, quarantine->name, 0700) == 0) break;
        quarantine->name[0] = '\0';
        if (errno != EEXIST || attempt == 3) return -1;
    }
    if (fstatat(parent, quarantine->name, &quarantine->identity,
                AT_SYMLINK_NOFOLLOW) != 0) return -1;
    quarantine->identity_known = true;
    if (!private_backup_directory(&quarantine->identity)) return -1;
    quarantine->fd = openat(parent, quarantine->name,
                            O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (quarantine->fd < 0) return -1;
    struct stat opened;
    if (fstat(quarantine->fd, &opened) != 0 ||
        !private_backup_directory(&opened) ||
        !same_backup_inode(&opened, &quarantine->identity)) return -1;
    return 0;
}

static int move_backup_noreplace(int from, int to, const char *name) {
#if defined(__linux__) && defined(SYS_renameat2)
    /* Linux UAPI RENAME_NOREPLACE = 1. Use the syscall directly: older libc
     * headers/libraries may not export renameat2 even when the kernel does. */
    return (int)syscall(SYS_renameat2, from, name, to, name, 1U);
#else
    (void)from; (void)to; (void)name;
    errno = ENOSYS;
    return -1;
#endif
}

static bool same_backup_snapshot(const struct stat *selected, const struct stat *current) {
    return S_ISREG(current->st_mode) && same_backup_inode(selected, current) &&
           selected->st_size == current->st_size &&
           selected->st_mtim.tv_sec == current->st_mtim.tv_sec &&
           selected->st_mtim.tv_nsec == current->st_mtim.tv_nsec;
}

/* The caller owns candidate and keeps this original inode pinned until return.
 * Never open the published name again and call a replacement the selected file. */
static int remove_pinned_backup_entry(int parent, const char *backup_dir,
                                      const char *name, int candidate,
                                      const struct stat *selected, bool missing_ok) {
    struct stat pinned;
    if (fstat(candidate, &pinned) != 0 || !same_backup_snapshot(selected, &pinned)) return -1;
    backup_cleanup_quarantine_t quarantine;
    if (create_backup_quarantine(parent, &quarantine) != 0) {
        (void)finish_backup_quarantine(parent, backup_dir, &quarantine, false, name);
        return -1;
    }
    int result = 0;
    bool retained = false;
    if (move_backup_noreplace(parent, quarantine.fd, name) != 0) {
        result = missing_ok && errno == ENOENT ? 0 : -1;
    } else {
        struct stat moved;
        bool unchanged = fstatat(quarantine.fd, name, &moved, AT_SYMLINK_NOFOLLOW) == 0 &&
                         same_backup_snapshot(selected, &moved);
        /* Only this process's UID can enter the verified private directory.
         * This does not serialize writers that already hold the file open. */
        if (unchanged && unlinkat(quarantine.fd, name, 0) == 0) {
            log_info("Removed inspected database backup: %s/%s", backup_dir, name);
        } else {
            result = -1;
            log_warn("Backup changed or could not be removed; restoring %s/%s", backup_dir, name);
            if (move_backup_noreplace(quarantine.fd, parent, name) != 0) {
                retained = true;
                log_warn("Cannot restore quarantined backup without overwriting: %s", strerror(errno));
            }
        }
    }
    if (finish_backup_quarantine(parent, backup_dir, &quarantine, retained, name) != 0) result = -1;
    return result;
}

static int cleanup_stale_backup_entry(int parent, const char *backup_dir,
                                      const char *name) {
#ifndef O_PATH
    (void)parent;
    log_warn("Cannot safely pin stale backup %s/%s on this platform", backup_dir, name);
    return -1;
#else
    /* O_PATH pins even an unreadable regular inode without following a symlink
     * or opening a FIFO/device. Keep it open until removal/restore completes. */
    int candidate = openat(parent, name, O_PATH | O_NOFOLLOW | O_CLOEXEC);
    if (candidate < 0) return errno == ENOENT ? 0 : -1;
    struct stat inspected;
    if (fstat(candidate, &inspected) != 0) { close(candidate); return -1; }
    int result = S_ISREG(inspected.st_mode)
        ? remove_pinned_backup_entry(parent, backup_dir, name, candidate, &inspected, true) : 0;
    close(candidate);
    return result;
#endif
}

static int cleanup_stale_backup_artifacts(const char *backup_dir) {
    int dfd = open(backup_dir, O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (dfd < 0) return errno == ENOENT ? 0 : -1;

    struct stat dir_st;
    if (fstat(dfd, &dir_st) != 0 ||
        !S_ISDIR(dir_st.st_mode) ||
        dir_st.st_uid != geteuid() ||
        (dir_st.st_mode & 077) != 0) {
        close(dfd);
        return -1;
    }

    DIR *dir = fdopendir(dfd);
    if (!dir) {
        close(dfd);
        return -1;
    }

    int result = 0;
    int parent = dirfd(dir);
    if (parent < 0) { closedir(dir); return -1; }
    struct dirent *entry;
    for (;;) {
        errno = 0;
        entry = readdir(dir);
        if (entry == NULL) {
            if (errno != 0) {
                log_warn("Failed to enumerate backup directory %s (%s)", backup_dir, strerror(errno));
                result = -1;
            }
            break;
        }
        if (is_temporary_backup_artifact(entry->d_name) &&
            cleanup_stale_backup_entry(parent, backup_dir, entry->d_name) != 0) {
            log_warn("Incomplete stale backup cleanup: %s/%s", backup_dir, entry->d_name);
            result = -1;
            /* A mismatch may have restored this name. Directory iteration
             * after mutation can revisit it; never delete it in this pass. */
            break;
        }
    }
    if (closedir(dir) != 0) result = -1;
    return result;
}

static int copy_file_contents(const char *source_path, const char *dest_path) {
    int src_fd = -1;
    int dst_fd = -1;
    char buffer[8192];

    src_fd = open(source_path, O_RDONLY);
    if (src_fd < 0) {
        log_error("Failed to open source file for copy: %s (%s)", source_path, strerror(errno));
        return -1;
    }

    dst_fd = open(dest_path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
    if (dst_fd < 0) {
        log_error("Failed to open destination file for copy: %s (%s)", dest_path, strerror(errno));
        close(src_fd);
        return -1;
    }

    while (1) {
        ssize_t bytes_read = read(src_fd, buffer, sizeof(buffer));
        if (bytes_read == 0) {
            break;
        }
        if (bytes_read < 0) {
            if (errno == EINTR) {
                continue;
            }
            log_error("Failed to read source file during copy: %s (%s)", source_path, strerror(errno));
            close(src_fd);
            close(dst_fd);
            return -1;
        }

        ssize_t total_written = 0;
        while (total_written < bytes_read) {
            ssize_t bytes_written = write(dst_fd, buffer + total_written, (size_t)(bytes_read - total_written));
            if (bytes_written <= 0) {
                if (bytes_written < 0 && errno == EINTR) {
                    continue;
                }
                if (bytes_written == 0) errno = EIO;
                log_error("Failed to write destination file during copy: %s (%s)", dest_path, strerror(errno));
                close(src_fd);
                close(dst_fd);
                return -1;
            }
            total_written += bytes_written;
        }
    }

    close(src_fd);
    close(dst_fd);
    return 0;
}

static int publish_latest_file(const char *source, const char *destination) {
    char temp_latest_path[PATH_MAX];

    if (snprintf(temp_latest_path, sizeof(temp_latest_path), "%s.tmp", destination) >= (int)sizeof(temp_latest_path)) {
        log_error("Latest backup temp path is too long: %s", destination);
        return -1;
    }

    unlink(temp_latest_path);

    if (link(source, temp_latest_path) != 0) {
        log_warn("Failed to hard-link latest backup, falling back to copy: %s", strerror(errno));
        if (copy_file_contents(source, temp_latest_path) != 0) {
            unlink(temp_latest_path);
            return -1;
        }
        if (sync_path_if_exists(temp_latest_path) != 0) {
            log_error("Failed to sync temporary latest backup before publish: %s", temp_latest_path);
            unlink(temp_latest_path);
            return -1;
        }
    }

    if (rename(temp_latest_path, destination) != 0) {
        log_error("Failed to publish latest backup %s -> %s: %s",
                  temp_latest_path, destination, strerror(errno));
        unlink(temp_latest_path);
        return -1;
    }

    if (sync_path_if_exists(destination) != 0 || sync_parent_directory(destination) != 0) {
        return -1;
    }

    return 0;
}

static int refresh_latest_backup(const char *timestamped_backup_path) {
    char source[PATH_MAX], latest[PATH_MAX];
    if (snprintf(source, sizeof(source), "%s.secrets", timestamped_backup_path) >= (int)sizeof(source) ||
        snprintf(latest, sizeof(latest), "%s.secrets", db_backup_path) >= (int)sizeof(latest)) {
        return -1;
    }

    /* The .bak file is also used for automatic recovery. Keep its fingerprint
     * in sync and discard any previous sidecar for a plaintext snapshot. */
    struct stat st;
    bool has_sidecar = lstat(source, &st) == 0;
    if (has_sidecar ? !S_ISREG(st.st_mode) : errno != ENOENT) return -1;
    if (publish_latest_file(timestamped_backup_path, db_backup_path) != 0) return -1;
    if (has_sidecar) return publish_latest_file(source, latest);
    if (unlink(latest) == 0) return sync_parent_directory(latest);
    return errno == ENOENT ? 0 : -1;
}

typedef struct {
    char *name;
    struct stat selected;
} selected_backup_t;

static int parse_backup_name_components(const char *name,
                                        const char **ts_start,
                                        size_t *ts_len,
                                        unsigned long *suffix) {
    static const char ext[] = ".sqlite3";
    size_t ext_len = sizeof(ext) - 1;
    size_t len;
    const char *dot;
    const char *suffix_start;
    char *endptr = NULL;
    unsigned long parsed_suffix = 0;

    if (!name || !ts_start || !ts_len || !suffix) {
        return -1;
    }

    len = strlen(name);
    if (len < 16 + ext_len) {
        return -1;
    }

    dot = name + (len - ext_len);
    if (strcmp(dot, ext) != 0) {
        return -1;
    }

    /* Only generated YYYYMMDDTHHMMSSZ[-N].sqlite3 names receive numeric
     * suffix ordering. Other .sqlite3 names retain their lexical order. */
    for (size_t i = 0; i < 16; i++) {
        if (i == 8 || i == 15) {
            if (name[i] != (i == 8 ? 'T' : 'Z')) return -1;
        } else if (name[i] < '0' || name[i] > '9') {
            return -1;
        }
    }
    suffix_start = name + 16;
    if (suffix_start != dot) {
        if (*suffix_start != '-' || suffix_start + 1 == dot) return -1;
        for (const char *p = suffix_start + 1; p < dot; p++) {
            if (*p < '0' || *p > '9') return -1;
        }
        errno = 0;
        parsed_suffix = strtoul(suffix_start + 1, &endptr, 10);
        if (errno != 0 || endptr != dot) return -1;
    }

    *ts_start = name;
    *ts_len = 16;
    *suffix = parsed_suffix;
    return 0;
}

static int compare_selected_backups(const void *lhs, const void *rhs) {
    const selected_backup_t *left = lhs, *right = rhs;
    const char *left_ts = NULL, *right_ts = NULL;
    size_t left_ts_len = 0, right_ts_len = 0;
    unsigned long left_suffix = 0, right_suffix = 0;
    size_t min_len;
    int cmp;

    bool left_generated = parse_backup_name_components(
        left->name, &left_ts, &left_ts_len, &left_suffix) == 0;
    bool right_generated = parse_backup_name_components(
        right->name, &right_ts, &right_ts_len, &right_suffix) == 0;
    if (left_generated != right_generated) {
        /* Keep malformed or foreign names ahead of generated snapshots. */
        return left_generated ? 1 : -1;
    }
    if (!left_generated) {
        return strcmp(left->name, right->name);
    }

    min_len = left_ts_len < right_ts_len ? left_ts_len : right_ts_len;
    cmp = strncmp(left_ts, right_ts, min_len);
    if (cmp != 0) {
        return cmp;
    }
    if (left_ts_len != right_ts_len) {
        return left_ts_len < right_ts_len ? -1 : 1;
    }

    if (left_suffix < right_suffix) {
        return -1;
    }
    if (left_suffix > right_suffix) {
        return 1;
    }

    return strcmp(left->name, right->name);
}

static int prune_timestamped_backups(const char *backup_dir, int retention_count) {
#ifndef O_PATH
    (void)retention_count;
    log_warn("Cannot safely pin published backups for retention: %s", backup_dir);
    return -1;
#else
    DIR *dir = opendir(backup_dir);
    if (!dir) {
        log_error("Failed to open backup directory for pruning: %s (%s)", backup_dir, strerror(errno));
        return -1;
    }
    int parent = dirfd(dir);
    if (parent < 0) { closedir(dir); return -1; }

    selected_backup_t *backups = NULL;
    size_t backup_count = 0, backup_capacity = 0;
    int result = 0;
    /* Collect the complete inventory before deleting anything. Keep inode
     * metadata rather than an open descriptor per backup; reopen each selected
     * name and verify it is still the inspected file before moving it. */
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) {
            if (errno != 0) result = -1;
            break;
        }
        if (entry->d_name[0] == '.' || !has_suffix(entry->d_name, ".sqlite3")) continue;
        int candidate = openat(parent, entry->d_name, O_PATH | O_NOFOLLOW | O_CLOEXEC);
        if (candidate < 0) { result = -1; break; }
        struct stat selected;
        if (fstat(candidate, &selected) != 0) { close(candidate); result = -1; break; }
        if (!S_ISREG(selected.st_mode)) { close(candidate); continue; }
        close(candidate);

        if (backup_count == backup_capacity) {
            if (backup_capacity > SIZE_MAX / 2) {
                result = -1; break;
            }
            size_t capacity = backup_capacity ? backup_capacity * 2 : 8;
            if (capacity > SIZE_MAX / sizeof(*backups)) {
                result = -1; break;
            }
            selected_backup_t *grown = realloc(backups, capacity * sizeof(*backups));
            if (!grown) { result = -1; break; }
            backups = grown;
            backup_capacity = capacity;
        }
        char *name = strdup(entry->d_name);
        if (!name) { result = -1; break; }
        backups[backup_count++] = (selected_backup_t){name, selected};
    }

    if (result == 0 && backup_count > 1) {
        qsort(backups, backup_count, sizeof(*backups), compare_selected_backups);
        /* A mutating directory may enumerate a name twice. Reject an ambiguous
         * inventory before deletion; distinct hard-linked names still count. */
        for (size_t i = 1; i < backup_count; ++i) {
            if (strcmp(backups[i - 1].name, backups[i].name) == 0) {
                result = -1;
                break;
            }
        }
    }
    if (result == 0 && backup_count > (size_t)retention_count) {
        size_t remove_count = backup_count - (size_t)retention_count;
        for (size_t i = 0; i < remove_count; ++i) {
            int candidate = openat(parent, backups[i].name,
                                   O_PATH | O_NOFOLLOW | O_CLOEXEC);
            if (candidate < 0) { result = -1; break; }
            if (remove_pinned_backup_entry(parent, backup_dir, backups[i].name,
                                          candidate, &backups[i].selected, false) != 0) {
                close(candidate);
                result = -1;
                break;  /* Do not continue after uncertainty or restoration. */
            }
            close(candidate);
            char sidecar[PATH_MAX];
            if (snprintf(sidecar, sizeof(sidecar), "%s.secrets", backups[i].name) >= (int)sizeof(sidecar) ||
                cleanup_stale_backup_entry(parent, backup_dir, sidecar) != 0) {
                result = -1;
                break;
            }
        }
    }
    for (size_t i = 0; i < backup_count; ++i) {
        free(backups[i].name);
    }
    free(backups);
    if (closedir(dir) != 0) result = -1;
    if (result != 0) log_warn("Incomplete published backup retention: %s", backup_dir);
    return result;
#endif
}

static int run_post_backup_script(const char *backup_path, const char *backup_dir) {
    if (g_config.db_post_backup_script[0] == '\0') {
        return 0;
    }

    log_info("Running post-backup script: %s", g_config.db_post_backup_script);

    pid_t pid = fork();
    if (pid < 0) {
        log_error("Failed to fork post-backup script process: %s", strerror(errno));
        return -1;
    }

    if (pid == 0) {
        const char *argv[] = {
            g_config.db_post_backup_script,
            backup_path,
            db_file_path,
            backup_dir,
            NULL
        };
        execv(g_config.db_post_backup_script, (char *const *)argv);
        {
            static const char msg[] = "Failed to execute post-backup script\n";
            (void)write(STDERR_FILENO, msg, sizeof(msg) - 1);
        }
        _exit(127);
    }

    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) {
            log_error("waitpid failed for post-backup script: %s", strerror(errno));
            return -1;
        }
    }

    if (WIFEXITED(status) && WEXITSTATUS(status) == 0) {
        log_info("Post-backup script completed successfully");
        return 0;
    }

    if (WIFEXITED(status)) {
        log_error("Post-backup script failed with exit code %d", WEXITSTATUS(status));
    } else if (WIFSIGNALED(status)) {
        log_error("Post-backup script terminated by signal %d", WTERMSIG(status));
    } else {
        log_error("Post-backup script did not complete successfully");
    }

    return -1;
}

static int perform_database_backup_cycle(const char *reason, bool run_post_backup_hook, bool abortable) {
    char backup_dir[PATH_MAX];
    char timestamped_backup_path[PATH_MAX];

    if (!db || db_file_path[0] == '\0') {
        log_error("Database not initialized, cannot create %s backup", reason);
        return -1;
    }

    log_info("Starting %s database backup cycle", reason);

    if (get_backup_directory(backup_dir, sizeof(backup_dir)) != 0) {
        return -1;
    }

    if (build_timestamped_backup_path(backup_dir, timestamped_backup_path, sizeof(timestamped_backup_path)) != 0) {
        return -1;
    }

    if (backup_database(db_file_path, timestamped_backup_path, abortable) != 0) {
        log_error("Failed to create %s database backup", reason);
        return -1;
    }

    if (refresh_latest_backup(timestamped_backup_path) != 0) {
        log_error("Failed to refresh latest backup link for %s backup", reason);
        return -1;
    }

    if (run_post_backup_hook && g_config.db_post_backup_script[0] != '\0' &&
        run_post_backup_script(timestamped_backup_path, backup_dir) != 0) {
        log_warn("Post-backup script failed after %s backup", reason);
    }

    if (prune_timestamped_backups(backup_dir, g_config.db_backup_retention_count) != 0) {
        log_warn("Failed to fully enforce backup retention after %s backup", reason);
    }

    log_info("Completed %s database backup cycle: %s", reason, timestamped_backup_path);
    return 0;
}

// Function to checkpoint the database WAL file
int checkpoint_database(void) {
    int rc = SQLITE_OK;
    int log_frames = -1;
    int ckpt_frames = -1;

    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    if (!wal_mode_enabled) {
        log_info("WAL mode not enabled, no checkpoint needed");
        return 0;
    }

    pthread_mutex_lock(get_db_mutex());

    log_info("Checkpointing WAL file");
    rc = sqlite3_wal_checkpoint_v2(db, NULL, SQLITE_CHECKPOINT_FULL, &log_frames, &ckpt_frames);
    if (rc != SQLITE_OK) {
        log_error("Failed to checkpoint WAL: %s", sqlite3_errmsg(db));
        pthread_mutex_unlock(get_db_mutex());
        return -1;
    }

    if (log_frames >= 0 && ckpt_frames >= 0 && ckpt_frames < log_frames) {
        log_warn("WAL checkpoint incomplete: checkpointed %d of %d frame(s), active readers may have prevented completion",
                 ckpt_frames, log_frames);
        pthread_mutex_unlock(get_db_mutex());
        return -1;
    }

    log_info("WAL checkpoint successful");
    pthread_mutex_unlock(get_db_mutex());
    return 0;
}

static void scheduled_backup_cond_init(void) {
    pthread_condattr_t attr;
    pthread_condattr_init(&attr);
#if defined(CLOCK_MONOTONIC)
    /* A wall-clock step (NTP correction) during shutdown must not lengthen
     * or defeat the bounded wait for the worker. */
    if (pthread_condattr_setclock(&attr, CLOCK_MONOTONIC) == 0) {
        scheduled_backup_cond_clock = CLOCK_MONOTONIC;
    }
#endif
    pthread_cond_init(&scheduled_backup_cond, &attr);
    pthread_condattr_destroy(&attr);
}

static int run_real_scheduled_backup_cycle(void) {
    return perform_database_backup_cycle("scheduled", true, true);
}

static void *scheduled_backup_thread_main(void *arg) {
    (void)arg;
    struct timespec started;
    clock_gettime(CLOCK_MONOTONIC, &started);

    int result = scheduled_backup_cycle_override
        ? scheduled_backup_cycle_override(run_real_scheduled_backup_cycle)
        : run_real_scheduled_backup_cycle();

    struct timespec ended;
    clock_gettime(CLOCK_MONOTONIC, &ended);
    double elapsed_seconds = (double)(ended.tv_sec - started.tv_sec) +
                             (double)(ended.tv_nsec - started.tv_nsec) / 1e9;
    time_t finished = time(NULL);

    if (result == 0) {
        log_info("Scheduled database backup completed in background after %.1f s",
                 elapsed_seconds);
    } else {
        log_warn("Scheduled database backup failed or was aborted in background "
                 "after %.1f s; next attempt after the configured interval",
                 elapsed_seconds);
    }

    pthread_mutex_lock(&scheduled_backup_lock);
    // Allow storage to recover after a slow or failed cycle: a failed or
    // aborted attempt waits out the interval like a successful one, but only
    // a success refreshes last_backup_time, so it never counts as a usable
    // snapshot or suppresses the shutdown backup.
    last_scheduled_backup_finished = finished;
    if (result == 0) {
        last_backup_time = finished;
    }
    scheduled_backup_in_flight = false;
    scheduled_backup_abandoned = false;
    pthread_cond_broadcast(&scheduled_backup_cond);
    pthread_mutex_unlock(&scheduled_backup_lock);
    return NULL;
}

/* Caller holds scheduled_backup_lock.  Joins a worker whose cycle has
 * finished so its thread resources are reclaimed; the join returns at once
 * because the worker exits right after publishing its result. */
static void reap_scheduled_backup_worker_locked(void) {
    if (scheduled_backup_thread_joinable && !scheduled_backup_in_flight) {
        pthread_join(scheduled_backup_thread, NULL);
        scheduled_backup_thread_joinable = false;
    }
}

bool db_scheduled_backup_in_flight(void) {
    pthread_mutex_lock(&scheduled_backup_lock);
    bool in_flight = scheduled_backup_in_flight;
    pthread_mutex_unlock(&scheduled_backup_lock);
    return in_flight;
}

bool db_scheduled_backup_wait_idle(int timeout_ms) {
    pthread_once(&scheduled_backup_cond_once, scheduled_backup_cond_init);

    struct timespec deadline;
    clock_gettime(scheduled_backup_cond_clock, &deadline);
    if (timeout_ms > 0) {
        deadline.tv_sec += timeout_ms / 1000;
        deadline.tv_nsec += (long)(timeout_ms % 1000) * 1000000L;
        if (deadline.tv_nsec >= 1000000000L) {
            deadline.tv_sec += 1;
            deadline.tv_nsec -= 1000000000L;
        }
    }

    pthread_mutex_lock(&scheduled_backup_lock);
    while (scheduled_backup_in_flight && !scheduled_backup_abandoned &&
           timeout_ms > 0) {
        if (pthread_cond_timedwait(&scheduled_backup_cond,
                                   &scheduled_backup_lock, &deadline) == ETIMEDOUT) {
            break;
        }
    }

    bool idle = !scheduled_backup_in_flight;
    if (idle) {
        reap_scheduled_backup_worker_locked();
    } else if (timeout_ms > 0 && !scheduled_backup_abandoned) {
        /* The worker had its whole budget and is still not done: a stuck
         * disk, or a long post-backup script.  Give up on it rather than
         * make every later caller wait the full budget again.  It publishes
         * its result whenever it finally finishes, and the scheduler keeps
         * refusing to overlap it until then. */
        scheduled_backup_abandoned = true;
        if (scheduled_backup_thread_joinable) {
            pthread_detach(scheduled_backup_thread);
            scheduled_backup_thread_joinable = false;
        }
    }
    pthread_mutex_unlock(&scheduled_backup_lock);
    return idle;
}

/*
 * Called at the top of shutdown_database(): stop the scheduled-backup worker
 * before anything that assumes it is gone.  Its outcome feeds the final-
 * backup decision (an aborted cycle must not read as a fresh backup), and
 * sqlite3_shutdown() at the end of shutdown_database() is undefined while
 * the worker's private backup connections are still open.
 *
 * Process restart/shutdown callers raised request_background_abort() long
 * before reaching here, so the worker is already bailing out at its next
 * between-batches or verification check.  A settings-driven database
 * restart (api_handlers_settings.c) cannot use that never-reset flag because
 * the process keeps running, so the in-flight backup is cancelled on its own
 * instead. The wait is bounded; if the worker remains active, leave the
 * database open so its private backup connection cannot outlive SQLite.
 */
static bool quiesce_scheduled_backup_worker(void) {
    pthread_mutex_lock(&scheduled_backup_lock);
    scheduled_backup_draining = true;
    bool in_flight = scheduled_backup_in_flight;
    pthread_mutex_unlock(&scheduled_backup_lock);

    if (in_flight) {
        log_info("Scheduled database backup still in flight; waiting up to %d s for it to stop",
                 DB_SCHEDULED_BACKUP_JOIN_TIMEOUT_MS / 1000);
        db_backup_request_cancel();
        // Returns at once if an earlier bounded wait (main.c's) already gave
        // up on this worker: its budget is not granted twice.
        if (!db_scheduled_backup_wait_idle(DB_SCHEDULED_BACKUP_JOIN_TIMEOUT_MS)) {
            log_error("Scheduled database backup worker has not stopped within its %d s budget; "
                      "deferring database close/reinitialization until worker exits",
                      DB_SCHEDULED_BACKUP_JOIN_TIMEOUT_MS / 1000);
            return false;
        }
        log_info("In-flight scheduled database backup stopped");
    } else {
        // Reap a worker whose cycle already finished but was not joined yet.
        (void)db_scheduled_backup_wait_idle(0);
    }

    // Idle: a cancel raised above (or by an earlier restart) must not leak
    // into the next database's initial or scheduled backups.
    db_backup_clear_cancel();
    return true;
}

int maybe_run_scheduled_database_backup(void) {
    if (!db || db_file_path[0] == '\0') {
        return 0;
    }

    if (db_init_flags & DB_INIT_NO_BACKUP) {
        return 0;
    }

    if (g_config.db_backup_interval_minutes <= 0) {
        return 0;
    }

    // A restart/shutdown is already pending: a cycle started now would only
    // abort at its first between-batches check, and shutdown would then have
    // to wait for it.
    if (is_background_abort_requested()) {
        return 0;
    }

    // The worker signals this condvar when it finishes, so it has to exist
    // before the first worker does (db_scheduled_backup_wait_idle() may
    // never have been called yet).
    pthread_once(&scheduled_backup_cond_once, scheduled_backup_cond_init);

    pthread_mutex_lock(&scheduled_backup_lock);

    if (scheduled_backup_in_flight) {
        // One cycle at a time; the next tick re-evaluates once it finishes.
        pthread_mutex_unlock(&scheduled_backup_lock);
        return 0;
    }
    reap_scheduled_backup_worker_locked();

    if (scheduled_backup_draining) {
        pthread_mutex_unlock(&scheduled_backup_lock);
        return 0;
    }

    time_t now = time(NULL);
    time_t interval_seconds = (time_t)g_config.db_backup_interval_minutes * 60;
    time_t last_cycle = last_scheduled_backup_finished > last_backup_time
        ? last_scheduled_backup_finished : last_backup_time;
    if (last_cycle != 0) {
        if (now < last_cycle) {
            pthread_mutex_unlock(&scheduled_backup_lock);
            return 0;
        }
        if (now - last_cycle < interval_seconds) {
            pthread_mutex_unlock(&scheduled_backup_lock);
            return 0;
        }
    }

    // Nothing is in flight here, so a cancel that shutdown_database() could
    // not clear (its bounded wait gave up on a worker that has since
    // finished) must not carry over and abort this fresh cycle.
    db_backup_clear_cancel();

    scheduled_backup_in_flight = true;
    scheduled_backup_abandoned = false;
    int rc = pthread_create(&scheduled_backup_thread, NULL,
                            scheduled_backup_thread_main, NULL);
    if (rc != 0) {
        scheduled_backup_in_flight = false;
        // Same cooldown as a failed cycle, so a persistent thread-creation
        // failure is not retried on every main-loop tick.
        last_scheduled_backup_finished = now;
        pthread_mutex_unlock(&scheduled_backup_lock);
        log_error("Failed to start scheduled database backup thread: %s", strerror(rc));
        return -1;
    }
    scheduled_backup_thread_joinable = true;
    pthread_mutex_unlock(&scheduled_backup_lock);

    log_info("Scheduled database backup started in background");
    return 1;
}

// Initialize the database
/* Startup only, before this process opens SQLite connections: closing a raw
 * descriptor for a live SQLite inode could release its POSIX locks. Existing
 * sidecars can contain credentials too. Read-only initialization bypasses this. */
static int private_database_file(const char *path, bool create) {
    int flags = O_RDWR | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK;
    int fd = open(path, flags | (create ? O_CREAT : 0), 0600);
    if (fd < 0) return !create && errno == ENOENT ? 0 : -1;
    struct stat info;
    int result = -1;
    if (fstat(fd, &info) == 0 && S_ISREG(info.st_mode) && info.st_nlink == 1 &&
        fchmod(fd, 0600) == 0) result = 0;
    close(fd);
    return result;
}

static int private_existing_database_files(const char *path) {
    static const char *suffixes[] = {"", "-wal", "-shm", "-journal"};
    char file[PATH_MAX];
    for (size_t i = 0; i < sizeof(suffixes) / sizeof(suffixes[0]); ++i) {
        int length = snprintf(file, sizeof(file), "%s%s", path, suffixes[i]);
        if (length < 0 || (size_t)length >= sizeof(file) ||
            private_database_file(file, false) != 0) return -1;
    }
    return 0;
}

/*
 * INT_01 D9: same effect as db_observation_meta_regenerate_epoch(), done with
 * raw SQL on the init connection because nothing else can use the database
 * yet, and so db_core.c does not pull the observation layer (and its
 * event-identity dependencies) into tools such as rebuild_recordings.
 */
static int regenerate_observation_epoch_after_restore(void) {
    char epoch[LIGHTNVR_UUID_STRING_SIZE];
    if (!db || lightnvr_uuid_generate_v4(epoch) != 0) return -1;
    sqlite3_stmt *stmt = NULL;
    int rc = -1;
    if (sqlite3_prepare_v2(db, "UPDATE observation_meta SET epoch_uuid = ? WHERE id = 1;",
                           -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, epoch, -1, SQLITE_TRANSIENT);
        if (sqlite3_step(stmt) == SQLITE_DONE) rc = 0;
    }
    sqlite3_finalize(stmt);
    if (rc == 0) log_info("Regenerated observation cursor epoch after database restore");
    return rc;
}

int init_database(const char *db_path) {
    return init_database_ex(db_path, DB_INIT_DEFAULT);
}

int init_database_ex(const char *db_path, unsigned flags) {
    int rc;
    char *err_msg = NULL;
    bool is_new_database = false;
    /* D9: a restored backup carries the old observation cursor epoch. */
    bool restored_from_backup = false;
    sqlite3 *test_db = NULL;
    sqlite3_stmt *stmt = NULL;

    if (db != NULL) {
        log_error("Refusing to initialize a second database while one is open");
        return -1;
    }

    if (!db_path || !db_path[0]) {
        log_error("Database path is empty");
        return -1;
    }
    size_t db_path_len = strlen(db_path);
    if (db_path_len >= sizeof(db_file_path) ||
        db_path_len > sizeof(db_backup_path) - sizeof(".bak")) {
        log_error("Database path is too long for database and backup paths");
        return -1;
    }

    wal_mode_enabled = false;

    db_init_flags = flags;

    log_info("Initializing database at path: %s", db_path);

    // Initialize SQLite with custom memory management
    // First, ensure SQLite is shut down to reset any previous state
    sqlite3_shutdown();

    // Configure SQLite for aggressive memory management
    rc = sqlite3_config(SQLITE_CONFIG_MEMSTATUS, 1);
    if (rc != SQLITE_OK) {
        log_warn("Failed to enable memory status tracking: %d", rc);
    }

    // Set a smaller page size to reduce memory usage
    rc = sqlite3_config(SQLITE_CONFIG_PAGECACHE, NULL, 0, 0);
    if (rc != SQLITE_OK) {
        log_warn("Failed to configure page cache: %d", rc);
    }

    // Initialize SQLite
    rc = sqlite3_initialize();
    if (rc != SQLITE_OK) {
        log_error("Failed to initialize SQLite: %d", rc);
        return -1;
    }

    // Set a soft heap limit to prevent excessive memory usage
    sqlite3_soft_heap_limit64((sqlite3_int64)8 * 1024 * 1024); // 8MB soft limit

    // Store the database path for backup/recovery operations
    safe_strcpy(db_file_path, db_path, sizeof(db_file_path), 0);

    // Create backup path by appending .bak to the database path
    snprintf(db_backup_path, sizeof(db_backup_path), "%s.bak", db_path);
    log_info("Backup path set to: %s", db_backup_path);

    struct stat backup_stat;
    pthread_mutex_lock(&scheduled_backup_lock);
    last_scheduled_backup_finished = 0;
    if (stat(db_backup_path, &backup_stat) == 0) {
        last_backup_time = backup_stat.st_mtime;
    } else {
        last_backup_time = 0;
    }
    pthread_mutex_unlock(&scheduled_backup_lock);

    bool read_only = (flags & DB_INIT_READ_ONLY) == DB_INIT_READ_ONLY;
    if (!read_only) {
        char backup_dir[PATH_MAX];
        if (snprintf(backup_dir, sizeof(backup_dir), "%s.backups", db_file_path) >=
            (int)sizeof(backup_dir)) {
            log_warn("Backup directory path is too long for stale-file cleanup");
        } else if (cleanup_stale_backup_artifacts(backup_dir) != 0) {
            log_warn("Failed to remove every stale temporary database backup");
        }
    }

    /*
     * One-shot consumers such as --generate-go2rtc-config only need SELECTs.
     * Returning a genuinely read-only global handle here avoids the normal
     * initialization path's WAL setup, write probe, migrations, tag backfill,
     * and external-motion cleanup.  In particular, that cleanup is an
     * unindexed scan of detections and made the preflight take tens of seconds
     * on production databases.
     */
    if (read_only) {
        rc = sqlite3_open_v2(db_path, &db,
                             SQLITE_OPEN_READONLY | SQLITE_OPEN_FULLMUTEX |
                             SQLITE_OPEN_PRIVATECACHE,
                             NULL);
        if (rc != SQLITE_OK) {
            log_error("Failed to open database read-only: %s",
                      db ? sqlite3_errmsg(db) : sqlite3_errstr(rc));
            if (db) {
                sqlite3_close_v2(db);
                db = NULL;
            }
            return -1;
        }

#ifdef SQLITE_FCNTL_PERSIST_WAL
        int persist_wal = 1;
        int persist_rc = sqlite3_file_control(
            db, "main", SQLITE_FCNTL_PERSIST_WAL, &persist_wal);
        if (persist_rc != SQLITE_OK && persist_rc != SQLITE_NOTFOUND) {
            log_warn("Failed to preserve WAL sidecars for read-only initialization: %s",
                     sqlite3_errstr(persist_rc));
        }
#endif

        sqlite3_busy_timeout(db, 10000);
        rc = sqlite3_exec(db, "PRAGMA query_only=ON;", NULL, NULL, NULL);
        if (rc != SQLITE_OK) {
            log_error("Failed to configure read-only database initialization: %s",
                      sqlite3_errmsg(db));
            sqlite3_close_v2(db);
            db = NULL;
            return -1;
        }

        log_info("Database initialized successfully (read-only)");
        // A read-only one-shot never runs the main loop, so it never
        // schedules a cycle; kept symmetrical with the normal path below.
        pthread_mutex_lock(&scheduled_backup_lock);
        scheduled_backup_draining = false;
        pthread_mutex_unlock(&scheduled_backup_lock);
        return 0;
    }

    if (private_existing_database_files(db_path) != 0) {
        log_error("Cannot restrict database/sidecar permissions; refusing writable initialization");
        return -1;
    }

    // Check if database already exists
    FILE *test_file = fopen(db_path, "r");
    if (test_file) {
        log_info("Database file already exists");
        fclose(test_file);

        // Check if the database is valid
        rc = sqlite3_open_v2(db_path, &test_db, SQLITE_OPEN_READONLY, NULL);
        if (rc != SQLITE_OK) {
            log_error("Database file exists but appears to be corrupt: %s",
                     test_db ? sqlite3_errmsg(test_db) : "unknown error");

            if (test_db) {
                sqlite3_close_v2(test_db);
                test_db = NULL;
            }

            // Check if we have a backup
            test_file = fopen(db_backup_path, "r");
            if (test_file) {
                log_info("Backup database file exists, attempting recovery");
                fclose(test_file);

                // Try to restore from backup
                if (restore_database_from_backup(db_backup_path, db_path) != 0) {
                    log_error("Failed to restore database from backup");
                    // Continue anyway, we'll try to create a new database
                } else {
                    log_info("Successfully restored database from backup");
                    restored_from_backup = true;
                }
            } else {
                log_warn("No backup database file found, will create a new database");
            }
        } else {
            // Run the consistency check on the database.
            //
            // This runs before the HTTP listener is bound, so its cost is dead
            // time during which a proxy in front of us can only return a
            // gateway error. Keep boot checks opt-in; operators can run quick
            // or full checks as explicit maintenance. Read-only one-shot
            // callers skip this path entirely.
            int check_mode = g_config.db_startup_check;
            if (check_mode < DB_STARTUP_CHECK_OFF || check_mode > DB_STARTUP_CHECK_FULL) {
                check_mode = DB_STARTUP_CHECK_OFF;
            }
            if (db_init_flags & DB_INIT_NO_CHECK) {
                check_mode = DB_STARTUP_CHECK_OFF;
            }

            const char *check_sql = (check_mode == DB_STARTUP_CHECK_FULL)
                                  ? "PRAGMA integrity_check;"
                                  : "PRAGMA quick_check;";
            const char *check_label = (check_mode == DB_STARTUP_CHECK_FULL) ? "full" : "quick";

            rc = (check_mode == DB_STARTUP_CHECK_OFF)
               ? SQLITE_DONE  /* sentinel: nothing prepared, skip the block below */
               : sqlite3_prepare_v2(test_db, check_sql, -1, &stmt, NULL);

            if (check_mode == DB_STARTUP_CHECK_OFF) {
                log_info("Skipping database startup consistency check");
            } else if (rc == SQLITE_OK) {
                log_info("Starting database %s check", check_label);
                time_t check_started = time(NULL);
                int step_rc = sqlite3_step(stmt);
                bool check_failed = false;
                const char *failure_reason = NULL;

                if (step_rc == SQLITE_ROW) {
                    const char *result = (const char *)sqlite3_column_text(stmt, 0);
                    if (!result || strcmp(result, "ok") != 0) {
                        check_failed = true;
                        failure_reason = result ? result : "empty check result";
                    } else {
                        log_info("Database %s check passed (%ld s)", check_label,
                                 (long)(time(NULL) - check_started));
                    }
                } else if (step_rc == SQLITE_BUSY || step_rc == SQLITE_LOCKED) {
                    failure_reason = sqlite3_errmsg(test_db);
                    log_warn("Database %s check could not run due to lock contention (rc=%d): %s",
                             check_label, step_rc,
                             failure_reason ? failure_reason : "unknown error");
                } else {
                    int primary_rc = step_rc & 0xFF;
                    failure_reason = sqlite3_errmsg(test_db);
                    if (primary_rc == SQLITE_CORRUPT || primary_rc == SQLITE_NOTADB) {
                        check_failed = true;
                        log_error("Database %s check reported corruption (rc=%d): %s",
                                  check_label, step_rc,
                                  failure_reason ? failure_reason : "unknown error");
                    } else {
                        log_warn("Database %s check execution was inconclusive (rc=%d): %s",
                                 check_label, step_rc,
                                 failure_reason ? failure_reason : "unknown error");
                    }
                }

                if (check_failed) {
                    log_error("Database %s check failed: %s", check_label,
                              failure_reason ? failure_reason : "unknown error");

                    // Try to restore from backup
                    if (stmt) {
                        sqlite3_finalize(stmt);
                        stmt = NULL;
                    }

                    if (test_db) {
                        sqlite3_close_v2(test_db);
                        test_db = NULL;
                    }

                    test_file = fopen(db_backup_path, "r");
                    if (test_file) {
                        log_info("Backup database file exists, attempting recovery");
                        fclose(test_file);

                        if (restore_database_from_backup(db_backup_path, db_path) != 0) {
                            log_error("Failed to restore database from backup");
                            // Continue anyway, we'll try to repair the database
                        } else {
                            log_info("Successfully restored database from backup");
                            restored_from_backup = true;
                        }
                    } else {
                        log_warn("No backup database file found, will attempt to repair");
                    }
                }
            } else {
                log_error("Failed to prepare database %s check (rc=%d): %s",
                          check_label, rc, sqlite3_errmsg(test_db));

                if (stmt) {
                    sqlite3_finalize(stmt);
                    stmt = NULL;
                }

                if (test_db) {
                    sqlite3_close_v2(test_db);
                    test_db = NULL;
                }

                int primary_rc = rc & 0xff;
                if (primary_rc == SQLITE_CORRUPT || primary_rc == SQLITE_NOTADB) {
                    test_file = fopen(db_backup_path, "r");
                    if (test_file) {
                        log_info("Backup database file exists, attempting recovery");
                        fclose(test_file);

                        if (restore_database_from_backup(db_backup_path, db_path) != 0) {
                            log_error("Failed to restore database from backup");
                            // Continue anyway, we'll try to repair the database
                        } else {
                            log_info("Successfully restored database from backup");
                            restored_from_backup = true;
                        }
                    } else {
                        log_warn("No backup database file found, will attempt to repair");
                    }
                } else {
                    log_warn("Skipping automatic restore: prepare failure was not a corruption indicator (rc=%d)", rc);
                }
            }
            if (stmt) {
                sqlite3_finalize(stmt);
                stmt = NULL;
            }

            if (test_db) {
                // Release any cached schema before closing
                sqlite3_exec(test_db, "PRAGMA schema_version;", NULL, NULL, NULL);
                sqlite3_close_v2(test_db);
                test_db = NULL;
            }
        }
    } else {
        log_info("Database file does not exist, will be created");
        is_new_database = true;
    }

    // Create directory for database if needed
    char *dir_path = strdup(db_path);
    if (!dir_path) {
        log_error("Failed to allocate memory for database directory path");
        return -1;
    }

    // Make a copy of the directory name before freeing dir_path
    char *dir = dirname(dir_path);

    log_info("Creating database directory if needed: %s", dir);
    if (mkdir_recursive(dir) != 0) {
        log_error("Failed to create database directory: %s", dir);
        free(dir_path);
        return -1;
    }

    // Check directory permissions
    struct stat st;
    if (stat(dir, &st) == 0) {
        log_info("Database directory permissions: %o", st.st_mode & 0777);
        if ((st.st_mode & 0200) == 0) {
            log_warn("Database directory is not writable");
        }
    }

    // Free the directory path, invalidating the dir pointer
    free(dir_path);

    /* Create privately before SQLite opens it, so new journals/WAL inherit 0600
     * even with a permissive umask. Do not change the process-wide umask. */
    if (private_database_file(db_path, true) != 0) {
        log_error("Cannot create private database file");
        return -1;
    }

    // Open database with extended options for better error handling
    log_info("Opening database at: %s", db_path);
    rc = sqlite3_open_v2(db_path, &db,
                        SQLITE_OPEN_READWRITE |
                        SQLITE_OPEN_FULLMUTEX | SQLITE_OPEN_PRIVATECACHE,
                        NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to open database: %s", db ? sqlite3_errmsg(db) : "unknown error");
        if (db) {
            sqlite3_close_v2(db); // Use close_v2 for better cleanup
            db = NULL;
        }
        return -1;
    }

    // Set busy timeout to avoid "database is locked" errors
    rc = sqlite3_busy_timeout(db, 10000);  // 10 seconds
    if (rc != SQLITE_OK) {
        log_warn("Failed to set busy timeout: %s", sqlite3_errmsg(db));
        // Continue anyway
    }

    // Enable WAL mode for better performance and crash resistance
    log_info("Enabling WAL mode for better crash resistance");
    rc = sqlite3_exec(db, "PRAGMA journal_mode=WAL;", NULL, NULL, &err_msg);
    if (rc != SQLITE_OK) {
        log_error("Failed to enable WAL mode: %s", err_msg);
        if (err_msg) {
            sqlite3_free(err_msg);
            err_msg = NULL;
        }
        // Continue anyway, but with less crash protection
    } else {
        // Verify WAL mode was enabled
        sqlite3_stmt *wal_stmt;
        rc = sqlite3_prepare_v2(db, "PRAGMA journal_mode;", -1, &wal_stmt, NULL);
        if (rc == SQLITE_OK && sqlite3_step(wal_stmt) == SQLITE_ROW) {
            const char *mode = (const char *)sqlite3_column_text(wal_stmt, 0);
            if (mode && strcmp(mode, "wal") == 0) {
                log_info("WAL mode successfully enabled");
                wal_mode_enabled = true;
#ifdef SQLITE_FCNTL_PERSIST_WAL
                /* LightNVR deliberately opens short-lived read-only
                 * connections for analytics and online backup. Keep the WAL
                 * sidecars attached to the long-lived writer instead of
                 * allowing connection-close cleanup to unlink the mmap-backed
                 * wal-index while the process is running. */
                int persist_wal = 1;
                int persist_rc = sqlite3_file_control(
                    db, "main", SQLITE_FCNTL_PERSIST_WAL, &persist_wal);
                if (persist_rc != SQLITE_OK &&
                    persist_rc != SQLITE_NOTFOUND) {
                    log_warn("Failed to enable persistent WAL sidecars: %s",
                             sqlite3_errstr(persist_rc));
                }
#endif
                /* Do not truncate a persistent WAL as a connection closes.
                 * Normal checkpoints may recycle it without invalidating the
                 * shared-memory mapping. */
                sqlite3_exec(db, "PRAGMA journal_size_limit=-1;", NULL, NULL,
                             NULL);
            } else {
                log_warn("WAL mode not enabled, current mode: %s", mode ? mode : "unknown");
            }
        }
        if (wal_stmt) {
            sqlite3_finalize(wal_stmt);
        }
    }

    // Set synchronous mode to NORMAL for better performance while maintaining safety
    log_info("Setting synchronous mode to NORMAL");
    rc = sqlite3_exec(db, "PRAGMA synchronous=NORMAL;", NULL, NULL, &err_msg);
    if (rc != SQLITE_OK) {
        log_warn("Failed to set synchronous mode: %s", err_msg);
        if (err_msg) {
            sqlite3_free(err_msg);
            err_msg = NULL;
        }
        // Continue anyway
    }

    // Enable auto_vacuum for new databases. Converting a populated legacy
    // database from NONE requires VACUUM, which can take longer than the
    // container startup deadline and needs substantial temporary disk space.
    // Leave that conversion to an explicit maintenance operation.
    log_info("Checking auto_vacuum mode");
    int auto_vacuum_before = -1;
    int auto_vacuum_after = -1;
    sqlite3_stmt *av_stmt = NULL;

    rc = sqlite3_prepare_v2(db, "PRAGMA auto_vacuum;", -1, &av_stmt, NULL);
    if (rc == SQLITE_OK) {
        if (sqlite3_step(av_stmt) == SQLITE_ROW) {
            auto_vacuum_before = sqlite3_column_int(av_stmt, 0);
        }
    } else {
        log_warn("Failed to read current auto_vacuum mode: %s", sqlite3_errmsg(db));
    }
    if (av_stmt) {
        sqlite3_finalize(av_stmt);
        av_stmt = NULL;
    }

    if (auto_vacuum_before == 0 && !is_new_database) {
        auto_vacuum_after = auto_vacuum_before;
        log_info("Deferring incremental auto_vacuum conversion for existing database; "
                 "VACUUM must be run during scheduled maintenance");
    } else {
        rc = sqlite3_exec(db, "PRAGMA auto_vacuum=INCREMENTAL;", NULL, NULL, &err_msg);
        if (rc != SQLITE_OK) {
            log_warn("Failed to request auto_vacuum=INCREMENTAL: %s", err_msg);
            if (err_msg) {
                sqlite3_free(err_msg);
                err_msg = NULL;
            }
            // Continue anyway
        }

        rc = sqlite3_prepare_v2(db, "PRAGMA auto_vacuum;", -1, &av_stmt, NULL);
        if (rc == SQLITE_OK) {
            if (sqlite3_step(av_stmt) == SQLITE_ROW) {
                auto_vacuum_after = sqlite3_column_int(av_stmt, 0);
            }
        } else {
            log_warn("Failed to verify auto_vacuum mode after PRAGMA: %s", sqlite3_errmsg(db));
        }
        if (av_stmt) {
            sqlite3_finalize(av_stmt);
            av_stmt = NULL;
        }

        // WAL setup has already written the header, even for a new database.
        // An empty database can be rebuilt immediately before migrations.
        if (is_new_database && auto_vacuum_before == 0 && auto_vacuum_after != 2) {
            rc = sqlite3_exec(db, "VACUUM;", NULL, NULL, &err_msg);
            if (rc != SQLITE_OK) {
                log_warn("VACUUM failed while initializing auto_vacuum: %s", err_msg);
                if (err_msg) {
                    sqlite3_free(err_msg);
                    err_msg = NULL;
                }
            } else {
                rc = sqlite3_prepare_v2(db, "PRAGMA auto_vacuum;", -1, &av_stmt, NULL);
                if (rc == SQLITE_OK && sqlite3_step(av_stmt) == SQLITE_ROW) {
                    auto_vacuum_after = sqlite3_column_int(av_stmt, 0);
                }
                if (av_stmt) {
                    sqlite3_finalize(av_stmt);
                    av_stmt = NULL;
                }
            }
        }
    }

    if (auto_vacuum_after == 2) {
        log_info("auto_vacuum is enabled in INCREMENTAL mode");
    } else if (auto_vacuum_before == 0 && !is_new_database) {
        log_info("auto_vacuum remains NONE until scheduled conversion");
    } else {
        log_warn("auto_vacuum is not INCREMENTAL after configuration attempt (mode=%d)", auto_vacuum_after);
    }

    // Check if we can write to the database without mutating persistent schema/data
    log_info("Testing database write capability");
    rc = sqlite3_exec(db, "BEGIN IMMEDIATE;", NULL, NULL, &err_msg);
    if (rc != SQLITE_OK) {
        log_error("Failed to begin write probe transaction: %s", err_msg);
        if (err_msg) {
            sqlite3_free(err_msg);
            err_msg = NULL;
        }
        sqlite3_close_v2(db); // Use close_v2 for better cleanup
        db = NULL;
        return -1;
    }

    rc = sqlite3_exec(db, "CREATE TABLE __lightnvr_write_probe__ (id INTEGER);", NULL, NULL, &err_msg);
    if (rc == SQLITE_OK) {
        rc = sqlite3_exec(db, "INSERT INTO __lightnvr_write_probe__ (id) VALUES (1);", NULL, NULL, &err_msg);
    }

    int rollback_rc = sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
    if (rollback_rc != SQLITE_OK) {
        log_error("Write probe rollback failed: %s", sqlite3_errmsg(db));
        if (rc == SQLITE_OK) rc = rollback_rc;
    }

    if (rc != SQLITE_OK) {
        log_error("Database write probe failed: %s",
                  err_msg ? err_msg : sqlite3_errmsg(db));
        if (err_msg) {
            sqlite3_free(err_msg);
            err_msg = NULL;
        }
        sqlite3_close_v2(db); // Use close_v2 for better cleanup
        db = NULL;
        return -1;
    } else {
        log_info("Database write test successful");
    }

    // Enable foreign keys
    rc = sqlite3_exec(db, "PRAGMA foreign_keys = ON;", NULL, NULL, &err_msg);
    if (rc != SQLITE_OK) {
        log_error("Failed to enable foreign keys: %s", err_msg);
        if (err_msg) {
            sqlite3_free(err_msg);
            err_msg = NULL;
        }
        sqlite3_close_v2(db); // Use close_v2 for better cleanup
        db = NULL;
        return -1;
    }

    // Note: All table creation is handled by SQL migrations in db/migrations/
    // The migration system supports both filesystem SQL files and embedded migrations
    // compiled into the binary. See db_embedded_migrations.h and db_migrations.c.

    // Run database migrations (creates all tables, indexes, etc.)
    //
    // Read-only one-shot callers skip this: they only SELECT from a schema a
    // server process already migrated, and running the pass here would make a
    // throwaway invocation take a write lock on the live database.
    if (db_init_flags & DB_INIT_NO_MIGRATE) {
        log_info("Skipping database migrations (read-only initialization)");
        rc = 0;
    } else {
        log_info("Running database migrations");
        rc = run_database_migrations();
    }
    if (rc != 0) {
        log_error("Failed to run database migrations");
        // Finalize any remaining statements before closing
        sqlite3_stmt *cleanup_stmt;
        while ((cleanup_stmt = sqlite3_next_stmt(db, NULL)) != NULL) {
            log_info("Finalizing statement during error cleanup");
            sqlite3_finalize(cleanup_stmt);
        }
        sqlite3_close_v2(db); // Use close_v2 for better cleanup
        db = NULL;
        return -1;
    }

    /* INT_01 D9 (contract section 7.6): the restored backup carries the old
     * observation_meta.epoch_uuid while its change seq rewinds, so cursors
     * issued against the lost history must stop validating. Runs after the
     * migrations so observation_meta exists. */
    if (restored_from_backup && !(db_init_flags & DB_INIT_NO_MIGRATE) &&
        regenerate_observation_epoch_after_restore() != 0) {
        log_error("Failed to regenerate the observation cursor epoch after restore");
        sqlite3_close_v2(db);
        db = NULL;
        return -1;
    }

    /* Normalize legacy comma-separated camera tags after the schema exists.
     * This rewrites every assignment, so it runs once rather than on every
     * start; both tag writers keep streams.tags and the normalized tables in
     * sync from then on. */
    if (db_camera_tags_backfill_legacy_once() != 0) {
        log_error("Failed to backfill normalized camera tags");
        sqlite3_close_v2(db);
        db = NULL;
        return -1;
    }

    /* An external motion interval cannot remain active across a process
     * restart: the in-memory trigger state is gone. Close any interrupted
     * interval at its start rather than letting it overlap every future
     * recording forever. The columns are guaranteed by migration 0046. */
    rc = sqlite3_exec(db,
        "UPDATE detections SET event_end_time = timestamp "
        "WHERE source = 'external_motion' AND event_end_time IS NULL;",
        NULL, NULL, &err_msg);
    if (rc != SQLITE_OK) {
        log_warn("Failed to close interrupted external motion intervals: %s",
                 err_msg ? err_msg : sqlite3_errmsg(db));
        if (err_msg) {
            sqlite3_free(err_msg);
            err_msg = NULL;
        }
    }

    log_info("Database initialized successfully");

    // Create an initial backup if this is a new database and backups are enabled
    if (is_new_database && !(flags & DB_INIT_NO_BACKUP)) {
        log_info("Creating initial backup of new database");
        if (perform_database_backup_cycle("initial", true, true) == 0) {
            log_info("Initial backup created successfully");
            pthread_mutex_lock(&scheduled_backup_lock);
            last_backup_time = time(NULL);
            pthread_mutex_unlock(&scheduled_backup_lock);
        } else {
            log_warn("Failed to create initial backup");
        }
    }

    // The database is fully open: scheduled cycles may start again after a
    // shutdown_database() (settings-driven restart) put the scheduler on hold.
    pthread_mutex_lock(&scheduled_backup_lock);
    scheduled_backup_draining = false;
    pthread_mutex_unlock(&scheduled_backup_lock);

    return 0;
}

// Ask SQLite to release unused heap memory back to the system.
static void reset_sqlite_internal_state(void) {
    log_info("Releasing unused SQLite memory");

    // Valid while initialized; returns amount of memory actually released.
    sqlite3_release_memory(INT_MAX);

    log_info("SQLite memory release request complete");
}

// Shutdown the database
void shutdown_database(void) {
    log_info("Starting database shutdown process");

    // Stop the scheduled-backup worker first (bounded wait, see the helper):
    // nothing below -- the final-backup decision, the handle close, or
    // sqlite3_shutdown() -- may run while a scheduled copy is still in
    // flight, and an aborted cycle must not read as a fresh backup.
    if (!quiesce_scheduled_backup_worker()) {
        log_error("Database shutdown deferred while scheduled backup is active");
        return;
    }

    // Create a final backup before shutting down.
    //
    // Skipped for read-only one-shot callers: the backup copies the whole
    // database and verifies the copy, so a process that only read a few rows
    // would otherwise spend minutes on exit writing a duplicate of a database
    // it never modified.
    time_t backup_interval_seconds = g_config.db_backup_interval_minutes > 0
        ? (time_t)g_config.db_backup_interval_minutes * 60 : 0;
    time_t now = time(NULL);
    // Snapshot under the scheduler lock: the worker is idle after the wait
    // above in every case except the abandoned one, where it may still
    // publish a (stale) completion concurrently.
    pthread_mutex_lock(&scheduled_backup_lock);
    time_t last_backup_snapshot = last_backup_time;
    pthread_mutex_unlock(&scheduled_backup_lock);
    // now >= last_backup_time guards two edge cases: a backward system clock
    // jump (NTP correction) after last_backup_time was recorded, and
    // time(NULL) itself failing (returns (time_t)-1 per POSIX). Either would
    // otherwise make `now - last_backup_time` negative -- always "less than"
    // a positive interval -- incorrectly treating a backup as recent (or the
    // timestamp as "in the future") and skipping the shutdown backup when it
    // shouldn't be skipped.
    bool recent_backup_exists = backup_interval_seconds > 0 &&
        last_backup_snapshot != 0 && now >= last_backup_snapshot &&
        now - last_backup_snapshot < backup_interval_seconds;

    if (db_init_flags & DB_INIT_NO_BACKUP) {
        log_info("Skipping shutdown backup (read-only initialization)");
    } else if (recent_backup_exists) {
        // A backup already exists from within the configured scheduled
        // interval -- most commonly, the hourly scheduled backup just ran a
        // few minutes before a restart/shutdown was requested. Taking
        // another one here would fully re-copy and re-verify a multi-
        // gigabyte database (observed up to ~9-10 minutes) purely to
        // capture a few minutes of additional changes, on every single
        // restart. The on-disk database file itself is still fully
        // checkpointed and closed cleanly below regardless -- this only
        // skips the *extra* standalone backup-file snapshot, whose purpose
        // is disaster recovery, not the shutdown's own data integrity. Worst
        // case if corruption strikes shortly after, recovery falls back to
        // a backup up to one scheduled interval old -- the same staleness
        // bound already accepted during normal steady-state operation
        // between scheduled backups.
        log_info("Skipping final backup: last backup was %ld seconds ago, "
                 "within the %d-minute scheduled interval",
                 (long)(now - last_backup_snapshot),
                 g_config.db_backup_interval_minutes);
    } else if (db != NULL && db_file_path[0] != '\0') {
        log_info("Creating final backup before shutdown");
        // Not abortable: this is the deliberate one-time backup taken while
        // already shutting down, so the abort flag is already guaranteed
        // set -- an abortable copy would bail out immediately every time
        // and never actually produce a backup. TimeoutStopSec is sized to
        // give this the room it needs to finish instead.
        if (perform_database_backup_cycle("shutdown", true, false) == 0) {
            log_info("Final backup created successfully");
        } else {
            log_warn("Failed to create final backup");
        }
    }

    /* Shutdown callers must first stop worker threads. Once requested, wait
     * for any in-flight database operation instead of closing the connection
     * without its lock after an arbitrary timeout. */
    log_info("Waiting for in-flight database operations before shutdown");
    pthread_mutex_lock(get_db_mutex());

    if (db != NULL) {
        // Store the database handle locally but DO NOT set the global to NULL yet
        sqlite3 *db_to_close = db;

        // If WAL mode is enabled, checkpoint the database to ensure all changes are written to the main database file
        if (wal_mode_enabled) {
            log_info("Checkpointing WAL before closing database");
            int log_frames = 0;
            int ckpt_frames = 0;
            int rc = sqlite3_wal_checkpoint_v2(
                db_to_close, NULL, SQLITE_CHECKPOINT_FULL, &log_frames, &ckpt_frames);
            if (rc != SQLITE_OK) {
                log_warn("Failed to checkpoint WAL: %s", sqlite3_errmsg(db_to_close));
            } else if (ckpt_frames < log_frames) {
                log_warn("WAL checkpoint incomplete before shutdown (checkpointed %d of %d frames)",
                         ckpt_frames, log_frames);
            } else {
                log_info("WAL checkpoint successful (%d of %d frames checkpointed)",
                         ckpt_frames, log_frames);
            }
        }

        // No longer using tracked statements - we now rely on sqlite3_next_stmt to find all statements

        // Finalize all prepared statements before closing the database
        // This helps prevent "corrupted size vs. prev_size in fastbins" errors
        int stmt_count = 0;
        sqlite3_stmt *stmt;

        log_info("Finalizing all prepared statements");

        // First pass: finalize all statements we can find
        while ((stmt = sqlite3_next_stmt(db_to_close, NULL)) != NULL) {
            log_info("Finalizing prepared statement %d during database shutdown", ++stmt_count);
            sqlite3_finalize(stmt);
        }
        log_info("Finalized %d prepared statements", stmt_count);

        // Second pass: check for any remaining statements
        stmt_count = 0;
        while ((stmt = sqlite3_next_stmt(db_to_close, NULL)) != NULL) {
            log_info("Finalizing remaining statement %d in second pass", ++stmt_count);
            sqlite3_finalize(stmt);
        }

        if (stmt_count > 0) {
            log_info("Finalized %d additional statements in second pass", stmt_count);
        }

        // Release any cached schema before closing
        log_info("Releasing cached schema resources");
        sqlite3_exec(db_to_close, "PRAGMA schema_version;", NULL, NULL, NULL);

        // Use sqlite3_close_v2 which is more forgiving with open statements
        log_info("Closing database with sqlite3_close_v2");
        int rc = sqlite3_close_v2(db_to_close);

        if (rc != SQLITE_OK) {
            log_warn("Error closing database: %s (code: %d)", sqlite3_errmsg(db_to_close), rc);

            // If there's an error, try to finalize any remaining statements
            log_info("Attempting to finalize any remaining statements");
            stmt_count = 0;
            while ((stmt = sqlite3_next_stmt(db_to_close, NULL)) != NULL) {
                log_info("Finalizing remaining statement %d in error recovery", ++stmt_count);
                sqlite3_finalize(stmt);
            }

            // Try closing again
            log_info("Retrying database close");
            rc = sqlite3_close_v2(db_to_close);
            if (rc != SQLITE_OK) {
                log_error("Failed to close database after retry: %s (code: %d)", sqlite3_errmsg(db_to_close), rc);
            } else {
                log_info("Successfully closed database on retry");
            }
        } else {
            log_info("Successfully closed database");
        }

        // Only set the global handle to NULL after the database is successfully closed
        // or after all attempts to close it have been made
        db = NULL;

        // Reset SQLite internal state to prevent memory leaks
        reset_sqlite_internal_state();
    } else {
        log_warn("Database handle is already NULL during shutdown");
    }

    pthread_mutex_unlock(get_db_mutex());

    /* db_mutex has static process lifetime. Destroying and later reinitializing
     * it races callers that retained get_db_mutex(), and reinitializing a live
     * static mutex is undefined behavior during settings-driven DB restarts. */

    // Final SQLite cleanup
    sqlite3_shutdown();

    log_info("Database shutdown complete");
}


// Get the database handle (for internal use by other database modules)
sqlite3 *get_db_handle(void) {
    return db;
}

// Get the database mutex (for internal use by other database modules)
pthread_mutex_t *get_db_mutex(void) {
    if (pthread_once(&db_mutex_once, init_db_mutex) != 0) abort();
    return &db_mutex;
}

int db_open_readonly_connection(sqlite3 **connection) {
    if (!connection) return -1;
    *connection = NULL;
    if (db_file_path[0] == '\0') {
        log_error("Cannot open read-only database connection before initialization");
        return -1;
    }

    int rc = sqlite3_open_v2(db_file_path, connection,
                             SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX |
                             SQLITE_OPEN_PRIVATECACHE,
                             NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to open read-only database connection: %s",
                  *connection ? sqlite3_errmsg(*connection) : "unknown error");
        if (*connection) sqlite3_close_v2(*connection);
        *connection = NULL;
        return -1;
    }
#ifdef SQLITE_FCNTL_PERSIST_WAL
    int persist_wal = 1;
    int persist_rc = sqlite3_file_control(
        *connection, "main", SQLITE_FCNTL_PERSIST_WAL, &persist_wal);
    if (persist_rc != SQLITE_OK && persist_rc != SQLITE_NOTFOUND) {
        log_warn("Failed to preserve WAL sidecars for read-only connection: %s",
                 sqlite3_errstr(persist_rc));
    }
#endif
    sqlite3_busy_timeout(*connection, 10000);
    rc = sqlite3_exec(*connection, "PRAGMA query_only=ON;", NULL, NULL, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to configure read-only database connection: %s",
                  sqlite3_errmsg(*connection));
        sqlite3_close_v2(*connection);
        *connection = NULL;
        return -1;
    }
    return 0;
}

void db_close_readonly_connection(sqlite3 *connection) {
    if (connection) sqlite3_close_v2(connection);
}

// These functions have been moved to db_backup.c
