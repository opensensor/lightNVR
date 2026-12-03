#define _GNU_SOURCE
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdatomic.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "unity.h"
#include "core/config.h"
#include "core/path_utils.h"
#include "database/db_core.h"
#include "database/db_recordings.h"
#include "database/db_storage_migrations.h"
#include "database/db_storage_targets.h"
#include "storage/storage_migration.h"
#include "storage/storage_deletion.h"
#include "utils/strings.h"

static char root[128], source_root[256], destination_root[256], db_path[256];
static char source_path[MAX_PATH_LENGTH], destination_path[MAX_PATH_LENGTH];
static const char payload[] = "verified source recording";
static char temporary_path[MAX_PATH_LENGTH], sentinel[256], verified_part[256];
static char source_uuid[LIGHTNVR_UUID_STRING_SIZE], destination_uuid[LIGHTNVR_UUID_STRING_SIZE];
static bool armed, injected;
enum publication_injection_kind {
    PUBLICATION_CONCURRENT_DATA = 1,
    PUBLICATION_SYMLINK = 2,
    PUBLICATION_REPLACE_STAGING = 3,
    PUBLICATION_MODIFY_VERIFIED_INODE = 4,
    PUBLICATION_CHANGE_PAYLOAD_CASE = 5
};
enum existing_bind_injection_kind {
    BIND_REPLACE_WITH_SYMLINK = 1,
    BIND_MUTATE_DESTINATION = 2,
    BIND_REPLACE_AFTER_HASH = 3
};
static int replacement_kind, publication_error, destination_stat_error;
static bool fail_part_unlinkat, part_unlinkat_failed;
static bool fail_source_unlinkat;
static int quarantine_error, committing_replacement;
static bool restore_collision, commit_failure_replacement, cancel_after_publication;
static bool replace_source_after_staging;
static bool replace_destination_after_commit;
static bool replace_source_before_open;
static int fail_staging_stat_call, staging_stat_calls;
static bool fail_verified_rehash_read, verified_rehash_read_failed;
static bool mutate_bound_source_during_hash, bound_source_mutated;

static bool replace_destination_after_source_staging;
static int replace_source_after_commit;
static bool remove_source_after_commit;
static bool stage_source_after_commit;
static int existing_bind_injection;
static bool fail_existing_posthash_stat;
static int fail_existing_sync, existing_sync_failed;
static bool mutate_published_after_sync, published_mutated;
static bool fail_missing_source_parent_sync, missing_source_sync_failed;
static bool fail_restored_source_parent_sync, restored_source_sync_failed;
static bool fail_source_ctime_refresh;
static bool fail_staging_directory_sync, staging_directory_sync_failed;
static bool fail_publish_private_sync, publish_private_sync_failed;
static bool fail_published_staging_clear;
static bool replace_published_staging_path;
static char private_artifact[MAX_PATH_LENGTH], active_job[LIGHTNVR_UUID_STRING_SIZE];
static char relocated_parent[256];
static pthread_mutex_t join_gate_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t join_gate_condition = PTHREAD_COND_INITIALIZER;
static bool hold_worker_join, worker_join_entered;
static atomic_bool concurrent_start_returned;
static atomic_bool concurrent_start_waiting;
static atomic_int concurrent_start_result;
static atomic_int maintenance_calls;
static _Thread_local bool tracking_concurrent_start;

int __real_storage_deletion_process_one(void);
int __wrap_storage_deletion_process_one(void) {
    atomic_fetch_add(&maintenance_calls, 1);
    return __real_storage_deletion_process_one();
}

static void put_file(const char *path, const char *bytes);
db_storage_migration_result_t __real_db_storage_migration_refresh_source_ctime(
    const storage_migration_job_t *, int64_t, int64_t);
db_storage_migration_result_t __wrap_db_storage_migration_refresh_source_ctime(
    const storage_migration_job_t *job, int64_t ctime_sec, int64_t ctime_nsec) {
    if (fail_source_ctime_refresh) {
        fail_source_ctime_refresh = false;
        return DB_STORAGE_MIGRATION_ERROR;
    }
    return __real_db_storage_migration_refresh_source_ctime(job, ctime_sec, ctime_nsec);
}
int __real_open(const char *path, int flags, ...);
int __wrap_open(const char *path, int flags, ...) {
    if (replace_source_before_open && !strcmp(path, source_path) &&
        (flags & O_ACCMODE) == O_RDONLY) {
        replace_source_before_open = false;
        char displaced[MAX_PATH_LENGTH];
        int n = snprintf(displaced, sizeof(displaced), "%s.replaced", source_path);
        TEST_ASSERT_TRUE(n > 0 && (size_t)n < sizeof(displaced));
        TEST_ASSERT_EQUAL_INT(0, rename(source_path, displaced));
        put_file(source_path, payload);
    }
    if (flags & O_CREAT) {
        va_list args;
        va_start(args, flags);
        mode_t mode = (mode_t)va_arg(args, int);
        va_end(args);
        return __real_open(path, flags, mode);
    }
    return __real_open(path, flags);
}

int __real_fstat(int fd, struct stat *info);
int __wrap_fstat(int fd, struct stat *info) {
    if (fail_staging_stat_call) {
        char descriptor_path[64], path[MAX_PATH_LENGTH];
        snprintf(descriptor_path, sizeof(descriptor_path), "/proc/self/fd/%d", fd);
        ssize_t length = readlink(descriptor_path, path, sizeof(path) - 1);
        if (length > 0) {
            path[length] = '\0';
            if (!strcmp(path, temporary_path) && ++staging_stat_calls == fail_staging_stat_call) {
                fail_staging_stat_call = 0;
                errno = EIO;
                return -1;
            }
        }
    }
    return __real_fstat(fd, info);
}

ssize_t __real_read(int fd, void *buffer, size_t count);
ssize_t __wrap_read(int fd, void *buffer, size_t count) {
    if (fail_verified_rehash_read) {
        char descriptor_path[64], path[MAX_PATH_LENGTH];
        snprintf(descriptor_path, sizeof(descriptor_path), "/proc/self/fd/%d", fd);
        ssize_t length = readlink(descriptor_path, path, sizeof(path) - 1);
        if (length > 0) {
            path[length] = '\0';
            if (strstr(path, ".publish-") && strstr(path, "/verified")) {
                fail_verified_rehash_read = false;
                verified_rehash_read_failed = true;
                errno = EIO;
                return -1;
            }
        }
    }
    ssize_t result = __real_read(fd, buffer, count);
    if (result > 0 && mutate_bound_source_during_hash) {
        char descriptor_path[64], path[MAX_PATH_LENGTH];
        snprintf(descriptor_path, sizeof(descriptor_path), "/proc/self/fd/%d", fd);
        ssize_t length = readlink(descriptor_path, path, sizeof(path) - 1);
        if (length > 0) {
            path[length] = '\0';
            if (!strcmp(path, source_path)) {
                char changed[sizeof(payload)];
                memset(changed, 'X', sizeof(changed) - 1);
                changed[sizeof(changed) - 1] = '\0';
                put_file(source_path, changed);
                mutate_bound_source_during_hash = false;
                bound_source_mutated = true;
            }
        }
    }
    return result;
}

int __real_pthread_cond_wait(pthread_cond_t *condition, pthread_mutex_t *mutex);
int __wrap_pthread_cond_wait(pthread_cond_t *condition, pthread_mutex_t *mutex) {
    /* The starter still owns worker.mutex here. Shutdown cannot clear its
     * stopping state until pthread_cond_wait atomically releases that mutex. */
    if (tracking_concurrent_start) atomic_store(&concurrent_start_waiting, true);
    return __real_pthread_cond_wait(condition, mutex);
}

int __real_fsync(int fd);
int __wrap_fsync(int fd) {
    if (fail_publish_private_sync) {
        char descriptor_path[64], path[MAX_PATH_LENGTH];
        snprintf(descriptor_path, sizeof(descriptor_path), "/proc/self/fd/%d", fd);
        ssize_t length = readlink(descriptor_path, path, sizeof(path) - 1);
        if (length > 0) {
            path[length] = '\0';
            if (strstr(path, ".publish-") && access(destination_path, F_OK) == 0) {
                fail_publish_private_sync = false;
                publish_private_sync_failed = true;
                errno = EIO;
                return -1;
            }
        }
    }
    if (mutate_published_after_sync || fail_missing_source_parent_sync ||
        fail_restored_source_parent_sync) {
        char descriptor_path[64], path[MAX_PATH_LENGTH], parent[MAX_PATH_LENGTH];
        snprintf(descriptor_path, sizeof(descriptor_path), "/proc/self/fd/%d", fd);
        ssize_t length = readlink(descriptor_path, path, sizeof(path) - 1);
        if (length > 0) {
            path[length] = '\0';
            safe_strcpy(parent, source_path, sizeof(parent), 0);
            char *slash = strrchr(parent, '/');
            if (slash) *slash = '\0';
            if (fail_missing_source_parent_sync && !strcmp(path, parent) &&
                access(source_path, F_OK) != 0) {
                fail_missing_source_parent_sync = false;
                missing_source_sync_failed = true;
                errno = EIO;
                return -1;
            }
            if (fail_restored_source_parent_sync && !strcmp(path, parent) &&
                access(source_path, F_OK) == 0) {
                fail_restored_source_parent_sync = false;
                restored_source_sync_failed = true;
                errno = EIO;
                return -1;
            }
            safe_strcpy(parent, destination_path, sizeof(parent), 0);
            slash = strrchr(parent, '/');
            if (slash) *slash = '\0';
            if (mutate_published_after_sync && !strcmp(path, parent) &&
                access(destination_path, F_OK) == 0) {
                int result = __real_fsync(fd);
                if (result == 0) {
                    char changed[sizeof(payload)];
                    memset(changed, 'X', sizeof(changed) - 1);
                    int file = open(destination_path, O_WRONLY | O_TRUNC | O_NOFOLLOW);
                    if (file >= 0) {
                        published_mutated = write(file, changed, sizeof(changed) - 1) ==
                            (ssize_t)(sizeof(changed) - 1);
                        close(file);
                    }
                    mutate_published_after_sync = false;
                }
                return result;
            }
        }
    }
    if (fail_staging_directory_sync) {
        char descriptor_path[64], path[MAX_PATH_LENGTH];
        snprintf(descriptor_path, sizeof(descriptor_path), "/proc/self/fd/%d", fd);
        ssize_t length = readlink(descriptor_path, path, sizeof(path) - 1);
        if (length > 0) {
            path[length] = '\0';
            if (strstr(path, "/.migration-reclaim-") != NULL) {
                fail_staging_directory_sync = false;
                staging_directory_sync_failed = true;
                errno = EIO;
                return -1;
            }
        }
    }
    if (fail_existing_sync) {
        char descriptor_path[64], path[MAX_PATH_LENGTH], parent[MAX_PATH_LENGTH];
        snprintf(descriptor_path, sizeof(descriptor_path), "/proc/self/fd/%d", fd);
        ssize_t length = readlink(descriptor_path, path, sizeof(path) - 1);
        if (length > 0) {
            path[length] = '\0';
            safe_strcpy(parent, destination_path, sizeof(parent), 0);
            char *slash = strrchr(parent, '/');
            if (slash) *slash = '\0';
            if ((fail_existing_sync == 1 && !strcmp(path, destination_path)) ||
                (fail_existing_sync == 2 && !strcmp(path, parent))) {
                fail_existing_sync = 0;
                existing_sync_failed = 1;
                errno = EIO;
                return -1;
            }
        }
    }
    return __real_fsync(fd);
}

int __real_pthread_join(pthread_t thread, void **value);
int __wrap_pthread_join(pthread_t thread, void **value) {
    pthread_mutex_lock(&join_gate_mutex);
    if (hold_worker_join) {
        worker_join_entered = true;
        pthread_cond_broadcast(&join_gate_condition);
        while (hold_worker_join)
            pthread_cond_wait(&join_gate_condition, &join_gate_mutex);
    }
    pthread_mutex_unlock(&join_gate_mutex);
    return __real_pthread_join(thread, value);
}

static void *stop_worker_on_thread(void *unused) {
    (void)unused;
    storage_migration_worker_shutdown();
    return NULL;
}

static void *start_worker_on_thread(void *unused) {
    (void)unused;
    tracking_concurrent_start = true;
    atomic_store(&concurrent_start_result, storage_migration_worker_start());
    tracking_concurrent_start = false;
    atomic_store(&concurrent_start_returned, true);
    return NULL;
}
int __real_unlinkat(int, const char *, int);
int __wrap_unlinkat(int parent, const char *name, int flags) {
    if (fail_source_unlinkat && flags == 0 && strcmp(name, "verified") == 0) {
        fail_source_unlinkat = false;
        errno = EACCES;
        return -1;
    }
    if (fail_part_unlinkat && (flags & AT_REMOVEDIR) &&
        strstr(name, ".migration-")) {
        part_unlinkat_failed = true;
        errno = EACCES;
        return -1;
    }
    return __real_unlinkat(parent, name, flags);
}
static void put_file(const char *path, const char *bytes) {
    TEST_ASSERT_EQUAL_INT(0, ensure_path(path));
    FILE *file = fopen(path, "w"); TEST_ASSERT_NOT_NULL(file);
    size_t length = fwrite(bytes, 1, strlen(bytes), file); int closed = fclose(file);
    TEST_ASSERT_EQUAL_UINT(strlen(bytes), length); TEST_ASSERT_EQUAL_INT(0, closed);
}
static bool is_destination_open_parent(int parent, const char *name) {
    const char *base = strrchr(destination_path, '/');
    if (!base) return false;
    base++;
    if (strcmp(name, base) != 0) return false;

    char expected_dir[MAX_PATH_LENGTH];
    size_t dir_len = (size_t)(base - destination_path - 1);
    if (dir_len >= sizeof(expected_dir)) return false;
    memcpy(expected_dir, destination_path, dir_len);
    expected_dir[dir_len] = '\0';

    char link_path[64];
    int written = snprintf(link_path, sizeof(link_path), "/proc/self/fd/%d", parent);
    if (written <= 0 || (size_t)written >= sizeof(link_path)) return false;

    char actual_dir[MAX_PATH_LENGTH];
    ssize_t n = readlink(link_path, actual_dir, sizeof(actual_dir) - 1);
    if (n < 0) return false;
    actual_dir[n] = '\0';

    return strcmp(actual_dir, expected_dir) == 0;
}
int __real_openat(int, const char *, int, ...);
int __wrap_openat(int parent, const char *name, int flags, ...) {
    if ((existing_bind_injection == BIND_REPLACE_WITH_SYMLINK ||
         existing_bind_injection == BIND_MUTATE_DESTINATION) &&
        is_destination_open_parent(parent, name)) {
        int kind = existing_bind_injection;
        existing_bind_injection = 0;
        if (kind == BIND_REPLACE_WITH_SYMLINK) {
            TEST_ASSERT_EQUAL_INT(0, rename(destination_path, verified_part));
            TEST_ASSERT_EQUAL_INT(0, symlink(sentinel, destination_path));
        } else if (kind == BIND_MUTATE_DESTINATION) {
            put_file(destination_path, "changed while binding");
        }
    }
    if (flags & O_CREAT) {
        va_list args;
        va_start(args, flags);
        mode_t mode = (mode_t)va_arg(args, int);
        va_end(args);
        return __real_openat(parent, name, flags, mode);
    }
    return __real_openat(parent, name, flags);
}
int __real_fstatat(int, const char *, struct stat *, int);
int __wrap_fstatat(int parent, const char *name, struct stat *info, int flags) {
    if (fail_existing_posthash_stat && is_destination_open_parent(parent, name)) {
        fail_existing_posthash_stat = false;
        errno = EIO;
        return -1;
    }
    if (existing_bind_injection == BIND_REPLACE_AFTER_HASH &&
        is_destination_open_parent(parent, name)) {
        existing_bind_injection = 0;
        TEST_ASSERT_EQUAL_INT(0, rename(destination_path, verified_part));
        put_file(destination_path, "changed after binding");
    }
    return __real_fstatat(parent, name, info, flags);
}
static void inject_before_publication(void) {
    armed = false; injected = true;
    if (replacement_kind == PUBLICATION_CONCURRENT_DATA) put_file(destination_path, "concurrent destination data");
    else if (replacement_kind == PUBLICATION_SYMLINK) TEST_ASSERT_EQUAL_INT(0, symlink(sentinel, destination_path));
    else if (replacement_kind == PUBLICATION_MODIFY_VERIFIED_INODE) put_file(temporary_path, "modified verified inode");
    else if (replacement_kind == PUBLICATION_CHANGE_PAYLOAD_CASE) {
        struct stat original;
        TEST_ASSERT_EQUAL_INT(0, stat(temporary_path, &original));
        TEST_ASSERT_EQUAL_UINT(strlen(payload), strlen("Verified source recording"));
        put_file(temporary_path, "Verified source recording");
        struct timespec times[2] = {original.st_atim, original.st_mtim};
        TEST_ASSERT_EQUAL_INT(0, utimensat(AT_FDCWD, temporary_path, times, 0));
    }
    else if (replacement_kind == PUBLICATION_REPLACE_STAGING) {
        TEST_ASSERT_EQUAL_INT(0, rename(temporary_path, verified_part));
        put_file(temporary_path, "unverified replacement data");
    } else TEST_FAIL_MESSAGE("Unknown publication injection kind");
}
int __real_lstat(const char *, struct stat *);
int __wrap_lstat(const char *path, struct stat *info) {
    if (destination_stat_error && !strcmp(path, destination_path)) { errno = destination_stat_error; return -1; }
    int result = __real_lstat(path, info); int saved = errno;
    if (armed && result != 0 && saved == ENOENT && strcmp(path, destination_path) == 0 &&
            access(temporary_path, F_OK) == 0) inject_before_publication();
    errno = saved; return result;
}
long __real_syscall(long, ...);
long __wrap_syscall(long number, ...) {
    if (number != SYS_renameat2) {
        TEST_FAIL_MESSAGE("Unexpected syscall in publication seam"); errno = ENOSYS; return -1;
    }
    va_list args; va_start(args, number);
    int oldfd = va_arg(args, int); const char *oldname = va_arg(args, const char *);
    int newfd = va_arg(args, int); const char *newname = va_arg(args, const char *);
    unsigned int flags = va_arg(args, unsigned int); va_end(args);
    bool quarantine = !strcmp(oldname, temporary_path) ||
        (!strcmp(newname, "verified") && strstr(oldname, ".migration-"));
    if (armed && ((replacement_kind >= 3 && quarantine) ||
        (replacement_kind < 3 && (!strcmp(newname, destination_path) || !strcmp(newname, "clip.mp4")))))
        inject_before_publication();
    if (quarantine_error && quarantine) { errno = quarantine_error; return -1; }
    if (publication_error && (!strcmp(newname, destination_path) || !strcmp(newname, "clip.mp4"))) {
        errno = publication_error; return -1;
    }
    if (quarantine && !strcmp(newname, "verified")) {
        char descriptor_path[64], directory[MAX_PATH_LENGTH];
        snprintf(descriptor_path, sizeof(descriptor_path), "/proc/self/fd/%d", newfd);
        ssize_t length = readlink(descriptor_path, directory, sizeof(directory)-1);
        TEST_ASSERT_TRUE(length > 0); directory[length] = '\0';
        int size = snprintf(private_artifact, sizeof(private_artifact), "%s/verified", directory);
        TEST_ASSERT_TRUE(size > 0 && (size_t)size < sizeof(private_artifact));
    }
    if (restore_collision && !strcmp(oldname, "verified") && strstr(newname, ".part"))
        put_file(temporary_path, "restore collision sentinel");
    long result = __real_syscall(number, oldfd, oldname, newfd, newname, flags);
    if (result == 0 && replace_source_after_staging &&
        !strcmp(oldname, "clip.mp4") && !strcmp(newname, "verified")) {
        replace_source_after_staging = false;
        put_file(source_path, "new recording at old path");
    }
    if (result == 0 && replace_destination_after_source_staging &&
        !strcmp(oldname, "clip.mp4") && !strcmp(newname, "verified")) {
        replace_destination_after_source_staging = false;
        TEST_ASSERT_EQUAL_INT(0, rename(destination_path, verified_part));
        put_file(destination_path, "destination replaced during source cleanup");
    }
    if (result == 0 && cancel_after_publication && !strcmp(newname, "clip.mp4")) {
        cancel_after_publication = false;
        TEST_ASSERT_EQUAL_INT(0, rename(destination_path, verified_part));
        put_file(destination_path, "cancelled substitution sentinel");
        storage_migration_job_t job;
        TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_request_cancel(active_job, &job));
    }
    return result;
}
db_storage_migration_result_t __real_db_storage_migration_update_progress(
    const char *, const char *, uint64_t, uint64_t);
db_storage_migration_result_t __wrap_db_storage_migration_update_progress(
    const char *uuid, const char *state, uint64_t copied, uint64_t total) {
    if (committing_replacement && !strcmp(state, "committing")) {
        int kind = committing_replacement; committing_replacement = 0;
        if (kind == 2) {
            char parent[MAX_PATH_LENGTH], relocated_file[MAX_PATH_LENGTH];
            strcpy(parent, destination_path); *strrchr(parent, '/') = 0;
            TEST_ASSERT_EQUAL_INT(0, rename(parent, relocated_parent));
            TEST_ASSERT_EQUAL_INT(0, mkdir(parent, 0700));
            int size = snprintf(relocated_file, sizeof(relocated_file), "%s/clip.mp4", relocated_parent);
            TEST_ASSERT_TRUE(size > 0 && (size_t)size < sizeof(relocated_file));
            TEST_ASSERT_EQUAL_INT(0, link(relocated_file, destination_path));
        } else {
            TEST_ASSERT_EQUAL_INT(0, rename(destination_path, verified_part));
            put_file(destination_path, "substituted published destination");
        }
    }
    return __real_db_storage_migration_update_progress(uuid, state, copied, total);
}
db_storage_migration_result_t __real_db_storage_migration_clear_staging(
    const char *, const char *, uint64_t, uint64_t);
db_storage_migration_result_t __wrap_db_storage_migration_clear_staging(
    const char *uuid, const char *path, uint64_t dev, uint64_t ino) {
    if (replace_published_staging_path && access(destination_path, F_OK) == 0) {
        replace_published_staging_path = false;
        put_file(path, "unowned staging replacement");
    }
    if (fail_published_staging_clear && access(destination_path, F_OK) == 0) {
        fail_published_staging_clear = false;
        return DB_STORAGE_MIGRATION_ERROR;
    }
    return __real_db_storage_migration_clear_staging(uuid, path, dev, ino);
}
db_storage_migration_result_t __real_db_storage_migration_commit_location(
    const storage_migration_job_t *, const char *, const char *);
db_storage_migration_result_t __wrap_db_storage_migration_commit_location(
    const storage_migration_job_t *job, const char *path, const char *checksum) {
    if (commit_failure_replacement) {
        TEST_ASSERT_EQUAL_INT(0, rename(destination_path, verified_part));
        put_file(destination_path, "failed commit substitution sentinel");
        return DB_STORAGE_MIGRATION_ERROR;
    }
    db_storage_migration_result_t result =
        __real_db_storage_migration_commit_location(job, path, checksum);
    if (result == DB_STORAGE_MIGRATION_OK && replace_destination_after_commit) {
        replace_destination_after_commit = false;
        TEST_ASSERT_EQUAL_INT(0, rename(destination_path, verified_part));
        put_file(destination_path, payload);
    }
    if (result == DB_STORAGE_MIGRATION_OK && replace_source_after_commit) {
        int mode = replace_source_after_commit;
        replace_source_after_commit = 0;
        if (mode == 1) {
            /* Legacy mutation scenario: truncate/write same pathname */
            put_file(source_path, "new recording at old path");
        } else {
            /* Pathname replacement scenario: create a different inode at source_path */
            char displaced[MAX_PATH_LENGTH];
            int n = snprintf(displaced, sizeof(displaced), "%s.replaced", source_path);
            TEST_ASSERT_TRUE(n > 0 && (size_t)n < sizeof(displaced));

            TEST_ASSERT_EQUAL_INT(0, rename(source_path, displaced));
            put_file(source_path, mode == 3 ? payload : "new recording at old path");
        }
    }
    if (result == DB_STORAGE_MIGRATION_OK && remove_source_after_commit) {
        remove_source_after_commit = false;
        TEST_ASSERT_EQUAL_INT(0, unlink(source_path));
    }
    if (result == DB_STORAGE_MIGRATION_OK && stage_source_after_commit) {
        stage_source_after_commit = false;
        char parent[MAX_PATH_LENGTH];
        int n = snprintf(parent, sizeof(parent), "%s/camera/.migration-delete-%s-fixture",
                         source_root, job->uuid);
        TEST_ASSERT_TRUE(n > 0 && (size_t)n < sizeof(parent));
        TEST_ASSERT_EQUAL_INT(0, mkdir(parent, 0700));
        n = snprintf(private_artifact, sizeof(private_artifact), "%s/verified", parent);
        TEST_ASSERT_TRUE(n > 0 && (size_t)n < sizeof(private_artifact));
        TEST_ASSERT_EQUAL_INT(0, rename(source_path, private_artifact));
    }
    return result;
}
static void assert_bytes(const char *path, const char *expected) {
    FILE *file = fopen(path, "r"); TEST_ASSERT_NOT_NULL(file);
    char actual[128] = {0}; size_t bytes = fread(actual, 1, sizeof(actual)-1, file); int closed = fclose(file);
    TEST_ASSERT_EQUAL_INT(0, closed); TEST_ASSERT_EQUAL_UINT(strlen(expected), bytes);
    TEST_ASSERT_EQUAL_STRING(expected, actual);
}
static void remove_owned_tree(const char *directory) {
    DIR *dir = opendir(directory); if (!dir) return;
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        char path[1024]; snprintf(path, sizeof(path), "%s/%s", directory, entry->d_name);
        struct stat info;
        if (__real_lstat(path, &info) == 0 && S_ISDIR(info.st_mode)) remove_owned_tree(path);
        else unlink(path);
    }
    closedir(dir); rmdir(directory);
}
static void configure_targets(void) {
    TEST_ASSERT_EQUAL_INT(0, db_storage_target_bootstrap_default(source_root, source_uuid));
    storage_target_t source;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_TARGET_OK, db_storage_target_probe(source_uuid, true, &source));
    storage_target_t destination = {0};
    strcpy(destination.name, "Migration destination"); strcpy(destination.target_type, "filesystem");
    safe_strcpy(destination.root_path, destination_root, sizeof(destination.root_path), 0);
    strcpy(destination.storage_class, "warm"); destination.enabled = true;
    destination.high_watermark_pct = 90.0; destination.low_watermark_pct = 80.0;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_TARGET_OK, db_storage_target_create(&destination));
    strcpy(destination_uuid, destination.uuid);
}
void setUp(void) {
    armed = injected = fail_part_unlinkat = part_unlinkat_failed = false; replacement_kind = publication_error = destination_stat_error = 0; quarantine_error = committing_replacement = 0; temporary_path[0] = '\0';
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(),
        "DELETE FROM storage_deletion_objects;DELETE FROM storage_deletions;"
        "DELETE FROM storage_migration_jobs;DELETE FROM detections;DELETE FROM recordings;DELETE FROM storage_targets;",
        NULL, NULL, NULL));
    remove_owned_tree(source_root); remove_owned_tree(destination_root); remove_owned_tree(relocated_parent);
    TEST_ASSERT_EQUAL_INT(0, mkdir(source_root, 0700)); TEST_ASSERT_EQUAL_INT(0, mkdir(destination_root, 0700));
    restore_collision = false;
    commit_failure_replacement = false;
    cancel_after_publication = false;
    replace_source_after_commit = false;
    remove_source_after_commit = false;
    stage_source_after_commit = false;
    replace_source_after_staging = false;
    replace_destination_after_commit = false;
    replace_source_before_open = false;
    fail_staging_stat_call = staging_stat_calls = 0;
    fail_verified_rehash_read = verified_rehash_read_failed = false;
    replace_destination_after_source_staging = false;
    fail_source_unlinkat = false;
    existing_bind_injection = 0; private_artifact[0] = 0;
    fail_existing_posthash_stat = false;
    fail_existing_sync = existing_sync_failed = 0;
    mutate_published_after_sync = published_mutated = false;
    fail_missing_source_parent_sync = missing_source_sync_failed = false;
    fail_restored_source_parent_sync = restored_source_sync_failed = false;
    fail_source_ctime_refresh = false;
    fail_staging_directory_sync = staging_directory_sync_failed = false;
    fail_publish_private_sync = publish_private_sync_failed = false;
    mutate_bound_source_during_hash = bound_source_mutated = false;
    fail_published_staging_clear = false;
    replace_published_staging_path = false;
    unlink(sentinel); unlink(verified_part); put_file(sentinel, "sentinel unchanged");
    configure_targets();
}
void tearDown(void) { armed = fail_part_unlinkat = false; }
static uint64_t create_job(storage_migration_job_t *job, const char *operation) {
    put_file(source_path, payload);
    recording_metadata_t recording = {0};
    strcpy(recording.stream_name, "migration-camera");
    strcpy(recording.camera_uuid, "11111111-1111-4111-8111-111111111111");
    safe_strcpy(recording.file_path, source_path, sizeof(recording.file_path), 0);
    strcpy(recording.storage_target_uuid, source_uuid); strcpy(recording.object_key, "camera/clip.mp4");
    strcpy(recording.placement_reason, "test"); strcpy(recording.codec, "h264");
    strcpy(recording.trigger_type, "continuous"); recording.start_time = 100; recording.end_time = 200;
    recording.size_bytes = strlen(payload); recording.width = 1920; recording.height = 1080;
    recording.fps = 30; recording.is_complete = true; recording.retention_override_days = -1;
    recording.retention_tier = RETENTION_TIER_STANDARD; recording.disk_pressure_eligible = true;
    uint64_t id = add_recording_metadata(&recording); TEST_ASSERT_NOT_EQUAL_UINT64(0, id);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create_operation(id, destination_uuid, operation, 0, job));
    strcpy(active_job, job->uuid);
    int staging_length = snprintf(temporary_path, sizeof(temporary_path),
                                  "%s/camera/.migration-%s.part", destination_root, job->uuid);
    TEST_ASSERT_TRUE(staging_length > 0 && (size_t)staging_length < sizeof(temporary_path));
    return id;
}
static void assert_source_location(uint64_t id) {
    recording_metadata_t recording;
    TEST_ASSERT_EQUAL_INT(0, get_recording_metadata_by_id(id, &recording));
    TEST_ASSERT_EQUAL_STRING(source_uuid, recording.storage_target_uuid);
    TEST_ASSERT_EQUAL_STRING(source_path, recording.file_path);
    assert_bytes(source_path, payload);
}
static int modify_source_during_destination_check(const storage_migration_job_t *job, void *unused) {
    (void)unused;
    char parent[MAX_PATH_LENGTH], staged[MAX_PATH_LENGTH];
    safe_strcpy(parent, source_path, sizeof(parent), 0);
    char *slash = strrchr(parent, '/');
    TEST_ASSERT_NOT_NULL(slash);
    *slash = '\0';
    DIR *directory = opendir(parent);
    TEST_ASSERT_NOT_NULL(directory);
    struct dirent *entry;
    bool found = false;
    while ((entry = readdir(directory)) != NULL) {
        if (strncmp(entry->d_name, ".migration-delete-", 18) != 0 ||
            !strstr(entry->d_name, job->uuid)) continue;
        int length = snprintf(staged, sizeof(staged), "%s/%s/verified", parent, entry->d_name);
        TEST_ASSERT_TRUE(length > 0 && (size_t)length < sizeof(staged));
        struct stat before;
        TEST_ASSERT_EQUAL_INT(0, stat(staged, &before));
        TEST_ASSERT_EQUAL_UINT(strlen(payload), strlen("Verified source recording"));
        put_file(staged, "Verified source recording");
        struct timespec times[2] = {before.st_atim, before.st_mtim};
        TEST_ASSERT_EQUAL_INT(0, utimensat(AT_FDCWD, staged, times, 0));
        found = true;
        break;
    }
    TEST_ASSERT_EQUAL_INT(0, closedir(directory));
    TEST_ASSERT_TRUE(found);
    return 0;
}
static int reject_destination_during_source_cleanup(const storage_migration_job_t *job,
                                                     void *unused) {
    (void)job;
    (void)unused;
    return -1;
}
static int accept_destination_during_source_cleanup(const storage_migration_job_t *job,
                                                     void *unused) {
    (void)job;
    (void)unused;
    return 0;
}
static void assert_restored_source_refresh_failure_is_retryable(bool fail_parent_sync,
                                                                 bool replace_marker_with_fifo) {
    storage_migration_job_t job, refreshed;
    create_job(&job, "copy");
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(),
        "UPDATE storage_migration_jobs SET state='cleanup_pending';",
        NULL, NULL, NULL));
    struct stat before, restored;
    TEST_ASSERT_EQUAL_INT(0, stat(source_path, &before));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_bind_source_identity(job.uuid,
            (uint64_t)before.st_dev, (uint64_t)before.st_ino,
            before.st_ctim.tv_sec, before.st_ctim.tv_nsec, &job));

    char error[STORAGE_MIGRATION_ERROR_MAX] = {0};
    fail_source_ctime_refresh = true;
    fail_restored_source_parent_sync = fail_parent_sync;
    TEST_ASSERT_EQUAL_INT(-1, storage_migration_remove_verified_source(
        &job, reject_destination_during_source_cleanup, NULL,
        source_path, error, NULL));
    TEST_ASSERT_FALSE(fail_source_ctime_refresh);
    TEST_ASSERT_EQUAL_STRING(
        "Restored source identity persistence failed; retry cleanup", error);
    TEST_ASSERT_EQUAL_INT(fail_parent_sync, restored_source_sync_failed);
    TEST_ASSERT_EQUAL_INT(0, stat(source_path, &restored));
    assert_bytes(source_path, payload);

    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_get(job.uuid, &refreshed));
    TEST_ASSERT_EQUAL_INT64(before.st_ctim.tv_sec, refreshed.source_ctime_sec);
    TEST_ASSERT_EQUAL_INT64(before.st_ctim.tv_nsec, refreshed.source_ctime_nsec);

    char parent[MAX_PATH_LENGTH];
    TEST_ASSERT_TRUE(snprintf(parent, sizeof(parent), "%s/camera", source_root)
        < (int)sizeof(parent));
    DIR *directory = opendir(parent);
    TEST_ASSERT_NOT_NULL(directory);
    struct dirent *entry;
    bool retained_directory = false;
    while ((entry = readdir(directory)) != NULL) {
        if (strncmp(entry->d_name, ".migration-delete-", 18) != 0 ||
            !strstr(entry->d_name, job.uuid)) continue;
        char path[MAX_PATH_LENGTH];
        TEST_ASSERT_TRUE(snprintf(path, sizeof(path), "%s/%s", parent, entry->d_name)
            < (int)sizeof(path));
        struct stat info;
        TEST_ASSERT_EQUAL_INT(0, stat(path, &info));
        TEST_ASSERT_TRUE(S_ISDIR(info.st_mode));
        if (replace_marker_with_fifo) {
            char marker[MAX_PATH_LENGTH];
            TEST_ASSERT_TRUE(snprintf(marker, sizeof(marker), "%s/restored-identity", path)
                < (int)sizeof(marker));
            TEST_ASSERT_EQUAL_INT(0, unlink(marker));
            TEST_ASSERT_EQUAL_INT(0, mkfifo(marker, 0600));
        }
        retained_directory = true;
    }
    TEST_ASSERT_EQUAL_INT(0, closedir(directory));
    TEST_ASSERT_TRUE(retained_directory);

    if (replace_marker_with_fifo) {
        pid_t pid = fork();
        TEST_ASSERT_TRUE(pid >= 0);
        if (pid == 0) {
            int rc = storage_migration_remove_verified_source(
                &refreshed, accept_destination_during_source_cleanup, NULL,
                source_path, error, NULL);
            _exit(rc == -1 ? 0 : 2);
        }
        const int max_wait_iterations = 200;
        const useconds_t wait_interval_us = 10000;
        int status = 0;
        int waited = 0;
        for (; waited < max_wait_iterations; ++waited) {
            pid_t done = waitpid(pid, &status, WNOHANG);
            TEST_ASSERT_TRUE(done >= 0);
            if (done == pid) break;
            usleep(wait_interval_us);
        }
        if (waited == max_wait_iterations) {
            kill(pid, SIGKILL);
            (void)waitpid(pid, &status, 0);
            TEST_FAIL_MESSAGE("storage_migration_remove_verified_source blocked on FIFO marker");
        }
        TEST_ASSERT_TRUE(WIFEXITED(status));
        TEST_ASSERT_EQUAL_INT(0, WEXITSTATUS(status));
        assert_bytes(source_path, payload);
        TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
            db_storage_migration_get(job.uuid, &refreshed));
        TEST_ASSERT_EQUAL_INT64(before.st_ctim.tv_sec, refreshed.source_ctime_sec);
        TEST_ASSERT_EQUAL_INT64(before.st_ctim.tv_nsec, refreshed.source_ctime_nsec);
        return;
    }
    TEST_ASSERT_EQUAL_INT(0, storage_migration_remove_verified_source(
        &refreshed, accept_destination_during_source_cleanup, NULL,
        source_path, error, NULL));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_get(job.uuid, &refreshed));
    TEST_ASSERT_EQUAL_INT64(restored.st_ctim.tv_sec, refreshed.source_ctime_sec);
    TEST_ASSERT_EQUAL_INT64(restored.st_ctim.tv_nsec, refreshed.source_ctime_nsec);
    TEST_ASSERT_EQUAL_INT(-1, access(source_path, F_OK));
}
static void test_restored_source_refresh_failure_is_retryable(void) {
    assert_restored_source_refresh_failure_is_retryable(false, false);
}
static void test_restored_source_sync_and_refresh_failure_is_retryable(void) {
    assert_restored_source_refresh_failure_is_retryable(true, false);
}
static void test_restore_marker_fifo_is_rejected_without_blocking(void) {
    assert_restored_source_refresh_failure_is_retryable(false, true);
}
static void test_restored_source_sync_failure_reports_new_identity(void) {
    storage_migration_job_t job;
    create_job(&job, "copy");
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    struct stat before, restored;
    TEST_ASSERT_EQUAL_INT(0, stat(source_path, &before));
    job.source_identity_known = true;
    job.source_dev = (uint64_t)before.st_dev;
    job.source_ino = (uint64_t)before.st_ino;
    job.source_ctime_sec = before.st_ctim.tv_sec;
    job.source_ctime_nsec = before.st_ctim.tv_nsec;
    storage_migration_source_cleanup_t cleanup;
    char error[STORAGE_MIGRATION_ERROR_MAX] = {0};
    fail_restored_source_parent_sync = true;
    TEST_ASSERT_EQUAL_INT(-1, storage_migration_remove_verified_source(
        &job, reject_destination_during_source_cleanup, NULL,
        source_path, error, &cleanup));
    TEST_ASSERT_TRUE(restored_source_sync_failed);
    TEST_ASSERT_TRUE(cleanup.source_restored);
    TEST_ASSERT_FALSE(cleanup.file_removed);
    TEST_ASSERT_EQUAL_INT(0, stat(source_path, &restored));
    TEST_ASSERT_EQUAL_INT64(restored.st_ctim.tv_sec, cleanup.restored_ctime_sec);
    TEST_ASSERT_EQUAL_INT64(restored.st_ctim.tv_nsec, cleanup.restored_ctime_nsec);
    assert_bytes(source_path, payload);
}
static void test_restored_source_sync_failure_refreshes_migration_identity(void) {
    storage_migration_job_t job, refreshed;
    create_job(&job, "copy");
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(),
        "UPDATE storage_migration_jobs SET state='cleanup_pending';",
        NULL, NULL, NULL));
    struct stat before, restored;
    TEST_ASSERT_EQUAL_INT(0, stat(source_path, &before));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_bind_source_identity(job.uuid,
            (uint64_t)before.st_dev, (uint64_t)before.st_ino,
            before.st_ctim.tv_sec, before.st_ctim.tv_nsec, &job));
    char error[STORAGE_MIGRATION_ERROR_MAX] = {0};
    fail_restored_source_parent_sync = true;
    TEST_ASSERT_EQUAL_INT(-1, storage_migration_remove_verified_source(
        &job, reject_destination_during_source_cleanup, NULL,
        source_path, error, NULL));
    TEST_ASSERT_TRUE(restored_source_sync_failed);
    TEST_ASSERT_EQUAL_INT(0, stat(source_path, &restored));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_get(job.uuid, &refreshed));
    TEST_ASSERT_EQUAL_INT64(restored.st_ctim.tv_sec, refreshed.source_ctime_sec);
    TEST_ASSERT_EQUAL_INT64(restored.st_ctim.tv_nsec, refreshed.source_ctime_nsec);
    char parent[MAX_PATH_LENGTH];
    TEST_ASSERT_TRUE(snprintf(parent, sizeof(parent), "%s/camera", source_root)
        < (int)sizeof(parent));
    DIR *directory = opendir(parent);
    TEST_ASSERT_NOT_NULL(directory);
    struct dirent *entry;
    while ((entry = readdir(directory)) != NULL)
        TEST_ASSERT_FALSE(strncmp(entry->d_name, ".migration-delete-", 18) == 0 &&
                          strstr(entry->d_name, job.uuid) != NULL);
    TEST_ASSERT_EQUAL_INT(0, closedir(directory));
    TEST_ASSERT_EQUAL_INT(-1, storage_migration_remove_verified_source(
        &refreshed, reject_destination_during_source_cleanup, NULL,
        source_path, error, NULL));
    TEST_ASSERT_EQUAL_STRING("Destination changed before source removal; retained", error);
    assert_bytes(source_path, payload);
}
static void test_source_changed_during_destination_check_is_retained(void) {
    storage_migration_job_t job;
    create_job(&job, "copy");
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
    struct stat source_identity;
    TEST_ASSERT_EQUAL_INT(0, stat(source_path, &source_identity));
    job.source_identity_known = true;
    job.source_dev = (uint64_t)source_identity.st_dev;
    job.source_ino = (uint64_t)source_identity.st_ino;
    job.source_ctime_sec = source_identity.st_ctim.tv_sec;
    job.source_ctime_nsec = source_identity.st_ctim.tv_nsec;
    char error[STORAGE_MIGRATION_ERROR_MAX] = {0};
    int result = storage_migration_remove_verified_source(
        &job, modify_source_during_destination_check, NULL, source_path, error, NULL);
    TEST_ASSERT_EQUAL_INT(-1, result);
    assert_bytes(source_path, "Verified source recording");
    assert_bytes(destination_path, payload);
}
static void test_normal_move_commits_verified_destination_and_removes_source(void) {
    storage_migration_job_t job; uint64_t id = create_job(&job, "move");
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("completed", job.state); TEST_ASSERT_EQUAL_UINT(64, strlen(job.checksum));
    assert_bytes(destination_path, payload); TEST_ASSERT_EQUAL_INT(-1, access(source_path, F_OK));
    TEST_ASSERT_EQUAL_INT(-1, access(temporary_path, F_OK));
    recording_metadata_t recording;
    TEST_ASSERT_EQUAL_INT(0, get_recording_metadata_by_id(id, &recording));
    TEST_ASSERT_EQUAL_STRING(destination_uuid, recording.storage_target_uuid);
    TEST_ASSERT_EQUAL_STRING(destination_path, recording.file_path);
}
static void test_missing_verified_source_reports_no_removal(void) {
    storage_migration_job_t job;
    create_job(&job, "move");
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    storage_migration_source_cleanup_t cleanup = {.file_removed = true};
    char error[STORAGE_MIGRATION_ERROR_MAX] = {0};
    TEST_ASSERT_EQUAL_INT(0, storage_migration_remove_verified_source(
        &job, NULL, NULL, source_path, error, &cleanup));
    TEST_ASSERT_FALSE(cleanup.file_removed);
}
static void test_source_replaced_after_commit_is_retained(void) {
    storage_migration_job_t job;
    create_job(&job, "move");
    replace_source_after_commit = true;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
                          db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("cleanup_pending", job.state);
    assert_bytes(source_path, "new recording at old path");
    assert_bytes(destination_path, payload);
}

static void test_source_path_replaced_after_commit_is_retained(void) {
    storage_migration_job_t job;
    create_job(&job, "move");
    replace_source_after_commit = 2;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("cleanup_pending", job.state);
    assert_bytes(source_path, "new recording at old path");
    assert_bytes(destination_path, payload);
}

static void test_recording_deletion_retains_replacement_source(void) {
    storage_migration_job_t job;
    uint64_t id = create_job(&job, "move");
    replace_source_after_commit = 2;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("cleanup_pending", job.state);
    TEST_ASSERT_EQUAL_INT(1, storage_recording_delete(id, "unit", NULL));
    assert_bytes(source_path, "new recording at old path");
    sqlite3_stmt *ledger = NULL;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_prepare_v2(get_db_handle(),
        "SELECT count(*) FROM storage_deletion_objects WHERE deletion_kind='verified_source' "
        "AND state='retry_wait';", -1, &ledger, NULL));
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(ledger));
    TEST_ASSERT_EQUAL_INT(1, sqlite3_column_int(ledger, 0));
    sqlite3_finalize(ledger);
}

static void test_deletion_ledger_retries_restored_verified_source(void) {
    storage_migration_job_t job;
    uint64_t id = create_job(&job, "move");
    fail_source_unlinkat = true;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("cleanup_pending", job.state);

    fail_source_unlinkat = true;
    TEST_ASSERT_EQUAL_INT(1, storage_recording_delete(id, "unit", NULL));
    TEST_ASSERT_FALSE(fail_source_unlinkat);
    assert_bytes(source_path, payload);
    struct stat restored;
    TEST_ASSERT_EQUAL_INT(0, stat(source_path, &restored));
    sqlite3_stmt *ledger = NULL;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_prepare_v2(get_db_handle(),
        "SELECT source_ctime_sec,source_ctime_nsec FROM storage_deletion_objects "
        "WHERE deletion_kind='verified_source' AND state='retry_wait';",
        -1, &ledger, NULL));
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(ledger));
    TEST_ASSERT_EQUAL_INT64(restored.st_ctim.tv_sec, sqlite3_column_int64(ledger, 0));
    TEST_ASSERT_EQUAL_INT64(restored.st_ctim.tv_nsec, sqlite3_column_int64(ledger, 1));
    sqlite3_finalize(ledger);

    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(),
        "UPDATE storage_deletion_objects SET next_attempt_at=0 WHERE state='retry_wait';",
        NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(1, storage_deletion_process_one());
    TEST_ASSERT_EQUAL_INT(-1, access(source_path, F_OK));
}

static void test_recording_deletion_retains_unowned_destination(void) {
    storage_migration_job_t job;
    uint64_t id = create_job(&job, "move");
    put_file(destination_path, "unrelated destination file");
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("failed", job.state);
    TEST_ASSERT_EQUAL_INT(0, storage_recording_delete(id, "unit", NULL));
    assert_bytes(destination_path, "unrelated destination file");
    TEST_ASSERT_EQUAL_INT(-1, access(source_path, F_OK));
}

static void test_same_bytes_source_replacement_is_retained(void) {
    storage_migration_job_t job;
    create_job(&job, "move");
    replace_source_after_commit = 3;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("cleanup_pending", job.state);
    TEST_ASSERT_TRUE(job.source_identity_known);
    assert_bytes(source_path, payload);
    assert_bytes(destination_path, payload);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(),
        "UPDATE storage_migration_jobs SET next_attempt_at=0;", NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("cleanup_pending", job.state);
    assert_bytes(source_path, payload);
}

static void test_source_path_reused_during_cleanup_is_preserved(void) {
    storage_migration_job_t job;
    create_job(&job, "move");
    replace_source_after_staging = true;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_FALSE(replace_source_after_staging);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
    assert_bytes(source_path, "new recording at old path");
    assert_bytes(destination_path, payload);
}

static void test_same_bytes_destination_replaced_after_commit_retains_source(void) {
    storage_migration_job_t job;
    create_job(&job, "move");
    replace_destination_after_commit = true;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_FALSE(replace_destination_after_commit);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("cleanup_pending", job.state);
    TEST_ASSERT_TRUE(job.destination_identity_known);
    assert_bytes(source_path, payload);
    assert_bytes(destination_path, payload);
    assert_bytes(verified_part, payload);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(),
        "UPDATE storage_migration_jobs SET next_attempt_at=0;", NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("cleanup_pending", job.state);
    assert_bytes(source_path, payload);
}

static void check_destination_stat_failure_is_retryable(int call, const char *message) {
    storage_migration_job_t job; uint64_t id = create_job(&job, "move");
    fail_staging_stat_call = call;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(0, fail_staging_stat_call);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("retry_wait", job.state);
    TEST_ASSERT_NOT_NULL(strstr(job.last_error, message));
    assert_source_location(id);
    TEST_ASSERT_EQUAL_INT(-1, access(destination_path, F_OK));
}

static void test_destination_preverification_stat_failure_is_retryable(void) {
    check_destination_stat_failure_is_retryable(2, "Cannot stat destination before verification");
}

static void test_transient_staging_stat_failure_is_retried(void) {
    storage_migration_job_t job;
    create_job(&job, "move");
    fail_staging_stat_call = 1;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(0, fail_staging_stat_call);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
    assert_bytes(destination_path, payload);
}

static void test_destination_postverification_stat_failure_is_retryable(void) {
    check_destination_stat_failure_is_retryable(4, "Cannot stat destination after verification");
}

static void test_destination_replaced_during_source_cleanup_retains_source(void) {
    storage_migration_job_t job;
    create_job(&job, "move");
    replace_destination_after_source_staging = true;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_FALSE(replace_destination_after_source_staging);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("cleanup_pending", job.state);
    assert_bytes(source_path, payload);
    assert_bytes(destination_path, "destination replaced during source cleanup");
}

static void test_source_already_removed_after_commit_completes_cleanup(void) {
    storage_migration_job_t job;
    create_job(&job, "move");
    remove_source_after_commit = true;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
                          db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
    TEST_ASSERT_NOT_EQUAL_INT(0, access(source_path, F_OK));
    assert_bytes(destination_path, payload);
}
static void test_missing_source_cleanup_retries_parent_sync_failure(void) {
    storage_migration_job_t job;
    create_job(&job, "move");
    remove_source_after_commit = true;
    fail_missing_source_parent_sync = true;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_TRUE(missing_source_sync_failed);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("cleanup_pending", job.state);
    TEST_ASSERT_NOT_EQUAL_INT(0, access(source_path, F_OK));
    assert_bytes(destination_path, payload);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(),
        "UPDATE storage_migration_jobs SET next_attempt_at=0;", NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
}

static void test_staged_source_missing_at_path_remains_pending(void) {
    storage_migration_job_t job;
    create_job(&job, "move");
    stage_source_after_commit = true;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_FALSE(stage_source_after_commit);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("cleanup_pending", job.state);
    TEST_ASSERT_NOT_EQUAL_INT(0, access(source_path, F_OK));
    assert_bytes(private_artifact, payload);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(),
        "UPDATE storage_migration_jobs SET next_attempt_at=0;", NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("cleanup_pending", job.state);
    assert_bytes(private_artifact, payload);
}

static void test_restored_source_identity_allows_cleanup_retry(void) {
    storage_migration_job_t job;
    create_job(&job, "move");
    fail_source_unlinkat = true;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_FALSE(fail_source_unlinkat);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("cleanup_pending", job.state);
    assert_bytes(source_path, payload);
    struct stat restored;
    TEST_ASSERT_EQUAL_INT(0, stat(source_path, &restored));
    TEST_ASSERT_EQUAL_INT64(restored.st_ctim.tv_sec, job.source_ctime_sec);
    TEST_ASSERT_EQUAL_INT64(restored.st_ctim.tv_nsec, job.source_ctime_nsec);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(),
        "UPDATE storage_migration_jobs SET next_attempt_at=0;", NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
    TEST_ASSERT_EQUAL_INT(-1, access(source_path, F_OK));
    assert_bytes(destination_path, payload);
}

static void test_normal_copy_keeps_source_and_verified_replica(void) {
    storage_migration_job_t job; uint64_t id = create_job(&job, "copy");
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("completed", job.state); assert_source_location(id);
    assert_bytes(destination_path, payload);
}
static void test_regular_destination_appearing_after_check_is_not_overwritten(void) {
    storage_migration_job_t job; uint64_t id = create_job(&job, "move");
    replacement_kind = PUBLICATION_CONCURRENT_DATA; armed = true;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one()); TEST_ASSERT_TRUE(injected);
    assert_bytes(destination_path, "concurrent destination data"); assert_source_location(id);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("failed", job.state);
}
static void test_symlink_destination_appearing_after_check_is_retained(void) {
    storage_migration_job_t job; uint64_t id = create_job(&job, "move");
    replacement_kind = PUBLICATION_SYMLINK; armed = true;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one()); TEST_ASSERT_TRUE(injected);
    struct stat info; TEST_ASSERT_EQUAL_INT(0, lstat(destination_path, &info));
    TEST_ASSERT_TRUE(S_ISLNK(info.st_mode)); assert_bytes(sentinel, "sentinel unchanged");
    assert_source_location(id);
}
static void test_existing_collision_survives_later_abandoned_cleanup(void) {
    storage_migration_job_t job; uint64_t id = create_job(&job, "move");
    put_file(destination_path, "preexisting unrelated data");
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    assert_bytes(destination_path, "preexisting unrelated data"); assert_source_location(id);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("failed", job.state);
    TEST_ASSERT_EQUAL_INT(0, storage_migration_process_one());
    assert_bytes(destination_path, "preexisting unrelated data"); assert_source_location(id);
}
static void check_replaced_source_before_open_is_rejected(bool existing_destination) {
    storage_migration_job_t job; uint64_t id = create_job(&job, "move");
    if (existing_destination) put_file(destination_path, payload);
    replace_source_before_open = true;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_FALSE(replace_source_before_open);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("failed", job.state);
    TEST_ASSERT_NOT_NULL(strstr(job.last_error, "Source changed since migration binding"));
    assert_source_location(id);
    if (existing_destination) assert_bytes(destination_path, payload);
    else TEST_ASSERT_EQUAL_INT(-1, access(destination_path, F_OK));
}
static void test_replaced_source_before_copy_open_is_rejected(void) {
    check_replaced_source_before_open_is_rejected(false);
}
static void test_replaced_source_before_existing_destination_hash_is_rejected(void) {
    check_replaced_source_before_open_is_rejected(true);
}
static void test_bound_source_mutation_during_hash_is_rejected(void) {
    storage_migration_job_t job;
    uint64_t id = create_job(&job, "move");
    put_file(destination_path, payload);
    mutate_bound_source_during_hash = true;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_TRUE(bound_source_mutated);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("retry_wait", job.state);
    TEST_ASSERT_NOT_NULL(strstr(job.last_error, "Source changed during hashing"));
    recording_metadata_t recording;
    TEST_ASSERT_EQUAL_INT(0, get_recording_metadata_by_id(id, &recording));
    TEST_ASSERT_EQUAL_STRING(source_uuid, recording.storage_target_uuid);
    assert_bytes(source_path, "XXXXXXXXXXXXXXXXXXXXXXXXX");
    assert_bytes(destination_path, payload);
}
static void test_copy_source_mutation_during_hash_is_rejected(void) {
    storage_migration_job_t job;
    uint64_t id = create_job(&job, "copy");
    put_file(destination_path, payload);
    mutate_bound_source_during_hash = true;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_TRUE(bound_source_mutated);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("retry_wait", job.state);
    TEST_ASSERT_NOT_NULL(strstr(job.last_error, "Source changed during hashing"));
    recording_metadata_t recording;
    TEST_ASSERT_EQUAL_INT(0, get_recording_metadata_by_id(id, &recording));
    TEST_ASSERT_EQUAL_STRING(source_uuid, recording.storage_target_uuid);
    assert_bytes(source_path, "XXXXXXXXXXXXXXXXXXXXXXXXX");
    assert_bytes(destination_path, payload);
}
static void test_existing_destination_posthash_stat_failure_is_retryable(void) {
    storage_migration_job_t job; uint64_t id = create_job(&job, "move");
    put_file(destination_path, payload);
    fail_existing_posthash_stat = true;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_FALSE(fail_existing_posthash_stat);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("retry_wait", job.state);
    TEST_ASSERT_NOT_NULL(strstr(job.last_error, "Cannot inspect existing destination identity"));
    assert_source_location(id);
    assert_bytes(destination_path, payload);
}
static void test_matching_existing_destination_commits_without_replacing_it(void) {
    storage_migration_job_t job; uint64_t id = create_job(&job, "move");
    put_file(destination_path, payload);
    struct stat before, after;
    TEST_ASSERT_EQUAL_INT(0, lstat(destination_path, &before));
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
    assert_bytes(destination_path, payload);
    TEST_ASSERT_EQUAL_INT(0, lstat(destination_path, &after));
    TEST_ASSERT_EQUAL_UINT64((uint64_t)before.st_dev, (uint64_t)after.st_dev);
    TEST_ASSERT_EQUAL_UINT64((uint64_t)before.st_ino, (uint64_t)after.st_ino);
    TEST_ASSERT_EQUAL_INT(-1, access(source_path, F_OK));
    recording_metadata_t recording;
    TEST_ASSERT_EQUAL_INT(0, get_recording_metadata_by_id(id, &recording));
    TEST_ASSERT_EQUAL_STRING(destination_uuid, recording.storage_target_uuid);
}
static void assert_existing_destination_sync_failure_is_retryable(int which) {
    storage_migration_job_t job;
    uint64_t id = create_job(&job, "move");
    put_file(destination_path, payload);
    fail_existing_sync = which;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_TRUE(existing_sync_failed);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("retry_wait", job.state);
    assert_source_location(id);
    assert_bytes(source_path, payload);
    assert_bytes(destination_path, payload);
}
static void test_existing_destination_file_sync_failure_is_retryable(void) {
    assert_existing_destination_sync_failure_is_retryable(1);
}
static void test_existing_destination_parent_sync_failure_is_retryable(void) {
    assert_existing_destination_sync_failure_is_retryable(2);
}
static void test_matching_existing_destination_substitution_blocks_commit(void) {
    storage_migration_job_t job; uint64_t id = create_job(&job, "move");
    put_file(destination_path, payload);
    committing_replacement = 1;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    assert_source_location(id);
    assert_bytes(verified_part, payload);
    assert_bytes(destination_path, "substituted published destination");
}
static void test_matching_destination_replaced_with_symlink_during_bind(void) {
    storage_migration_job_t job; uint64_t id = create_job(&job, "move");
    put_file(destination_path, payload);
    existing_bind_injection = BIND_REPLACE_WITH_SYMLINK;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    assert_source_location(id);
    struct stat info;
    TEST_ASSERT_EQUAL_INT(0, lstat(destination_path, &info));
    TEST_ASSERT_TRUE(S_ISLNK(info.st_mode));
    assert_bytes(verified_part, payload);
}
static void test_matching_destination_mutated_during_bind(void) {
    storage_migration_job_t job; uint64_t id = create_job(&job, "move");
    put_file(destination_path, payload);
    existing_bind_injection = BIND_MUTATE_DESTINATION;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    assert_source_location(id);
    assert_bytes(destination_path, "changed while binding");
}
static void test_matching_destination_replaced_after_hash(void) {
    storage_migration_job_t job; uint64_t id = create_job(&job, "move");
    put_file(destination_path, payload);
    existing_bind_injection = BIND_REPLACE_AFTER_HASH;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    assert_source_location(id);
    assert_bytes(verified_part, payload);
    assert_bytes(destination_path, "changed after binding");
}
static void test_unverified_temporary_replacement_is_not_committed(void) {
    storage_migration_job_t job; uint64_t id = create_job(&job, "move");
    replacement_kind = PUBLICATION_REPLACE_STAGING; armed = true;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one()); TEST_ASSERT_TRUE(injected);
    assert_source_location(id);
    TEST_ASSERT_EQUAL_INT(-1, access(destination_path, F_OK));
    assert_bytes(verified_part, payload);
}
static void test_unavailable_registered_source_preserves_metadata_and_bytes(void) {
    storage_migration_job_t job; uint64_t id = create_job(&job, "move");
    char moved[256]; snprintf(moved, sizeof(moved), "%s/source-unavailable", root);
    TEST_ASSERT_EQUAL_INT(0, rename(source_root, moved));
    int result = storage_migration_process_one();
    TEST_ASSERT_EQUAL_INT(0, rename(moved, source_root));
    TEST_ASSERT_EQUAL_INT(1, result); assert_source_location(id);
    TEST_ASSERT_EQUAL_INT(-1, access(destination_path, F_OK));
}
static void publication_failure(int error) {
    storage_migration_job_t job; uint64_t id = create_job(&job, "move");
    publication_error = error;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    assert_source_location(id); TEST_ASSERT_EQUAL_INT(-1, access(destination_path, F_OK));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("retry_wait", job.state);
    TEST_ASSERT_NOT_EQUAL_INT(0, access(temporary_path, F_OK));
}
static void test_unsupported_atomic_publication_retains_source_and_cleans_staging(void) { publication_failure(ENOSYS); }
static void test_unsupported_filesystem_publication_retains_source_and_cleans_staging(void) { publication_failure(EINVAL); }
static void test_publication_io_failure_retains_source_and_cleans_staging(void) { publication_failure(EIO); }
static void test_private_publication_sync_failure_keeps_source_until_retry(void) {
    storage_migration_job_t job;
    uint64_t id = create_job(&job, "move");
    fail_publish_private_sync = true;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_TRUE(publish_private_sync_failed);
    assert_source_location(id);
    assert_bytes(destination_path, payload);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("retry_wait", job.state);
    TEST_ASSERT_NOT_NULL(strstr(job.last_error,
        "Cannot sync private staging directory after publication"));
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(),
        "UPDATE storage_migration_jobs SET next_attempt_at=0;", NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
    assert_bytes(destination_path, payload);
}
static void test_collision_cleanup_failure_never_overwrites_competing_destination(void) {
    storage_migration_job_t job; uint64_t id = create_job(&job, "move");
    replacement_kind = PUBLICATION_CONCURRENT_DATA; armed = fail_part_unlinkat = true;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one()); TEST_ASSERT_TRUE(injected);
    TEST_ASSERT_TRUE(part_unlinkat_failed);
    assert_bytes(destination_path, "concurrent destination data"); assert_source_location(id);
    TEST_ASSERT_NOT_EQUAL_INT(0, access(temporary_path, F_OK));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("failed", job.state);
}
static int artifacts_cleaned(const char *uuid) {
    sqlite3_stmt *statement = NULL;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_prepare_v2(get_db_handle(),
        "SELECT artifacts_cleaned FROM storage_migration_jobs WHERE uuid=?", -1, &statement, NULL));
    sqlite3_bind_text(statement, 1, uuid, -1, SQLITE_TRANSIENT);
    int result = sqlite3_step(statement); int cleaned = result == SQLITE_ROW ? sqlite3_column_int(statement, 0) : -1;
    sqlite3_finalize(statement); TEST_ASSERT_EQUAL_INT(SQLITE_ROW, result); return cleaned;
}
static void assert_cleanup_pending(storage_migration_job_t *job, const char *state) {
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job->uuid, job));
    TEST_ASSERT_EQUAL_STRING(state, job->state); TEST_ASSERT_EQUAL_INT(0, artifacts_cleaned(job->uuid));
    TEST_ASSERT_GREATER_THAN_INT64(0, job->next_attempt_at);
    TEST_ASSERT_TRUE(job->last_error[0] != '\0');
}
static void test_abandoned_cleanup_retains_unowned_symlink(void) {
    storage_migration_job_t job; uint64_t id = create_job(&job, "move");
    TEST_ASSERT_EQUAL_INT(0, ensure_path(destination_path));
    TEST_ASSERT_EQUAL_INT(0, symlink(sentinel, destination_path));
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(0, storage_migration_process_one());
    struct stat info; TEST_ASSERT_EQUAL_INT(0, lstat(destination_path, &info));
    TEST_ASSERT_TRUE(S_ISLNK(info.st_mode)); assert_bytes(sentinel, "sentinel unchanged");
    assert_source_location(id); assert_cleanup_pending(&job, "failed");
}
static void test_cancelled_job_retains_unowned_final_destination(void) {
    storage_migration_job_t job; uint64_t id = create_job(&job, "move");
    put_file(destination_path, "unowned cancelled destination");
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_request_cancel(job.uuid, &job));
    TEST_ASSERT_EQUAL_INT(0, storage_migration_process_one());
    assert_bytes(destination_path, "unowned cancelled destination"); assert_source_location(id);
    assert_cleanup_pending(&job, "cancelled");
}
static void test_cancelled_job_without_artifacts_completes_cleanup(void) {
    storage_migration_job_t job; uint64_t id = create_job(&job, "move");
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_request_cancel(job.uuid, &job));
    TEST_ASSERT_EQUAL_INT(0, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("cancelled", job.state); TEST_ASSERT_EQUAL_INT(1, artifacts_cleaned(job.uuid));
    assert_source_location(id);
}
static void test_matching_bytes_do_not_prove_abandoned_destination_ownership(void) {
    storage_migration_job_t job; uint64_t id = create_job(&job, "move");
    put_file(destination_path, payload);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_request_cancel(job.uuid, &job));
    TEST_ASSERT_EQUAL_INT(0, storage_migration_process_one());
    assert_bytes(destination_path, payload); assert_source_location(id); assert_cleanup_pending(&job, "cancelled");
}
static void test_destination_inspection_error_keeps_cleanup_pending(void) {
    storage_migration_job_t job; uint64_t id = create_job(&job, "move");
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_request_cancel(job.uuid, &job));
    destination_stat_error = EACCES;
    TEST_ASSERT_EQUAL_INT(0, storage_migration_process_one());
    destination_stat_error = 0;
    assert_source_location(id); assert_cleanup_pending(&job, "cancelled");
}
static void test_preexisting_temporary_is_preserved_while_fresh_attempt_succeeds(void) {
    storage_migration_job_t job; uint64_t id = create_job(&job, "move");
    put_file(temporary_path, "preexisting temporary sentinel");
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    assert_bytes(temporary_path, "preexisting temporary sentinel");
    recording_metadata_t recording;
    TEST_ASSERT_EQUAL_INT(0, get_recording_metadata_by_id(id, &recording));
    TEST_ASSERT_EQUAL_STRING(destination_uuid, recording.storage_target_uuid);
    assert_bytes(destination_path, payload);
    TEST_ASSERT_EQUAL_INT(-1, access(source_path, F_OK));
}
static void test_preexisting_temporary_survives_failed_job_and_later_cleanup(void) {
    storage_migration_job_t job; uint64_t id = create_job(&job, "move");
    put_file(temporary_path, "unowned temporary cleanup sentinel");
    put_file(destination_path, "unowned final cleanup sentinel");
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    assert_bytes(temporary_path, "unowned temporary cleanup sentinel");
    assert_source_location(id);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(),
        "UPDATE storage_migration_jobs SET next_attempt_at=0;", NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_INT64(0, job.next_attempt_at);
    TEST_ASSERT_EQUAL_INT(0, storage_migration_process_one());
    assert_bytes(temporary_path, "unowned temporary cleanup sentinel");
    assert_bytes(destination_path, "unowned final cleanup sentinel");
    assert_source_location(id); assert_cleanup_pending(&job, "failed");
}
static void test_failed_publication_cleans_staging_before_retry(void) {
    storage_migration_job_t job; uint64_t id = create_job(&job, "move");
    publication_error = EIO;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    assert_source_location(id);
    TEST_ASSERT_NOT_EQUAL_INT(0, access(temporary_path, F_OK));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("", job.staging_path);
    publication_error = 0;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(),
        "UPDATE storage_migration_jobs SET next_attempt_at=0;", NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_NOT_EQUAL_INT(0, access(temporary_path, F_OK));
    assert_bytes(destination_path, payload);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
}
static void test_published_staging_clear_failure_preserves_source_until_retry(void) {
    storage_migration_job_t job;
    uint64_t id = create_job(&job, "move");
    fail_published_staging_clear = true;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_FALSE(fail_published_staging_clear);
    assert_source_location(id);
    assert_bytes(destination_path, payload);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("retry_wait", job.state);
    TEST_ASSERT_EQUAL_STRING(temporary_path, job.staging_path);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(),
        "UPDATE storage_migration_jobs SET next_attempt_at=0;", NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
    TEST_ASSERT_EQUAL_STRING("", job.staging_path);
    assert_bytes(destination_path, payload);
}
static void test_published_staging_replacement_is_preserved(void) {
    storage_migration_job_t job;
    uint64_t id = create_job(&job, "move");
    replace_published_staging_path = true;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_FALSE(replace_published_staging_path);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
    TEST_ASSERT_EQUAL_STRING("", job.staging_path);
    assert_bytes(destination_path, payload);
    assert_bytes(temporary_path, "unowned staging replacement");
    recording_metadata_t recording;
    TEST_ASSERT_EQUAL_INT(0, get_recording_metadata_by_id(id, &recording));
    TEST_ASSERT_EQUAL_STRING(destination_uuid, recording.storage_target_uuid);
}
static void check_cancelled_job_reclaims_owned_private_staging_entry(bool scoped) {
    storage_migration_job_t job;
    uint64_t id = create_job(&job, "move");
    put_file(temporary_path, payload);
    struct stat staged;
    TEST_ASSERT_EQUAL_INT(0, stat(temporary_path, &staged));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_bind_staging(job.uuid, temporary_path,
                                          (uint64_t)staged.st_dev,
                                          (uint64_t)staged.st_ino));
    char private_dir[MAX_PATH_LENGTH], private_file[MAX_PATH_LENGTH];
    const char *nonce = "11111111-1111-4111-8111-111111111111";
    int length = scoped ?
        snprintf(private_dir, sizeof(private_dir),
            "%s/camera/.migration-reclaim-%s-%s", destination_root, job.uuid, nonce) :
        snprintf(private_dir, sizeof(private_dir),
            "%s/camera/.migration-reclaim-%s", destination_root, nonce);
    TEST_ASSERT_TRUE(length > 0 && (size_t)length < sizeof(private_dir));
    TEST_ASSERT_EQUAL_INT(0, mkdir(private_dir, 0700));
    length = snprintf(private_file, sizeof(private_file), "%s/owned", private_dir);
    TEST_ASSERT_TRUE(length > 0 && (size_t)length < sizeof(private_file));
    TEST_ASSERT_EQUAL_INT(0, rename(temporary_path, private_file));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_request_cancel(job.uuid, &job));
    TEST_ASSERT_EQUAL_INT(0, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("", job.staging_path);
    TEST_ASSERT_NOT_EQUAL_INT(0, access(private_file, F_OK));
    TEST_ASSERT_NOT_EQUAL_INT(0, access(private_dir, F_OK));
    assert_source_location(id);
    assert_bytes(source_path, payload);
}
static void test_cancelled_job_reclaims_legacy_private_staging_entry(void) {
    check_cancelled_job_reclaims_owned_private_staging_entry(false);
}
static void test_cancelled_job_reclaims_scoped_private_staging_entry(void) {
    check_cancelled_job_reclaims_owned_private_staging_entry(true);
}
static void check_many_legacy_reclaim_entries(bool scoped) {
    storage_migration_job_t job;
    uint64_t id = create_job(&job, "move");
    put_file(temporary_path, payload);
    struct stat staged;
    TEST_ASSERT_EQUAL_INT(0, stat(temporary_path, &staged));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_bind_staging(job.uuid, temporary_path,
            (uint64_t)staged.st_dev, (uint64_t)staged.st_ino));
    char private_dir[MAX_PATH_LENGTH], private_file[MAX_PATH_LENGTH];
    for (unsigned int index = 0; index < 130; ++index) {
        TEST_ASSERT_TRUE(snprintf(private_dir, sizeof(private_dir),
            "%s/camera/.migration-reclaim-00000000-0000-4000-8000-%012x",
            destination_root, index) < (int)sizeof(private_dir));
        TEST_ASSERT_EQUAL_INT(0, mkdir(private_dir, 0700));
    }
    TEST_ASSERT_TRUE(snprintf(private_dir, sizeof(private_dir),
        scoped ? "%s/camera/.migration-reclaim-%s-ffffffff-ffff-4fff-8fff-ffffffffffff" :
                 "%s/camera/.migration-reclaim-ffffffff-ffff-4fff-8fff-ffffffffffff",
        destination_root, job.uuid) < (int)sizeof(private_dir));
    TEST_ASSERT_EQUAL_INT(0, mkdir(private_dir, 0700));
    TEST_ASSERT_TRUE(snprintf(private_file, sizeof(private_file), "%s/owned", private_dir)
        < (int)sizeof(private_file));
    TEST_ASSERT_EQUAL_INT(0, rename(temporary_path, private_file));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_request_cancel(job.uuid, &job));
    TEST_ASSERT_EQUAL_INT(0, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    if (scoped) TEST_ASSERT_EQUAL_STRING("", job.staging_path);
    for (int attempt = 0; !scoped && attempt < 3 && job.staging_path[0] != '\0'; ++attempt) {
        TEST_ASSERT_EQUAL_INT(0, sqlite3_exec(get_db_handle(),
            "UPDATE storage_migration_jobs SET next_attempt_at=0 WHERE uuid IN "
            "(SELECT uuid FROM storage_migration_jobs WHERE staging_path<>'');",
            NULL, NULL, NULL));
        TEST_ASSERT_EQUAL_INT(0, storage_migration_process_one());
        TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    }
    TEST_ASSERT_EQUAL_STRING("", job.staging_path);
    TEST_ASSERT_NOT_EQUAL_INT(0, access(private_file, F_OK));
    assert_source_location(id);
}
static void test_scoped_reclaim_precedes_many_legacy_entries(void) {
    check_many_legacy_reclaim_entries(true);
}
static void test_legacy_reclaim_scan_resumes_after_limit(void) {
    check_many_legacy_reclaim_entries(false);
}
static void test_scoped_reclaim_scan_resumes_after_limit_and_long_name(void) {
    storage_migration_job_t job;
    uint64_t id = create_job(&job, "move");
    put_file(temporary_path, payload);
    struct stat staged;
    TEST_ASSERT_EQUAL_INT(0, stat(temporary_path, &staged));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_bind_staging(job.uuid, temporary_path,
            (uint64_t)staged.st_dev, (uint64_t)staged.st_ino));
    char private_dir[MAX_PATH_LENGTH], private_file[MAX_PATH_LENGTH];
    for (unsigned int index = 0; index < 130; ++index) {
        TEST_ASSERT_TRUE(snprintf(private_dir, sizeof(private_dir),
            "%s/camera/.migration-reclaim-%s-00000000-0000-4000-8000-%012x",
            destination_root, job.uuid, index) < (int)sizeof(private_dir));
        TEST_ASSERT_EQUAL_INT(0, mkdir(private_dir, 0700));
    }
    char long_leaf[201];
    int prefix_len = snprintf(long_leaf, sizeof(long_leaf), ".migration-reclaim-%s-0", job.uuid);
    TEST_ASSERT_TRUE(prefix_len > 0 && prefix_len < 200);
    memset(long_leaf + prefix_len, 'a', 200 - (size_t)prefix_len);
    long_leaf[200] = '\0';
    TEST_ASSERT_TRUE(snprintf(private_dir, sizeof(private_dir), "%s/camera/%s",
        destination_root, long_leaf) < (int)sizeof(private_dir));
    TEST_ASSERT_EQUAL_INT(0, mkdir(private_dir, 0700));
    TEST_ASSERT_TRUE(snprintf(private_dir, sizeof(private_dir),
        "%s/camera/.migration-reclaim-%s-ffffffff-ffff-4fff-8fff-ffffffffffff",
        destination_root, job.uuid) < (int)sizeof(private_dir));
    TEST_ASSERT_EQUAL_INT(0, mkdir(private_dir, 0700));
    TEST_ASSERT_TRUE(snprintf(private_file, sizeof(private_file), "%s/owned", private_dir)
        < (int)sizeof(private_file));
    TEST_ASSERT_EQUAL_INT(0, rename(temporary_path, private_file));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_request_cancel(job.uuid, &job));
    TEST_ASSERT_EQUAL_INT(0, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING(temporary_path, job.staging_path);
    TEST_ASSERT_EQUAL_INT(0, sqlite3_exec(get_db_handle(),
        "UPDATE storage_migration_jobs SET next_attempt_at=0 WHERE uuid IN "
        "(SELECT uuid FROM storage_migration_jobs WHERE staging_path<>'');",
        NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(0, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("", job.staging_path);
    TEST_ASSERT_NOT_EQUAL_INT(0, access(private_file, F_OK));
    assert_source_location(id);
}
static void check_cancelled_job_publish_private_entry(bool replacement, bool short_name) {
    storage_migration_job_t job;
    uint64_t id = create_job(&job, "move");
    put_file(temporary_path, payload);
    struct stat staged;
    TEST_ASSERT_EQUAL_INT(0, stat(temporary_path, &staged));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_bind_staging(job.uuid, temporary_path,
            (uint64_t)staged.st_dev, (uint64_t)staged.st_ino));
    if (replacement) {
        char original_path[MAX_PATH_LENGTH];
        TEST_ASSERT_TRUE(snprintf(original_path, sizeof(original_path), "%s.original",
            temporary_path) < (int)sizeof(original_path));
        TEST_ASSERT_EQUAL_INT(0, rename(temporary_path, original_path));
        put_file(temporary_path, "unowned private replacement");
        TEST_ASSERT_EQUAL_INT(0, unlink(original_path));
    }
    char private_dir[MAX_PATH_LENGTH], private_file[MAX_PATH_LENGTH];
    int length = short_name
        ? snprintf(private_dir, sizeof(private_dir),
            "%s/camera/migration-%s.publish-11111111-1111-4111-8111-111111111111",
            destination_root, job.uuid)
        : snprintf(private_dir, sizeof(private_dir),
            "%s/camera/clip.mp4.migration-%s.publish-11111111-1111-4111-8111-111111111111",
            destination_root, job.uuid);
    TEST_ASSERT_TRUE(length > 0 && (size_t)length < sizeof(private_dir));
    TEST_ASSERT_EQUAL_INT(0, mkdir(private_dir, 0700));
    TEST_ASSERT_TRUE(snprintf(private_file, sizeof(private_file), "%s/verified", private_dir)
        < (int)sizeof(private_file));
    TEST_ASSERT_EQUAL_INT(0, rename(temporary_path, private_file));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_request_cancel(job.uuid, &job));
    TEST_ASSERT_EQUAL_INT(0, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_get(job.uuid, &job));
    if (replacement) {
        TEST_ASSERT_EQUAL_STRING(temporary_path, job.staging_path);
        assert_bytes(private_file, "unowned private replacement");
        assert_cleanup_pending(&job, "cancelled");
    } else {
        TEST_ASSERT_EQUAL_STRING("", job.staging_path);
        TEST_ASSERT_NOT_EQUAL_INT(0, access(private_file, F_OK));
        TEST_ASSERT_NOT_EQUAL_INT(0, access(private_dir, F_OK));
    }
    assert_source_location(id);
}
static void test_cancelled_job_reclaims_verified_publish_private_entry(void) {
    check_cancelled_job_publish_private_entry(false, false);
}
static void test_cancelled_job_preserves_publish_private_replacement(void) {
    check_cancelled_job_publish_private_entry(true, false);
}
static void test_cancelled_job_reclaims_short_publish_private_entry(void) {
    check_cancelled_job_publish_private_entry(false, true);
}
static void test_cancelled_job_preserves_short_publish_private_replacement(void) {
    check_cancelled_job_publish_private_entry(true, true);
}
static void check_empty_scoped_reclaim_does_not_hide_owned_staging(bool owned_in_a) {
    storage_migration_job_t job;
    uint64_t id = create_job(&job, "move");
    put_file(temporary_path, payload);
    struct stat staged;
    TEST_ASSERT_EQUAL_INT(0, stat(temporary_path, &staged));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_bind_staging(job.uuid, temporary_path,
            (uint64_t)staged.st_dev, (uint64_t)staged.st_ino));
    char dir_a[MAX_PATH_LENGTH], dir_b[MAX_PATH_LENGTH], owned_file[MAX_PATH_LENGTH];
    TEST_ASSERT_TRUE(snprintf(dir_a, sizeof(dir_a),
        "%s/camera/.migration-reclaim-%s-11111111-1111-4111-8111-111111111111",
        destination_root, job.uuid) < (int)sizeof(dir_a));
    TEST_ASSERT_TRUE(snprintf(dir_b, sizeof(dir_b),
        "%s/camera/.migration-reclaim-%s-22222222-2222-4222-8222-222222222222",
        destination_root, job.uuid) < (int)sizeof(dir_b));
    TEST_ASSERT_EQUAL_INT(0, mkdir(dir_a, 0700));
    TEST_ASSERT_EQUAL_INT(0, mkdir(dir_b, 0700));
    TEST_ASSERT_TRUE(snprintf(owned_file, sizeof(owned_file), "%s/owned",
        owned_in_a ? dir_a : dir_b)
        < (int)sizeof(owned_file));
    TEST_ASSERT_EQUAL_INT(0, rename(temporary_path, owned_file));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_request_cancel(job.uuid, &job));
    TEST_ASSERT_EQUAL_INT(0, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("", job.staging_path);
    /* The other empty scoped directory may remain after recovery. */
    if (access(dir_a, F_OK) == 0) TEST_ASSERT_EQUAL_INT(0, rmdir(dir_a));
    if (access(dir_b, F_OK) == 0) TEST_ASSERT_EQUAL_INT(0, rmdir(dir_b));
    TEST_ASSERT_NOT_EQUAL_INT(0, access(owned_file, F_OK));
    assert_source_location(id);
}
static void test_owned_staging_in_scoped_directory_b(void) {
    check_empty_scoped_reclaim_does_not_hide_owned_staging(false);
}
static void test_owned_staging_in_scoped_directory_a(void) {
    check_empty_scoped_reclaim_does_not_hide_owned_staging(true);
}
static void test_staging_cleanup_retries_after_directory_sync_failure(void) {
    storage_migration_job_t job;
    uint64_t id = create_job(&job, "move");
    put_file(temporary_path, payload);
    struct stat staged;
    TEST_ASSERT_EQUAL_INT(0, stat(temporary_path, &staged));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_bind_staging(job.uuid, temporary_path,
            (uint64_t)staged.st_dev, (uint64_t)staged.st_ino));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_request_cancel(job.uuid, &job));
    fail_staging_directory_sync = true;
    staging_directory_sync_failed = false;
    TEST_ASSERT_EQUAL_INT(0, storage_migration_process_one());
    TEST_ASSERT_TRUE(staging_directory_sync_failed);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING(temporary_path, job.staging_path);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(),
        "UPDATE storage_migration_jobs SET next_attempt_at=0;", NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(0, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("", job.staging_path);
    TEST_ASSERT_NOT_EQUAL_INT(0, access(temporary_path, F_OK));
    assert_source_location(id);
}
static void test_preexisting_temporary_symlink_and_target_survive(void) {
    storage_migration_job_t job; create_job(&job, "copy");
    TEST_ASSERT_EQUAL_INT(0, ensure_path(temporary_path));
    TEST_ASSERT_EQUAL_INT(0, symlink(sentinel, temporary_path));
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    assert_bytes(sentinel, "sentinel unchanged"); assert_bytes(destination_path, payload);
    struct stat info; TEST_ASSERT_EQUAL_INT(0, lstat(temporary_path, &info));
    TEST_ASSERT_TRUE(S_ISLNK(info.st_mode));
}
static void test_fresh_attempt_without_legacy_name_keeps_cleanup_pending(void) {
    storage_migration_job_t job; uint64_t id = create_job(&job, "move");
    char fresh[MAX_PATH_LENGTH];
    int length = snprintf(fresh, sizeof(fresh), "%s/camera/.migration-%s.%s.part", destination_root,
                          job.uuid, "11111111-1111-4111-8111-111111111111");
    TEST_ASSERT_TRUE(length > 0 && (size_t)length < sizeof(fresh));
    put_file(fresh, "unowned fresh attempt");
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_request_cancel(job.uuid, &job));
    TEST_ASSERT_EQUAL_INT(0, storage_migration_process_one());
    assert_bytes(fresh, "unowned fresh attempt"); assert_source_location(id);
    TEST_ASSERT_EQUAL_INT(-1, access(temporary_path, F_OK));
    assert_cleanup_pending(&job, "cancelled");
}
static void test_quarantine_unsupported_retains_source_and_removes_temporary(void) {
    storage_migration_job_t job; create_job(&job, "move");
    quarantine_error = ENOSYS;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("retry_wait", job.state);
    TEST_ASSERT_NOT_EQUAL_INT(0, access(temporary_path, F_OK));
    assert_bytes(source_path, payload);
    TEST_ASSERT_EQUAL_INT(-1, access(destination_path, F_OK));
}
static void test_post_publication_substitution_is_rejected_before_commit(void) {
    storage_migration_job_t job; uint64_t id = create_job(&job, "move");
    committing_replacement = 1;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    assert_source_location(id); assert_bytes(verified_part, payload);
    assert_bytes(destination_path, "substituted published destination");
}
static void test_restore_collision_retains_private_entry_and_cleanup_debt(void) {
    storage_migration_job_t job; uint64_t id = create_job(&job, "move");
    replacement_kind = PUBLICATION_REPLACE_STAGING; armed = restore_collision = true;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    assert_source_location(id); assert_bytes(verified_part, payload);
    assert_bytes(temporary_path, "restore collision sentinel");
    assert_bytes(private_artifact, "unverified replacement data");
    TEST_ASSERT_EQUAL_INT(0, unlink(temporary_path)); /* Remove only test-created sentinel. */
    TEST_ASSERT_EQUAL_INT(0, storage_migration_process_one());
    assert_bytes(private_artifact, "unverified replacement data");
    assert_cleanup_pending(&job, "failed");
}
static void test_failed_commit_does_not_unlink_substituted_destination(void) {
    storage_migration_job_t job; uint64_t id = create_job(&job, "move");
    commit_failure_replacement = true;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    assert_source_location(id); assert_bytes(verified_part, payload);
    assert_bytes(destination_path, "failed commit substitution sentinel");
}
static void test_cancelled_publication_does_not_unlink_substituted_destination(void) {
    storage_migration_job_t job; uint64_t id = create_job(&job, "move");
    cancel_after_publication = true;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    assert_source_location(id); assert_bytes(verified_part, payload);
    assert_bytes(destination_path, "cancelled substitution sentinel");
    TEST_ASSERT_EQUAL_INT(0, storage_migration_process_one());
    assert_cleanup_pending(&job, "cancelled");
}
static void test_verified_temporary_read_error_is_retryable(void) {
    storage_migration_job_t job; uint64_t id = create_job(&job, "move");
    fail_verified_rehash_read = true;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_TRUE(verified_rehash_read_failed);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("retry_wait", job.state);
    assert_source_location(id);
    assert_bytes(source_path, payload);
    TEST_ASSERT_EQUAL_INT(-1, access(destination_path, F_OK));
}

static void test_modified_verified_inode_is_rejected(void) {
    storage_migration_job_t job; uint64_t id = create_job(&job, "move");
    replacement_kind = PUBLICATION_MODIFY_VERIFIED_INODE; armed = true;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one()); TEST_ASSERT_TRUE(injected);
    assert_source_location(id); TEST_ASSERT_NOT_EQUAL_INT(0, access(temporary_path, F_OK));
    TEST_ASSERT_EQUAL_INT(-1, access(destination_path, F_OK));
}
static void test_same_length_modified_verified_inode_is_rejected(void) {
    storage_migration_job_t job; uint64_t id = create_job(&job, "move");
    replacement_kind = PUBLICATION_CHANGE_PAYLOAD_CASE; armed = true;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one()); TEST_ASSERT_TRUE(injected);
    assert_source_location(id); TEST_ASSERT_NOT_EQUAL_INT(0, access(temporary_path, F_OK));
    TEST_ASSERT_EQUAL_INT(-1, access(destination_path, F_OK));
}
static void test_published_content_mutation_blocks_catalog_commit(void) {
    storage_migration_job_t job; uint64_t id = create_job(&job, "move");
    mutate_published_after_sync = true;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_TRUE(published_mutated);
    assert_source_location(id);
    assert_bytes(source_path, payload);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_TRUE(strcmp(job.state, "completed") != 0);
}
static void test_parent_replacement_with_same_file_inode_is_rejected(void) {
    storage_migration_job_t job; uint64_t id = create_job(&job, "move");
    committing_replacement = 2;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    assert_source_location(id); assert_bytes(destination_path, payload);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("failed", job.state);
}

static int timed_join_thread(pthread_t thread, time_t timeout_seconds) {
    struct timespec deadline;
    if (clock_gettime(CLOCK_REALTIME, &deadline) != 0) {
        return errno;
    }
    deadline.tv_sec += timeout_seconds;
    return pthread_timedjoin_np(thread, NULL, &deadline);
}

static void join_thread_or_terminate(pthread_t thread, const char *context) {
    int join_result = timed_join_thread(thread, 5);
    if (join_result != 0) {
        fprintf(stderr, "Migration worker join failed in %s (error %d)\n",
                context, join_result);
        fflush(stderr);
        _Exit(EXIT_FAILURE);
    }
}

static void test_worker_start_waits_for_shutdown_join(void) {
    TEST_ASSERT_EQUAL_INT(0, storage_migration_worker_start());
    pthread_mutex_lock(&join_gate_mutex);
    hold_worker_join = true;
    worker_join_entered = false;
    pthread_mutex_unlock(&join_gate_mutex);
    atomic_store(&concurrent_start_returned, false);
    atomic_store(&concurrent_start_waiting, false);
    atomic_store(&concurrent_start_result, -1);
    pthread_t stopper, starter;
    int stopper_create_result = pthread_create(&stopper, NULL, stop_worker_on_thread, NULL);
    if (stopper_create_result != 0) {
        pthread_mutex_lock(&join_gate_mutex);
        hold_worker_join = false;
        pthread_cond_broadcast(&join_gate_condition);
        pthread_mutex_unlock(&join_gate_mutex);
        storage_migration_worker_shutdown();
        TEST_FAIL_MESSAGE("Failed to create stopper thread");
    }
    pthread_mutex_lock(&join_gate_mutex);
    struct timespec deadline;
    clock_gettime(CLOCK_REALTIME, &deadline);
    deadline.tv_sec += 5;
    while (!worker_join_entered &&
           pthread_cond_timedwait(&join_gate_condition, &join_gate_mutex, &deadline) == 0) {}
    bool joined_gate = worker_join_entered;
    pthread_mutex_unlock(&join_gate_mutex);
    if (!joined_gate) {
        pthread_mutex_lock(&join_gate_mutex);
        hold_worker_join = false;
        pthread_cond_broadcast(&join_gate_condition);
        pthread_mutex_unlock(&join_gate_mutex);
        join_thread_or_terminate(stopper, "shutdown timeout cleanup");
        TEST_FAIL_MESSAGE("Migration shutdown did not reach pthread_join");
    }
    int starter_create_result = pthread_create(&starter, NULL, start_worker_on_thread, NULL);
    if (starter_create_result != 0) {
        pthread_mutex_lock(&join_gate_mutex);
        hold_worker_join = false;
        pthread_cond_broadcast(&join_gate_condition);
        pthread_mutex_unlock(&join_gate_mutex);
        join_thread_or_terminate(stopper, "starter creation failure cleanup");
        storage_migration_worker_shutdown();
        TEST_ASSERT_EQUAL_INT(0, starter_create_result);
    }
    struct timespec wait_start_deadline;
    clock_gettime(CLOCK_REALTIME, &wait_start_deadline);
    wait_start_deadline.tv_sec += 5;
    while (!atomic_load(&concurrent_start_waiting)) {
        struct timespec now;
        clock_gettime(CLOCK_REALTIME, &now);
        if (now.tv_sec > wait_start_deadline.tv_sec ||
            (now.tv_sec == wait_start_deadline.tv_sec && now.tv_nsec >= wait_start_deadline.tv_nsec)) {
            break;
        }
        struct timespec pause = {.tv_nsec = 1000000};
        nanosleep(&pause, NULL);
    }
    bool starter_waited_for_join = atomic_load(&concurrent_start_waiting);
    bool starter_returned_while_join_held = atomic_load(&concurrent_start_returned);
    pthread_mutex_lock(&join_gate_mutex);
    hold_worker_join = false;
    pthread_cond_broadcast(&join_gate_condition);
    pthread_mutex_unlock(&join_gate_mutex);
    int stopper_join_result = timed_join_thread(stopper, 5);
    int starter_join_result = timed_join_thread(starter, 5);
    if (stopper_join_result != 0 || starter_join_result != 0) {
        /* Shutdown may itself wait on one of these stuck threads. End this
         * test process promptly so a regression cannot hang the suite. */
        fprintf(stderr, "Migration worker join failed: stopper=%d starter=%d\n",
                stopper_join_result, starter_join_result);
        fflush(stderr);
        _Exit(EXIT_FAILURE);
    }
    storage_migration_worker_shutdown();
    TEST_ASSERT_TRUE_MESSAGE(starter_waited_for_join,
                             "Starter did not enter the worker condition wait");
    TEST_ASSERT_FALSE_MESSAGE(starter_returned_while_join_held,
                              "Starter returned before shutdown joined the previous worker");
    TEST_ASSERT_TRUE(atomic_load(&concurrent_start_returned));
    TEST_ASSERT_EQUAL_INT(0, atomic_load(&concurrent_start_result));
}
static int exercise_maintenance_worker(void) {
    atomic_store(&maintenance_calls, 0);
    if (storage_migration_worker_start() != 0) return 2;
    for (int attempt = 0; attempt < 200 && atomic_load(&maintenance_calls) == 0; ++attempt) {
        struct timespec pause = {.tv_nsec = 10000000};
        nanosleep(&pause, NULL);
    }
    bool ran = atomic_load(&maintenance_calls) > 0;
    storage_migration_worker_shutdown();
    return ran ? 0 : 3;
}
static void test_maintenance_worker_runs_after_start(void) {
    const int timeout_seconds = 5;
    pid_t pid = fork();
    TEST_ASSERT_TRUE_MESSAGE(pid >= 0, "fork failed for maintenance worker timeout wrapper");
    if (pid == 0) _exit(exercise_maintenance_worker());

    int status = 0;
    bool finished = false;
    for (int i = 0; i < timeout_seconds * 10; ++i) {
        pid_t waited = waitpid(pid, &status, WNOHANG);
        if (waited < 0) {
            kill(pid, SIGKILL);
            (void)waitpid(pid, &status, 0);
            TEST_FAIL_MESSAGE("waitpid failed for maintenance worker");
        }
        if (waited == pid) {
            finished = true;
            break;
        }
        struct timespec pause = {.tv_nsec = 100000000};
        nanosleep(&pause, NULL);
    }

    if (!finished) {
        kill(pid, SIGKILL);
        (void)waitpid(pid, &status, 0);
        TEST_FAIL_MESSAGE("Maintenance worker start or shutdown timed out");
    }

    TEST_ASSERT_TRUE_MESSAGE(WIFEXITED(status), "maintenance worker subprocess did not exit normally");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, WEXITSTATUS(status), "maintenance worker subprocess reported failure");
}
int main(void) {
    strcpy(root, "/tmp/lightnvr-storage-migration-publication-XXXXXX"); if (!mkdtemp(root)) return 2;
    snprintf(source_root, sizeof(source_root), "%s/source", root);
    snprintf(destination_root, sizeof(destination_root), "%s/destination", root);
    snprintf(db_path, sizeof(db_path), "%s/database.sqlite", root);
    snprintf(relocated_parent, sizeof(relocated_parent), "%s/relocated-parent", root);
    snprintf(source_path, sizeof(source_path), "%s/camera/clip.mp4", source_root);
    snprintf(destination_path, sizeof(destination_path), "%s/camera/clip.mp4", destination_root);
    snprintf(sentinel, sizeof(sentinel), "%s/sentinel", root);
    snprintf(verified_part, sizeof(verified_part), "%s/verified-part", root);
    load_default_config(&g_config);
    if (init_database_ex(db_path, DB_INIT_NO_BACKUP) != 0) { free(g_config.streams); remove_owned_tree(root); return 2; }
    UNITY_BEGIN();
    RUN_TEST(test_normal_move_commits_verified_destination_and_removes_source);
    RUN_TEST(test_missing_verified_source_reports_no_removal);
    RUN_TEST(test_source_replaced_after_commit_is_retained);
    RUN_TEST(test_source_path_replaced_after_commit_is_retained);
    RUN_TEST(test_recording_deletion_retains_replacement_source);
    RUN_TEST(test_deletion_ledger_retries_restored_verified_source);
    RUN_TEST(test_recording_deletion_retains_unowned_destination);
    RUN_TEST(test_same_bytes_source_replacement_is_retained);
    RUN_TEST(test_source_path_reused_during_cleanup_is_preserved);
    RUN_TEST(test_destination_replaced_during_source_cleanup_retains_source);
    RUN_TEST(test_same_bytes_destination_replaced_after_commit_retains_source);
    RUN_TEST(test_destination_preverification_stat_failure_is_retryable);
    RUN_TEST(test_transient_staging_stat_failure_is_retried);
    RUN_TEST(test_destination_postverification_stat_failure_is_retryable);
    RUN_TEST(test_source_already_removed_after_commit_completes_cleanup);
    RUN_TEST(test_missing_source_cleanup_retries_parent_sync_failure);
    RUN_TEST(test_staged_source_missing_at_path_remains_pending);
    RUN_TEST(test_restored_source_identity_allows_cleanup_retry);
    RUN_TEST(test_normal_copy_keeps_source_and_verified_replica);
    RUN_TEST(test_regular_destination_appearing_after_check_is_not_overwritten);
    RUN_TEST(test_symlink_destination_appearing_after_check_is_retained);
    RUN_TEST(test_existing_collision_survives_later_abandoned_cleanup);
    RUN_TEST(test_replaced_source_before_copy_open_is_rejected);
    RUN_TEST(test_replaced_source_before_existing_destination_hash_is_rejected);
    RUN_TEST(test_bound_source_mutation_during_hash_is_rejected);
    RUN_TEST(test_copy_source_mutation_during_hash_is_rejected);
    RUN_TEST(test_existing_destination_posthash_stat_failure_is_retryable);
    RUN_TEST(test_matching_existing_destination_commits_without_replacing_it);
    RUN_TEST(test_existing_destination_file_sync_failure_is_retryable);
    RUN_TEST(test_existing_destination_parent_sync_failure_is_retryable);
    RUN_TEST(test_matching_existing_destination_substitution_blocks_commit);
    RUN_TEST(test_matching_destination_replaced_with_symlink_during_bind);
    RUN_TEST(test_matching_destination_mutated_during_bind);
    RUN_TEST(test_matching_destination_replaced_after_hash);
    RUN_TEST(test_unverified_temporary_replacement_is_not_committed);
    RUN_TEST(test_unavailable_registered_source_preserves_metadata_and_bytes);
    RUN_TEST(test_unsupported_atomic_publication_retains_source_and_cleans_staging);
    RUN_TEST(test_unsupported_filesystem_publication_retains_source_and_cleans_staging);
    RUN_TEST(test_publication_io_failure_retains_source_and_cleans_staging);
    RUN_TEST(test_private_publication_sync_failure_keeps_source_until_retry);
    RUN_TEST(test_collision_cleanup_failure_never_overwrites_competing_destination);
    RUN_TEST(test_abandoned_cleanup_retains_unowned_symlink);
    RUN_TEST(test_cancelled_job_retains_unowned_final_destination);
    RUN_TEST(test_cancelled_job_without_artifacts_completes_cleanup);
    RUN_TEST(test_matching_bytes_do_not_prove_abandoned_destination_ownership);
    RUN_TEST(test_destination_inspection_error_keeps_cleanup_pending);
    RUN_TEST(test_preexisting_temporary_is_preserved_while_fresh_attempt_succeeds);
    RUN_TEST(test_preexisting_temporary_survives_failed_job_and_later_cleanup);
    RUN_TEST(test_failed_publication_cleans_staging_before_retry);
    RUN_TEST(test_published_staging_clear_failure_preserves_source_until_retry);
    RUN_TEST(test_published_staging_replacement_is_preserved);
    RUN_TEST(test_cancelled_job_reclaims_legacy_private_staging_entry);
    RUN_TEST(test_cancelled_job_reclaims_scoped_private_staging_entry);
    RUN_TEST(test_scoped_reclaim_precedes_many_legacy_entries);
    RUN_TEST(test_legacy_reclaim_scan_resumes_after_limit);
    RUN_TEST(test_scoped_reclaim_scan_resumes_after_limit_and_long_name);
    RUN_TEST(test_cancelled_job_reclaims_verified_publish_private_entry);
    RUN_TEST(test_cancelled_job_preserves_publish_private_replacement);
    RUN_TEST(test_cancelled_job_reclaims_short_publish_private_entry);
    RUN_TEST(test_cancelled_job_preserves_short_publish_private_replacement);
    RUN_TEST(test_owned_staging_in_scoped_directory_b);
    RUN_TEST(test_owned_staging_in_scoped_directory_a);
    RUN_TEST(test_staging_cleanup_retries_after_directory_sync_failure);
    RUN_TEST(test_preexisting_temporary_symlink_and_target_survive);
    RUN_TEST(test_fresh_attempt_without_legacy_name_keeps_cleanup_pending);
    RUN_TEST(test_quarantine_unsupported_retains_source_and_removes_temporary);
    RUN_TEST(test_post_publication_substitution_is_rejected_before_commit);
    RUN_TEST(test_restore_collision_retains_private_entry_and_cleanup_debt);
    RUN_TEST(test_failed_commit_does_not_unlink_substituted_destination);
    RUN_TEST(test_cancelled_publication_does_not_unlink_substituted_destination);
    RUN_TEST(test_verified_temporary_read_error_is_retryable);
    RUN_TEST(test_modified_verified_inode_is_rejected);
    RUN_TEST(test_same_length_modified_verified_inode_is_rejected);
    RUN_TEST(test_published_content_mutation_blocks_catalog_commit);
    RUN_TEST(test_source_changed_during_destination_check_is_retained);
    RUN_TEST(test_restored_source_sync_failure_reports_new_identity);
    RUN_TEST(test_restored_source_sync_failure_refreshes_migration_identity);
    RUN_TEST(test_restored_source_refresh_failure_is_retryable);
    RUN_TEST(test_restored_source_sync_and_refresh_failure_is_retryable);
    RUN_TEST(test_restore_marker_fifo_is_rejected_without_blocking);
    RUN_TEST(test_parent_replacement_with_same_file_inode_is_rejected);
    RUN_TEST(test_worker_start_waits_for_shutdown_join);
    RUN_TEST(test_maintenance_worker_runs_after_start);
    int result = UNITY_END(); shutdown_database(); free(g_config.streams); g_config.streams = NULL;
    remove_owned_tree(root); return result;
}
