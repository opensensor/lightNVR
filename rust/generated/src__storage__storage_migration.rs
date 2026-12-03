use ::f128;
use ::libc;
unsafe extern "C" {
    pub type __dirstream;
    pub type sqlite3_stmt;
    pub type sqlite3;
    unsafe fn lightnvr_uuid_is_valid(value: *const ::core::ffi::c_char) -> bool;
    unsafe fn lightnvr_uuid_generate_v4(output: *mut ::core::ffi::c_char) -> ::core::ffi::c_int;
    unsafe fn db_storage_target_count() -> ::core::ffi::c_int;
    unsafe fn db_storage_target_list(
        targets: *mut storage_target_t,
        max_count: ::core::ffi::c_int,
    ) -> ::core::ffi::c_int;
    unsafe fn db_storage_target_get(
        uuid: *const ::core::ffi::c_char,
        target: *mut storage_target_t,
    ) -> db_storage_target_result_t;
    unsafe fn db_storage_target_resolve_path(
        target_uuid: *const ::core::ffi::c_char,
        object_key: *const ::core::ffi::c_char,
        absolute_path: *mut ::core::ffi::c_char,
    ) -> ::core::ffi::c_int;
    unsafe fn db_storage_target_mount_guard_active(target: *const storage_target_t) -> bool;
    unsafe fn db_storage_migration_get(
        uuid: *const ::core::ffi::c_char,
        job: *mut storage_migration_job_t,
    ) -> db_storage_migration_result_t;
    unsafe fn db_storage_migration_claim_due(
        job: *mut storage_migration_job_t,
    ) -> ::core::ffi::c_int;
    unsafe fn db_storage_migration_claim_interrupted(
        job: *mut storage_migration_job_t,
    ) -> ::core::ffi::c_int;
    unsafe fn db_storage_migration_bind_source_identity(
        uuid: *const ::core::ffi::c_char,
        dev: uint64_t,
        ino: uint64_t,
        ctime_sec: int64_t,
        ctime_nsec: int64_t,
        job: *mut storage_migration_job_t,
    ) -> db_storage_migration_result_t;
    unsafe fn db_storage_migration_bind_source_etag(
        uuid: *const ::core::ffi::c_char,
        etag: *const ::core::ffi::c_char,
        job: *mut storage_migration_job_t,
    ) -> db_storage_migration_result_t;
    unsafe fn db_storage_migration_bind_staging(
        uuid: *const ::core::ffi::c_char,
        path: *const ::core::ffi::c_char,
        dev: uint64_t,
        ino: uint64_t,
    ) -> db_storage_migration_result_t;
    unsafe fn db_storage_migration_clear_staging(
        uuid: *const ::core::ffi::c_char,
        path: *const ::core::ffi::c_char,
        dev: uint64_t,
        ino: uint64_t,
    ) -> db_storage_migration_result_t;
    unsafe fn db_storage_migration_legacy_scan_cursor(
        job: *const storage_migration_job_t,
        next: *const ::core::ffi::c_char,
        cursor: *mut ::core::ffi::c_char,
    ) -> db_storage_migration_result_t;
    unsafe fn db_storage_migration_refresh_source_ctime(
        job: *const storage_migration_job_t,
        ctime_sec: int64_t,
        ctime_nsec: int64_t,
    ) -> db_storage_migration_result_t;
    unsafe fn db_storage_migration_update_progress(
        uuid: *const ::core::ffi::c_char,
        state: *const ::core::ffi::c_char,
        bytes_copied: uint64_t,
        bytes_total: uint64_t,
    ) -> db_storage_migration_result_t;
    unsafe fn db_storage_migration_record_failure(
        job: *const storage_migration_job_t,
        error: *const ::core::ffi::c_char,
        retryable: bool,
    ) -> db_storage_migration_result_t;
    unsafe fn db_storage_migration_defer_source(
        uuid: *const ::core::ffi::c_char,
    ) -> db_storage_migration_result_t;
    unsafe fn db_storage_migration_commit_location(
        job: *const storage_migration_job_t,
        destination_path: *const ::core::ffi::c_char,
        checksum: *const ::core::ffi::c_char,
    ) -> db_storage_migration_result_t;
    unsafe fn db_storage_migration_complete_cleanup(
        uuid: *const ::core::ffi::c_char,
    ) -> db_storage_migration_result_t;
    unsafe fn db_storage_migration_defer_cleanup(
        job: *const storage_migration_job_t,
        error: *const ::core::ffi::c_char,
    ) -> db_storage_migration_result_t;
    unsafe fn db_storage_migration_commit_copy(
        job: *const storage_migration_job_t,
        checksum: *const ::core::ffi::c_char,
    ) -> db_storage_migration_result_t;
    unsafe fn db_storage_migration_mark_cancelled(
        uuid: *const ::core::ffi::c_char,
        job: *mut storage_migration_job_t,
    ) -> db_storage_migration_result_t;
    unsafe fn db_storage_migration_cancel_requested(uuid: *const ::core::ffi::c_char) -> bool;
    unsafe fn __errno_location() -> *mut ::core::ffi::c_int;
    unsafe fn closedir(__dirp: *mut DIR) -> ::core::ffi::c_int;
    unsafe fn opendir(__name: *const ::core::ffi::c_char) -> *mut DIR;
    unsafe fn fdopendir(__fd: ::core::ffi::c_int) -> *mut DIR;
    unsafe fn readdir(__dirp: *mut DIR) -> *mut dirent;
    unsafe fn rewinddir(__dirp: *mut DIR);
    unsafe fn open(
        __file: *const ::core::ffi::c_char,
        __oflag: ::core::ffi::c_int,
        ...
    ) -> ::core::ffi::c_int;
    unsafe fn openat(
        __fd: ::core::ffi::c_int,
        __file: *const ::core::ffi::c_char,
        __oflag: ::core::ffi::c_int,
        ...
    ) -> ::core::ffi::c_int;
    unsafe fn dirname(__path: *mut ::core::ffi::c_char) -> *mut ::core::ffi::c_char;
    unsafe fn mbedtls_sha256_init(ctx: *mut mbedtls_sha256_context);
    unsafe fn mbedtls_sha256_free(ctx: *mut mbedtls_sha256_context);
    unsafe fn mbedtls_sha256_starts(
        ctx: *mut mbedtls_sha256_context,
        is224: ::core::ffi::c_int,
    ) -> ::core::ffi::c_int;
    unsafe fn mbedtls_sha256_update(
        ctx: *mut mbedtls_sha256_context,
        input: *const ::core::ffi::c_uchar,
        ilen: size_t,
    ) -> ::core::ffi::c_int;
    unsafe fn mbedtls_sha256_finish(
        ctx: *mut mbedtls_sha256_context,
        output: *mut ::core::ffi::c_uchar,
    ) -> ::core::ffi::c_int;
    unsafe fn time(__timer: *mut time_t) -> time_t;
    unsafe fn nanosleep(
        __requested_time: *const timespec,
        __remaining: *mut timespec,
    ) -> ::core::ffi::c_int;
    unsafe fn clock_gettime(__clock_id: clockid_t, __tp: *mut timespec) -> ::core::ffi::c_int;
    unsafe fn pthread_create(
        __newthread: *mut pthread_t,
        __attr: *const pthread_attr_t,
        __start_routine: Option<
            unsafe extern "C" fn(*mut ::core::ffi::c_void) -> *mut ::core::ffi::c_void,
        >,
        __arg: *mut ::core::ffi::c_void,
    ) -> ::core::ffi::c_int;
    unsafe fn pthread_join(
        __th: pthread_t,
        __thread_return: *mut *mut ::core::ffi::c_void,
    ) -> ::core::ffi::c_int;
    unsafe fn pthread_mutex_trylock(__mutex: *mut pthread_mutex_t) -> ::core::ffi::c_int;
    unsafe fn pthread_mutex_lock(__mutex: *mut pthread_mutex_t) -> ::core::ffi::c_int;
    unsafe fn pthread_mutex_unlock(__mutex: *mut pthread_mutex_t) -> ::core::ffi::c_int;
    unsafe fn pthread_cond_broadcast(__cond: *mut pthread_cond_t) -> ::core::ffi::c_int;
    unsafe fn pthread_cond_wait(
        __cond: *mut pthread_cond_t,
        __mutex: *mut pthread_mutex_t,
    ) -> ::core::ffi::c_int;
    unsafe fn pthread_cond_timedwait(
        __cond: *mut pthread_cond_t,
        __mutex: *mut pthread_mutex_t,
        __abstime: *const timespec,
    ) -> ::core::ffi::c_int;
    unsafe fn snprintf(
        __s: *mut ::core::ffi::c_char,
        __maxlen: size_t,
        __format: *const ::core::ffi::c_char,
        ...
    ) -> ::core::ffi::c_int;
    unsafe fn flock(
        __fd: ::core::ffi::c_int,
        __operation: ::core::ffi::c_int,
    ) -> ::core::ffi::c_int;
    unsafe fn fstat(__fd: ::core::ffi::c_int, __buf: *mut stat) -> ::core::ffi::c_int;
    unsafe fn fstatat(
        __fd: ::core::ffi::c_int,
        __file: *const ::core::ffi::c_char,
        __buf: *mut stat,
        __flag: ::core::ffi::c_int,
    ) -> ::core::ffi::c_int;
    unsafe fn lstat(__file: *const ::core::ffi::c_char, __buf: *mut stat) -> ::core::ffi::c_int;
    unsafe fn mkdirat(
        __fd: ::core::ffi::c_int,
        __path: *const ::core::ffi::c_char,
        __mode: __mode_t,
    ) -> ::core::ffi::c_int;
    unsafe fn lseek(
        __fd: ::core::ffi::c_int,
        __offset: __off_t,
        __whence: ::core::ffi::c_int,
    ) -> __off_t;
    unsafe fn close(__fd: ::core::ffi::c_int) -> ::core::ffi::c_int;
    unsafe fn read(
        __fd: ::core::ffi::c_int,
        __buf: *mut ::core::ffi::c_void,
        __nbytes: size_t,
    ) -> ssize_t;
    unsafe fn write(
        __fd: ::core::ffi::c_int,
        __buf: *const ::core::ffi::c_void,
        __n: size_t,
    ) -> ssize_t;
    unsafe fn dup(__fd: ::core::ffi::c_int) -> ::core::ffi::c_int;
    unsafe fn geteuid() -> __uid_t;
    unsafe fn unlinkat(
        __fd: ::core::ffi::c_int,
        __name: *const ::core::ffi::c_char,
        __flag: ::core::ffi::c_int,
    ) -> ::core::ffi::c_int;
    unsafe fn fsync(__fd: ::core::ffi::c_int) -> ::core::ffi::c_int;
    unsafe fn syscall(__sysno: ::core::ffi::c_long, ...) -> ::core::ffi::c_long;
    unsafe fn _log_message_ctx(
        level: log_level_t,
        component: *const ::core::ffi::c_char,
        stream: *const ::core::ffi::c_char,
        format: *const ::core::ffi::c_char,
        ...
    );
    unsafe fn log_set_thread_context(
        component: *const ::core::ffi::c_char,
        stream_name: *const ::core::ffi::c_char,
    );
    unsafe fn ensure_path(path: *const ::core::ffi::c_char) -> ::core::ffi::c_int;
    unsafe fn db_storage_lifecycle_schedule(max_jobs: ::core::ffi::c_int) -> ::core::ffi::c_int;
    unsafe fn db_storage_lifecycle_expire(max_recordings: ::core::ffi::c_int)
    -> ::core::ffi::c_int;
    unsafe fn db_storage_lifecycle_enforce_archive_budgets(
        max_recordings: ::core::ffi::c_int,
    ) -> ::core::ffi::c_int;
    unsafe fn db_storage_lifecycle_reconcile() -> ::core::ffi::c_int;
    unsafe fn sqlite3_exec(
        _: *mut sqlite3,
        sql: *const ::core::ffi::c_char,
        callback: Option<
            unsafe extern "C" fn(
                *mut ::core::ffi::c_void,
                ::core::ffi::c_int,
                *mut *mut ::core::ffi::c_char,
                *mut *mut ::core::ffi::c_char,
            ) -> ::core::ffi::c_int,
        >,
        _: *mut ::core::ffi::c_void,
        errmsg: *mut *mut ::core::ffi::c_char,
    ) -> ::core::ffi::c_int;
    unsafe fn sqlite3_prepare_v2(
        db: *mut sqlite3,
        zSql: *const ::core::ffi::c_char,
        nByte: ::core::ffi::c_int,
        ppStmt: *mut *mut sqlite3_stmt,
        pzTail: *mut *const ::core::ffi::c_char,
    ) -> ::core::ffi::c_int;
    unsafe fn sqlite3_bind_int64(
        _: *mut sqlite3_stmt,
        _: ::core::ffi::c_int,
        _: sqlite3_int64,
    ) -> ::core::ffi::c_int;
    unsafe fn sqlite3_bind_text(
        _: *mut sqlite3_stmt,
        _: ::core::ffi::c_int,
        _: *const ::core::ffi::c_char,
        _: ::core::ffi::c_int,
        _: Option<unsafe extern "C" fn(*mut ::core::ffi::c_void) -> ()>,
    ) -> ::core::ffi::c_int;
    unsafe fn sqlite3_step(_: *mut sqlite3_stmt) -> ::core::ffi::c_int;
    unsafe fn sqlite3_column_text(
        _: *mut sqlite3_stmt,
        iCol: ::core::ffi::c_int,
    ) -> *const ::core::ffi::c_uchar;
    unsafe fn sqlite3_finalize(pStmt: *mut sqlite3_stmt) -> ::core::ffi::c_int;
    unsafe fn sqlite3_db_filename(
        db: *mut sqlite3,
        zDbName: *const ::core::ffi::c_char,
    ) -> sqlite3_filename;
    unsafe fn get_db_handle() -> *mut sqlite3;
    unsafe fn get_db_mutex() -> *mut pthread_mutex_t;
    unsafe fn storage_target_probe_and_publish(
        uuid: *const ::core::ffi::c_char,
        write_test: bool,
        target: *mut storage_target_t,
    ) -> db_storage_target_result_t;
    unsafe fn storage_s3_probe(
        target: *mut storage_target_t,
        write_test: bool,
    ) -> ::core::ffi::c_int;
    unsafe fn storage_s3_stat(
        target: *const storage_target_t,
        key: *const ::core::ffi::c_char,
        size: *mut uint64_t,
        error: *mut ::core::ffi::c_char,
    ) -> ::core::ffi::c_int;
    unsafe fn storage_s3_stat_etag(
        target: *const storage_target_t,
        key: *const ::core::ffi::c_char,
        size: *mut uint64_t,
        etag: *mut ::core::ffi::c_char,
        error: *mut ::core::ffi::c_char,
    ) -> ::core::ffi::c_int;
    unsafe fn storage_s3_upload_if_absent(
        target: *const storage_target_t,
        key: *const ::core::ffi::c_char,
        path: *const ::core::ffi::c_char,
        checksum: *const ::core::ffi::c_char,
        control: *const storage_transfer_control_t,
        error: *mut ::core::ffi::c_char,
    ) -> ::core::ffi::c_int;
    unsafe fn storage_s3_download_with_fd(
        target: *const storage_target_t,
        key: *const ::core::ffi::c_char,
        path: *const ::core::ffi::c_char,
        expected_size: uint64_t,
        expected_checksum: *const ::core::ffi::c_char,
        control: *const storage_transfer_control_t,
        on_created: storage_s3_staging_created_fn,
        created_context: *mut ::core::ffi::c_void,
        owned_fd: *mut ::core::ffi::c_int,
        error: *mut ::core::ffi::c_char,
    ) -> ::core::ffi::c_int;
    unsafe fn storage_s3_verify(
        target: *const storage_target_t,
        key: *const ::core::ffi::c_char,
        size: uint64_t,
        checksum: *const ::core::ffi::c_char,
        control: *const storage_transfer_control_t,
        error: *mut ::core::ffi::c_char,
    ) -> ::core::ffi::c_int;
    unsafe fn storage_s3_abort_upload(
        target: *const storage_target_t,
        key: *const ::core::ffi::c_char,
        upload_id: *const ::core::ffi::c_char,
        error: *mut ::core::ffi::c_char,
    ) -> ::core::ffi::c_int;
    unsafe fn storage_s3_delete_if_match(
        target: *const storage_target_t,
        key: *const ::core::ffi::c_char,
        etag: *const ::core::ffi::c_char,
        error: *mut ::core::ffi::c_char,
    ) -> ::core::ffi::c_int;
    unsafe fn storage_deletion_process_one() -> ::core::ffi::c_int;
    unsafe fn storage_source_resolve(
        recording_id: uint64_t,
        path: *mut ::core::ffi::c_char,
        error: *mut ::core::ffi::c_char,
    ) -> ::core::ffi::c_int;
    unsafe fn storage_source_has_lease(recording_id: uint64_t) -> bool;
    unsafe fn safe_strcpy(
        dest: *mut ::core::ffi::c_char,
        src: *const ::core::ffi::c_char,
        dst_size: size_t,
        src_size: size_t,
    ) -> ::core::ffi::c_int;
    unsafe fn memset(
        __s: *mut ::core::ffi::c_void,
        __c: ::core::ffi::c_int,
        __n: size_t,
    ) -> *mut ::core::ffi::c_void;
    unsafe fn strcpy(
        __dest: *mut ::core::ffi::c_char,
        __src: *const ::core::ffi::c_char,
    ) -> *mut ::core::ffi::c_char;
    unsafe fn strcmp(
        __s1: *const ::core::ffi::c_char,
        __s2: *const ::core::ffi::c_char,
    ) -> ::core::ffi::c_int;
    unsafe fn strncmp(
        __s1: *const ::core::ffi::c_char,
        __s2: *const ::core::ffi::c_char,
        __n: size_t,
    ) -> ::core::ffi::c_int;
    unsafe fn strrchr(
        __s: *const ::core::ffi::c_char,
        __c: ::core::ffi::c_int,
    ) -> *mut ::core::ffi::c_char;
    unsafe fn strstr(
        __haystack: *const ::core::ffi::c_char,
        __needle: *const ::core::ffi::c_char,
    ) -> *mut ::core::ffi::c_char;
    unsafe fn strlen(__s: *const ::core::ffi::c_char) -> size_t;
    unsafe fn strerror(__errnum: ::core::ffi::c_int) -> *mut ::core::ffi::c_char;
    unsafe fn malloc(__size: size_t) -> *mut ::core::ffi::c_void;
    unsafe fn calloc(__nmemb: size_t, __size: size_t) -> *mut ::core::ffi::c_void;
    unsafe fn free(__ptr: *mut ::core::ffi::c_void);
    unsafe fn getenv(__name: *const ::core::ffi::c_char) -> *mut ::core::ffi::c_char;
}
pub type size_t = usize;
pub type __dev_t = ::core::ffi::c_ulong;
pub type __uid_t = ::core::ffi::c_uint;
pub type __gid_t = ::core::ffi::c_uint;
pub type __ino_t = ::core::ffi::c_ulong;
pub type __mode_t = ::core::ffi::c_uint;
pub type __nlink_t = ::core::ffi::c_ulong;
pub type __off_t = ::core::ffi::c_long;
pub type __time_t = ::core::ffi::c_long;
pub type __clockid_t = ::core::ffi::c_int;
pub type __blksize_t = ::core::ffi::c_long;
pub type __blkcnt_t = ::core::ffi::c_long;
pub type __syscall_slong_t = ::core::ffi::c_long;
pub type off_t = __off_t;
pub type ssize_t = isize;
pub type clockid_t = __clockid_t;
pub type time_t = __time_t;
pub type int64_t = i64;
#[derive(Copy, Clone)]
#[repr(C)]
pub struct timespec {
    pub tv_sec: __time_t,
    pub tv_nsec: __syscall_slong_t,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub union __atomic_wide_counter {
    pub __value64: ::core::ffi::c_ulonglong,
    pub __value32: C2Rust_Unnamed,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed {
    pub __low: ::core::ffi::c_uint,
    pub __high: ::core::ffi::c_uint,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct __pthread_internal_list {
    pub __prev: *mut __pthread_internal_list,
    pub __next: *mut __pthread_internal_list,
}
pub type __pthread_list_t = __pthread_internal_list;
#[derive(Copy, Clone)]
#[repr(C)]
pub struct __pthread_mutex_s {
    pub __lock: ::core::ffi::c_int,
    pub __count: ::core::ffi::c_uint,
    pub __owner: ::core::ffi::c_int,
    pub __nusers: ::core::ffi::c_uint,
    pub __kind: ::core::ffi::c_int,
    pub __spins: ::core::ffi::c_short,
    pub __glibc_reserved: ::core::ffi::c_short,
    pub __list: __pthread_list_t,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct __pthread_cond_s {
    pub __wseq: __atomic_wide_counter,
    pub __g1_start: __atomic_wide_counter,
    pub __g_size: [::core::ffi::c_uint; 2],
    pub __g1_orig_size: ::core::ffi::c_uint,
    pub __wrefs: ::core::ffi::c_uint,
    pub __g_signals: [::core::ffi::c_uint; 2],
    pub __unused_initialized_1: ::core::ffi::c_uint,
    pub __unused_initialized_2: ::core::ffi::c_uint,
}
pub type pthread_t = ::core::ffi::c_ulong;
#[derive(Copy, Clone)]
#[repr(C)]
pub union pthread_attr_t {
    pub __size: [::core::ffi::c_char; 56],
    pub __align: ::core::ffi::c_long,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub union pthread_mutex_t {
    pub __data: __pthread_mutex_s,
    pub __size: [::core::ffi::c_char; 40],
    pub __align: ::core::ffi::c_long,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub union pthread_cond_t {
    pub __data: __pthread_cond_s,
    pub __size: [::core::ffi::c_char; 48],
    pub __align: ::core::ffi::c_longlong,
}
pub type uint32_t = u32;
pub type uint64_t = u64;
#[derive(Copy, Clone)]
#[repr(C)]
pub struct storage_target_t {
    pub uuid: [::core::ffi::c_char; 37],
    pub name: [::core::ffi::c_char; 128],
    pub target_type: [::core::ffi::c_char; 24],
    pub root_path: [::core::ffi::c_char; 512],
    pub enabled: bool,
    pub is_default: bool,
    pub storage_class: [::core::ffi::c_char; 16],
    pub reserve_bytes: uint64_t,
    pub high_watermark_pct: ::core::ffi::c_double,
    pub low_watermark_pct: ::core::ffi::c_double,
    pub health_status: [::core::ffi::c_char; 16],
    pub capacity_bytes: uint64_t,
    pub available_bytes: uint64_t,
    pub filesystem_device: uint64_t,
    pub last_probe_at: int64_t,
    pub last_success_at: int64_t,
    pub last_error: [::core::ffi::c_char; 256],
    pub revision: int64_t,
    pub created_at: int64_t,
    pub updated_at: int64_t,
    pub recording_count: uint64_t,
    pub recording_bytes: uint64_t,
    pub mount_required: bool,
    pub mount_guard_path: [::core::ffi::c_char; 512],
    pub migration_bandwidth_bps: uint64_t,
    pub archival_window_start_minute: ::core::ffi::c_int,
    pub archival_window_end_minute: ::core::ffi::c_int,
    pub replica_count: uint64_t,
    pub replica_bytes: uint64_t,
    pub endpoint: [::core::ffi::c_char; 512],
    pub region: [::core::ffi::c_char; 64],
    pub bucket: [::core::ffi::c_char; 128],
    pub credential_ref: [::core::ffi::c_char; 128],
    pub archive_budget_bytes: uint64_t,
}
#[derive(Clone, Copy, PartialEq, Eq)]
#[repr(transparent)]
pub struct db_storage_target_result_t(pub ::core::ffi::c_int);
impl db_storage_target_result_t {
    pub const DB_STORAGE_TARGET_OK: Self = Self(0);
    pub const DB_STORAGE_TARGET_NOT_FOUND: Self = Self(-1);
    pub const DB_STORAGE_TARGET_CONFLICT: Self = Self(-2);
    pub const DB_STORAGE_TARGET_INVALID: Self = Self(-3);
    pub const DB_STORAGE_TARGET_STALE: Self = Self(-4);
    pub const DB_STORAGE_TARGET_LIMIT: Self = Self(-5);
    pub const DB_STORAGE_TARGET_IN_USE: Self = Self(-6);
    pub const DB_STORAGE_TARGET_UNAVAILABLE: Self = Self(-7);
    pub const DB_STORAGE_TARGET_ERROR: Self = Self(-8);
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct storage_migration_job_t {
    pub uuid: [::core::ffi::c_char; 37],
    pub recording_id: uint64_t,
    pub owner_user_id: int64_t,
    pub operation: [::core::ffi::c_char; 8],
    pub source_target_uuid: [::core::ffi::c_char; 37],
    pub source_object_key: [::core::ffi::c_char; 512],
    pub destination_target_uuid: [::core::ffi::c_char; 37],
    pub destination_object_key: [::core::ffi::c_char; 512],
    pub state: [::core::ffi::c_char; 24],
    pub checksum: [::core::ffi::c_char; 65],
    pub bytes_total: uint64_t,
    pub bytes_copied: uint64_t,
    pub attempt_count: ::core::ffi::c_int,
    pub max_attempts: ::core::ffi::c_int,
    pub next_attempt_at: int64_t,
    pub last_error: [::core::ffi::c_char; 256],
    pub cancel_requested: bool,
    pub bandwidth_limit_bps: uint64_t,
    pub window_start_minute: ::core::ffi::c_int,
    pub window_end_minute: ::core::ffi::c_int,
    pub revision: int64_t,
    pub created_at: int64_t,
    pub updated_at: int64_t,
    pub started_at: int64_t,
    pub completed_at: int64_t,
    pub source_identity_known: bool,
    pub source_dev: uint64_t,
    pub source_ino: uint64_t,
    pub source_ctime_sec: int64_t,
    pub source_ctime_nsec: int64_t,
    pub source_etag: [::core::ffi::c_char; 192],
    pub destination_identity_known: bool,
    pub destination_dev: uint64_t,
    pub destination_ino: uint64_t,
    pub destination_ctime_sec: int64_t,
    pub destination_ctime_nsec: int64_t,
    pub staging_path: [::core::ffi::c_char; 512],
    pub staging_dev: uint64_t,
    pub staging_ino: uint64_t,
}
#[derive(Clone, Copy, PartialEq, Eq)]
#[repr(transparent)]
pub struct db_storage_migration_result_t(pub ::core::ffi::c_int);
impl db_storage_migration_result_t {
    pub const DB_STORAGE_MIGRATION_OK: Self = Self(0);
    pub const DB_STORAGE_MIGRATION_NOT_FOUND: Self = Self(-1);
    pub const DB_STORAGE_MIGRATION_CONFLICT: Self = Self(-2);
    pub const DB_STORAGE_MIGRATION_INVALID: Self = Self(-3);
    pub const DB_STORAGE_MIGRATION_SOURCE_INCOMPLETE: Self = Self(-4);
    pub const DB_STORAGE_MIGRATION_TARGET_UNAVAILABLE: Self = Self(-5);
    pub const DB_STORAGE_MIGRATION_SOURCE_CHANGED: Self = Self(-6);
    pub const DB_STORAGE_MIGRATION_ERROR: Self = Self(-7);
}
#[derive(Clone, Copy, PartialEq, Eq)]
#[repr(transparent)]
pub struct log_level_t(pub ::core::ffi::c_uint);
impl log_level_t {
    pub const LOG_LEVEL_ERROR: Self = Self(0);
    pub const LOG_LEVEL_WARN: Self = Self(1);
    pub const LOG_LEVEL_INFO: Self = Self(2);
    pub const LOG_LEVEL_DEBUG: Self = Self(3);
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct migration_worker_control_t {
    pub mutex: pthread_mutex_t,
    pub condition: pthread_cond_t,
    pub thread: pthread_t,
    pub maintenance_thread: pthread_t,
    pub running: bool,
    pub stopping: bool,
    pub exited: bool,
}
pub type atomic_bool = bool;
#[derive(Copy, Clone)]
#[repr(C)]
pub struct migration_publication_t {
    pub fd: ::core::ffi::c_int,
    pub parent: ::core::ffi::c_int,
    pub identity: stat,
    pub parent_identity: stat,
    pub parent_path: [::core::ffi::c_char; 512],
    pub leaf: [::core::ffi::c_char; 512],
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct stat {
    pub st_dev: __dev_t,
    pub st_ino: __ino_t,
    pub st_nlink: __nlink_t,
    pub st_mode: __mode_t,
    pub st_uid: __uid_t,
    pub st_gid: __gid_t,
    pub __pad0: ::core::ffi::c_int,
    pub st_rdev: __dev_t,
    pub st_size: __off_t,
    pub st_blksize: __blksize_t,
    pub st_blocks: __blkcnt_t,
    pub st_atim: timespec,
    pub st_mtim: timespec,
    pub st_ctim: timespec,
    pub __glibc_reserved: [__syscall_slong_t; 3],
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct storage_migration_source_cleanup_t {
    pub file_removed: bool,
    pub source_restored: bool,
    pub restored_ctime_sec: int64_t,
    pub restored_ctime_nsec: int64_t,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct storage_transfer_control_t {
    pub cancelled: storage_transfer_cancel_fn,
    pub context: *mut ::core::ffi::c_void,
    pub bandwidth_bps: uint64_t,
    pub job_uuid: *const ::core::ffi::c_char,
}
pub type storage_transfer_cancel_fn =
    Option<unsafe extern "C" fn(*mut ::core::ffi::c_void) -> bool>;
#[derive(Copy, Clone)]
#[repr(C)]
pub struct restored_source_marker_t {
    pub magic: uint64_t,
    pub dev: uint64_t,
    pub ino: uint64_t,
    pub previous_sec: int64_t,
    pub previous_nsec: int64_t,
    pub restored_sec: int64_t,
    pub restored_nsec: int64_t,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct mbedtls_sha256_context {
    pub private_buffer: [::core::ffi::c_uchar; 64],
    pub private_total: [uint32_t; 2],
    pub private_state: [uint32_t; 8],
    pub private_is224: ::core::ffi::c_int,
}
pub type DIR = __dirstream;
#[derive(Copy, Clone)]
#[repr(C)]
pub struct dirent {
    pub d_ino: __ino_t,
    pub d_off: __off_t,
    pub d_reclen: ::core::ffi::c_ushort,
    pub d_type: ::core::ffi::c_uchar,
    pub d_name: [::core::ffi::c_char; 256],
}
pub type sqlite3_destructor_type = Option<unsafe extern "C" fn(*mut ::core::ffi::c_void) -> ()>;
#[derive(Copy, Clone)]
#[repr(C)]
pub struct restore_staging_binding_t {
    pub job: *mut storage_migration_job_t,
    pub path: *const ::core::ffi::c_char,
    pub error: *mut ::core::ffi::c_char,
    pub identity: stat,
    pub bound: bool,
}
pub type storage_s3_staging_created_fn = Option<
    unsafe extern "C" fn(::core::ffi::c_int, *mut ::core::ffi::c_void) -> ::core::ffi::c_int,
>;
pub type sqlite3_int64 = sqlite_int64;
pub type sqlite_int64 = ::core::ffi::c_longlong;
pub type sqlite3_filename = *const ::core::ffi::c_char;
#[derive(Clone, Copy, PartialEq, Eq)]
#[repr(transparent)]
pub struct C2Rust_Unnamed_0(pub ::core::ffi::c_uint);
impl C2Rust_Unnamed_0 {
    pub const PTHREAD_MUTEX_TIMED_NP: Self = Self(0);
    pub const PTHREAD_MUTEX_RECURSIVE_NP: Self = Self(1);
    pub const PTHREAD_MUTEX_ERRORCHECK_NP: Self = Self(2);
    pub const PTHREAD_MUTEX_ADAPTIVE_NP: Self = Self(3);
    pub const PTHREAD_MUTEX_NORMAL: Self = Self(0);
    pub const PTHREAD_MUTEX_RECURSIVE: Self = Self(1);
    pub const PTHREAD_MUTEX_ERRORCHECK: Self = Self(2);
    pub const PTHREAD_MUTEX_DEFAULT: Self = Self(0);
    pub const PTHREAD_MUTEX_FAST_NP: Self = Self(0);
}
#[derive(Clone, Copy, PartialEq, Eq)]
#[repr(transparent)]
pub struct C2Rust_Unnamed_1(pub ::core::ffi::c_int);
impl C2Rust_Unnamed_1 {
    pub const STORAGE_S3_OK: Self = Self(0);
    pub const STORAGE_S3_ERROR: Self = Self(-1);
    pub const STORAGE_S3_MISSING: Self = Self(-2);
    pub const STORAGE_S3_CANCELLED: Self = Self(-3);
    pub const STORAGE_S3_CONFLICT: Self = Self(-4);
}
#[derive(Clone, Copy, PartialEq, Eq)]
#[repr(transparent)]
pub struct C2Rust_Unnamed_2(pub ::core::ffi::c_int);
impl C2Rust_Unnamed_2 {
    pub const STORAGE_SOURCE_READY: Self = Self(0);
    pub const STORAGE_SOURCE_PREPARING: Self = Self(1);
    pub const STORAGE_SOURCE_ERROR: Self = Self(-1);
    pub const STORAGE_SOURCE_MISSING: Self = Self(-2);
    pub const STORAGE_SOURCE_DELETING: Self = Self(-3);
}
pub const ENAMETOOLONG: ::core::ffi::c_int = 36 as ::core::ffi::c_int;
pub const ENOSYS: ::core::ffi::c_int = 38 as ::core::ffi::c_int;
pub const EWOULDBLOCK: ::core::ffi::c_int = EAGAIN;
pub const EOPNOTSUPP: ::core::ffi::c_int = 95 as ::core::ffi::c_int;
pub const ESTALE: ::core::ffi::c_int = 116 as ::core::ffi::c_int;
pub const LIGHTNVR_UUID_STRING_SIZE: ::core::ffi::c_int = 37 as ::core::ffi::c_int;
pub const STORAGE_TARGET_MAX_COUNT: ::core::ffi::c_int = 128 as ::core::ffi::c_int;
pub const STORAGE_MIGRATION_CHECKSUM_MAX: ::core::ffi::c_int = 65 as ::core::ffi::c_int;
pub const STORAGE_MIGRATION_ERROR_MAX: ::core::ffi::c_int = 256 as ::core::ffi::c_int;
pub const __O_CLOEXEC: ::core::ffi::c_int = 0o2000000 as ::core::ffi::c_int;
pub const EPERM: ::core::ffi::c_int = 1 as ::core::ffi::c_int;
pub const ENOENT: ::core::ffi::c_int = 2 as ::core::ffi::c_int;
pub const EINTR: ::core::ffi::c_int = 4 as ::core::ffi::c_int;
pub const EIO: ::core::ffi::c_int = 5 as ::core::ffi::c_int;
pub const EAGAIN: ::core::ffi::c_int = 11 as ::core::ffi::c_int;
pub const EBUSY: ::core::ffi::c_int = 16 as ::core::ffi::c_int;
pub const EEXIST: ::core::ffi::c_int = 17 as ::core::ffi::c_int;
pub const EINVAL: ::core::ffi::c_int = 22 as ::core::ffi::c_int;
pub const __S_IFMT: ::core::ffi::c_int = 0o170000 as ::core::ffi::c_int;
pub const O_RDONLY: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
pub const O_WRONLY: ::core::ffi::c_int = 0o1 as ::core::ffi::c_int;
pub const O_RDWR: ::core::ffi::c_int = 0o2 as ::core::ffi::c_int;
pub const O_CREAT: ::core::ffi::c_int = 0o100 as ::core::ffi::c_int;
pub const O_EXCL: ::core::ffi::c_int = 0o200 as ::core::ffi::c_int;
pub const O_NONBLOCK: ::core::ffi::c_int = 0o4000 as ::core::ffi::c_int;
pub const __O_DIRECTORY: ::core::ffi::c_int = 0o200000 as ::core::ffi::c_int;
pub const __O_NOFOLLOW: ::core::ffi::c_int = 0o400000 as ::core::ffi::c_int;
pub const __NR_renameat2: ::core::ffi::c_int = 316 as ::core::ffi::c_int;
pub const O_DIRECTORY: ::core::ffi::c_int = __O_DIRECTORY;
pub const O_NOFOLLOW: ::core::ffi::c_int = __O_NOFOLLOW;
pub const O_CLOEXEC: ::core::ffi::c_int = __O_CLOEXEC;
pub const SYS_renameat2: ::core::ffi::c_int = __NR_renameat2;
pub const AT_SYMLINK_NOFOLLOW: ::core::ffi::c_int = 0x100 as ::core::ffi::c_int;
pub const AT_REMOVEDIR: ::core::ffi::c_int = 0x200 as ::core::ffi::c_int;
pub const CLOCK_REALTIME: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
pub const CLOCK_MONOTONIC: ::core::ffi::c_int = 1 as ::core::ffi::c_int;
pub const PTHREAD_COND_INITIALIZER: pthread_cond_t = pthread_cond_t {
    __data: __pthread_cond_s {
        __wseq: __atomic_wide_counter {
            __value64: 0 as ::core::ffi::c_ulonglong,
        },
        __g1_start: __atomic_wide_counter {
            __value64: 0 as ::core::ffi::c_ulonglong,
        },
        __g_size: [0 as ::core::ffi::c_uint, 0 as ::core::ffi::c_uint],
        __g1_orig_size: 0 as ::core::ffi::c_uint,
        __wrefs: 0 as ::core::ffi::c_uint,
        __g_signals: [0 as ::core::ffi::c_uint, 0 as ::core::ffi::c_uint],
        __unused_initialized_1: 0 as ::core::ffi::c_uint,
        __unused_initialized_2: 0 as ::core::ffi::c_uint,
    },
};
pub const SEEK_SET: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
pub const LOCK_EX: ::core::ffi::c_int = 2 as ::core::ffi::c_int;
pub const LOCK_UN: ::core::ffi::c_int = 8 as ::core::ffi::c_int;
pub const LOCK_NB: ::core::ffi::c_int = 4 as ::core::ffi::c_int;
pub const LOG_COMPONENT: *const ::core::ffi::c_char = NULL as *const ::core::ffi::c_char;
pub const _log_stream_name: *const ::core::ffi::c_char = NULL as *const ::core::ffi::c_char;
pub const SQLITE_OK: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
pub const SQLITE_ROW: ::core::ffi::c_int = 100 as ::core::ffi::c_int;
pub const SQLITE_DONE: ::core::ffi::c_int = 101 as ::core::ffi::c_int;
pub const MIGRATION_COPY_BUFFER: ::core::ffi::c_uint =
    (256 as ::core::ffi::c_uint).wrapping_mul(1024 as ::core::ffi::c_uint);
pub const MIGRATION_PROGRESS_INTERVAL: ::core::ffi::c_ulonglong = (4 as ::core::ffi::c_ulonglong)
    .wrapping_mul(1024 as ::core::ffi::c_ulonglong)
    .wrapping_mul(1024 as ::core::ffi::c_ulonglong);
static mut worker: migration_worker_control_t = migration_worker_control_t {
    mutex: pthread_mutex_t {
        __data: __pthread_mutex_s {
            __lock: 0 as ::core::ffi::c_int,
            __count: 0 as ::core::ffi::c_uint,
            __owner: 0 as ::core::ffi::c_int,
            __nusers: 0 as ::core::ffi::c_uint,
            __kind: C2Rust_Unnamed_0::PTHREAD_MUTEX_TIMED_NP.0 as ::core::ffi::c_int,
            __spins: 0 as ::core::ffi::c_short,
            __glibc_reserved: 0 as ::core::ffi::c_short,
            __list: __pthread_internal_list {
                __prev: ::core::ptr::null_mut::<__pthread_internal_list>(),
                __next: ::core::ptr::null_mut::<__pthread_internal_list>(),
            },
        },
    },
    condition: PTHREAD_COND_INITIALIZER,
    thread: 0,
    maintenance_thread: 0,
    running: r#false != 0,
    stopping: r#false != 0,
    exited: r#true != 0,
};
static mut migration_process_mutex: pthread_mutex_t = pthread_mutex_t {
    __data: __pthread_mutex_s {
        __lock: 0 as ::core::ffi::c_int,
        __count: 0 as ::core::ffi::c_uint,
        __owner: 0 as ::core::ffi::c_int,
        __nusers: 0 as ::core::ffi::c_uint,
        __kind: C2Rust_Unnamed_0::PTHREAD_MUTEX_TIMED_NP.0 as ::core::ffi::c_int,
        __spins: 0 as ::core::ffi::c_short,
        __glibc_reserved: 0 as ::core::ffi::c_short,
        __list: __pthread_internal_list {
            __prev: ::core::ptr::null_mut::<__pthread_internal_list>(),
            __next: ::core::ptr::null_mut::<__pthread_internal_list>(),
        },
    },
};
static mut stop_requested: atomic_bool = r#false != 0;
unsafe extern "C" fn migration_cancel_requested(mut job: *const storage_migration_job_t) -> bool {
    return !job.is_null()
        && db_storage_migration_cancel_requested(
            &raw const (*job).uuid as *const ::core::ffi::c_char,
        ) as ::core::ffi::c_int
            != 0;
}
unsafe extern "C" fn transfer_cancelled(mut context: *mut ::core::ffi::c_void) -> bool {
    return ::core::sync::atomic::AtomicBool::from_ptr(&raw mut stop_requested).load(::core::sync::atomic::Ordering::SeqCst) as ::core::ffi::c_int
        != 0
        || migration_cancel_requested(context as *const storage_migration_job_t)
            as ::core::ffi::c_int
            != 0;
}
unsafe extern "C" fn throttle_copy(
    mut job: *const storage_migration_job_t,
    mut started: *const timespec,
    mut copied: uint64_t,
) -> ::core::ffi::c_int {
    if job.is_null() || (*job).bandwidth_limit_bps == 0 as uint64_t || started.is_null() {
        return 0 as ::core::ffi::c_int;
    }
    let mut now: timespec = timespec {
        tv_sec: 0,
        tv_nsec: 0,
    };
    if clock_gettime(CLOCK_MONOTONIC, &raw mut now) != 0 as ::core::ffi::c_int {
        return 0 as ::core::ffi::c_int;
    }
    let mut expected_ns: ::f128::f128 = ::f128::f128::new(copied) * ::f128::f128::new(1000000000.0)
        / ::f128::f128::new((*job).bandwidth_limit_bps);
    let mut elapsed_ns: int64_t = ((now.tv_sec - (*started).tv_sec) as int64_t
        as ::core::ffi::c_longlong
        * 1000000000 as ::core::ffi::c_longlong
        + (now.tv_nsec - (*started).tv_nsec) as int64_t as ::core::ffi::c_longlong)
        as int64_t;
    if expected_ns <= ::f128::f128::new(elapsed_ns) {
        return 0 as ::core::ffi::c_int;
    }
    let mut wait_ns: int64_t = Into::<int64_t>::into(expected_ns - ::f128::f128::new(elapsed_ns));
    let max_sleep_slice_ns: int64_t = 100000000 as int64_t;
    while wait_ns > 0 as int64_t {
        if ::core::sync::atomic::AtomicBool::from_ptr(&raw mut stop_requested).load(::core::sync::atomic::Ordering::SeqCst) {
            return -1 as ::core::ffi::c_int;
        }
        if migration_cancel_requested(job) {
            return 1 as ::core::ffi::c_int;
        }
        let mut slice_ns: int64_t = if wait_ns > max_sleep_slice_ns {
            max_sleep_slice_ns
        } else {
            wait_ns
        };
        let mut delay: timespec = timespec {
            tv_sec: (slice_ns as ::core::ffi::c_longlong / 1000000000 as ::core::ffi::c_longlong)
                as __time_t,
            tv_nsec: (slice_ns as ::core::ffi::c_longlong % 1000000000 as ::core::ffi::c_longlong)
                as __syscall_slong_t,
        };
        while nanosleep(&raw mut delay, &raw mut delay) != 0 as ::core::ffi::c_int {
            if *__errno_location() != EINTR {
                return -1 as ::core::ffi::c_int;
            }
            if ::core::sync::atomic::AtomicBool::from_ptr(&raw mut stop_requested).load(::core::sync::atomic::Ordering::SeqCst) {
                return -1 as ::core::ffi::c_int;
            }
            if migration_cancel_requested(job) {
                return 1 as ::core::ffi::c_int;
            }
        }
        wait_ns -= slice_ns;
    }
    return if migration_cancel_requested(job) as ::core::ffi::c_int != 0 {
        1 as ::core::ffi::c_int
    } else {
        0 as ::core::ffi::c_int
    };
}
unsafe extern "C" fn set_error(
    mut error: *mut ::core::ffi::c_char,
    mut operation: *const ::core::ffi::c_char,
    mut path: *const ::core::ffi::c_char,
) {
    let mut saved_errno: ::core::ffi::c_int = *__errno_location();
    snprintf(
        error,
        STORAGE_MIGRATION_ERROR_MAX as size_t,
        b"%s%s%s: %s\0".as_ptr() as *const ::core::ffi::c_char,
        operation,
        if !path.is_null() {
            b" \0".as_ptr() as *const ::core::ffi::c_char
        } else {
            b"\0".as_ptr() as *const ::core::ffi::c_char
        },
        if !path.is_null() {
            path
        } else {
            b"\0".as_ptr() as *const ::core::ffi::c_char
        },
        strerror(saved_errno),
    );
}
unsafe extern "C" fn digest_hex(
    mut digest: *const ::core::ffi::c_uchar,
    mut output: *mut ::core::ffi::c_char,
) {
    static mut symbols: [::core::ffi::c_char; 17] = unsafe {
        ::core::mem::transmute::<[u8; 17], [::core::ffi::c_char; 17]>(*b"0123456789abcdef\0")
    };
    let mut index: size_t = 0 as size_t;
    while index < 32 as size_t {
        *output.offset(index.wrapping_mul(2 as size_t) as isize) =
            symbols[(*digest.offset(index as isize) as ::core::ffi::c_int
                >> 4 as ::core::ffi::c_int) as usize];
        *output.offset(index.wrapping_mul(2 as size_t).wrapping_add(1 as size_t) as isize) =
            symbols[(*digest.offset(index as isize) as ::core::ffi::c_int
                & 0xf as ::core::ffi::c_int) as usize];
        index = index.wrapping_add(1);
    }
    *output.offset(64isize) = '\0' as ::core::ffi::c_char;
}
unsafe extern "C" fn finish_digest(
    mut context: *mut mbedtls_sha256_context,
    mut output: *mut ::core::ffi::c_char,
) -> ::core::ffi::c_int {
    let mut digest: [::core::ffi::c_uchar; 32] = [0; 32];
    let mut result: ::core::ffi::c_int =
        mbedtls_sha256_finish(context, &raw mut digest as *mut ::core::ffi::c_uchar);
    mbedtls_sha256_free(context);
    if result != 0 as ::core::ffi::c_int {
        return -1 as ::core::ffi::c_int;
    }
    digest_hex(&raw mut digest as *mut ::core::ffi::c_uchar, output);
    return 0 as ::core::ffi::c_int;
}
unsafe extern "C" fn sha256_descriptor(
    mut descriptor: ::core::ffi::c_int,
    mut path: *const ::core::ffi::c_char,
    mut size: *mut uint64_t,
    mut job: *const storage_migration_job_t,
    mut checksum: *mut ::core::ffi::c_char,
    mut error: *mut ::core::ffi::c_char,
) -> ::core::ffi::c_int {
    if lseek(descriptor, 0 as __off_t, SEEK_SET) < 0 as __off_t {
        set_error(
            error,
            b"Cannot seek\0".as_ptr() as *const ::core::ffi::c_char,
            path,
        );
        return -1 as ::core::ffi::c_int;
    }
    let mut status: stat = stat {
        st_dev: 0,
        st_ino: 0,
        st_nlink: 0,
        st_mode: 0,
        st_uid: 0,
        st_gid: 0,
        __pad0: 0,
        st_rdev: 0,
        st_size: 0,
        st_blksize: 0,
        st_blocks: 0,
        st_atim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_mtim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_ctim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        __glibc_reserved: [0; 3],
    };
    if fstat(descriptor, &raw mut status) != 0 as ::core::ffi::c_int {
        set_error(
            error,
            b"Not a readable regular file\0".as_ptr() as *const ::core::ffi::c_char,
            path,
        );
        return -1 as ::core::ffi::c_int;
    }
    if !(status.st_mode & __S_IFMT as __mode_t == 0o100000 as __mode_t)
        || status.st_size < 0 as __off_t
    {
        *__errno_location() = EINVAL;
        set_error(
            error,
            b"Not a readable regular file\0".as_ptr() as *const ::core::ffi::c_char,
            path,
        );
        return -1 as ::core::ffi::c_int;
    }
    let mut context: mbedtls_sha256_context = mbedtls_sha256_context {
        private_buffer: [0; 64],
        private_total: [0; 2],
        private_state: [0; 8],
        private_is224: 0,
    };
    mbedtls_sha256_init(&raw mut context);
    if mbedtls_sha256_starts(&raw mut context, 0 as ::core::ffi::c_int) != 0 as ::core::ffi::c_int {
        mbedtls_sha256_free(&raw mut context);
        safe_strcpy(
            error,
            b"Could not initialize SHA-256\0".as_ptr() as *const ::core::ffi::c_char,
            STORAGE_MIGRATION_ERROR_MAX as size_t,
            0 as size_t,
        );
        return -1 as ::core::ffi::c_int;
    }
    let mut buffer: *mut ::core::ffi::c_uchar =
        malloc(MIGRATION_COPY_BUFFER as size_t) as *mut ::core::ffi::c_uchar;
    if buffer.is_null() {
        mbedtls_sha256_free(&raw mut context);
        safe_strcpy(
            error,
            b"Out of memory while verifying recording\0".as_ptr() as *const ::core::ffi::c_char,
            STORAGE_MIGRATION_ERROR_MAX as size_t,
            0 as size_t,
        );
        return -1 as ::core::ffi::c_int;
    }
    let mut total: uint64_t = 0 as uint64_t;
    let mut result: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
    loop {
        if ::core::sync::atomic::AtomicBool::from_ptr(&raw mut stop_requested).load(::core::sync::atomic::Ordering::SeqCst) as ::core::ffi::c_int
            != 0
            || migration_cancel_requested(job) as ::core::ffi::c_int != 0
        {
            safe_strcpy(
                error,
                if ::core::sync::atomic::AtomicBool::from_ptr(&raw mut stop_requested).load(::core::sync::atomic::Ordering::SeqCst) as ::core::ffi::c_int
                    != 0
                {
                    b"Migration worker is shutting down\0".as_ptr() as *const ::core::ffi::c_char
                } else {
                    b"Cancelled by operator\0".as_ptr() as *const ::core::ffi::c_char
                },
                STORAGE_MIGRATION_ERROR_MAX as size_t,
                0 as size_t,
            );
            result = if migration_cancel_requested(job) as ::core::ffi::c_int != 0 {
                -3 as ::core::ffi::c_int
            } else {
                -1 as ::core::ffi::c_int
            };
            break;
        } else {
            let mut count: ssize_t = read(
                descriptor,
                buffer as *mut ::core::ffi::c_void,
                MIGRATION_COPY_BUFFER as size_t,
            );
            if count == 0 as ssize_t {
                break;
            }
            if count < 0 as ssize_t {
                if *__errno_location() == EINTR {
                    continue;
                }
                set_error(
                    error,
                    b"Cannot read\0".as_ptr() as *const ::core::ffi::c_char,
                    path,
                );
                result = -1 as ::core::ffi::c_int;
                break;
            } else if mbedtls_sha256_update(&raw mut context, buffer, count as size_t)
                != 0 as ::core::ffi::c_int
            {
                safe_strcpy(
                    error,
                    b"SHA-256 update failed\0".as_ptr() as *const ::core::ffi::c_char,
                    STORAGE_MIGRATION_ERROR_MAX as size_t,
                    0 as size_t,
                );
                result = -1 as ::core::ffi::c_int;
                break;
            } else {
                total = total.wrapping_add(count as uint64_t);
            }
        }
    }
    free(buffer as *mut ::core::ffi::c_void);
    if result == 0 as ::core::ffi::c_int
        && finish_digest(&raw mut context, checksum) != 0 as ::core::ffi::c_int
    {
        safe_strcpy(
            error,
            b"Could not finish SHA-256\0".as_ptr() as *const ::core::ffi::c_char,
            STORAGE_MIGRATION_ERROR_MAX as size_t,
            0 as size_t,
        );
        result = -1 as ::core::ffi::c_int;
    } else if result != 0 as ::core::ffi::c_int {
        mbedtls_sha256_free(&raw mut context);
    }
    if result == 0 as ::core::ffi::c_int && !size.is_null() {
        *size = total;
    }
    return result;
}
unsafe extern "C" fn validate_bound_source(
    mut job: *const storage_migration_job_t,
    mut status: *const stat,
    mut path: *const ::core::ffi::c_char,
    mut error: *mut ::core::ffi::c_char,
) -> ::core::ffi::c_int {
    if job.is_null()
        || strcmp(
            &raw const (*job).operation as *const ::core::ffi::c_char,
            b"move\0".as_ptr() as *const ::core::ffi::c_char,
        ) != 0 as ::core::ffi::c_int
    {
        return 0 as ::core::ffi::c_int;
    }
    if !(*job).source_identity_known
        || (*status).st_dev as uint64_t != (*job).source_dev
        || (*status).st_ino as uint64_t != (*job).source_ino
        || (*status).st_ctim.tv_sec as int64_t != (*job).source_ctime_sec
        || (*status).st_ctim.tv_nsec as int64_t != (*job).source_ctime_nsec
    {
        *__errno_location() = ESTALE;
        set_error(
            error,
            b"Source changed since migration binding\0".as_ptr() as *const ::core::ffi::c_char,
            path,
        );
        return -2 as ::core::ffi::c_int;
    }
    return 0 as ::core::ffi::c_int;
}
unsafe extern "C" fn sha256_file(
    mut path: *const ::core::ffi::c_char,
    mut size: *mut uint64_t,
    mut job: *const storage_migration_job_t,
    mut bound_source: bool,
    mut checksum: *mut ::core::ffi::c_char,
    mut error: *mut ::core::ffi::c_char,
) -> ::core::ffi::c_int {
    let mut descriptor: ::core::ffi::c_int =
        open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if descriptor < 0 as ::core::ffi::c_int {
        set_error(
            error,
            b"Cannot open\0".as_ptr() as *const ::core::ffi::c_char,
            path,
        );
        return -1 as ::core::ffi::c_int;
    }
    let mut result: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
    let mut verify_stability: bool = r#false != 0;
    let mut pre_hash_status: stat = stat {
        st_dev: 0,
        st_ino: 0,
        st_nlink: 0,
        st_mode: 0,
        st_uid: 0,
        st_gid: 0,
        __pad0: 0,
        st_rdev: 0,
        st_size: 0,
        st_blksize: 0,
        st_blocks: 0,
        st_atim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_mtim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_ctim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        __glibc_reserved: [0; 3],
    };
    if bound_source as ::core::ffi::c_int != 0
        && !job.is_null()
        && (strcmp(
            &raw const (*job).operation as *const ::core::ffi::c_char,
            b"move\0".as_ptr() as *const ::core::ffi::c_char,
        ) == 0
            || strcmp(
                &raw const (*job).operation as *const ::core::ffi::c_char,
                b"copy\0".as_ptr() as *const ::core::ffi::c_char,
            ) == 0)
    {
        let mut status: stat = stat {
            st_dev: 0,
            st_ino: 0,
            st_nlink: 0,
            st_mode: 0,
            st_uid: 0,
            st_gid: 0,
            __pad0: 0,
            st_rdev: 0,
            st_size: 0,
            st_blksize: 0,
            st_blocks: 0,
            st_atim: timespec {
                tv_sec: 0,
                tv_nsec: 0,
            },
            st_mtim: timespec {
                tv_sec: 0,
                tv_nsec: 0,
            },
            st_ctim: timespec {
                tv_sec: 0,
                tv_nsec: 0,
            },
            __glibc_reserved: [0; 3],
        };
        if fstat(descriptor, &raw mut status) != 0 as ::core::ffi::c_int {
            set_error(
                error,
                b"Cannot stat source\0".as_ptr() as *const ::core::ffi::c_char,
                path,
            );
            result = -1 as ::core::ffi::c_int;
        } else if !(status.st_mode & __S_IFMT as __mode_t == 0o100000 as __mode_t) {
            *__errno_location() = EINVAL;
            set_error(
                error,
                b"Source is not a regular file\0".as_ptr() as *const ::core::ffi::c_char,
                path,
            );
            result = -1 as ::core::ffi::c_int;
        } else {
            if strcmp(
                &raw const (*job).operation as *const ::core::ffi::c_char,
                b"move\0".as_ptr() as *const ::core::ffi::c_char,
            ) == 0
            {
                result = validate_bound_source(job, &raw mut status, path, error);
            }
            if result == 0 as ::core::ffi::c_int {
                pre_hash_status = status;
                verify_stability = r#true != 0;
            }
        }
    }
    if result == 0 as ::core::ffi::c_int {
        result = sha256_descriptor(descriptor, path, size, job, checksum, error);
        if result == 0 as ::core::ffi::c_int && verify_stability as ::core::ffi::c_int != 0 {
            let mut post_hash_status: stat = stat {
                st_dev: 0,
                st_ino: 0,
                st_nlink: 0,
                st_mode: 0,
                st_uid: 0,
                st_gid: 0,
                __pad0: 0,
                st_rdev: 0,
                st_size: 0,
                st_blksize: 0,
                st_blocks: 0,
                st_atim: timespec {
                    tv_sec: 0,
                    tv_nsec: 0,
                },
                st_mtim: timespec {
                    tv_sec: 0,
                    tv_nsec: 0,
                },
                st_ctim: timespec {
                    tv_sec: 0,
                    tv_nsec: 0,
                },
                __glibc_reserved: [0; 3],
            };
            if fstat(descriptor, &raw mut post_hash_status) != 0 as ::core::ffi::c_int {
                set_error(
                    error,
                    b"Cannot stat source after hashing\0".as_ptr() as *const ::core::ffi::c_char,
                    path,
                );
                result = -1 as ::core::ffi::c_int;
            } else if post_hash_status.st_size as uint64_t != pre_hash_status.st_size as uint64_t
                || post_hash_status.st_mtim.tv_sec != pre_hash_status.st_mtim.tv_sec
                || post_hash_status.st_mtim.tv_nsec != pre_hash_status.st_mtim.tv_nsec
                || post_hash_status.st_ctim.tv_sec != pre_hash_status.st_ctim.tv_sec
                || post_hash_status.st_ctim.tv_nsec != pre_hash_status.st_ctim.tv_nsec
            {
                *__errno_location() = ESTALE;
                set_error(
                    error,
                    b"Source changed during hashing\0".as_ptr() as *const ::core::ffi::c_char,
                    path,
                );
                result = -1 as ::core::ffi::c_int;
            }
        }
    }
    close(descriptor);
    return result;
}
unsafe extern "C" fn write_all(
    mut descriptor: ::core::ffi::c_int,
    mut buffer: *const ::core::ffi::c_uchar,
    mut length: size_t,
) -> ::core::ffi::c_int {
    let mut offset: size_t = 0 as size_t;
    while offset < length {
        let mut written: ssize_t = write(
            descriptor,
            buffer.offset(offset as isize) as *const ::core::ffi::c_void,
            length.wrapping_sub(offset),
        );
        if written < 0 as ssize_t {
            if *__errno_location() == EINTR {
                continue;
            }
            return -1 as ::core::ffi::c_int;
        } else {
            if written == 0 as ssize_t {
                *__errno_location() = EIO;
                return -1 as ::core::ffi::c_int;
            }
            offset = offset.wrapping_add(written as size_t);
        }
    }
    return 0 as ::core::ffi::c_int;
}
unsafe extern "C" fn verified_existing_destination(
    mut job: *const storage_migration_job_t,
    mut source_path: *const ::core::ffi::c_char,
    mut destination_path: *const ::core::ffi::c_char,
    mut bytes_total: *mut uint64_t,
    mut checksum: *mut ::core::ffi::c_char,
    mut error: *mut ::core::ffi::c_char,
) -> ::core::ffi::c_int {
    let mut destination_status: stat = stat {
        st_dev: 0,
        st_ino: 0,
        st_nlink: 0,
        st_mode: 0,
        st_uid: 0,
        st_gid: 0,
        __pad0: 0,
        st_rdev: 0,
        st_size: 0,
        st_blksize: 0,
        st_blocks: 0,
        st_atim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_mtim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_ctim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        __glibc_reserved: [0; 3],
    };
    if lstat(destination_path, &raw mut destination_status) != 0 as ::core::ffi::c_int {
        if *__errno_location() == ENOENT {
            return 0 as ::core::ffi::c_int;
        }
        set_error(
            error,
            b"Cannot inspect destination\0".as_ptr() as *const ::core::ffi::c_char,
            destination_path,
        );
        return -1 as ::core::ffi::c_int;
    }
    if !(destination_status.st_mode & __S_IFMT as __mode_t == 0o100000 as __mode_t) {
        safe_strcpy(
            error,
            b"Destination exists and is not a regular file\0".as_ptr()
                as *const ::core::ffi::c_char,
            STORAGE_MIGRATION_ERROR_MAX as size_t,
            0 as size_t,
        );
        return -2 as ::core::ffi::c_int;
    }
    let mut source_checksum: [::core::ffi::c_char; 65] = [0; 65];
    let mut source_size: uint64_t = 0 as uint64_t;
    let mut hash_result: ::core::ffi::c_int = sha256_file(
        source_path,
        &raw mut source_size,
        job,
        r#true != 0,
        &raw mut source_checksum as *mut ::core::ffi::c_char,
        error,
    );
    if hash_result != 0 as ::core::ffi::c_int {
        return hash_result;
    }
    *bytes_total = source_size;
    safe_strcpy(
        checksum,
        &raw mut source_checksum as *mut ::core::ffi::c_char,
        STORAGE_MIGRATION_CHECKSUM_MAX as size_t,
        0 as size_t,
    );
    return 1 as ::core::ffi::c_int;
}
unsafe extern "C" fn same_inode(mut a: *const stat, mut b: *const stat) -> bool {
    return (*a).st_dev == (*b).st_dev && (*a).st_ino == (*b).st_ino;
}
unsafe extern "C" fn same_verified_file(mut a: *const stat, mut b: *const stat) -> bool {
    return same_inode(a, b) as ::core::ffi::c_int != 0
        && (*b).st_mode & __S_IFMT as __mode_t == 0o100000 as __mode_t
        && (*a).st_size == (*b).st_size
        && (*a).st_mtim.tv_sec == (*b).st_mtim.tv_sec
        && (*a).st_mtim.tv_nsec == (*b).st_mtim.tv_nsec;
}
unsafe extern "C" fn same_verified_file_unchanged(mut a: *const stat, mut b: *const stat) -> bool {
    return same_verified_file(a, b) as ::core::ffi::c_int != 0
        && (*a).st_ctim.tv_sec == (*b).st_ctim.tv_sec
        && (*a).st_ctim.tv_nsec == (*b).st_ctim.tv_nsec;
}
unsafe extern "C" fn release_publication(mut publication: *mut migration_publication_t) {
    if (*publication).fd >= 0 as ::core::ffi::c_int {
        close((*publication).fd);
    }
    if (*publication).parent >= 0 as ::core::ffi::c_int {
        close((*publication).parent);
    }
    (*publication).parent = -1 as ::core::ffi::c_int;
    (*publication).fd = (*publication).parent;
}
unsafe extern "C" fn publication_still_verified(
    mut publication: *const migration_publication_t,
) -> bool {
    if (*publication).fd < 0 as ::core::ffi::c_int {
        return r#true != 0;
    }
    let mut held: stat = stat {
        st_dev: 0,
        st_ino: 0,
        st_nlink: 0,
        st_mode: 0,
        st_uid: 0,
        st_gid: 0,
        __pad0: 0,
        st_rdev: 0,
        st_size: 0,
        st_blksize: 0,
        st_blocks: 0,
        st_atim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_mtim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_ctim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        __glibc_reserved: [0; 3],
    };
    let mut named: stat = stat {
        st_dev: 0,
        st_ino: 0,
        st_nlink: 0,
        st_mode: 0,
        st_uid: 0,
        st_gid: 0,
        __pad0: 0,
        st_rdev: 0,
        st_size: 0,
        st_blksize: 0,
        st_blocks: 0,
        st_atim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_mtim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_ctim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        __glibc_reserved: [0; 3],
    };
    let mut parent: stat = stat {
        st_dev: 0,
        st_ino: 0,
        st_nlink: 0,
        st_mode: 0,
        st_uid: 0,
        st_gid: 0,
        __pad0: 0,
        st_rdev: 0,
        st_size: 0,
        st_blksize: 0,
        st_blocks: 0,
        st_atim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_mtim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_ctim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        __glibc_reserved: [0; 3],
    };
    return fstat((*publication).fd, &raw mut held) == 0 as ::core::ffi::c_int
        && same_verified_file_unchanged(&raw const (*publication).identity, &raw mut held)
            as ::core::ffi::c_int
            != 0
        && fstatat(
            (*publication).parent,
            &raw const (*publication).leaf as *const ::core::ffi::c_char,
            &raw mut named,
            AT_SYMLINK_NOFOLLOW,
        ) == 0 as ::core::ffi::c_int
        && same_verified_file_unchanged(&raw const (*publication).identity, &raw mut named)
            as ::core::ffi::c_int
            != 0
        && lstat(
            &raw const (*publication).parent_path as *const ::core::ffi::c_char,
            &raw mut parent,
        ) == 0 as ::core::ffi::c_int
        && same_inode(&raw const (*publication).parent_identity, &raw mut parent)
            as ::core::ffi::c_int
            != 0;
}
unsafe extern "C" fn verify_cleanup_publication(
    mut job: *const storage_migration_job_t,
    mut context: *mut ::core::ffi::c_void,
) -> ::core::ffi::c_int {
    return if publication_still_verified(context as *const migration_publication_t)
        as ::core::ffi::c_int
        != 0
    {
        0 as ::core::ffi::c_int
    } else {
        -1 as ::core::ffi::c_int
    };
}
unsafe extern "C" fn verify_cleanup_s3_destination(
    mut job: *const storage_migration_job_t,
    mut context: *mut ::core::ffi::c_void,
) -> ::core::ffi::c_int {
    let mut target: *mut storage_target_t = context as *mut storage_target_t;
    let mut control: storage_transfer_control_t = storage_transfer_control_t {
        cancelled: Some(
            transfer_cancelled as unsafe extern "C" fn(*mut ::core::ffi::c_void) -> bool,
        ),
        context: job as *mut ::core::ffi::c_void,
        bandwidth_bps: (*job).bandwidth_limit_bps,
        job_uuid: ::core::ptr::null::<::core::ffi::c_char>(),
    };
    let mut error: [::core::ffi::c_char; 256] = [
        0 as ::core::ffi::c_char,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
    ];
    return storage_s3_verify(
        target,
        &raw const (*job).destination_object_key as *const ::core::ffi::c_char,
        (*job).bytes_total,
        &raw const (*job).checksum as *const ::core::ffi::c_char,
        &raw mut control,
        &raw mut error as *mut ::core::ffi::c_char,
    );
}
unsafe extern "C" fn bind_existing_destination(
    mut job: *const storage_migration_job_t,
    mut destination_path: *const ::core::ffi::c_char,
    mut expected_size: uint64_t,
    mut expected_checksum: *const ::core::ffi::c_char,
    mut publication: *mut migration_publication_t,
    mut error: *mut ::core::ffi::c_char,
) -> ::core::ffi::c_int {
    let mut parent_path: [::core::ffi::c_char; 512] = [0; 512];
    safe_strcpy(
        &raw mut parent_path as *mut ::core::ffi::c_char,
        destination_path,
        ::core::mem::size_of::<[::core::ffi::c_char; 512]>(),
        0 as size_t,
    );
    let mut parent_name: *mut ::core::ffi::c_char =
        dirname(&raw mut parent_path as *mut ::core::ffi::c_char);
    let mut leaf: *const ::core::ffi::c_char = strrchr(destination_path, '/' as ::core::ffi::c_int);
    leaf = if !leaf.is_null() {
        leaf.offset(1 as ::core::ffi::c_int as isize)
    } else {
        destination_path
    };
    let mut parent: ::core::ffi::c_int =
        open(parent_name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if parent < 0 as ::core::ffi::c_int {
        set_error(
            error,
            b"Cannot open existing destination parent\0".as_ptr() as *const ::core::ffi::c_char,
            parent_name,
        );
        return -1 as ::core::ffi::c_int;
    }
    let mut fd: ::core::ffi::c_int =
        openat(parent, leaf, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    let mut before: stat = stat {
        st_dev: 0,
        st_ino: 0,
        st_nlink: 0,
        st_mode: 0,
        st_uid: 0,
        st_gid: 0,
        __pad0: 0,
        st_rdev: 0,
        st_size: 0,
        st_blksize: 0,
        st_blocks: 0,
        st_atim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_mtim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_ctim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        __glibc_reserved: [0; 3],
    };
    let mut after: stat = stat {
        st_dev: 0,
        st_ino: 0,
        st_nlink: 0,
        st_mode: 0,
        st_uid: 0,
        st_gid: 0,
        __pad0: 0,
        st_rdev: 0,
        st_size: 0,
        st_blksize: 0,
        st_blocks: 0,
        st_atim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_mtim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_ctim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        __glibc_reserved: [0; 3],
    };
    let mut named: stat = stat {
        st_dev: 0,
        st_ino: 0,
        st_nlink: 0,
        st_mode: 0,
        st_uid: 0,
        st_gid: 0,
        __pad0: 0,
        st_rdev: 0,
        st_size: 0,
        st_blksize: 0,
        st_blocks: 0,
        st_atim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_mtim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_ctim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        __glibc_reserved: [0; 3],
    };
    let mut parent_identity: stat = stat {
        st_dev: 0,
        st_ino: 0,
        st_nlink: 0,
        st_mode: 0,
        st_uid: 0,
        st_gid: 0,
        __pad0: 0,
        st_rdev: 0,
        st_size: 0,
        st_blksize: 0,
        st_blocks: 0,
        st_atim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_mtim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_ctim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        __glibc_reserved: [0; 3],
    };
    let mut parent_named: stat = stat {
        st_dev: 0,
        st_ino: 0,
        st_nlink: 0,
        st_mode: 0,
        st_uid: 0,
        st_gid: 0,
        __pad0: 0,
        st_rdev: 0,
        st_size: 0,
        st_blksize: 0,
        st_blocks: 0,
        st_atim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_mtim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_ctim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        __glibc_reserved: [0; 3],
    };
    let mut size: uint64_t = 0 as uint64_t;
    let mut checksum: [::core::ffi::c_char; 65] = [0; 65];
    let mut result: ::core::ffi::c_int = -1 as ::core::ffi::c_int;
    if fd < 0 as ::core::ffi::c_int
        || fstat(fd, &raw mut before) != 0 as ::core::ffi::c_int
        || fstat(parent, &raw mut parent_identity) != 0 as ::core::ffi::c_int
    {
        set_error(
            error,
            b"Cannot bind existing destination\0".as_ptr() as *const ::core::ffi::c_char,
            destination_path,
        );
    } else if !(before.st_mode & __S_IFMT as __mode_t == 0o100000 as __mode_t) {
        *__errno_location() = EINVAL;
        set_error(
            error,
            b"Existing destination is not a regular file\0".as_ptr() as *const ::core::ffi::c_char,
            destination_path,
        );
        result = -2 as ::core::ffi::c_int;
    } else {
        result = sha256_descriptor(
            fd,
            destination_path,
            &raw mut size,
            job,
            &raw mut checksum as *mut ::core::ffi::c_char,
            error,
        );
        if result == 0 as ::core::ffi::c_int {
            if size != expected_size
                || strcmp(
                    &raw mut checksum as *mut ::core::ffi::c_char,
                    expected_checksum,
                ) != 0 as ::core::ffi::c_int
            {
                safe_strcpy(
                    error,
                    b"Existing destination changed after verification\0".as_ptr()
                        as *const ::core::ffi::c_char,
                    STORAGE_MIGRATION_ERROR_MAX as size_t,
                    0 as size_t,
                );
                result = -2 as ::core::ffi::c_int;
            } else if fstat(fd, &raw mut after) != 0 as ::core::ffi::c_int
                || fstatat(parent, leaf, &raw mut named, AT_SYMLINK_NOFOLLOW)
                    != 0 as ::core::ffi::c_int
                || lstat(parent_name, &raw mut parent_named) != 0 as ::core::ffi::c_int
            {
                set_error(
                    error,
                    b"Cannot inspect existing destination identity\0".as_ptr()
                        as *const ::core::ffi::c_char,
                    destination_path,
                );
                result = -1 as ::core::ffi::c_int;
            } else if !same_verified_file_unchanged(&raw mut before, &raw mut after)
                || !same_verified_file_unchanged(&raw mut after, &raw mut named)
                || !same_inode(&raw mut parent_identity, &raw mut parent_named)
            {
                safe_strcpy(
                    error,
                    b"Existing destination identity changed after verification\0".as_ptr()
                        as *const ::core::ffi::c_char,
                    STORAGE_MIGRATION_ERROR_MAX as size_t,
                    0 as size_t,
                );
                result = -2 as ::core::ffi::c_int;
            } else if fsync(fd) != 0 as ::core::ffi::c_int {
                set_error(
                    error,
                    b"Cannot sync existing destination file\0".as_ptr()
                        as *const ::core::ffi::c_char,
                    destination_path,
                );
                result = -1 as ::core::ffi::c_int;
            } else if fsync(parent) != 0 as ::core::ffi::c_int {
                set_error(
                    error,
                    b"Cannot sync existing destination parent\0".as_ptr()
                        as *const ::core::ffi::c_char,
                    parent_name,
                );
                result = -1 as ::core::ffi::c_int;
            } else {
                (*publication).fd = fd;
                (*publication).parent = parent;
                (*publication).identity = after;
                (*publication).parent_identity = parent_identity;
                safe_strcpy(
                    &raw mut (*publication).parent_path as *mut ::core::ffi::c_char,
                    parent_name,
                    ::core::mem::size_of::<[::core::ffi::c_char; 512]>(),
                    0 as size_t,
                );
                safe_strcpy(
                    &raw mut (*publication).leaf as *mut ::core::ffi::c_char,
                    leaf,
                    ::core::mem::size_of::<[::core::ffi::c_char; 512]>(),
                    0 as size_t,
                );
                return 0 as ::core::ffi::c_int;
            }
        }
    }
    if fd >= 0 as ::core::ffi::c_int {
        close(fd);
    }
    close(parent);
    return result;
}
unsafe extern "C" fn move_migration_noreplace(
    mut from: ::core::ffi::c_int,
    mut old_name: *const ::core::ffi::c_char,
    mut to: ::core::ffi::c_int,
    mut new_name: *const ::core::ffi::c_char,
) -> ::core::ffi::c_int {
    if syscall(
        SYS_renameat2 as ::core::ffi::c_long,
        from,
        old_name,
        to,
        new_name,
        1 as ::core::ffi::c_uint,
    ) as ::core::ffi::c_int
        == 0 as ::core::ffi::c_int
    {
        return 0 as ::core::ffi::c_int;
    }
    if !(*__errno_location() == ENOSYS
        || *__errno_location() == EINVAL
        || *__errno_location() == EOPNOTSUPP)
    {
        return -1 as ::core::ffi::c_int;
    }
    *__errno_location() = ENOTSUP;
    return -1 as ::core::ffi::c_int;
}
unsafe extern "C" fn remove_owned_staging(
    mut job: *const storage_migration_job_t,
    mut error: *mut ::core::ffi::c_char,
) -> ::core::ffi::c_int {
    if (*job).staging_path[0usize] == 0 {
        return 0 as ::core::ffi::c_int;
    }
    let mut parent_path: [::core::ffi::c_char; 512] = [0; 512];
    safe_strcpy(
        &raw mut parent_path as *mut ::core::ffi::c_char,
        &raw const (*job).staging_path as *const ::core::ffi::c_char,
        ::core::mem::size_of::<[::core::ffi::c_char; 512]>(),
        0 as size_t,
    );
    let mut parent_name: *mut ::core::ffi::c_char =
        dirname(&raw mut parent_path as *mut ::core::ffi::c_char);
    let mut leaf: *const ::core::ffi::c_char = strrchr(
        &raw const (*job).staging_path as *const ::core::ffi::c_char,
        '/' as ::core::ffi::c_int,
    );
    leaf = if !leaf.is_null() {
        leaf.offset(1 as ::core::ffi::c_int as isize)
    } else {
        &raw const (*job).staging_path as *const ::core::ffi::c_char
    };
    let mut parent: ::core::ffi::c_int =
        open(parent_name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if parent < 0 as ::core::ffi::c_int {
        set_error(
            error,
            b"Cannot inspect staging parent\0".as_ptr() as *const ::core::ffi::c_char,
            parent_name,
        );
        return -1 as ::core::ffi::c_int;
    }
    let mut fd: ::core::ffi::c_int =
        openat(parent, leaf, O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
    if fd < 0 as ::core::ffi::c_int && *__errno_location() == ENOENT {
        let mut dfd: ::core::ffi::c_int = dup(parent);
        let mut dir: *mut DIR = if dfd >= 0 as ::core::ffi::c_int {
            fdopendir(dfd)
        } else {
            ::core::ptr::null_mut::<DIR>()
        };
        if dir.is_null() {
            if dfd >= 0 as ::core::ffi::c_int {
                close(dfd);
            }
            close(parent);
            set_error(
                error,
                b"Cannot inspect private staging cleanup directories\0".as_ptr()
                    as *const ::core::ffi::c_char,
                parent_name,
            );
            return -1 as ::core::ffi::c_int;
        }
        let mut recovered: bool = r#false != 0;
        let mut scan_failed: bool = r#false != 0;
        let mut scan_pending: bool = r#false != 0;
        let mut cursor: [::core::ffi::c_char; 64] = [
            0 as ::core::ffi::c_char,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
        ];
        if db_storage_migration_legacy_scan_cursor(
            job,
            ::core::ptr::null::<::core::ffi::c_char>(),
            &raw mut cursor as *mut ::core::ffi::c_char,
        )
        .0 != db_storage_migration_result_t::DB_STORAGE_MIGRATION_OK.0
        {
            closedir(dir);
            close(parent);
            safe_strcpy(
                error,
                b"Cannot read legacy staging scan cursor\0".as_ptr() as *const ::core::ffi::c_char,
                STORAGE_MIGRATION_ERROR_MAX as size_t,
                0 as size_t,
            );
            return -1 as ::core::ffi::c_int;
        }
        let mut reclaim_prefix: [::core::ffi::c_char; 128] = [0; 128];
        let mut reclaim_prefix_len: ::core::ffi::c_int = snprintf(
            &raw mut reclaim_prefix as *mut ::core::ffi::c_char,
            ::core::mem::size_of::<[::core::ffi::c_char; 128]>(),
            b".migration-reclaim-%s-\0".as_ptr() as *const ::core::ffi::c_char,
            &raw const (*job).uuid as *const ::core::ffi::c_char,
        );
        if reclaim_prefix_len <= 0 as ::core::ffi::c_int
            || reclaim_prefix_len as size_t >= ::core::mem::size_of::<[::core::ffi::c_char; 128]>()
        {
            closedir(dir);
            close(parent);
            set_error(
                error,
                b"Cannot build private staging reclaim prefix\0".as_ptr()
                    as *const ::core::ffi::c_char,
                &raw const (*job).uuid as *const ::core::ffi::c_char,
            );
            return -1 as ::core::ffi::c_int;
        }
        let mut staging_marker: [::core::ffi::c_char; 53] = [0; 53];
        let mut marker_len: ::core::ffi::c_int = snprintf(
            &raw mut staging_marker as *mut ::core::ffi::c_char,
            ::core::mem::size_of::<[::core::ffi::c_char; 53]>(),
            b".migration-%s\0".as_ptr() as *const ::core::ffi::c_char,
            &raw const (*job).uuid as *const ::core::ffi::c_char,
        );
        let mut marker: *const ::core::ffi::c_char = if marker_len > 0 as ::core::ffi::c_int
            && (marker_len as size_t) < ::core::mem::size_of::<[::core::ffi::c_char; 53]>()
        {
            strstr(leaf, &raw mut staging_marker as *mut ::core::ffi::c_char)
        } else {
            ::core::ptr::null_mut::<::core::ffi::c_char>()
        };
        let mut publish_prefix: [::core::ffi::c_char; 512] = [0; 512];
        let mut publish_prefix_len: ::core::ffi::c_int = if !marker.is_null() && marker != leaf {
            snprintf(
                &raw mut publish_prefix as *mut ::core::ffi::c_char,
                ::core::mem::size_of::<[::core::ffi::c_char; 512]>(),
                b"%.*s.migration-%s.publish-\0".as_ptr() as *const ::core::ffi::c_char,
                marker.offset_from(leaf) as ::core::ffi::c_int,
                leaf,
                &raw const (*job).uuid as *const ::core::ffi::c_char,
            )
        } else {
            -1 as ::core::ffi::c_int
        };
        let mut destination_leaf: *const ::core::ffi::c_char = strrchr(
            &raw const (*job).destination_object_key as *const ::core::ffi::c_char,
            '/' as ::core::ffi::c_int,
        );
        destination_leaf = if !destination_leaf.is_null() {
            destination_leaf.offset(1 as ::core::ffi::c_int as isize)
        } else {
            &raw const (*job).destination_object_key as *const ::core::ffi::c_char
        };
        let mut old_publish_prefix: [::core::ffi::c_char; 512] = [0; 512];
        let mut old_publish_prefix_len: ::core::ffi::c_int = snprintf(
            &raw mut old_publish_prefix as *mut ::core::ffi::c_char,
            ::core::mem::size_of::<[::core::ffi::c_char; 512]>(),
            b"%s.migration-%s.publish-\0".as_ptr() as *const ::core::ffi::c_char,
            destination_leaf,
            &raw const (*job).uuid as *const ::core::ffi::c_char,
        );
        if old_publish_prefix_len <= 0 as ::core::ffi::c_int
            || old_publish_prefix_len as size_t
                >= ::core::mem::size_of::<[::core::ffi::c_char; 512]>()
        {
            closedir(dir);
            close(parent);
            set_error(
                error,
                b"Cannot build legacy publish prefix\0".as_ptr() as *const ::core::ffi::c_char,
                &raw const (*job).uuid as *const ::core::ffi::c_char,
            );
            return -1 as ::core::ffi::c_int;
        }
        if publish_prefix_len
            >= ::core::mem::size_of::<[::core::ffi::c_char; 512]>() as ::core::ffi::c_int
        {
            closedir(dir);
            close(parent);
            set_error(
                error,
                b"Cannot build private staging publish prefix\0".as_ptr()
                    as *const ::core::ffi::c_char,
                &raw const (*job).uuid as *const ::core::ffi::c_char,
            );
            return -1 as ::core::ffi::c_int;
        }
        let mut short_publish_prefix: [::core::ffi::c_char; 128] = [0; 128];
        let mut short_publish_prefix_len: ::core::ffi::c_int = snprintf(
            &raw mut short_publish_prefix as *mut ::core::ffi::c_char,
            ::core::mem::size_of::<[::core::ffi::c_char; 128]>(),
            b"migration-%s.publish-\0".as_ptr() as *const ::core::ffi::c_char,
            &raw const (*job).uuid as *const ::core::ffi::c_char,
        );
        if short_publish_prefix_len <= 0 as ::core::ffi::c_int
            || short_publish_prefix_len as size_t
                >= ::core::mem::size_of::<[::core::ffi::c_char; 128]>()
        {
            closedir(dir);
            close(parent);
            set_error(
                error,
                b"Cannot build short private staging publish prefix\0".as_ptr()
                    as *const ::core::ffi::c_char,
                &raw const (*job).uuid as *const ::core::ffi::c_char,
            );
            return -1 as ::core::ffi::c_int;
        }
        let mut phase: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
        while phase < 2 as ::core::ffi::c_int && !recovered && !scan_failed {
            let mut names: [[::core::ffi::c_char; 256]; 128] = [[0; 256]; 128];
            let mut count: size_t = 0 as size_t;
            let mut more: bool = r#false != 0;
            rewinddir(dir);
            let mut entry: *mut dirent = ::core::ptr::null_mut::<dirent>();
            *__errno_location() = 0 as ::core::ffi::c_int;
            loop {
                entry = readdir(dir);
                if entry.is_null() {
                    break;
                }
                let mut name: *const ::core::ffi::c_char =
                    &raw mut (*entry).d_name as *mut ::core::ffi::c_char;
                let mut legacy: bool = strncmp(
                    name,
                    b".migration-reclaim-\0".as_ptr() as *const ::core::ffi::c_char,
                    19 as size_t,
                ) == 0 as ::core::ffi::c_int
                    && strlen(name)
                        == (19 as ::core::ffi::c_int + LIGHTNVR_UUID_STRING_SIZE
                            - 1 as ::core::ffi::c_int) as size_t
                    && lightnvr_uuid_is_valid(name.offset(19 as ::core::ffi::c_int as isize))
                        as ::core::ffi::c_int
                        != 0;
                let mut scoped: bool = strncmp(
                    name,
                    &raw mut reclaim_prefix as *mut ::core::ffi::c_char,
                    reclaim_prefix_len as size_t,
                ) == 0 as ::core::ffi::c_int
                    || publish_prefix_len > 0 as ::core::ffi::c_int
                        && strncmp(
                            name,
                            &raw mut publish_prefix as *mut ::core::ffi::c_char,
                            publish_prefix_len as size_t,
                        ) == 0 as ::core::ffi::c_int
                    || strncmp(
                        name,
                        &raw mut short_publish_prefix as *mut ::core::ffi::c_char,
                        short_publish_prefix_len as size_t,
                    ) == 0 as ::core::ffi::c_int
                    || strncmp(
                        name,
                        &raw mut old_publish_prefix as *mut ::core::ffi::c_char,
                        old_publish_prefix_len as size_t,
                    ) == 0 as ::core::ffi::c_int;
                if phase == 0 as ::core::ffi::c_int && !scoped
                    || phase == 1 as ::core::ffi::c_int
                        && (!legacy
                            || strcmp(name, &raw mut cursor as *mut ::core::ffi::c_char)
                                <= 0 as ::core::ffi::c_int)
                {
                    continue;
                }
                if strlen(name) >= ::core::mem::size_of::<[::core::ffi::c_char; 256]>() {
                    scan_failed = r#true != 0;
                    break;
                } else {
                    let mut at: size_t = 0 as size_t;
                    while at < count
                        && strcmp(
                            &raw mut *(&raw mut names as *mut [::core::ffi::c_char; 256])
                                .offset(at as isize)
                                as *mut ::core::ffi::c_char,
                            name,
                        ) < 0 as ::core::ffi::c_int
                    {
                        at = at.wrapping_add(1);
                    }
                    if at >= 128 as size_t {
                        more = r#true != 0;
                    } else {
                        if count == 128 as size_t {
                            more = r#true != 0;
                        } else {
                            count = count.wrapping_add(1);
                        }
                        let mut i: size_t = count.wrapping_sub(1 as size_t);
                        while i > at {
                            strcpy(
                                &raw mut *(&raw mut names as *mut [::core::ffi::c_char; 256])
                                    .offset(i as isize)
                                    as *mut ::core::ffi::c_char,
                                &raw mut *(&raw mut names as *mut [::core::ffi::c_char; 256])
                                    .offset(i.wrapping_sub(1 as size_t) as isize)
                                    as *mut ::core::ffi::c_char,
                            );
                            i = i.wrapping_sub(1);
                        }
                        strcpy(
                            &raw mut *(&raw mut names as *mut [::core::ffi::c_char; 256])
                                .offset(at as isize)
                                as *mut ::core::ffi::c_char,
                            name,
                        );
                    }
                }
            }
            if *__errno_location() != 0 as ::core::ffi::c_int {
                scan_failed = r#true != 0;
            }
            if scan_failed {
                break;
            }
            let mut index: size_t = 0 as size_t;
            while index < count && !recovered && !scan_failed {
                let mut name_0: *const ::core::ffi::c_char =
                    &raw mut *(&raw mut names as *mut [::core::ffi::c_char; 256])
                        .offset(index as isize) as *mut ::core::ffi::c_char;
                let mut legacy_0: bool = phase == 1 as ::core::ffi::c_int;
                let mut publish_match: bool = publish_prefix_len > 0 as ::core::ffi::c_int
                    && strncmp(
                        name_0,
                        &raw mut publish_prefix as *mut ::core::ffi::c_char,
                        publish_prefix_len as size_t,
                    ) == 0 as ::core::ffi::c_int
                    || strncmp(
                        name_0,
                        &raw mut short_publish_prefix as *mut ::core::ffi::c_char,
                        short_publish_prefix_len as size_t,
                    ) == 0 as ::core::ffi::c_int
                    || strncmp(
                        name_0,
                        &raw mut old_publish_prefix as *mut ::core::ffi::c_char,
                        old_publish_prefix_len as size_t,
                    ) == 0 as ::core::ffi::c_int;
                let mut artifact: *const ::core::ffi::c_char =
                    if publish_match as ::core::ffi::c_int != 0 {
                        b"verified\0".as_ptr() as *const ::core::ffi::c_char
                    } else {
                        b"owned\0".as_ptr() as *const ::core::ffi::c_char
                    };
                let mut r#priv: ::core::ffi::c_int = openat(
                    parent,
                    name_0,
                    O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC,
                );
                if r#priv < 0 as ::core::ffi::c_int {
                    scan_failed = r#true != 0;
                    break;
                } else {
                    let mut private_named: stat = stat {
                        st_dev: 0,
                        st_ino: 0,
                        st_nlink: 0,
                        st_mode: 0,
                        st_uid: 0,
                        st_gid: 0,
                        __pad0: 0,
                        st_rdev: 0,
                        st_size: 0,
                        st_blksize: 0,
                        st_blocks: 0,
                        st_atim: timespec {
                            tv_sec: 0,
                            tv_nsec: 0,
                        },
                        st_mtim: timespec {
                            tv_sec: 0,
                            tv_nsec: 0,
                        },
                        st_ctim: timespec {
                            tv_sec: 0,
                            tv_nsec: 0,
                        },
                        __glibc_reserved: [0; 3],
                    };
                    let mut private_held: stat = stat {
                        st_dev: 0,
                        st_ino: 0,
                        st_nlink: 0,
                        st_mode: 0,
                        st_uid: 0,
                        st_gid: 0,
                        __pad0: 0,
                        st_rdev: 0,
                        st_size: 0,
                        st_blksize: 0,
                        st_blocks: 0,
                        st_atim: timespec {
                            tv_sec: 0,
                            tv_nsec: 0,
                        },
                        st_mtim: timespec {
                            tv_sec: 0,
                            tv_nsec: 0,
                        },
                        st_ctim: timespec {
                            tv_sec: 0,
                            tv_nsec: 0,
                        },
                        __glibc_reserved: [0; 3],
                    };
                    let mut artifact_named: stat = stat {
                        st_dev: 0,
                        st_ino: 0,
                        st_nlink: 0,
                        st_mode: 0,
                        st_uid: 0,
                        st_gid: 0,
                        __pad0: 0,
                        st_rdev: 0,
                        st_size: 0,
                        st_blksize: 0,
                        st_blocks: 0,
                        st_atim: timespec {
                            tv_sec: 0,
                            tv_nsec: 0,
                        },
                        st_mtim: timespec {
                            tv_sec: 0,
                            tv_nsec: 0,
                        },
                        st_ctim: timespec {
                            tv_sec: 0,
                            tv_nsec: 0,
                        },
                        __glibc_reserved: [0; 3],
                    };
                    let mut held: stat = stat {
                        st_dev: 0,
                        st_ino: 0,
                        st_nlink: 0,
                        st_mode: 0,
                        st_uid: 0,
                        st_gid: 0,
                        __pad0: 0,
                        st_rdev: 0,
                        st_size: 0,
                        st_blksize: 0,
                        st_blocks: 0,
                        st_atim: timespec {
                            tv_sec: 0,
                            tv_nsec: 0,
                        },
                        st_mtim: timespec {
                            tv_sec: 0,
                            tv_nsec: 0,
                        },
                        st_ctim: timespec {
                            tv_sec: 0,
                            tv_nsec: 0,
                        },
                        __glibc_reserved: [0; 3],
                    };
                    let mut private_ok: bool =
                        fstatat(parent, name_0, &raw mut private_named, AT_SYMLINK_NOFOLLOW)
                            == 0 as ::core::ffi::c_int
                            && fstat(r#priv, &raw mut private_held) == 0 as ::core::ffi::c_int
                            && same_inode(&raw mut private_named, &raw mut private_held)
                                as ::core::ffi::c_int
                                != 0
                            && private_held.st_uid == geteuid()
                            && private_held.st_mode & 0o777 as __mode_t == 0o700 as __mode_t;
                    let mut artifact_fd: ::core::ffi::c_int =
                        if private_ok as ::core::ffi::c_int != 0 {
                            openat(
                                r#priv,
                                artifact,
                                O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC,
                            )
                        } else {
                            -1 as ::core::ffi::c_int
                        };
                    if !private_ok {
                        scan_failed = r#true != 0;
                    }
                    if private_ok as ::core::ffi::c_int != 0
                        && artifact_fd < 0 as ::core::ffi::c_int
                        && *__errno_location() != ENOENT
                    {
                        scan_failed = r#true != 0;
                    }
                    let mut artifact_ok: bool = artifact_fd >= 0 as ::core::ffi::c_int
                        && fstat(artifact_fd, &raw mut held) == 0 as ::core::ffi::c_int
                        && fstatat(
                            r#priv,
                            artifact,
                            &raw mut artifact_named,
                            AT_SYMLINK_NOFOLLOW,
                        ) == 0 as ::core::ffi::c_int
                        && held.st_mode & __S_IFMT as __mode_t == 0o100000 as __mode_t
                        && same_inode(&raw mut held, &raw mut artifact_named) as ::core::ffi::c_int
                            != 0;
                    if artifact_fd >= 0 as ::core::ffi::c_int && !artifact_ok {
                        scan_failed = r#true != 0;
                    }
                    if !legacy_0
                        && artifact_ok as ::core::ffi::c_int != 0
                        && (held.st_dev as uint64_t != (*job).staging_dev
                            || held.st_ino as uint64_t != (*job).staging_ino)
                    {
                        scan_failed = r#true != 0;
                    }
                    if artifact_ok as ::core::ffi::c_int != 0
                        && held.st_dev as uint64_t == (*job).staging_dev
                        && held.st_ino as uint64_t == (*job).staging_ino
                    {
                        recovered = r#true != 0;
                        if unlinkat(r#priv, artifact, 0 as ::core::ffi::c_int)
                            != 0 as ::core::ffi::c_int
                        {
                            scan_failed = r#true != 0;
                        }
                    } else if private_ok as ::core::ffi::c_int != 0
                        && artifact_fd < 0 as ::core::ffi::c_int
                        && *__errno_location() == ENOENT
                        && !legacy_0
                    {
                        if fsync(r#priv) != 0 as ::core::ffi::c_int
                            || fsync(parent) != 0 as ::core::ffi::c_int
                            || fstatat(parent, name_0, &raw mut private_named, AT_SYMLINK_NOFOLLOW)
                                != 0 as ::core::ffi::c_int
                            || !same_inode(&raw mut private_named, &raw mut private_held)
                            || unlinkat(parent, name_0, AT_REMOVEDIR) != 0 as ::core::ffi::c_int
                            || fsync(parent) != 0 as ::core::ffi::c_int
                        {
                            scan_failed = r#true != 0;
                        }
                    }
                    if recovered as ::core::ffi::c_int != 0
                        && !scan_failed
                        && (fsync(r#priv) != 0 as ::core::ffi::c_int
                            || fsync(parent) != 0 as ::core::ffi::c_int
                            || fstatat(parent, name_0, &raw mut private_named, AT_SYMLINK_NOFOLLOW)
                                != 0 as ::core::ffi::c_int
                            || !same_inode(&raw mut private_named, &raw mut private_held)
                            || unlinkat(parent, name_0, AT_REMOVEDIR) != 0 as ::core::ffi::c_int
                            || fsync(parent) != 0 as ::core::ffi::c_int
                            || db_storage_migration_clear_staging(
                                &raw const (*job).uuid as *const ::core::ffi::c_char,
                                &raw const (*job).staging_path as *const ::core::ffi::c_char,
                                (*job).staging_dev,
                                (*job).staging_ino,
                            )
                            .0 != db_storage_migration_result_t::DB_STORAGE_MIGRATION_OK.0)
                    {
                        scan_failed = r#true != 0;
                    }
                    if artifact_fd >= 0 as ::core::ffi::c_int {
                        close(artifact_fd);
                    }
                    close(r#priv);
                    index = index.wrapping_add(1);
                }
            }
            if !recovered && !scan_failed && more as ::core::ffi::c_int != 0 {
                if phase == 0 as ::core::ffi::c_int {
                    scan_pending = r#true != 0;
                } else if db_storage_migration_legacy_scan_cursor(
                    job,
                    &raw mut *(&raw mut names as *mut [::core::ffi::c_char; 256])
                        .offset(count.wrapping_sub(1 as size_t) as isize)
                        as *mut ::core::ffi::c_char,
                    &raw mut cursor as *mut ::core::ffi::c_char,
                )
                .0 != db_storage_migration_result_t::DB_STORAGE_MIGRATION_OK.0
                {
                    scan_failed = r#true != 0;
                } else {
                    scan_pending = r#true != 0;
                }
            }
            if scan_pending {
                break;
            }
            phase += 1;
        }
        closedir(dir);
        if scan_failed {
            close(parent);
            safe_strcpy(
                error,
                b"Private staging cleanup could not be completed\0".as_ptr()
                    as *const ::core::ffi::c_char,
                STORAGE_MIGRATION_ERROR_MAX as size_t,
                0 as size_t,
            );
            return -1 as ::core::ffi::c_int;
        }
        if recovered {
            close(parent);
            return 0 as ::core::ffi::c_int;
        }
        if scan_pending {
            close(parent);
            safe_strcpy(
                error,
                b"Legacy staging scan continues on next retry\0".as_ptr()
                    as *const ::core::ffi::c_char,
                STORAGE_MIGRATION_ERROR_MAX as size_t,
                0 as size_t,
            );
            return -4 as ::core::ffi::c_int;
        }
        let mut clear_result: ::core::ffi::c_int = if fsync(parent) == 0 as ::core::ffi::c_int
            && db_storage_migration_clear_staging(
                &raw const (*job).uuid as *const ::core::ffi::c_char,
                &raw const (*job).staging_path as *const ::core::ffi::c_char,
                (*job).staging_dev,
                (*job).staging_ino,
            )
            .0 == db_storage_migration_result_t::DB_STORAGE_MIGRATION_OK.0
        {
            0 as ::core::ffi::c_int
        } else {
            -1 as ::core::ffi::c_int
        };
        close(parent);
        return clear_result;
    }
    let mut held_0: stat = stat {
        st_dev: 0,
        st_ino: 0,
        st_nlink: 0,
        st_mode: 0,
        st_uid: 0,
        st_gid: 0,
        __pad0: 0,
        st_rdev: 0,
        st_size: 0,
        st_blksize: 0,
        st_blocks: 0,
        st_atim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_mtim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_ctim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        __glibc_reserved: [0; 3],
    };
    let mut named: stat = stat {
        st_dev: 0,
        st_ino: 0,
        st_nlink: 0,
        st_mode: 0,
        st_uid: 0,
        st_gid: 0,
        __pad0: 0,
        st_rdev: 0,
        st_size: 0,
        st_blksize: 0,
        st_blocks: 0,
        st_atim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_mtim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_ctim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        __glibc_reserved: [0; 3],
    };
    if fd < 0 as ::core::ffi::c_int
        || fstat(fd, &raw mut held_0) != 0 as ::core::ffi::c_int
        || !(held_0.st_mode & __S_IFMT as __mode_t == 0o100000 as __mode_t)
        || held_0.st_dev as uint64_t != (*job).staging_dev
        || held_0.st_ino as uint64_t != (*job).staging_ino
        || fstatat(parent, leaf, &raw mut named, AT_SYMLINK_NOFOLLOW) != 0 as ::core::ffi::c_int
        || !same_inode(&raw mut held_0, &raw mut named)
    {
        safe_strcpy(
            error,
            b"Staging identity changed; retained\0".as_ptr() as *const ::core::ffi::c_char,
            STORAGE_MIGRATION_ERROR_MAX as size_t,
            0 as size_t,
        );
        if fd >= 0 as ::core::ffi::c_int {
            close(fd);
        }
        close(parent);
        return -1 as ::core::ffi::c_int;
    }
    let mut private_name: [::core::ffi::c_char; 96] = [0; 96];
    let mut nonce: [::core::ffi::c_char; 37] = [0; 37];
    if lightnvr_uuid_generate_v4(&raw mut nonce as *mut ::core::ffi::c_char)
        != 0 as ::core::ffi::c_int
        || snprintf(
            &raw mut private_name as *mut ::core::ffi::c_char,
            ::core::mem::size_of::<[::core::ffi::c_char; 96]>(),
            b".migration-reclaim-%s-%s\0".as_ptr() as *const ::core::ffi::c_char,
            &raw const (*job).uuid as *const ::core::ffi::c_char,
            &raw mut nonce as *mut ::core::ffi::c_char,
        ) >= ::core::mem::size_of::<[::core::ffi::c_char; 96]>() as ::core::ffi::c_int
        || mkdirat(
            parent,
            &raw mut private_name as *mut ::core::ffi::c_char,
            0o700 as __mode_t,
        ) != 0 as ::core::ffi::c_int
    {
        set_error(
            error,
            b"Cannot create private staging cleanup directory\0".as_ptr()
                as *const ::core::ffi::c_char,
            parent_name,
        );
        close(fd);
        close(parent);
        return -1 as ::core::ffi::c_int;
    }
    let mut private_identity: stat = stat {
        st_dev: 0,
        st_ino: 0,
        st_nlink: 0,
        st_mode: 0,
        st_uid: 0,
        st_gid: 0,
        __pad0: 0,
        st_rdev: 0,
        st_size: 0,
        st_blksize: 0,
        st_blocks: 0,
        st_atim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_mtim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_ctim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        __glibc_reserved: [0; 3],
    };
    let mut private_opened: stat = stat {
        st_dev: 0,
        st_ino: 0,
        st_nlink: 0,
        st_mode: 0,
        st_uid: 0,
        st_gid: 0,
        __pad0: 0,
        st_rdev: 0,
        st_size: 0,
        st_blksize: 0,
        st_blocks: 0,
        st_atim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_mtim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_ctim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        __glibc_reserved: [0; 3],
    };
    if fstatat(
        parent,
        &raw mut private_name as *mut ::core::ffi::c_char,
        &raw mut private_identity,
        AT_SYMLINK_NOFOLLOW,
    ) != 0 as ::core::ffi::c_int
        || !(private_identity.st_mode & __S_IFMT as __mode_t == 0o40000 as __mode_t)
        || private_identity.st_uid != geteuid()
        || private_identity.st_mode & 0o777 as __mode_t != 0o700 as __mode_t
    {
        close(fd);
        close(parent);
        return -1 as ::core::ffi::c_int;
    }
    let mut private_fd: ::core::ffi::c_int = openat(
        parent,
        &raw mut private_name as *mut ::core::ffi::c_char,
        O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC,
    );
    if private_fd < 0 as ::core::ffi::c_int
        || fstat(private_fd, &raw mut private_opened) != 0 as ::core::ffi::c_int
        || !same_inode(&raw mut private_identity, &raw mut private_opened)
    {
        if private_fd >= 0 as ::core::ffi::c_int {
            close(private_fd);
        }
        close(fd);
        close(parent);
        return -1 as ::core::ffi::c_int;
    }
    let mut result: ::core::ffi::c_int = -1 as ::core::ffi::c_int;
    let mut moved: bool = r#false != 0;
    if private_fd >= 0 as ::core::ffi::c_int
        && move_migration_noreplace(
            parent,
            leaf,
            private_fd,
            b"owned\0".as_ptr() as *const ::core::ffi::c_char,
        ) == 0 as ::core::ffi::c_int
    {
        moved = r#true != 0;
        if fstatat(
            private_fd,
            b"owned\0".as_ptr() as *const ::core::ffi::c_char,
            &raw mut named,
            AT_SYMLINK_NOFOLLOW,
        ) == 0 as ::core::ffi::c_int
            && fstat(fd, &raw mut held_0) == 0 as ::core::ffi::c_int
            && named.st_mode & __S_IFMT as __mode_t == 0o100000 as __mode_t
            && named.st_dev as uint64_t == (*job).staging_dev
            && named.st_ino as uint64_t == (*job).staging_ino
            && same_inode(&raw mut held_0, &raw mut named) as ::core::ffi::c_int != 0
            && unlinkat(
                private_fd,
                b"owned\0".as_ptr() as *const ::core::ffi::c_char,
                0 as ::core::ffi::c_int,
            ) == 0 as ::core::ffi::c_int
        {
            moved = r#false != 0;
            if fsync(private_fd) == 0 as ::core::ffi::c_int
                && fsync(parent) == 0 as ::core::ffi::c_int
            {
                result = 0 as ::core::ffi::c_int;
            }
        }
    }
    if moved as ::core::ffi::c_int != 0
        && move_migration_noreplace(
            private_fd,
            b"owned\0".as_ptr() as *const ::core::ffi::c_char,
            parent,
            leaf,
        ) == 0 as ::core::ffi::c_int
    {
        moved = r#false != 0;
        if fsync(private_fd) != 0 as ::core::ffi::c_int || fsync(parent) != 0 as ::core::ffi::c_int
        {
            result = -1 as ::core::ffi::c_int;
        }
    }
    if moved {
        safe_strcpy(
            error,
            b"Staging cleanup artifact retained in private directory\0".as_ptr()
                as *const ::core::ffi::c_char,
            STORAGE_MIGRATION_ERROR_MAX as size_t,
            0 as size_t,
        );
    }
    if !moved
        && (fstatat(
            parent,
            &raw mut private_name as *mut ::core::ffi::c_char,
            &raw mut private_opened,
            AT_SYMLINK_NOFOLLOW,
        ) != 0 as ::core::ffi::c_int
            || !same_inode(&raw mut private_identity, &raw mut private_opened)
            || unlinkat(
                parent,
                &raw mut private_name as *mut ::core::ffi::c_char,
                AT_REMOVEDIR,
            ) != 0 as ::core::ffi::c_int
            || fsync(parent) != 0 as ::core::ffi::c_int)
    {
        result = -1 as ::core::ffi::c_int;
    }
    if result == 0 as ::core::ffi::c_int
        && db_storage_migration_clear_staging(
            &raw const (*job).uuid as *const ::core::ffi::c_char,
            &raw const (*job).staging_path as *const ::core::ffi::c_char,
            (*job).staging_dev,
            (*job).staging_ino,
        )
        .0 != db_storage_migration_result_t::DB_STORAGE_MIGRATION_OK.0
    {
        result = -1 as ::core::ffi::c_int;
    }
    if private_fd >= 0 as ::core::ffi::c_int {
        close(private_fd);
    }
    close(fd);
    close(parent);
    return result;
}
unsafe extern "C" fn publish_verified_temporary(
    mut descriptor: ::core::ffi::c_int,
    mut verified: *const stat,
    mut temporary: *const ::core::ffi::c_char,
    mut destination: *const ::core::ffi::c_char,
    mut job: *const storage_migration_job_t,
    mut expected_size: uint64_t,
    mut expected_checksum: *const ::core::ffi::c_char,
    mut publication: *mut migration_publication_t,
    mut error: *mut ::core::ffi::c_char,
) -> ::core::ffi::c_int {
    let mut published_size: uint64_t = 0;
    let mut published_checksum: [::core::ffi::c_char; 65] = [0; 65];
    let mut rehashed: stat = stat {
        st_dev: 0,
        st_ino: 0,
        st_nlink: 0,
        st_mode: 0,
        st_uid: 0,
        st_gid: 0,
        __pad0: 0,
        st_rdev: 0,
        st_size: 0,
        st_blksize: 0,
        st_blocks: 0,
        st_atim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_mtim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_ctim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        __glibc_reserved: [0; 3],
    };
    let mut hash_result: ::core::ffi::c_int = 0;
    let mut published_before_hash: stat = stat {
        st_dev: 0,
        st_ino: 0,
        st_nlink: 0,
        st_mode: 0,
        st_uid: 0,
        st_gid: 0,
        __pad0: 0,
        st_rdev: 0,
        st_size: 0,
        st_blksize: 0,
        st_blocks: 0,
        st_atim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_mtim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_ctim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        __glibc_reserved: [0; 3],
    };
    let mut published_identity: stat = stat {
        st_dev: 0,
        st_ino: 0,
        st_nlink: 0,
        st_mode: 0,
        st_uid: 0,
        st_gid: 0,
        __pad0: 0,
        st_rdev: 0,
        st_size: 0,
        st_blksize: 0,
        st_blocks: 0,
        st_atim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_mtim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_ctim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        __glibc_reserved: [0; 3],
    };
    let mut parent_path: [::core::ffi::c_char; 512] = [0; 512];
    let mut private_name: [::core::ffi::c_char; 512] = [
        0 as ::core::ffi::c_char,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
    ];
    safe_strcpy(
        &raw mut parent_path as *mut ::core::ffi::c_char,
        destination,
        ::core::mem::size_of::<[::core::ffi::c_char; 512]>(),
        0 as size_t,
    );
    let mut parent_name: *mut ::core::ffi::c_char =
        dirname(&raw mut parent_path as *mut ::core::ffi::c_char);
    let mut destination_leaf: *const ::core::ffi::c_char =
        strrchr(destination, '/' as ::core::ffi::c_int);
    destination_leaf = if !destination_leaf.is_null() {
        destination_leaf.offset(1 as ::core::ffi::c_int as isize)
    } else {
        destination
    };
    let mut temporary_leaf: *const ::core::ffi::c_char =
        strrchr(temporary, '/' as ::core::ffi::c_int);
    temporary_leaf = if !temporary_leaf.is_null() {
        temporary_leaf.offset(1 as ::core::ffi::c_int as isize)
    } else {
        temporary
    };
    let mut parent: ::core::ffi::c_int =
        open(parent_name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    let mut private_fd: ::core::ffi::c_int = -1 as ::core::ffi::c_int;
    let mut result: ::core::ffi::c_int = -1 as ::core::ffi::c_int;
    let mut private_created: bool = r#false != 0;
    let mut identity_known: bool = r#false != 0;
    let mut retained: bool = r#false != 0;
    let mut directory_identity: stat = stat {
        st_dev: 0,
        st_ino: 0,
        st_nlink: 0,
        st_mode: 0,
        st_uid: 0,
        st_gid: 0,
        __pad0: 0,
        st_rdev: 0,
        st_size: 0,
        st_blksize: 0,
        st_blocks: 0,
        st_atim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_mtim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_ctim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        __glibc_reserved: [0; 3],
    };
    let mut current: stat = stat {
        st_dev: 0,
        st_ino: 0,
        st_nlink: 0,
        st_mode: 0,
        st_uid: 0,
        st_gid: 0,
        __pad0: 0,
        st_rdev: 0,
        st_size: 0,
        st_blksize: 0,
        st_blocks: 0,
        st_atim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_mtim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_ctim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        __glibc_reserved: [0; 3],
    };
    let mut parent_identity: stat = stat {
        st_dev: 0,
        st_ino: 0,
        st_nlink: 0,
        st_mode: 0,
        st_uid: 0,
        st_gid: 0,
        __pad0: 0,
        st_rdev: 0,
        st_size: 0,
        st_blksize: 0,
        st_blocks: 0,
        st_atim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_mtim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_ctim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        __glibc_reserved: [0; 3],
    };
    '_finish: {
        if !(parent < 0 as ::core::ffi::c_int
            || fstat(parent, &raw mut parent_identity) != 0 as ::core::ffi::c_int)
        {
            let mut attempt: ::core::ffi::c_uint = 0 as ::core::ffi::c_uint;
            while attempt < 4 as ::core::ffi::c_uint {
                let mut uuid: [::core::ffi::c_char; 37] = [0; 37];
                if lightnvr_uuid_generate_v4(&raw mut uuid as *mut ::core::ffi::c_char)
                    != 0 as ::core::ffi::c_int
                {
                    break '_finish;
                }
                let mut length: ::core::ffi::c_int = snprintf(
                    &raw mut private_name as *mut ::core::ffi::c_char,
                    ::core::mem::size_of::<[::core::ffi::c_char; 512]>(),
                    b"migration-%s.publish-%s\0".as_ptr() as *const ::core::ffi::c_char,
                    &raw const (*job).uuid as *const ::core::ffi::c_char,
                    &raw mut uuid as *mut ::core::ffi::c_char,
                );
                if length < 0 as ::core::ffi::c_int
                    || length as size_t >= ::core::mem::size_of::<[::core::ffi::c_char; 512]>()
                {
                    *__errno_location() = ENAMETOOLONG;
                    break '_finish;
                } else if mkdirat(
                    parent,
                    &raw mut private_name as *mut ::core::ffi::c_char,
                    0o700 as __mode_t,
                ) == 0 as ::core::ffi::c_int
                {
                    private_created = r#true != 0;
                    break;
                } else {
                    if *__errno_location() != EEXIST {
                        break '_finish;
                    }
                    attempt = attempt.wrapping_add(1);
                }
            }
            if !(!private_created
                || fstatat(
                    parent,
                    &raw mut private_name as *mut ::core::ffi::c_char,
                    &raw mut directory_identity,
                    AT_SYMLINK_NOFOLLOW,
                ) != 0 as ::core::ffi::c_int)
            {
                identity_known = r#true != 0;
                if !(directory_identity.st_mode & __S_IFMT as __mode_t == 0o40000 as __mode_t)
                    || directory_identity.st_uid != geteuid()
                    || directory_identity.st_mode & 0o777 as __mode_t != 0o700 as __mode_t
                {
                    *__errno_location() = EPERM;
                } else {
                    private_fd = openat(
                        parent,
                        &raw mut private_name as *mut ::core::ffi::c_char,
                        O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC,
                    );
                    if !(private_fd < 0 as ::core::ffi::c_int
                        || fstat(private_fd, &raw mut current) != 0 as ::core::ffi::c_int
                        || !same_inode(&raw mut directory_identity, &raw mut current))
                    {
                        if move_migration_noreplace(
                            parent,
                            temporary_leaf,
                            private_fd,
                            b"verified\0".as_ptr() as *const ::core::ffi::c_char,
                        ) == 0 as ::core::ffi::c_int
                        {
                            retained = r#true != 0;
                            if fstatat(
                                private_fd,
                                b"verified\0".as_ptr() as *const ::core::ffi::c_char,
                                &raw mut current,
                                AT_SYMLINK_NOFOLLOW,
                            ) != 0 as ::core::ffi::c_int
                                || !same_verified_file(verified, &raw mut current)
                            {
                                safe_strcpy(
                                    error,
                                    b"Temporary identity changed after verification; retained\0"
                                        .as_ptr()
                                        as *const ::core::ffi::c_char,
                                    STORAGE_MIGRATION_ERROR_MAX as size_t,
                                    0 as size_t,
                                );
                                result = -2 as ::core::ffi::c_int;
                            } else {
                                published_size = 0 as uint64_t;
                                published_checksum = [0; 65];
                                rehashed = stat {
                                    st_dev: 0,
                                    st_ino: 0,
                                    st_nlink: 0,
                                    st_mode: 0,
                                    st_uid: 0,
                                    st_gid: 0,
                                    __pad0: 0,
                                    st_rdev: 0,
                                    st_size: 0,
                                    st_blksize: 0,
                                    st_blocks: 0,
                                    st_atim: timespec {
                                        tv_sec: 0,
                                        tv_nsec: 0,
                                    },
                                    st_mtim: timespec {
                                        tv_sec: 0,
                                        tv_nsec: 0,
                                    },
                                    st_ctim: timespec {
                                        tv_sec: 0,
                                        tv_nsec: 0,
                                    },
                                    __glibc_reserved: [0; 3],
                                };
                                hash_result = sha256_descriptor(
                                    descriptor,
                                    temporary,
                                    &raw mut published_size,
                                    job,
                                    &raw mut published_checksum as *mut ::core::ffi::c_char,
                                    error,
                                );
                                if hash_result != 0 as ::core::ffi::c_int {
                                    result = hash_result;
                                } else if fstat(descriptor, &raw mut rehashed)
                                    != 0 as ::core::ffi::c_int
                                {
                                    set_error(
                                        error,
                                        b"Cannot recheck verified temporary\0".as_ptr()
                                            as *const ::core::ffi::c_char,
                                        temporary,
                                    );
                                    result = -1 as ::core::ffi::c_int;
                                } else if published_size != expected_size
                                    || strcmp(
                                        &raw mut published_checksum as *mut ::core::ffi::c_char,
                                        expected_checksum,
                                    ) != 0 as ::core::ffi::c_int
                                    || !same_verified_file_unchanged(
                                        &raw mut current,
                                        &raw mut rehashed,
                                    )
                                {
                                    safe_strcpy(
                                        error,
                                        b"Verified temporary content changed before publication\0"
                                            .as_ptr()
                                            as *const ::core::ffi::c_char,
                                        STORAGE_MIGRATION_ERROR_MAX as size_t,
                                        0 as size_t,
                                    );
                                    result = -2 as ::core::ffi::c_int;
                                } else if move_migration_noreplace(
                                    private_fd,
                                    b"verified\0".as_ptr() as *const ::core::ffi::c_char,
                                    parent,
                                    destination_leaf,
                                ) != 0 as ::core::ffi::c_int
                                {
                                    if *__errno_location() == EEXIST {
                                        safe_strcpy(
                                            error,
                                            b"Destination appeared while migration was copying\0"
                                                .as_ptr()
                                                as *const ::core::ffi::c_char,
                                            STORAGE_MIGRATION_ERROR_MAX as size_t,
                                            0 as size_t,
                                        );
                                        result = -2 as ::core::ffi::c_int;
                                    } else {
                                        set_error(
                                            error,
                                            b"Cannot publish verified destination\0".as_ptr()
                                                as *const ::core::ffi::c_char,
                                            destination,
                                        );
                                    }
                                } else if fsync(private_fd) != 0 as ::core::ffi::c_int {
                                    set_error(
                                        error,
                                        b"Cannot sync private staging directory after publication\0"
                                            .as_ptr()
                                            as *const ::core::ffi::c_char,
                                        temporary,
                                    );
                                    break '_finish;
                                } else if fsync(parent) != 0 as ::core::ffi::c_int {
                                    set_error(
                                        error,
                                        b"Cannot sync published destination directory\0".as_ptr()
                                            as *const ::core::ffi::c_char,
                                        destination,
                                    );
                                    break '_finish;
                                } else {
                                    retained = r#false != 0;
                                    published_before_hash = stat {
                                        st_dev: 0,
                                        st_ino: 0,
                                        st_nlink: 0,
                                        st_mode: 0,
                                        st_uid: 0,
                                        st_gid: 0,
                                        __pad0: 0,
                                        st_rdev: 0,
                                        st_size: 0,
                                        st_blksize: 0,
                                        st_blocks: 0,
                                        st_atim: timespec {
                                            tv_sec: 0,
                                            tv_nsec: 0,
                                        },
                                        st_mtim: timespec {
                                            tv_sec: 0,
                                            tv_nsec: 0,
                                        },
                                        st_ctim: timespec {
                                            tv_sec: 0,
                                            tv_nsec: 0,
                                        },
                                        __glibc_reserved: [0; 3],
                                    };
                                    if fstat(descriptor, &raw mut published_before_hash)
                                        != 0 as ::core::ffi::c_int
                                    {
                                        set_error(
                                            error,
                                            b"Cannot snapshot published destination before final verification\0"
                                                .as_ptr() as *const ::core::ffi::c_char,
                                            destination,
                                        );
                                        break '_finish;
                                    } else {
                                        hash_result = sha256_descriptor(
                                            descriptor,
                                            temporary,
                                            &raw mut published_size,
                                            job,
                                            &raw mut published_checksum as *mut ::core::ffi::c_char,
                                            error,
                                        );
                                        published_identity = stat {
                                            st_dev: 0,
                                            st_ino: 0,
                                            st_nlink: 0,
                                            st_mode: 0,
                                            st_uid: 0,
                                            st_gid: 0,
                                            __pad0: 0,
                                            st_rdev: 0,
                                            st_size: 0,
                                            st_blksize: 0,
                                            st_blocks: 0,
                                            st_atim: timespec {
                                                tv_sec: 0,
                                                tv_nsec: 0,
                                            },
                                            st_mtim: timespec {
                                                tv_sec: 0,
                                                tv_nsec: 0,
                                            },
                                            st_ctim: timespec {
                                                tv_sec: 0,
                                                tv_nsec: 0,
                                            },
                                            __glibc_reserved: [0; 3],
                                        };
                                        if hash_result != 0 as ::core::ffi::c_int
                                            || published_size != expected_size
                                            || strcmp(
                                                &raw mut published_checksum
                                                    as *mut ::core::ffi::c_char,
                                                expected_checksum,
                                            ) != 0 as ::core::ffi::c_int
                                            || fstat(descriptor, &raw mut published_identity)
                                                != 0 as ::core::ffi::c_int
                                            || !same_verified_file_unchanged(
                                                &raw mut published_before_hash,
                                                &raw mut published_identity,
                                            )
                                            || !same_verified_file(
                                                verified,
                                                &raw mut published_identity,
                                            )
                                        {
                                            if hash_result == 0 as ::core::ffi::c_int {
                                                safe_strcpy(
                                                    error,
                                                    b"Published destination changed during final verification\0"
                                                        .as_ptr() as *const ::core::ffi::c_char,
                                                    STORAGE_MIGRATION_ERROR_MAX as size_t,
                                                    0 as size_t,
                                                );
                                            }
                                            result = if hash_result == -3 as ::core::ffi::c_int {
                                                -3 as ::core::ffi::c_int
                                            } else {
                                                -1 as ::core::ffi::c_int
                                            };
                                            break '_finish;
                                        } else {
                                            (*publication).fd = descriptor;
                                            (*publication).parent = parent;
                                            (*publication).identity = published_identity;
                                            (*publication).parent_identity = parent_identity;
                                            safe_strcpy(
                                                &raw mut (*publication).parent_path
                                                    as *mut ::core::ffi::c_char,
                                                parent_name,
                                                ::core::mem::size_of::<[::core::ffi::c_char; 512]>(
                                                ),
                                                0 as size_t,
                                            );
                                            safe_strcpy(
                                                &raw mut (*publication).leaf
                                                    as *mut ::core::ffi::c_char,
                                                destination_leaf,
                                                ::core::mem::size_of::<[::core::ffi::c_char; 512]>(
                                                ),
                                                0 as size_t,
                                            );
                                            result = 0 as ::core::ffi::c_int;
                                            break '_finish;
                                        }
                                    }
                                }
                            }
                            if move_migration_noreplace(
                                private_fd,
                                b"verified\0".as_ptr() as *const ::core::ffi::c_char,
                                parent,
                                temporary_leaf,
                            ) == 0 as ::core::ffi::c_int
                            {
                                retained = r#false != 0;
                            }
                        }
                    }
                }
            }
        }
    }
    if result != 0 as ::core::ffi::c_int && *error.offset(0isize) == 0 {
        set_error(
            error,
            b"Cannot bind verified temporary\0".as_ptr() as *const ::core::ffi::c_char,
            temporary,
        );
    }
    if private_created {
        if retained as ::core::ffi::c_int != 0
            || !identity_known
            || fstatat(
                parent,
                &raw mut private_name as *mut ::core::ffi::c_char,
                &raw mut current,
                AT_SYMLINK_NOFOLLOW,
            ) != 0 as ::core::ffi::c_int
            || !same_inode(&raw mut directory_identity, &raw mut current)
            || unlinkat(
                parent,
                &raw mut private_name as *mut ::core::ffi::c_char,
                AT_REMOVEDIR,
            ) != 0 as ::core::ffi::c_int
        {
            _log_message_ctx(
                log_level_t::LOG_LEVEL_WARN,
                LOG_COMPONENT,
                _log_stream_name,
                b"Migration private artifact retained for inspection: %s/%s\0".as_ptr()
                    as *const ::core::ffi::c_char,
                parent_name,
                &raw mut private_name as *mut ::core::ffi::c_char,
            );
        }
    }
    if private_fd >= 0 as ::core::ffi::c_int {
        close(private_fd);
    }
    if result != 0 as ::core::ffi::c_int && parent >= 0 as ::core::ffi::c_int {
        close(parent);
    }
    return result;
}
unsafe extern "C" fn migration_staging_path(
    mut destination: *const ::core::ffi::c_char,
    mut job_uuid: *const ::core::ffi::c_char,
    mut attempt_uuid: *const ::core::ffi::c_char,
    mut path: *mut ::core::ffi::c_char,
    mut path_size: size_t,
) -> ::core::ffi::c_int {
    let mut slash: *const ::core::ffi::c_char = strrchr(destination, '/' as ::core::ffi::c_int);
    if slash.is_null()
        || !lightnvr_uuid_is_valid(job_uuid)
        || !attempt_uuid.is_null() && !lightnvr_uuid_is_valid(attempt_uuid)
    {
        return -1 as ::core::ffi::c_int;
    }
    let mut length: ::core::ffi::c_int = snprintf(
        path,
        path_size,
        b"%.*s/.migration-%s%s%s.part\0".as_ptr() as *const ::core::ffi::c_char,
        slash.offset_from(destination) as ::core::ffi::c_int,
        destination,
        job_uuid,
        if !attempt_uuid.is_null() {
            b".\0".as_ptr() as *const ::core::ffi::c_char
        } else {
            b"\0".as_ptr() as *const ::core::ffi::c_char
        },
        if !attempt_uuid.is_null() {
            attempt_uuid
        } else {
            b"\0".as_ptr() as *const ::core::ffi::c_char
        },
    );
    return if length > 0 as ::core::ffi::c_int && (length as size_t) < path_size {
        0 as ::core::ffi::c_int
    } else {
        -1 as ::core::ffi::c_int
    };
}
unsafe extern "C" fn copy_and_verify(
    mut job: *mut storage_migration_job_t,
    mut source_path: *const ::core::ffi::c_char,
    mut destination_path: *const ::core::ffi::c_char,
    mut publication: *mut migration_publication_t,
    mut checksum: *mut ::core::ffi::c_char,
    mut error: *mut ::core::ffi::c_char,
) -> ::core::ffi::c_int {
    let mut staging_result: ::core::ffi::c_int = remove_owned_staging(job, error);
    if staging_result != 0 as ::core::ffi::c_int {
        return staging_result;
    }
    (*job).staging_path[0usize] = '\0' as ::core::ffi::c_char;
    let mut existing: ::core::ffi::c_int = verified_existing_destination(
        job,
        source_path,
        destination_path,
        &raw mut (*job).bytes_total,
        checksum,
        error,
    );
    if existing != 0 as ::core::ffi::c_int {
        if existing < 0 as ::core::ffi::c_int {
            return existing;
        }
        return bind_existing_destination(
            job,
            destination_path,
            (*job).bytes_total,
            checksum,
            publication,
            error,
        );
    }
    let mut temporary_path: [::core::ffi::c_char; 512] = [0; 512];
    if migration_staging_path(
        destination_path,
        &raw mut (*job).uuid as *mut ::core::ffi::c_char,
        ::core::ptr::null::<::core::ffi::c_char>(),
        &raw mut temporary_path as *mut ::core::ffi::c_char,
        ::core::mem::size_of::<[::core::ffi::c_char; 512]>(),
    ) != 0 as ::core::ffi::c_int
    {
        safe_strcpy(
            error,
            b"Destination path is too long for migration\0".as_ptr() as *const ::core::ffi::c_char,
            STORAGE_MIGRATION_ERROR_MAX as size_t,
            0 as size_t,
        );
        return -2 as ::core::ffi::c_int;
    }
    if ensure_path(&raw mut temporary_path as *mut ::core::ffi::c_char) != 0 as ::core::ffi::c_int {
        set_error(
            error,
            b"Cannot create destination directory for\0".as_ptr() as *const ::core::ffi::c_char,
            destination_path,
        );
        return -1 as ::core::ffi::c_int;
    }
    let mut source: ::core::ffi::c_int =
        open(source_path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if source < 0 as ::core::ffi::c_int {
        set_error(
            error,
            b"Cannot open source\0".as_ptr() as *const ::core::ffi::c_char,
            source_path,
        );
        return -1 as ::core::ffi::c_int;
    }
    let mut source_status: stat = stat {
        st_dev: 0,
        st_ino: 0,
        st_nlink: 0,
        st_mode: 0,
        st_uid: 0,
        st_gid: 0,
        __pad0: 0,
        st_rdev: 0,
        st_size: 0,
        st_blksize: 0,
        st_blocks: 0,
        st_atim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_mtim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_ctim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        __glibc_reserved: [0; 3],
    };
    if fstat(source, &raw mut source_status) != 0 as ::core::ffi::c_int {
        set_error(
            error,
            b"Cannot stat source\0".as_ptr() as *const ::core::ffi::c_char,
            source_path,
        );
        close(source);
        return -1 as ::core::ffi::c_int;
    }
    if !(source_status.st_mode & __S_IFMT as __mode_t == 0o100000 as __mode_t)
        || source_status.st_size < 0 as __off_t
    {
        *__errno_location() = EINVAL;
        set_error(
            error,
            b"Source is not a complete regular file\0".as_ptr() as *const ::core::ffi::c_char,
            source_path,
        );
        close(source);
        return -2 as ::core::ffi::c_int;
    }
    let mut source_identity: ::core::ffi::c_int =
        validate_bound_source(job, &raw mut source_status, source_path, error);
    if source_identity != 0 as ::core::ffi::c_int {
        close(source);
        return source_identity;
    }
    let mut destination: ::core::ffi::c_int = -1 as ::core::ffi::c_int;
    let mut attempt: ::core::ffi::c_uint = 0 as ::core::ffi::c_uint;
    while attempt < 8 as ::core::ffi::c_uint {
        destination = open(
            &raw mut temporary_path as *mut ::core::ffi::c_char,
            O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW,
            source_status.st_mode & 0o777 as __mode_t,
        );
        if destination >= 0 as ::core::ffi::c_int || *__errno_location() != EEXIST {
            break;
        }
        _log_message_ctx(
            log_level_t::LOG_LEVEL_WARN,
            LOG_COMPONENT,
            _log_stream_name,
            b"Unowned migration temporary retained for inspection: %s\0".as_ptr()
                as *const ::core::ffi::c_char,
            &raw mut temporary_path as *mut ::core::ffi::c_char,
        );
        let mut attempt_uuid: [::core::ffi::c_char; 37] = [0; 37];
        if lightnvr_uuid_generate_v4(&raw mut attempt_uuid as *mut ::core::ffi::c_char)
            != 0 as ::core::ffi::c_int
        {
            break;
        }
        if migration_staging_path(
            destination_path,
            &raw mut (*job).uuid as *mut ::core::ffi::c_char,
            &raw mut attempt_uuid as *mut ::core::ffi::c_char,
            &raw mut temporary_path as *mut ::core::ffi::c_char,
            ::core::mem::size_of::<[::core::ffi::c_char; 512]>(),
        ) != 0 as ::core::ffi::c_int
        {
            *__errno_location() = ENAMETOOLONG;
            break;
        } else {
            attempt = attempt.wrapping_add(1);
        }
    }
    if destination < 0 as ::core::ffi::c_int {
        set_error(
            error,
            b"Cannot create temporary destination\0".as_ptr() as *const ::core::ffi::c_char,
            &raw mut temporary_path as *mut ::core::ffi::c_char,
        );
        close(source);
        return -1 as ::core::ffi::c_int;
    }
    let mut staging_identity: stat = stat {
        st_dev: 0,
        st_ino: 0,
        st_nlink: 0,
        st_mode: 0,
        st_uid: 0,
        st_gid: 0,
        __pad0: 0,
        st_rdev: 0,
        st_size: 0,
        st_blksize: 0,
        st_blocks: 0,
        st_atim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_mtim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_ctim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        __glibc_reserved: [0; 3],
    };
    let mut staging_stat: ::core::ffi::c_int = -1 as ::core::ffi::c_int;
    let mut stat_attempt: ::core::ffi::c_uint = 0 as ::core::ffi::c_uint;
    while stat_attempt < 3 as ::core::ffi::c_uint {
        staging_stat = fstat(destination, &raw mut staging_identity);
        if staging_stat == 0 as ::core::ffi::c_int {
            break;
        }
        stat_attempt = stat_attempt.wrapping_add(1);
    }
    if staging_stat != 0 as ::core::ffi::c_int
        || db_storage_migration_bind_staging(
            &raw mut (*job).uuid as *mut ::core::ffi::c_char,
            &raw mut temporary_path as *mut ::core::ffi::c_char,
            staging_identity.st_dev as uint64_t,
            staging_identity.st_ino as uint64_t,
        )
        .0 != db_storage_migration_result_t::DB_STORAGE_MIGRATION_OK.0
    {
        if staging_stat == 0 as ::core::ffi::c_int {
            let mut unbound: storage_migration_job_t = *job;
            safe_strcpy(
                &raw mut unbound.staging_path as *mut ::core::ffi::c_char,
                &raw mut temporary_path as *mut ::core::ffi::c_char,
                ::core::mem::size_of::<[::core::ffi::c_char; 512]>(),
                0 as size_t,
            );
            unbound.staging_dev = staging_identity.st_dev as uint64_t;
            unbound.staging_ino = staging_identity.st_ino as uint64_t;
            remove_owned_staging(&raw mut unbound, error);
        }
        safe_strcpy(
            error,
            b"Cannot persist staging file ownership\0".as_ptr() as *const ::core::ffi::c_char,
            STORAGE_MIGRATION_ERROR_MAX as size_t,
            0 as size_t,
        );
        close(destination);
        close(source);
        return -1 as ::core::ffi::c_int;
    }
    safe_strcpy(
        &raw mut (*job).staging_path as *mut ::core::ffi::c_char,
        &raw mut temporary_path as *mut ::core::ffi::c_char,
        ::core::mem::size_of::<[::core::ffi::c_char; 512]>(),
        0 as size_t,
    );
    (*job).staging_dev = staging_identity.st_dev as uint64_t;
    (*job).staging_ino = staging_identity.st_ino as uint64_t;
    let mut buffer: *mut ::core::ffi::c_uchar =
        malloc(MIGRATION_COPY_BUFFER as size_t) as *mut ::core::ffi::c_uchar;
    if buffer.is_null() {
        safe_strcpy(
            error,
            b"Out of memory while copying recording\0".as_ptr() as *const ::core::ffi::c_char,
            STORAGE_MIGRATION_ERROR_MAX as size_t,
            0 as size_t,
        );
        close(destination);
        close(source);
        return -1 as ::core::ffi::c_int;
    }
    let mut context: mbedtls_sha256_context = mbedtls_sha256_context {
        private_buffer: [0; 64],
        private_total: [0; 2],
        private_state: [0; 8],
        private_is224: 0,
    };
    mbedtls_sha256_init(&raw mut context);
    if mbedtls_sha256_starts(&raw mut context, 0 as ::core::ffi::c_int) != 0 as ::core::ffi::c_int {
        safe_strcpy(
            error,
            b"Could not initialize SHA-256\0".as_ptr() as *const ::core::ffi::c_char,
            STORAGE_MIGRATION_ERROR_MAX as size_t,
            0 as size_t,
        );
        mbedtls_sha256_free(&raw mut context);
        free(buffer as *mut ::core::ffi::c_void);
        close(destination);
        close(source);
        return -1 as ::core::ffi::c_int;
    }
    let mut copied: uint64_t = 0 as uint64_t;
    let mut reported: uint64_t = 0 as uint64_t;
    let mut result: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
    let mut copy_started: timespec = timespec {
        tv_sec: 0,
        tv_nsec: 0,
    };
    clock_gettime(CLOCK_MONOTONIC, &raw mut copy_started);
    loop {
        if ::core::sync::atomic::AtomicBool::from_ptr(&raw mut stop_requested).load(::core::sync::atomic::Ordering::SeqCst) {
            safe_strcpy(
                error,
                b"Migration worker is shutting down\0".as_ptr() as *const ::core::ffi::c_char,
                STORAGE_MIGRATION_ERROR_MAX as size_t,
                0 as size_t,
            );
            result = -1 as ::core::ffi::c_int;
            break;
        } else if migration_cancel_requested(job) {
            safe_strcpy(
                error,
                b"Cancelled by operator\0".as_ptr() as *const ::core::ffi::c_char,
                STORAGE_MIGRATION_ERROR_MAX as size_t,
                0 as size_t,
            );
            result = -3 as ::core::ffi::c_int;
            break;
        } else {
            let mut count: ssize_t = read(
                source,
                buffer as *mut ::core::ffi::c_void,
                MIGRATION_COPY_BUFFER as size_t,
            );
            if count == 0 as ssize_t {
                break;
            }
            if count < 0 as ssize_t {
                if *__errno_location() == EINTR {
                    continue;
                }
                set_error(
                    error,
                    b"Cannot read source\0".as_ptr() as *const ::core::ffi::c_char,
                    source_path,
                );
                result = -1 as ::core::ffi::c_int;
                break;
            } else if write_all(destination, buffer, count as size_t) != 0 as ::core::ffi::c_int {
                set_error(
                    error,
                    b"Cannot write temporary destination\0".as_ptr() as *const ::core::ffi::c_char,
                    &raw mut temporary_path as *mut ::core::ffi::c_char,
                );
                result = -1 as ::core::ffi::c_int;
                break;
            } else if mbedtls_sha256_update(&raw mut context, buffer, count as size_t)
                != 0 as ::core::ffi::c_int
            {
                safe_strcpy(
                    error,
                    b"SHA-256 update failed\0".as_ptr() as *const ::core::ffi::c_char,
                    STORAGE_MIGRATION_ERROR_MAX as size_t,
                    0 as size_t,
                );
                result = -1 as ::core::ffi::c_int;
                break;
            } else {
                copied = copied.wrapping_add(count as uint64_t);
                let mut throttled: ::core::ffi::c_int =
                    throttle_copy(job, &raw mut copy_started, copied);
                if throttled != 0 as ::core::ffi::c_int {
                    safe_strcpy(
                        error,
                        if throttled > 0 as ::core::ffi::c_int {
                            b"Cancelled by operator\0".as_ptr() as *const ::core::ffi::c_char
                        } else {
                            b"Migration worker is shutting down\0".as_ptr()
                                as *const ::core::ffi::c_char
                        },
                        STORAGE_MIGRATION_ERROR_MAX as size_t,
                        0 as size_t,
                    );
                    result = if throttled > 0 as ::core::ffi::c_int {
                        -3 as ::core::ffi::c_int
                    } else {
                        -1 as ::core::ffi::c_int
                    };
                    break;
                } else {
                    if (copied.wrapping_sub(reported) as ::core::ffi::c_ulonglong)
                        < MIGRATION_PROGRESS_INTERVAL
                    {
                        continue;
                    }
                    if db_storage_migration_update_progress(
                        &raw mut (*job).uuid as *mut ::core::ffi::c_char,
                        b"copying\0".as_ptr() as *const ::core::ffi::c_char,
                        copied,
                        source_status.st_size as uint64_t,
                    )
                    .0 != db_storage_migration_result_t::DB_STORAGE_MIGRATION_OK.0
                    {
                        safe_strcpy(
                            error,
                            b"Could not persist migration progress\0".as_ptr()
                                as *const ::core::ffi::c_char,
                            STORAGE_MIGRATION_ERROR_MAX as size_t,
                            0 as size_t,
                        );
                        result = -1 as ::core::ffi::c_int;
                        break;
                    } else {
                        reported = copied;
                    }
                }
            }
        }
    }
    if result == 0 as ::core::ffi::c_int && fsync(destination) != 0 as ::core::ffi::c_int {
        set_error(
            error,
            b"Cannot sync temporary destination\0".as_ptr() as *const ::core::ffi::c_char,
            &raw mut temporary_path as *mut ::core::ffi::c_char,
        );
        result = -1 as ::core::ffi::c_int;
    }
    if result == 0 as ::core::ffi::c_int {
        let mut source_status_final: stat = stat {
            st_dev: 0,
            st_ino: 0,
            st_nlink: 0,
            st_mode: 0,
            st_uid: 0,
            st_gid: 0,
            __pad0: 0,
            st_rdev: 0,
            st_size: 0,
            st_blksize: 0,
            st_blocks: 0,
            st_atim: timespec {
                tv_sec: 0,
                tv_nsec: 0,
            },
            st_mtim: timespec {
                tv_sec: 0,
                tv_nsec: 0,
            },
            st_ctim: timespec {
                tv_sec: 0,
                tv_nsec: 0,
            },
            __glibc_reserved: [0; 3],
        };
        if fstat(source, &raw mut source_status_final) != 0 as ::core::ffi::c_int {
            set_error(
                error,
                b"Cannot stat source after copy\0".as_ptr() as *const ::core::ffi::c_char,
                source_path,
            );
            result = -1 as ::core::ffi::c_int;
        } else if source_status_final.st_dev != source_status.st_dev
            || source_status_final.st_ino != source_status.st_ino
            || source_status_final.st_size != source_status.st_size
            || source_status_final.st_mtim.tv_sec != source_status.st_mtim.tv_sec
            || source_status_final.st_mtim.tv_nsec != source_status.st_mtim.tv_nsec
            || source_status_final.st_ctim.tv_sec != source_status.st_ctim.tv_sec
            || source_status_final.st_ctim.tv_nsec != source_status.st_ctim.tv_nsec
            || copied != source_status.st_size as uint64_t
            || copied != source_status_final.st_size as uint64_t
        {
            safe_strcpy(
                error,
                b"Source changed during copy\0".as_ptr() as *const ::core::ffi::c_char,
                STORAGE_MIGRATION_ERROR_MAX as size_t,
                0 as size_t,
            );
            result = -1 as ::core::ffi::c_int;
        }
    }
    free(buffer as *mut ::core::ffi::c_void);
    close(source);
    let mut source_checksum: [::core::ffi::c_char; 65] = [0; 65];
    if result == 0 as ::core::ffi::c_int
        && finish_digest(
            &raw mut context,
            &raw mut source_checksum as *mut ::core::ffi::c_char,
        ) != 0 as ::core::ffi::c_int
    {
        safe_strcpy(
            error,
            b"Could not finish source SHA-256\0".as_ptr() as *const ::core::ffi::c_char,
            STORAGE_MIGRATION_ERROR_MAX as size_t,
            0 as size_t,
        );
        result = -1 as ::core::ffi::c_int;
    } else if result != 0 as ::core::ffi::c_int {
        mbedtls_sha256_free(&raw mut context);
    }
    if result != 0 as ::core::ffi::c_int {
        close(destination);
        remove_owned_staging(job, error);
        return result;
    }
    (*job).bytes_total = copied;
    if db_storage_migration_update_progress(
        &raw mut (*job).uuid as *mut ::core::ffi::c_char,
        b"verifying\0".as_ptr() as *const ::core::ffi::c_char,
        copied,
        copied,
    )
    .0 != db_storage_migration_result_t::DB_STORAGE_MIGRATION_OK.0
    {
        safe_strcpy(
            error,
            b"Could not persist verification state\0".as_ptr() as *const ::core::ffi::c_char,
            STORAGE_MIGRATION_ERROR_MAX as size_t,
            0 as size_t,
        );
        close(destination);
        return -1 as ::core::ffi::c_int;
    }
    let mut destination_size: uint64_t = 0 as uint64_t;
    let mut destination_checksum: [::core::ffi::c_char; 65] = [0; 65];
    let mut verified: stat = stat {
        st_dev: 0,
        st_ino: 0,
        st_nlink: 0,
        st_mode: 0,
        st_uid: 0,
        st_gid: 0,
        __pad0: 0,
        st_rdev: 0,
        st_size: 0,
        st_blksize: 0,
        st_blocks: 0,
        st_atim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_mtim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_ctim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        __glibc_reserved: [0; 3],
    };
    let mut after_verification: stat = stat {
        st_dev: 0,
        st_ino: 0,
        st_nlink: 0,
        st_mode: 0,
        st_uid: 0,
        st_gid: 0,
        __pad0: 0,
        st_rdev: 0,
        st_size: 0,
        st_blksize: 0,
        st_blocks: 0,
        st_atim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_mtim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_ctim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        __glibc_reserved: [0; 3],
    };
    if fstat(destination, &raw mut verified) != 0 as ::core::ffi::c_int {
        set_error(
            error,
            b"Cannot stat destination before verification\0".as_ptr() as *const ::core::ffi::c_char,
            &raw mut temporary_path as *mut ::core::ffi::c_char,
        );
        close(destination);
        return -1 as ::core::ffi::c_int;
    }
    let mut verify_result: ::core::ffi::c_int = sha256_descriptor(
        destination,
        &raw mut temporary_path as *mut ::core::ffi::c_char,
        &raw mut destination_size,
        job,
        &raw mut destination_checksum as *mut ::core::ffi::c_char,
        error,
    );
    if verify_result != 0 as ::core::ffi::c_int {
        close(destination);
        return if verify_result == -3 as ::core::ffi::c_int {
            -3 as ::core::ffi::c_int
        } else {
            -1 as ::core::ffi::c_int
        };
    }
    if fstat(destination, &raw mut after_verification) != 0 as ::core::ffi::c_int {
        set_error(
            error,
            b"Cannot stat destination after verification\0".as_ptr() as *const ::core::ffi::c_char,
            &raw mut temporary_path as *mut ::core::ffi::c_char,
        );
        close(destination);
        return -1 as ::core::ffi::c_int;
    }
    if !same_verified_file_unchanged(&raw mut verified, &raw mut after_verification) {
        safe_strcpy(
            error,
            b"Destination changed during verification\0".as_ptr() as *const ::core::ffi::c_char,
            STORAGE_MIGRATION_ERROR_MAX as size_t,
            0 as size_t,
        );
        close(destination);
        return -1 as ::core::ffi::c_int;
    }
    if destination_size != copied
        || strcmp(
            &raw mut source_checksum as *mut ::core::ffi::c_char,
            &raw mut destination_checksum as *mut ::core::ffi::c_char,
        ) != 0 as ::core::ffi::c_int
    {
        safe_strcpy(
            error,
            b"Destination checksum verification failed\0".as_ptr() as *const ::core::ffi::c_char,
            STORAGE_MIGRATION_ERROR_MAX as size_t,
            0 as size_t,
        );
        close(destination);
        return -1 as ::core::ffi::c_int;
    }
    if migration_cancel_requested(job) {
        safe_strcpy(
            error,
            b"Cancelled by operator\0".as_ptr() as *const ::core::ffi::c_char,
            STORAGE_MIGRATION_ERROR_MAX as size_t,
            0 as size_t,
        );
        close(destination);
        return -3 as ::core::ffi::c_int;
    }
    result = publish_verified_temporary(
        destination,
        &raw mut verified,
        &raw mut temporary_path as *mut ::core::ffi::c_char,
        destination_path,
        job,
        copied,
        &raw mut source_checksum as *mut ::core::ffi::c_char,
        publication,
        error,
    );
    if result != 0 as ::core::ffi::c_int {
        close(destination);
        remove_owned_staging(job, error);
        return result;
    }
    if db_storage_migration_clear_staging(
        &raw mut (*job).uuid as *mut ::core::ffi::c_char,
        &raw mut (*job).staging_path as *mut ::core::ffi::c_char,
        (*job).staging_dev,
        (*job).staging_ino,
    )
    .0 != db_storage_migration_result_t::DB_STORAGE_MIGRATION_OK.0
    {
        safe_strcpy(
            error,
            b"Could not clear published staging ownership\0".as_ptr() as *const ::core::ffi::c_char,
            STORAGE_MIGRATION_ERROR_MAX as size_t,
            0 as size_t,
        );
        release_publication(publication);
        return -1 as ::core::ffi::c_int;
    }
    (*job).staging_path[0usize] = '\0' as ::core::ffi::c_char;
    safe_strcpy(
        checksum,
        &raw mut source_checksum as *mut ::core::ffi::c_char,
        STORAGE_MIGRATION_CHECKSUM_MAX as size_t,
        0 as size_t,
    );
    return 0 as ::core::ffi::c_int;
}
unsafe extern "C" fn destination_retained(
    mut job: *const storage_migration_job_t,
) -> ::core::ffi::c_int {
    let mut db: *mut sqlite3 = get_db_handle();
    let mut mutex: *mut pthread_mutex_t = get_db_mutex();
    if db.is_null() || mutex.is_null() {
        return -1 as ::core::ffi::c_int;
    }
    pthread_mutex_lock(mutex);
    let mut stmt: *mut sqlite3_stmt = ::core::ptr::null_mut::<sqlite3_stmt>();
    let mut retained: ::core::ffi::c_int = -1 as ::core::ffi::c_int;
    if sqlite3_prepare_v2(
        db,
        b"SELECT 1 FROM recordings WHERE storage_target_uuid=?1 AND object_key=?2 UNION ALL SELECT 1 FROM storage_recording_copies WHERE target_uuid=?1 AND object_key=?2 LIMIT 1;\0"
            .as_ptr() as *const ::core::ffi::c_char,
        -1 as ::core::ffi::c_int,
        &raw mut stmt,
        ::core::ptr::null_mut::<*const ::core::ffi::c_char>(),
    ) == SQLITE_OK
    {
        sqlite3_bind_text(
            stmt,
            1 as ::core::ffi::c_int,
            &raw const (*job).destination_target_uuid as *const ::core::ffi::c_char,
            -1 as ::core::ffi::c_int,
            ::core::mem::transmute::<
                ::libc::intptr_t,
                Option<unsafe extern "C" fn(*mut ::core::ffi::c_void) -> ()>,
            >(-1 as ::core::ffi::c_int as ::libc::intptr_t),
        );
        sqlite3_bind_text(
            stmt,
            2 as ::core::ffi::c_int,
            &raw const (*job).destination_object_key as *const ::core::ffi::c_char,
            -1 as ::core::ffi::c_int,
            ::core::mem::transmute::<
                ::libc::intptr_t,
                Option<unsafe extern "C" fn(*mut ::core::ffi::c_void) -> ()>,
            >(-1 as ::core::ffi::c_int as ::libc::intptr_t),
        );
        let mut rc: ::core::ffi::c_int = sqlite3_step(stmt);
        retained = if rc == SQLITE_ROW {
            1 as ::core::ffi::c_int
        } else if rc == SQLITE_DONE {
            0 as ::core::ffi::c_int
        } else {
            -1 as ::core::ffi::c_int
        };
    }
    if !stmt.is_null() {
        sqlite3_finalize(stmt);
    }
    pthread_mutex_unlock(mutex);
    return retained;
}
unsafe extern "C" fn staged_source_exists(
    mut parent: ::core::ffi::c_int,
    mut job_uuid: *const ::core::ffi::c_char,
) -> ::core::ffi::c_int {
    let mut prefix: [::core::ffi::c_char; 61] = [0; 61];
    let mut length: ::core::ffi::c_int = snprintf(
        &raw mut prefix as *mut ::core::ffi::c_char,
        ::core::mem::size_of::<[::core::ffi::c_char; 61]>(),
        b".migration-delete-%s-\0".as_ptr() as *const ::core::ffi::c_char,
        job_uuid,
    );
    if length < 0 as ::core::ffi::c_int
        || length as size_t >= ::core::mem::size_of::<[::core::ffi::c_char; 61]>()
    {
        return -1 as ::core::ffi::c_int;
    }
    let mut scan_fd: ::core::ffi::c_int = dup(parent);
    if scan_fd < 0 as ::core::ffi::c_int {
        return -1 as ::core::ffi::c_int;
    }
    let mut directory: *mut DIR = fdopendir(scan_fd);
    if directory.is_null() {
        close(scan_fd);
        return -1 as ::core::ffi::c_int;
    }
    let mut result: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
    loop {
        *__errno_location() = 0 as ::core::ffi::c_int;
        let mut entry: *mut dirent = readdir(directory);
        if entry.is_null() {
            if *__errno_location() != 0 {
                result = -1 as ::core::ffi::c_int;
            }
            break;
        } else {
            if strncmp(
                &raw mut (*entry).d_name as *mut ::core::ffi::c_char,
                &raw mut prefix as *mut ::core::ffi::c_char,
                length as size_t,
            ) != 0 as ::core::ffi::c_int
            {
                continue;
            }
            let mut private_fd: ::core::ffi::c_int = openat(
                parent,
                &raw mut (*entry).d_name as *mut ::core::ffi::c_char,
                O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC,
            );
            if private_fd < 0 as ::core::ffi::c_int {
                result = -1 as ::core::ffi::c_int;
                break;
            } else {
                let mut artifact: stat = stat {
                    st_dev: 0,
                    st_ino: 0,
                    st_nlink: 0,
                    st_mode: 0,
                    st_uid: 0,
                    st_gid: 0,
                    __pad0: 0,
                    st_rdev: 0,
                    st_size: 0,
                    st_blksize: 0,
                    st_blocks: 0,
                    st_atim: timespec {
                        tv_sec: 0,
                        tv_nsec: 0,
                    },
                    st_mtim: timespec {
                        tv_sec: 0,
                        tv_nsec: 0,
                    },
                    st_ctim: timespec {
                        tv_sec: 0,
                        tv_nsec: 0,
                    },
                    __glibc_reserved: [0; 3],
                };
                let mut found: ::core::ffi::c_int = fstatat(
                    private_fd,
                    b"verified\0".as_ptr() as *const ::core::ffi::c_char,
                    &raw mut artifact,
                    AT_SYMLINK_NOFOLLOW,
                );
                let mut saved_errno: ::core::ffi::c_int = *__errno_location();
                close(private_fd);
                if found == 0 as ::core::ffi::c_int {
                    result = 1 as ::core::ffi::c_int;
                    break;
                } else {
                    if saved_errno == ENOENT {
                        continue;
                    }
                    result = -1 as ::core::ffi::c_int;
                    break;
                }
            }
        }
    }
    closedir(directory);
    return result;
}
unsafe extern "C" fn persist_restored_source_marker(
    mut private_fd: ::core::ffi::c_int,
    mut parent: ::core::ffi::c_int,
    mut job: *const storage_migration_job_t,
    mut restored: *const stat,
) -> ::core::ffi::c_int {
    let mut marker: restored_source_marker_t = restored_source_marker_t {
        magic: 0x4c4e56525253544f as uint64_t,
        dev: (*restored).st_dev as uint64_t,
        ino: (*restored).st_ino as uint64_t,
        previous_sec: (*job).source_ctime_sec,
        previous_nsec: (*job).source_ctime_nsec,
        restored_sec: (*restored).st_ctim.tv_sec as int64_t,
        restored_nsec: (*restored).st_ctim.tv_nsec as int64_t,
    };
    let mut fd: ::core::ffi::c_int = openat(
        private_fd,
        b"restored-identity\0".as_ptr() as *const ::core::ffi::c_char,
        O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC,
        0o600 as ::core::ffi::c_int,
    );
    if fd < 0 as ::core::ffi::c_int {
        return -1 as ::core::ffi::c_int;
    }
    let mut result: ::core::ffi::c_int = write_all(
        fd,
        &raw mut marker as *const ::core::ffi::c_uchar,
        ::core::mem::size_of::<restored_source_marker_t>(),
    );
    if result == 0 as ::core::ffi::c_int {
        result = fsync(fd);
    }
    if close(fd) != 0 as ::core::ffi::c_int {
        result = -1 as ::core::ffi::c_int;
    }
    if result == 0 as ::core::ffi::c_int {
        result = fsync(private_fd);
    }
    if result == 0 as ::core::ffi::c_int {
        result = fsync(parent);
    }
    return result;
}
unsafe extern "C" fn recover_restored_source_identity(
    mut parent: ::core::ffi::c_int,
    mut job: *const storage_migration_job_t,
    mut source: *const stat,
    mut recovered_sec: *mut int64_t,
    mut recovered_nsec: *mut int64_t,
) -> ::core::ffi::c_int {
    let mut prefix: [::core::ffi::c_char; 61] = [0; 61];
    let mut length: ::core::ffi::c_int = snprintf(
        &raw mut prefix as *mut ::core::ffi::c_char,
        ::core::mem::size_of::<[::core::ffi::c_char; 61]>(),
        b".migration-delete-%s-\0".as_ptr() as *const ::core::ffi::c_char,
        &raw const (*job).uuid as *const ::core::ffi::c_char,
    );
    if length < 0 as ::core::ffi::c_int
        || length as size_t >= ::core::mem::size_of::<[::core::ffi::c_char; 61]>()
    {
        return -1 as ::core::ffi::c_int;
    }
    let mut scan_fd: ::core::ffi::c_int = dup(parent);
    if scan_fd < 0 as ::core::ffi::c_int {
        return -1 as ::core::ffi::c_int;
    }
    let mut directory: *mut DIR = fdopendir(scan_fd);
    if directory.is_null() {
        close(scan_fd);
        return -1 as ::core::ffi::c_int;
    }
    let mut result: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
    loop {
        *__errno_location() = 0 as ::core::ffi::c_int;
        let mut entry: *mut dirent = readdir(directory);
        if entry.is_null() {
            if *__errno_location() != 0 {
                result = -1 as ::core::ffi::c_int;
            }
            break;
        } else {
            if strncmp(
                &raw mut (*entry).d_name as *mut ::core::ffi::c_char,
                &raw mut prefix as *mut ::core::ffi::c_char,
                length as size_t,
            ) != 0 as ::core::ffi::c_int
            {
                continue;
            }
            let mut private_fd: ::core::ffi::c_int = openat(
                parent,
                &raw mut (*entry).d_name as *mut ::core::ffi::c_char,
                O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC,
            );
            if private_fd < 0 as ::core::ffi::c_int {
                result = -1 as ::core::ffi::c_int;
                break;
            } else {
                let mut dir_status: stat = stat {
                    st_dev: 0,
                    st_ino: 0,
                    st_nlink: 0,
                    st_mode: 0,
                    st_uid: 0,
                    st_gid: 0,
                    __pad0: 0,
                    st_rdev: 0,
                    st_size: 0,
                    st_blksize: 0,
                    st_blocks: 0,
                    st_atim: timespec {
                        tv_sec: 0,
                        tv_nsec: 0,
                    },
                    st_mtim: timespec {
                        tv_sec: 0,
                        tv_nsec: 0,
                    },
                    st_ctim: timespec {
                        tv_sec: 0,
                        tv_nsec: 0,
                    },
                    __glibc_reserved: [0; 3],
                };
                let mut marker_status: stat = stat {
                    st_dev: 0,
                    st_ino: 0,
                    st_nlink: 0,
                    st_mode: 0,
                    st_uid: 0,
                    st_gid: 0,
                    __pad0: 0,
                    st_rdev: 0,
                    st_size: 0,
                    st_blksize: 0,
                    st_blocks: 0,
                    st_atim: timespec {
                        tv_sec: 0,
                        tv_nsec: 0,
                    },
                    st_mtim: timespec {
                        tv_sec: 0,
                        tv_nsec: 0,
                    },
                    st_ctim: timespec {
                        tv_sec: 0,
                        tv_nsec: 0,
                    },
                    __glibc_reserved: [0; 3],
                };
                if fstat(private_fd, &raw mut dir_status) != 0 as ::core::ffi::c_int
                    || dir_status.st_uid != geteuid()
                    || dir_status.st_mode & 0o777 as __mode_t != 0o700 as __mode_t
                {
                    close(private_fd);
                    result = -1 as ::core::ffi::c_int;
                    break;
                } else {
                    let mut fd: ::core::ffi::c_int = openat(
                        private_fd,
                        b"restored-identity\0".as_ptr() as *const ::core::ffi::c_char,
                        O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC,
                    );
                    if fd < 0 as ::core::ffi::c_int && *__errno_location() == ENOENT {
                        close(private_fd);
                    } else {
                        let mut marker: restored_source_marker_t = restored_source_marker_t {
                            magic: 0,
                            dev: 0,
                            ino: 0,
                            previous_sec: 0,
                            previous_nsec: 0,
                            restored_sec: 0,
                            restored_nsec: 0,
                        };
                        let mut marker_readable: bool = fd >= 0 as ::core::ffi::c_int
                            && fstat(fd, &raw mut marker_status) == 0 as ::core::ffi::c_int
                            && marker_status.st_mode & __S_IFMT as __mode_t == 0o100000 as __mode_t
                            && marker_status.st_uid == geteuid()
                            && marker_status.st_size
                                == ::core::mem::size_of::<restored_source_marker_t>() as off_t
                            && read(
                                fd,
                                &raw mut marker as *mut ::core::ffi::c_void,
                                ::core::mem::size_of::<restored_source_marker_t>(),
                            ) == ::core::mem::size_of::<restored_source_marker_t>() as ssize_t;
                        if fd >= 0 as ::core::ffi::c_int {
                            close(fd);
                        }
                        if !marker_readable || marker.magic != 0x4c4e56525253544f as uint64_t {
                            close(private_fd);
                            result = -1 as ::core::ffi::c_int;
                            break;
                        } else {
                            let mut marker_matches: bool = marker.dev
                                == (*source).st_dev as uint64_t
                                && marker.ino == (*source).st_ino as uint64_t
                                && marker.previous_sec == (*job).source_ctime_sec
                                && marker.previous_nsec == (*job).source_ctime_nsec
                                && marker.restored_sec == (*source).st_ctim.tv_sec as int64_t
                                && marker.restored_nsec == (*source).st_ctim.tv_nsec as int64_t;
                            if !marker_matches {
                                close(private_fd);
                            } else if db_storage_migration_refresh_source_ctime(
                                job,
                                marker.restored_sec,
                                marker.restored_nsec,
                            )
                            .0 != db_storage_migration_result_t::DB_STORAGE_MIGRATION_OK.0
                            {
                                close(private_fd);
                                result = -1 as ::core::ffi::c_int;
                                break;
                            } else {
                                *recovered_sec = marker.restored_sec;
                                *recovered_nsec = marker.restored_nsec;
                                if unlinkat(
                                    private_fd,
                                    b"restored-identity\0".as_ptr() as *const ::core::ffi::c_char,
                                    0 as ::core::ffi::c_int,
                                ) != 0 as ::core::ffi::c_int
                                    || fsync(private_fd) != 0 as ::core::ffi::c_int
                                    || unlinkat(
                                        parent,
                                        &raw mut (*entry).d_name as *mut ::core::ffi::c_char,
                                        AT_REMOVEDIR,
                                    ) != 0 as ::core::ffi::c_int
                                    || fsync(parent) != 0 as ::core::ffi::c_int
                                {
                                    _log_message_ctx(
                                        log_level_t::LOG_LEVEL_WARN,
                                        LOG_COMPONENT,
                                        _log_stream_name,
                                        b"Restored source identity marker retained for cleanup: %s\0"
                                            .as_ptr() as *const ::core::ffi::c_char,
                                        &raw mut (*entry).d_name as *mut ::core::ffi::c_char,
                                    );
                                }
                                close(private_fd);
                                result = 1 as ::core::ffi::c_int;
                                break;
                            }
                        }
                    }
                }
            }
        }
    }
    closedir(directory);
    return result;
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn storage_migration_remove_verified_source(
    mut job: *const storage_migration_job_t,
    mut verify_destination: Option<
        unsafe extern "C" fn(
            *const storage_migration_job_t,
            *mut ::core::ffi::c_void,
        ) -> ::core::ffi::c_int,
    >,
    mut verify_destination_ctx: *mut ::core::ffi::c_void,
    mut source_path: *const ::core::ffi::c_char,
    mut error: *mut ::core::ffi::c_char,
    mut cleanup: *mut storage_migration_source_cleanup_t,
) -> ::core::ffi::c_int {
    let mut recovered_job: storage_migration_job_t = storage_migration_job_t {
        uuid: [0; 37],
        recording_id: 0,
        owner_user_id: 0,
        operation: [0; 8],
        source_target_uuid: [0; 37],
        source_object_key: [0; 512],
        destination_target_uuid: [0; 37],
        destination_object_key: [0; 512],
        state: [0; 24],
        checksum: [0; 65],
        bytes_total: 0,
        bytes_copied: 0,
        attempt_count: 0,
        max_attempts: 0,
        next_attempt_at: 0,
        last_error: [0; 256],
        cancel_requested: false,
        bandwidth_limit_bps: 0,
        window_start_minute: 0,
        window_end_minute: 0,
        revision: 0,
        created_at: 0,
        updated_at: 0,
        started_at: 0,
        completed_at: 0,
        source_identity_known: false,
        source_dev: 0,
        source_ino: 0,
        source_ctime_sec: 0,
        source_ctime_nsec: 0,
        source_etag: [0; 192],
        destination_identity_known: false,
        destination_dev: 0,
        destination_ino: 0,
        destination_ctime_sec: 0,
        destination_ctime_nsec: 0,
        staging_path: [0; 512],
        staging_dev: 0,
        staging_ino: 0,
    };
    let mut uuid: [::core::ffi::c_char; 37] = [0; 37];
    let mut length: ::core::ffi::c_int = 0;
    if !cleanup.is_null() {
        memset(
            cleanup as *mut ::core::ffi::c_void,
            0 as ::core::ffi::c_int,
            ::core::mem::size_of::<storage_migration_source_cleanup_t>(),
        );
    }
    let mut parent_path: [::core::ffi::c_char; 512] = [0; 512];
    let mut private_name: [::core::ffi::c_char; 512] = [0; 512];
    safe_strcpy(
        &raw mut parent_path as *mut ::core::ffi::c_char,
        source_path,
        ::core::mem::size_of::<[::core::ffi::c_char; 512]>(),
        0 as size_t,
    );
    let mut parent_name: *mut ::core::ffi::c_char =
        dirname(&raw mut parent_path as *mut ::core::ffi::c_char);
    let mut leaf: *const ::core::ffi::c_char = strrchr(source_path, '/' as ::core::ffi::c_int);
    leaf = if !leaf.is_null() {
        leaf.offset(1 as ::core::ffi::c_int as isize)
    } else {
        source_path
    };
    let mut parent: ::core::ffi::c_int =
        open(parent_name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if parent < 0 as ::core::ffi::c_int {
        set_error(
            error,
            b"Cannot open source parent\0".as_ptr() as *const ::core::ffi::c_char,
            parent_name,
        );
        return -1 as ::core::ffi::c_int;
    }
    let mut source: ::core::ffi::c_int = -1 as ::core::ffi::c_int;
    let mut private_fd: ::core::ffi::c_int = -1 as ::core::ffi::c_int;
    let mut result: ::core::ffi::c_int = -1 as ::core::ffi::c_int;
    let mut private_created: bool = r#false != 0;
    let mut private_identity_known: bool = r#false != 0;
    let mut retained: bool = r#false != 0;
    let mut before: stat = stat {
        st_dev: 0,
        st_ino: 0,
        st_nlink: 0,
        st_mode: 0,
        st_uid: 0,
        st_gid: 0,
        __pad0: 0,
        st_rdev: 0,
        st_size: 0,
        st_blksize: 0,
        st_blocks: 0,
        st_atim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_mtim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_ctim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        __glibc_reserved: [0; 3],
    };
    let mut after: stat = stat {
        st_dev: 0,
        st_ino: 0,
        st_nlink: 0,
        st_mode: 0,
        st_uid: 0,
        st_gid: 0,
        __pad0: 0,
        st_rdev: 0,
        st_size: 0,
        st_blksize: 0,
        st_blocks: 0,
        st_atim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_mtim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_ctim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        __glibc_reserved: [0; 3],
    };
    let mut named: stat = stat {
        st_dev: 0,
        st_ino: 0,
        st_nlink: 0,
        st_mode: 0,
        st_uid: 0,
        st_gid: 0,
        __pad0: 0,
        st_rdev: 0,
        st_size: 0,
        st_blksize: 0,
        st_blocks: 0,
        st_atim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_mtim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_ctim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        __glibc_reserved: [0; 3],
    };
    let mut parent_identity: stat = stat {
        st_dev: 0,
        st_ino: 0,
        st_nlink: 0,
        st_mode: 0,
        st_uid: 0,
        st_gid: 0,
        __pad0: 0,
        st_rdev: 0,
        st_size: 0,
        st_blksize: 0,
        st_blocks: 0,
        st_atim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_mtim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_ctim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        __glibc_reserved: [0; 3],
    };
    let mut parent_named: stat = stat {
        st_dev: 0,
        st_ino: 0,
        st_nlink: 0,
        st_mode: 0,
        st_uid: 0,
        st_gid: 0,
        __pad0: 0,
        st_rdev: 0,
        st_size: 0,
        st_blksize: 0,
        st_blocks: 0,
        st_atim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_mtim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_ctim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        __glibc_reserved: [0; 3],
    };
    let mut private_identity: stat = stat {
        st_dev: 0,
        st_ino: 0,
        st_nlink: 0,
        st_mode: 0,
        st_uid: 0,
        st_gid: 0,
        __pad0: 0,
        st_rdev: 0,
        st_size: 0,
        st_blksize: 0,
        st_blocks: 0,
        st_atim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_mtim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_ctim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        __glibc_reserved: [0; 3],
    };
    let mut bytes: uint64_t = 0 as uint64_t;
    let mut hash: [::core::ffi::c_char; 65] = [0; 65];
    '_done: {
        if fstat(parent, &raw mut parent_identity) != 0 as ::core::ffi::c_int
            || lstat(parent_name, &raw mut parent_named) != 0 as ::core::ffi::c_int
            || !same_inode(&raw mut parent_identity, &raw mut parent_named)
        {
            set_error(
                error,
                b"Source parent identity changed\0".as_ptr() as *const ::core::ffi::c_char,
                parent_name,
            );
        } else {
            source = openat(parent, leaf, O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
            if source < 0 as ::core::ffi::c_int {
                if *__errno_location() == ENOENT {
                    let mut staged: ::core::ffi::c_int = staged_source_exists(
                        parent,
                        &raw const (*job).uuid as *const ::core::ffi::c_char,
                    );
                    if staged == 0 as ::core::ffi::c_int {
                        if fsync(parent) != 0 as ::core::ffi::c_int {
                            set_error(
                                error,
                                b"Cannot sync source parent directory\0".as_ptr()
                                    as *const ::core::ffi::c_char,
                                parent_name,
                            );
                        } else {
                            result = 0 as ::core::ffi::c_int;
                        }
                    } else {
                        safe_strcpy(
                            error,
                            if staged > 0 as ::core::ffi::c_int {
                                b"Source retained in private cleanup directory; manual verification required\0"
                                    .as_ptr() as *const ::core::ffi::c_char
                            } else {
                                b"Cannot inspect private source cleanup directories\0".as_ptr()
                                    as *const ::core::ffi::c_char
                            },
                            STORAGE_MIGRATION_ERROR_MAX as size_t,
                            0 as size_t,
                        );
                    }
                } else {
                    set_error(
                        error,
                        b"Cannot open source\0".as_ptr() as *const ::core::ffi::c_char,
                        source_path,
                    );
                }
            } else if !(*job).source_identity_known {
                safe_strcpy(
                    error,
                    b"Source identity was not recorded; manual cleanup required\0".as_ptr()
                        as *const ::core::ffi::c_char,
                    STORAGE_MIGRATION_ERROR_MAX as size_t,
                    0 as size_t,
                );
            } else if fstat(source, &raw mut before) != 0 as ::core::ffi::c_int
                || !(before.st_mode & __S_IFMT as __mode_t == 0o100000 as __mode_t)
                || before.st_dev as uint64_t != (*job).source_dev
                || before.st_ino as uint64_t != (*job).source_ino
            {
                safe_strcpy(
                    error,
                    b"Source identity/content changed before cleanup\0".as_ptr()
                        as *const ::core::ffi::c_char,
                    STORAGE_MIGRATION_ERROR_MAX as size_t,
                    0 as size_t,
                );
            } else {
                recovered_job = storage_migration_job_t {
                    uuid: [0; 37],
                    recording_id: 0,
                    owner_user_id: 0,
                    operation: [0; 8],
                    source_target_uuid: [0; 37],
                    source_object_key: [0; 512],
                    destination_target_uuid: [0; 37],
                    destination_object_key: [0; 512],
                    state: [0; 24],
                    checksum: [0; 65],
                    bytes_total: 0,
                    bytes_copied: 0,
                    attempt_count: 0,
                    max_attempts: 0,
                    next_attempt_at: 0,
                    last_error: [0; 256],
                    cancel_requested: false,
                    bandwidth_limit_bps: 0,
                    window_start_minute: 0,
                    window_end_minute: 0,
                    revision: 0,
                    created_at: 0,
                    updated_at: 0,
                    started_at: 0,
                    completed_at: 0,
                    source_identity_known: false,
                    source_dev: 0,
                    source_ino: 0,
                    source_ctime_sec: 0,
                    source_ctime_nsec: 0,
                    source_etag: [0; 192],
                    destination_identity_known: false,
                    destination_dev: 0,
                    destination_ino: 0,
                    destination_ctime_sec: 0,
                    destination_ctime_nsec: 0,
                    staging_path: [0; 512],
                    staging_dev: 0,
                    staging_ino: 0,
                };
                if before.st_ctim.tv_sec as int64_t != (*job).source_ctime_sec
                    || before.st_ctim.tv_nsec as int64_t != (*job).source_ctime_nsec
                {
                    let mut recovered_sec: int64_t = 0 as int64_t;
                    let mut recovered_nsec: int64_t = 0 as int64_t;
                    if recover_restored_source_identity(
                        parent,
                        job,
                        &raw mut before,
                        &raw mut recovered_sec,
                        &raw mut recovered_nsec,
                    ) != 1 as ::core::ffi::c_int
                    {
                        safe_strcpy(
                            error,
                            b"Source identity/content changed before cleanup\0".as_ptr()
                                as *const ::core::ffi::c_char,
                            STORAGE_MIGRATION_ERROR_MAX as size_t,
                            0 as size_t,
                        );
                        break '_done;
                    } else {
                        recovered_job = *job;
                        recovered_job.source_ctime_sec = recovered_sec;
                        recovered_job.source_ctime_nsec = recovered_nsec;
                        job = &raw mut recovered_job;
                    }
                }
                if fstatat(parent, leaf, &raw mut named, AT_SYMLINK_NOFOLLOW)
                    != 0 as ::core::ffi::c_int
                    || !same_verified_file_unchanged(&raw mut before, &raw mut named)
                {
                    safe_strcpy(
                        error,
                        b"Source identity/content changed before cleanup\0".as_ptr()
                            as *const ::core::ffi::c_char,
                        STORAGE_MIGRATION_ERROR_MAX as size_t,
                        0 as size_t,
                    );
                } else {
                    uuid = [0; 37];
                    if lightnvr_uuid_generate_v4(&raw mut uuid as *mut ::core::ffi::c_char)
                        == 0 as ::core::ffi::c_int
                    {
                        length = snprintf(
                            &raw mut private_name as *mut ::core::ffi::c_char,
                            ::core::mem::size_of::<[::core::ffi::c_char; 512]>(),
                            b".migration-delete-%s-%s\0".as_ptr() as *const ::core::ffi::c_char,
                            &raw const (*job).uuid as *const ::core::ffi::c_char,
                            &raw mut uuid as *mut ::core::ffi::c_char,
                        );
                        if length < 0 as ::core::ffi::c_int
                            || length as size_t
                                >= ::core::mem::size_of::<[::core::ffi::c_char; 512]>()
                            || mkdirat(
                                parent,
                                &raw mut private_name as *mut ::core::ffi::c_char,
                                0o700 as __mode_t,
                            ) != 0 as ::core::ffi::c_int
                        {
                            set_error(
                                error,
                                b"Cannot create source cleanup directory\0".as_ptr()
                                    as *const ::core::ffi::c_char,
                                source_path,
                            );
                        } else {
                            private_created = r#true != 0;
                            if fstatat(
                                parent,
                                &raw mut private_name as *mut ::core::ffi::c_char,
                                &raw mut private_identity,
                                AT_SYMLINK_NOFOLLOW,
                            ) == 0 as ::core::ffi::c_int
                            {
                                private_identity_known = r#true != 0;
                                if !(!(private_identity.st_mode & __S_IFMT as __mode_t
                                    == 0o40000 as __mode_t)
                                    || private_identity.st_uid != geteuid()
                                    || private_identity.st_mode & 0o777 as __mode_t
                                        != 0o700 as __mode_t)
                                {
                                    private_fd = openat(
                                        parent,
                                        &raw mut private_name as *mut ::core::ffi::c_char,
                                        O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC,
                                    );
                                    if !(private_fd < 0 as ::core::ffi::c_int
                                        || fstat(private_fd, &raw mut named)
                                            != 0 as ::core::ffi::c_int
                                        || !same_inode(&raw mut private_identity, &raw mut named))
                                    {
                                        if move_migration_noreplace(
                                            parent,
                                            leaf,
                                            private_fd,
                                            b"verified\0".as_ptr() as *const ::core::ffi::c_char,
                                        ) != 0 as ::core::ffi::c_int
                                        {
                                            set_error(
                                                error,
                                                b"Cannot stage verified source\0".as_ptr()
                                                    as *const ::core::ffi::c_char,
                                                source_path,
                                            );
                                        } else {
                                            retained = r#true != 0;
                                            if fstatat(
                                                private_fd,
                                                b"verified\0".as_ptr()
                                                    as *const ::core::ffi::c_char,
                                                &raw mut named,
                                                AT_SYMLINK_NOFOLLOW,
                                            ) != 0 as ::core::ffi::c_int
                                                || fstat(source, &raw mut after)
                                                    != 0 as ::core::ffi::c_int
                                                || !same_verified_file(
                                                    &raw mut before,
                                                    &raw mut named,
                                                )
                                                || !same_verified_file_unchanged(
                                                    &raw mut named,
                                                    &raw mut after,
                                                )
                                            {
                                                safe_strcpy(
                                                    error,
                                                    b"Moved source identity changed; retained\0"
                                                        .as_ptr()
                                                        as *const ::core::ffi::c_char,
                                                    STORAGE_MIGRATION_ERROR_MAX as size_t,
                                                    0 as size_t,
                                                );
                                            } else if sha256_descriptor(
                                                source,
                                                source_path,
                                                &raw mut bytes,
                                                job,
                                                &raw mut hash as *mut ::core::ffi::c_char,
                                                error,
                                            ) != 0 as ::core::ffi::c_int
                                                || bytes != (*job).bytes_total
                                                || strcmp(
                                                    &raw mut hash as *mut ::core::ffi::c_char,
                                                    &raw const (*job).checksum
                                                        as *const ::core::ffi::c_char,
                                                ) != 0 as ::core::ffi::c_int
                                                || fstat(source, &raw mut after)
                                                    != 0 as ::core::ffi::c_int
                                                || !same_verified_file_unchanged(
                                                    &raw mut named,
                                                    &raw mut after,
                                                )
                                            {
                                                safe_strcpy(
                                                    error,
                                                    b"Moved source content changed; retained\0"
                                                        .as_ptr()
                                                        as *const ::core::ffi::c_char,
                                                    STORAGE_MIGRATION_ERROR_MAX as size_t,
                                                    0 as size_t,
                                                );
                                            } else if verify_destination.is_some()
                                                && verify_destination
                                                    .expect("non-null function pointer")(
                                                    job,
                                                    verify_destination_ctx,
                                                ) != 0 as ::core::ffi::c_int
                                            {
                                                safe_strcpy(
                                                    error,
                                                    b"Destination changed before source removal; retained\0"
                                                        .as_ptr() as *const ::core::ffi::c_char,
                                                    STORAGE_MIGRATION_ERROR_MAX as size_t,
                                                    0 as size_t,
                                                );
                                            } else if fstat(source, &raw mut after)
                                                != 0 as ::core::ffi::c_int
                                                || !same_verified_file_unchanged(
                                                    &raw mut named,
                                                    &raw mut after,
                                                )
                                            {
                                                safe_strcpy(
                                                    error,
                                                    b"Moved source changed after destination verification; retained\0"
                                                        .as_ptr() as *const ::core::ffi::c_char,
                                                    STORAGE_MIGRATION_ERROR_MAX as size_t,
                                                    0 as size_t,
                                                );
                                            } else if unlinkat(
                                                private_fd,
                                                b"verified\0".as_ptr()
                                                    as *const ::core::ffi::c_char,
                                                0 as ::core::ffi::c_int,
                                            ) != 0 as ::core::ffi::c_int
                                            {
                                                set_error(
                                                    error,
                                                    b"Cannot remove verified source\0".as_ptr()
                                                        as *const ::core::ffi::c_char,
                                                    source_path,
                                                );
                                            } else {
                                                if !cleanup.is_null() {
                                                    (*cleanup).file_removed = r#true != 0;
                                                }
                                                retained = r#false != 0;
                                                result = if fsync(private_fd)
                                                    == 0 as ::core::ffi::c_int
                                                    && fsync(parent) == 0 as ::core::ffi::c_int
                                                {
                                                    0 as ::core::ffi::c_int
                                                } else {
                                                    -1 as ::core::ffi::c_int
                                                };
                                                break '_done;
                                            }
                                            if move_migration_noreplace(
                                                private_fd,
                                                b"verified\0".as_ptr()
                                                    as *const ::core::ffi::c_char,
                                                parent,
                                                leaf,
                                            ) == 0 as ::core::ffi::c_int
                                            {
                                                let mut restored_after: stat = stat {
                                                    st_dev: 0,
                                                    st_ino: 0,
                                                    st_nlink: 0,
                                                    st_mode: 0,
                                                    st_uid: 0,
                                                    st_gid: 0,
                                                    __pad0: 0,
                                                    st_rdev: 0,
                                                    st_size: 0,
                                                    st_blksize: 0,
                                                    st_blocks: 0,
                                                    st_atim: timespec {
                                                        tv_sec: 0,
                                                        tv_nsec: 0,
                                                    },
                                                    st_mtim: timespec {
                                                        tv_sec: 0,
                                                        tv_nsec: 0,
                                                    },
                                                    st_ctim: timespec {
                                                        tv_sec: 0,
                                                        tv_nsec: 0,
                                                    },
                                                    __glibc_reserved: [0; 3],
                                                };
                                                retained = r#false != 0;
                                                if fstat(source, &raw mut after)
                                                    == 0 as ::core::ffi::c_int
                                                    && fstatat(
                                                        parent,
                                                        leaf,
                                                        &raw mut restored_after,
                                                        AT_SYMLINK_NOFOLLOW,
                                                    ) == 0 as ::core::ffi::c_int
                                                    && same_verified_file(
                                                        &raw mut before,
                                                        &raw mut after,
                                                    )
                                                        as ::core::ffi::c_int
                                                        != 0
                                                    && same_verified_file_unchanged(
                                                        &raw mut after,
                                                        &raw mut restored_after,
                                                    )
                                                        as ::core::ffi::c_int
                                                        != 0
                                                {
                                                    if !cleanup.is_null() {
                                                        (*cleanup).source_restored = r#true != 0;
                                                        (*cleanup).restored_ctime_sec =
                                                            restored_after.st_ctim.tv_sec
                                                                as int64_t;
                                                        (*cleanup).restored_ctime_nsec =
                                                            restored_after.st_ctim.tv_nsec
                                                                as int64_t;
                                                    }
                                                    if fsync(parent) != 0 as ::core::ffi::c_int {
                                                        if db_storage_migration_refresh_source_ctime(
                                                                job,
                                                                restored_after.st_ctim.tv_sec as int64_t,
                                                                restored_after.st_ctim.tv_nsec as int64_t,
                                                            )
                                                            .0
                                                            != db_storage_migration_result_t::DB_STORAGE_MIGRATION_OK.0
                                                        {
                                                            if cleanup.is_null() {
                                                                if persist_restored_source_marker(
                                                                    private_fd,
                                                                    parent,
                                                                    job,
                                                                    &raw mut restored_after,
                                                                ) != 0 as ::core::ffi::c_int
                                                                {
                                                                    _log_message_ctx(
                                                                        log_level_t::LOG_LEVEL_WARN,
                                                                        LOG_COMPONENT,
                                                                        _log_stream_name,
                                                                        b"Could not persist restored source identity marker: %s\0"
                                                                            .as_ptr() as *const ::core::ffi::c_char,
                                                                        source_path,
                                                                    );
                                                                }
                                                                retained = r#true != 0;
                                                                safe_strcpy(
                                                                    error,
                                                                    b"Restored source identity persistence failed; retry cleanup\0"
                                                                        .as_ptr() as *const ::core::ffi::c_char,
                                                                    STORAGE_MIGRATION_ERROR_MAX as size_t,
                                                                    0 as size_t,
                                                                );
                                                                result = -1 as ::core::ffi::c_int;
                                                                break '_done;
                                                            } else {
                                                                _log_message_ctx(
                                                                    log_level_t::LOG_LEVEL_WARN,
                                                                    LOG_COMPONENT,
                                                                    _log_stream_name,
                                                                    b"Restored source identity could not be persisted: %s\0"
                                                                        .as_ptr() as *const ::core::ffi::c_char,
                                                                    source_path,
                                                                );
                                                            }
                                                        }
                                                        safe_strcpy(
                                                            error,
                                                            b"Restored source directory sync failed; retry cleanup\0"
                                                                .as_ptr() as *const ::core::ffi::c_char,
                                                            STORAGE_MIGRATION_ERROR_MAX as size_t,
                                                            0 as size_t,
                                                        );
                                                        result = -1 as ::core::ffi::c_int;
                                                    } else if db_storage_migration_refresh_source_ctime(
                                                            job,
                                                            restored_after.st_ctim.tv_sec as int64_t,
                                                            restored_after.st_ctim.tv_nsec as int64_t,
                                                        )
                                                        .0
                                                        != db_storage_migration_result_t::DB_STORAGE_MIGRATION_OK.0
                                                    {
                                                        if cleanup.is_null() {
                                                            if persist_restored_source_marker(
                                                                private_fd,
                                                                parent,
                                                                job,
                                                                &raw mut restored_after,
                                                            ) != 0 as ::core::ffi::c_int
                                                            {
                                                                _log_message_ctx(
                                                                    log_level_t::LOG_LEVEL_WARN,
                                                                    LOG_COMPONENT,
                                                                    _log_stream_name,
                                                                    b"Could not persist restored source identity marker: %s\0"
                                                                        .as_ptr() as *const ::core::ffi::c_char,
                                                                    source_path,
                                                                );
                                                            }
                                                            retained = r#true != 0;
                                                            safe_strcpy(
                                                                error,
                                                                b"Restored source identity persistence failed; retry cleanup\0"
                                                                    .as_ptr() as *const ::core::ffi::c_char,
                                                                STORAGE_MIGRATION_ERROR_MAX as size_t,
                                                                0 as size_t,
                                                            );
                                                            result = -1 as ::core::ffi::c_int;
                                                        } else {
                                                            _log_message_ctx(
                                                                log_level_t::LOG_LEVEL_WARN,
                                                                LOG_COMPONENT,
                                                                _log_stream_name,
                                                                b"Restored source identity could not be persisted: %s\0"
                                                                    .as_ptr() as *const ::core::ffi::c_char,
                                                                source_path,
                                                            );
                                                        }
                                                    }
                                                } else {
                                                    _log_message_ctx(
                                                        log_level_t::LOG_LEVEL_WARN,
                                                        LOG_COMPONENT,
                                                        _log_stream_name,
                                                        b"Restored source identity verification failed: %s\0"
                                                            .as_ptr() as *const ::core::ffi::c_char,
                                                        source_path,
                                                    );
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    if private_created as ::core::ffi::c_int != 0 && !retained {
        let mut current: stat = stat {
            st_dev: 0,
            st_ino: 0,
            st_nlink: 0,
            st_mode: 0,
            st_uid: 0,
            st_gid: 0,
            __pad0: 0,
            st_rdev: 0,
            st_size: 0,
            st_blksize: 0,
            st_blocks: 0,
            st_atim: timespec {
                tv_sec: 0,
                tv_nsec: 0,
            },
            st_mtim: timespec {
                tv_sec: 0,
                tv_nsec: 0,
            },
            st_ctim: timespec {
                tv_sec: 0,
                tv_nsec: 0,
            },
            __glibc_reserved: [0; 3],
        };
        if !private_identity_known
            || fstatat(
                parent,
                &raw mut private_name as *mut ::core::ffi::c_char,
                &raw mut current,
                AT_SYMLINK_NOFOLLOW,
            ) != 0 as ::core::ffi::c_int
            || !same_inode(&raw mut private_identity, &raw mut current)
            || unlinkat(
                parent,
                &raw mut private_name as *mut ::core::ffi::c_char,
                AT_REMOVEDIR,
            ) != 0 as ::core::ffi::c_int
        {
            _log_message_ctx(
                log_level_t::LOG_LEVEL_WARN,
                LOG_COMPONENT,
                _log_stream_name,
                b"Source cleanup directory retained: %s/%s\0".as_ptr()
                    as *const ::core::ffi::c_char,
                parent_name,
                &raw mut private_name as *mut ::core::ffi::c_char,
            );
        }
    }
    if retained {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_WARN,
            LOG_COMPONENT,
            _log_stream_name,
            b"Source cleanup artifact retained in private directory: %s/%s\0".as_ptr()
                as *const ::core::ffi::c_char,
            parent_name,
            &raw mut private_name as *mut ::core::ffi::c_char,
        );
    }
    if private_fd >= 0 as ::core::ffi::c_int {
        close(private_fd);
    }
    if source >= 0 as ::core::ffi::c_int {
        close(source);
    }
    close(parent);
    return result;
}
unsafe extern "C" fn verify_destination_file_bound(
    mut job: *const storage_migration_job_t,
    mut destination: *const storage_target_t,
    mut publication: *mut migration_publication_t,
    mut error: *mut ::core::ffi::c_char,
) -> ::core::ffi::c_int {
    let mut path: [::core::ffi::c_char; 512] = [0; 512];
    if !db_storage_target_mount_guard_active(destination)
        || db_storage_target_resolve_path(
            &raw const (*destination).uuid as *const ::core::ffi::c_char,
            &raw const (*job).destination_object_key as *const ::core::ffi::c_char,
            &raw mut path as *mut ::core::ffi::c_char,
        ) != 0 as ::core::ffi::c_int
    {
        safe_strcpy(
            error,
            b"Committed destination path is unavailable\0".as_ptr() as *const ::core::ffi::c_char,
            STORAGE_MIGRATION_ERROR_MAX as size_t,
            0 as size_t,
        );
        return -1 as ::core::ffi::c_int;
    }
    if !(*job).destination_identity_known {
        safe_strcpy(
            error,
            b"Committed destination identity was not recorded\0".as_ptr()
                as *const ::core::ffi::c_char,
            STORAGE_MIGRATION_ERROR_MAX as size_t,
            0 as size_t,
        );
        return -2 as ::core::ffi::c_int;
    }
    let mut result: ::core::ffi::c_int = bind_existing_destination(
        job,
        &raw mut path as *mut ::core::ffi::c_char,
        (*job).bytes_total,
        &raw const (*job).checksum as *const ::core::ffi::c_char,
        publication,
        error,
    );
    if result != 0 as ::core::ffi::c_int {
        return result;
    }
    let mut identity: *const stat = &raw mut (*publication).identity;
    if (*identity).st_dev as uint64_t != (*job).destination_dev
        || (*identity).st_ino as uint64_t != (*job).destination_ino
        || (*identity).st_ctim.tv_sec as int64_t != (*job).destination_ctime_sec
        || (*identity).st_ctim.tv_nsec as int64_t != (*job).destination_ctime_nsec
    {
        safe_strcpy(
            error,
            b"Committed destination identity changed before cleanup\0".as_ptr()
                as *const ::core::ffi::c_char,
            STORAGE_MIGRATION_ERROR_MAX as size_t,
            0 as size_t,
        );
        release_publication(publication);
        return -2 as ::core::ffi::c_int;
    }
    return 0 as ::core::ffi::c_int;
}
unsafe extern "C" fn finish_cleanup(
    mut job: *mut storage_migration_job_t,
    mut source_path: *const ::core::ffi::c_char,
    mut committed_publication: *mut migration_publication_t,
) -> ::core::ffi::c_int {
    if storage_source_has_lease((*job).recording_id) {
        db_storage_migration_defer_cleanup(
            job,
            b"Source cleanup waits for active recording readers\0".as_ptr()
                as *const ::core::ffi::c_char,
        );
        return -1 as ::core::ffi::c_int;
    }
    let mut destination: storage_target_t = storage_target_t {
        uuid: [0; 37],
        name: [0; 128],
        target_type: [0; 24],
        root_path: [0; 512],
        enabled: false,
        is_default: false,
        storage_class: [0; 16],
        reserve_bytes: 0,
        high_watermark_pct: 0.,
        low_watermark_pct: 0.,
        health_status: [0; 16],
        capacity_bytes: 0,
        available_bytes: 0,
        filesystem_device: 0,
        last_probe_at: 0,
        last_success_at: 0,
        last_error: [0; 256],
        revision: 0,
        created_at: 0,
        updated_at: 0,
        recording_count: 0,
        recording_bytes: 0,
        mount_required: false,
        mount_guard_path: [0; 512],
        migration_bandwidth_bps: 0,
        archival_window_start_minute: 0,
        archival_window_end_minute: 0,
        replica_count: 0,
        replica_bytes: 0,
        endpoint: [0; 512],
        region: [0; 64],
        bucket: [0; 128],
        credential_ref: [0; 128],
        archive_budget_bytes: 0,
    };
    let mut source: storage_target_t = storage_target_t {
        uuid: [0; 37],
        name: [0; 128],
        target_type: [0; 24],
        root_path: [0; 512],
        enabled: false,
        is_default: false,
        storage_class: [0; 16],
        reserve_bytes: 0,
        high_watermark_pct: 0.,
        low_watermark_pct: 0.,
        health_status: [0; 16],
        capacity_bytes: 0,
        available_bytes: 0,
        filesystem_device: 0,
        last_probe_at: 0,
        last_success_at: 0,
        last_error: [0; 256],
        revision: 0,
        created_at: 0,
        updated_at: 0,
        recording_count: 0,
        recording_bytes: 0,
        mount_required: false,
        mount_guard_path: [0; 512],
        migration_bandwidth_bps: 0,
        archival_window_start_minute: 0,
        archival_window_end_minute: 0,
        replica_count: 0,
        replica_bytes: 0,
        endpoint: [0; 512],
        region: [0; 64],
        bucket: [0; 128],
        credential_ref: [0; 128],
        archive_budget_bytes: 0,
    };
    let mut error: [::core::ffi::c_char; 256] = [
        0 as ::core::ffi::c_char,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
    ];
    let mut rebound_publication: migration_publication_t = migration_publication_t {
        fd: -1 as ::core::ffi::c_int,
        parent: -1 as ::core::ffi::c_int,
        identity: stat {
            st_dev: 0,
            st_ino: 0,
            st_nlink: 0,
            st_mode: 0,
            st_uid: 0,
            st_gid: 0,
            __pad0: 0,
            st_rdev: 0,
            st_size: 0,
            st_blksize: 0,
            st_blocks: 0,
            st_atim: timespec {
                tv_sec: 0,
                tv_nsec: 0,
            },
            st_mtim: timespec {
                tv_sec: 0,
                tv_nsec: 0,
            },
            st_ctim: timespec {
                tv_sec: 0,
                tv_nsec: 0,
            },
            __glibc_reserved: [0; 3],
        },
        parent_identity: stat {
            st_dev: 0,
            st_ino: 0,
            st_nlink: 0,
            st_mode: 0,
            st_uid: 0,
            st_gid: 0,
            __pad0: 0,
            st_rdev: 0,
            st_size: 0,
            st_blksize: 0,
            st_blocks: 0,
            st_atim: timespec {
                tv_sec: 0,
                tv_nsec: 0,
            },
            st_mtim: timespec {
                tv_sec: 0,
                tv_nsec: 0,
            },
            st_ctim: timespec {
                tv_sec: 0,
                tv_nsec: 0,
            },
            __glibc_reserved: [0; 3],
        },
        parent_path: [0; 512],
        leaf: [0; 512],
    };
    let mut destination_publication: *mut migration_publication_t = if !committed_publication
        .is_null()
        && (*committed_publication).fd >= 0 as ::core::ffi::c_int
    {
        committed_publication
    } else {
        &raw mut rebound_publication
    };
    let mut destination_verify_control: storage_transfer_control_t = storage_transfer_control_t {
        cancelled: Some(
            transfer_cancelled as unsafe extern "C" fn(*mut ::core::ffi::c_void) -> bool,
        ),
        context: job as *mut ::core::ffi::c_void,
        bandwidth_bps: (*job).bandwidth_limit_bps,
        job_uuid: ::core::ptr::null::<::core::ffi::c_char>(),
    };
    let mut destination_is_s3: bool = r#false != 0;
    let mut verified: ::core::ffi::c_int = -1 as ::core::ffi::c_int;
    if destination_retained(job) == 1 as ::core::ffi::c_int
        && storage_target_probe_and_publish(
            &raw mut (*job).destination_target_uuid as *mut ::core::ffi::c_char,
            r#false != 0,
            &raw mut destination,
        )
        .0 == db_storage_target_result_t::DB_STORAGE_TARGET_OK.0
    {
        if strcmp(
            &raw mut destination.target_type as *mut ::core::ffi::c_char,
            b"s3\0".as_ptr() as *const ::core::ffi::c_char,
        ) == 0
        {
            destination_is_s3 = r#true != 0;
            verified = storage_s3_verify(
                &raw mut destination,
                &raw mut (*job).destination_object_key as *mut ::core::ffi::c_char,
                (*job).bytes_total,
                &raw mut (*job).checksum as *mut ::core::ffi::c_char,
                &raw mut destination_verify_control,
                &raw mut error as *mut ::core::ffi::c_char,
            );
        } else if destination_publication == committed_publication
            || verify_destination_file_bound(
                job,
                &raw mut destination,
                destination_publication,
                &raw mut error as *mut ::core::ffi::c_char,
            ) == 0 as ::core::ffi::c_int
        {
            verified = 0 as ::core::ffi::c_int;
        }
    }
    if verified != 0 as ::core::ffi::c_int
        || db_storage_target_get(
            &raw mut (*job).source_target_uuid as *mut ::core::ffi::c_char,
            &raw mut source,
        )
        .0 != db_storage_target_result_t::DB_STORAGE_TARGET_OK.0
    {
        release_publication(&raw mut rebound_publication);
        db_storage_migration_defer_cleanup(
            job,
            b"Source retained: committed destination cannot be verified\0".as_ptr()
                as *const ::core::ffi::c_char,
        );
        return -1 as ::core::ffi::c_int;
    }
    if !publication_still_verified(destination_publication) {
        release_publication(&raw mut rebound_publication);
        db_storage_migration_defer_cleanup(
            job,
            b"Source retained: committed destination identity changed\0".as_ptr()
                as *const ::core::ffi::c_char,
        );
        return -1 as ::core::ffi::c_int;
    }
    let mut removed: ::core::ffi::c_int = 0;
    if strcmp(
        &raw mut source.target_type as *mut ::core::ffi::c_char,
        b"s3\0".as_ptr() as *const ::core::ffi::c_char,
    ) == 0
    {
        if (*job).source_etag[0usize] == 0 {
            safe_strcpy(
                &raw mut error as *mut ::core::ffi::c_char,
                b"Source retained: migration has no source ETag\0".as_ptr()
                    as *const ::core::ffi::c_char,
                ::core::mem::size_of::<[::core::ffi::c_char; 256]>(),
                0 as size_t,
            );
            removed = -1 as ::core::ffi::c_int;
        } else if storage_s3_probe(&raw mut source, r#false != 0) == 0 as ::core::ffi::c_int {
            if !destination_is_s3 && !publication_still_verified(destination_publication) {
                release_publication(&raw mut rebound_publication);
                db_storage_migration_defer_cleanup(
                    job,
                    b"Source retained: committed destination identity changed during source probe\0"
                        .as_ptr() as *const ::core::ffi::c_char,
                );
                return -1 as ::core::ffi::c_int;
            } else if destination_is_s3 as ::core::ffi::c_int != 0
                && storage_s3_verify(
                    &raw mut destination,
                    &raw mut (*job).destination_object_key as *mut ::core::ffi::c_char,
                    (*job).bytes_total,
                    &raw mut (*job).checksum as *mut ::core::ffi::c_char,
                    &raw mut destination_verify_control,
                    &raw mut error as *mut ::core::ffi::c_char,
                ) != 0 as ::core::ffi::c_int
            {
                release_publication(&raw mut rebound_publication);
                db_storage_migration_defer_cleanup(
                    job,
                    b"Source retained: committed S3 destination cannot be reverified after source probe\0"
                        .as_ptr() as *const ::core::ffi::c_char,
                );
                return -1 as ::core::ffi::c_int;
            }
            removed = storage_s3_delete_if_match(
                &raw mut source,
                &raw mut (*job).source_object_key as *mut ::core::ffi::c_char,
                &raw mut (*job).source_etag as *mut ::core::ffi::c_char,
                &raw mut error as *mut ::core::ffi::c_char,
            );
        } else {
            removed = -1 as ::core::ffi::c_int;
        }
    } else {
        let mut resolved_source_path: [::core::ffi::c_char; 512] = [0; 512];
        if !db_storage_target_mount_guard_active(&raw mut source)
            || db_storage_target_resolve_path(
                &raw mut source.uuid as *mut ::core::ffi::c_char,
                &raw mut (*job).source_object_key as *mut ::core::ffi::c_char,
                &raw mut resolved_source_path as *mut ::core::ffi::c_char,
            ) != 0 as ::core::ffi::c_int
            || strcmp(
                &raw mut resolved_source_path as *mut ::core::ffi::c_char,
                source_path,
            ) != 0 as ::core::ffi::c_int
        {
            release_publication(&raw mut rebound_publication);
            db_storage_migration_defer_cleanup(
                job,
                b"Source retained: source mount or path changed\0".as_ptr()
                    as *const ::core::ffi::c_char,
            );
            return -1 as ::core::ffi::c_int;
        }
        removed = storage_migration_remove_verified_source(
            job,
            if destination_is_s3 as ::core::ffi::c_int != 0 {
                Some(
                    verify_cleanup_s3_destination
                        as unsafe extern "C" fn(
                            *const storage_migration_job_t,
                            *mut ::core::ffi::c_void,
                        ) -> ::core::ffi::c_int,
                )
            } else {
                Some(
                    verify_cleanup_publication
                        as unsafe extern "C" fn(
                            *const storage_migration_job_t,
                            *mut ::core::ffi::c_void,
                        ) -> ::core::ffi::c_int,
                )
            },
            if destination_is_s3 as ::core::ffi::c_int != 0 {
                &raw mut destination as *mut ::core::ffi::c_void
            } else {
                destination_publication as *mut ::core::ffi::c_void
            },
            source_path,
            &raw mut error as *mut ::core::ffi::c_char,
            ::core::ptr::null_mut::<storage_migration_source_cleanup_t>(),
        );
    }
    release_publication(&raw mut rebound_publication);
    if removed != 0 as ::core::ffi::c_int {
        db_storage_migration_defer_cleanup(
            job,
            if error[0usize] as ::core::ffi::c_int != 0 {
                &raw mut error as *mut ::core::ffi::c_char
            } else {
                b"Verified destination committed; source cleanup failed\0".as_ptr()
                    as *const ::core::ffi::c_char
            },
        );
        return -1 as ::core::ffi::c_int;
    }
    return if db_storage_migration_complete_cleanup(
        &raw mut (*job).uuid as *mut ::core::ffi::c_char,
    )
    .0 == db_storage_migration_result_t::DB_STORAGE_MIGRATION_OK.0
    {
        0 as ::core::ffi::c_int
    } else {
        -1 as ::core::ffi::c_int
    };
}
unsafe extern "C" fn cleanup_abandoned() {
    let mut db: *mut sqlite3 = get_db_handle();
    let mut mutex: *mut pthread_mutex_t = get_db_mutex();
    if db.is_null() || mutex.is_null() {
        return;
    }
    let mut uuid: [::core::ffi::c_char; 37] = [
        0 as ::core::ffi::c_char,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
    ];
    let mut upload: [::core::ffi::c_char; 1024] = [
        0 as ::core::ffi::c_char,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
    ];
    pthread_mutex_lock(mutex);
    sqlite3_exec(
        db,
        b"UPDATE storage_migration_jobs SET state='cancelled',next_attempt_at=0,updated_at=strftime('%s','now'),revision=revision+1 WHERE cancel_requested=1 AND artifacts_cleaned=1 AND state IN('copying','verifying','committing');\0"
            .as_ptr() as *const ::core::ffi::c_char,
        None,
        NULL,
        ::core::ptr::null_mut::<*mut ::core::ffi::c_char>(),
    );
    let mut stmt: *mut sqlite3_stmt = ::core::ptr::null_mut::<sqlite3_stmt>();
    let mut sql: *const ::core::ffi::c_char = b"SELECT uuid,upload_id FROM storage_migration_jobs WHERE next_attempt_at<=strftime('%s','now') AND ((artifacts_cleaned=0 AND (state IN('failed','cancelled') OR (cancel_requested=1 AND state IN('copying','verifying','committing')))) OR (state='completed' AND upload_id<>'')) ORDER BY updated_at LIMIT 1;\0"
        .as_ptr() as *const ::core::ffi::c_char;
    if sqlite3_prepare_v2(
        db,
        sql,
        -1 as ::core::ffi::c_int,
        &raw mut stmt,
        ::core::ptr::null_mut::<*const ::core::ffi::c_char>(),
    ) == SQLITE_OK
        && sqlite3_step(stmt) == SQLITE_ROW
    {
        safe_strcpy(
            &raw mut uuid as *mut ::core::ffi::c_char,
            sqlite3_column_text(stmt, 0 as ::core::ffi::c_int) as *const ::core::ffi::c_char,
            ::core::mem::size_of::<[::core::ffi::c_char; 37]>(),
            0 as size_t,
        );
        safe_strcpy(
            &raw mut upload as *mut ::core::ffi::c_char,
            sqlite3_column_text(stmt, 1 as ::core::ffi::c_int) as *const ::core::ffi::c_char,
            ::core::mem::size_of::<[::core::ffi::c_char; 1024]>(),
            0 as size_t,
        );
    }
    if !stmt.is_null() {
        sqlite3_finalize(stmt);
    }
    pthread_mutex_unlock(mutex);
    if *(&raw mut uuid as *mut ::core::ffi::c_char) == 0 {
        return;
    }
    let mut job: storage_migration_job_t = storage_migration_job_t {
        uuid: [0; 37],
        recording_id: 0,
        owner_user_id: 0,
        operation: [0; 8],
        source_target_uuid: [0; 37],
        source_object_key: [0; 512],
        destination_target_uuid: [0; 37],
        destination_object_key: [0; 512],
        state: [0; 24],
        checksum: [0; 65],
        bytes_total: 0,
        bytes_copied: 0,
        attempt_count: 0,
        max_attempts: 0,
        next_attempt_at: 0,
        last_error: [0; 256],
        cancel_requested: false,
        bandwidth_limit_bps: 0,
        window_start_minute: 0,
        window_end_minute: 0,
        revision: 0,
        created_at: 0,
        updated_at: 0,
        started_at: 0,
        completed_at: 0,
        source_identity_known: false,
        source_dev: 0,
        source_ino: 0,
        source_ctime_sec: 0,
        source_ctime_nsec: 0,
        source_etag: [0; 192],
        destination_identity_known: false,
        destination_dev: 0,
        destination_ino: 0,
        destination_ctime_sec: 0,
        destination_ctime_nsec: 0,
        staging_path: [0; 512],
        staging_dev: 0,
        staging_ino: 0,
    };
    let mut target: storage_target_t = storage_target_t {
        uuid: [0; 37],
        name: [0; 128],
        target_type: [0; 24],
        root_path: [0; 512],
        enabled: false,
        is_default: false,
        storage_class: [0; 16],
        reserve_bytes: 0,
        high_watermark_pct: 0.,
        low_watermark_pct: 0.,
        health_status: [0; 16],
        capacity_bytes: 0,
        available_bytes: 0,
        filesystem_device: 0,
        last_probe_at: 0,
        last_success_at: 0,
        last_error: [0; 256],
        revision: 0,
        created_at: 0,
        updated_at: 0,
        recording_count: 0,
        recording_bytes: 0,
        mount_required: false,
        mount_guard_path: [0; 512],
        migration_bandwidth_bps: 0,
        archival_window_start_minute: 0,
        archival_window_end_minute: 0,
        replica_count: 0,
        replica_bytes: 0,
        endpoint: [0; 512],
        region: [0; 64],
        bucket: [0; 128],
        credential_ref: [0; 128],
        archive_budget_bytes: 0,
    };
    let mut result: ::core::ffi::c_int = -1 as ::core::ffi::c_int;
    let mut staging_cleanup_failed: bool = r#false != 0;
    let mut error: [::core::ffi::c_char; 256] = [
        0 as ::core::ffi::c_char,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
    ];
    let mut path: [::core::ffi::c_char; 512] = [0; 512];
    if db_storage_migration_get(&raw mut uuid as *mut ::core::ffi::c_char, &raw mut job).0
        == db_storage_migration_result_t::DB_STORAGE_MIGRATION_OK.0
        && db_storage_target_get(
            &raw mut job.destination_target_uuid as *mut ::core::ffi::c_char,
            &raw mut target,
        )
        .0 == db_storage_target_result_t::DB_STORAGE_TARGET_OK.0
    {
        staging_cleanup_failed =
            remove_owned_staging(&raw mut job, &raw mut error as *mut ::core::ffi::c_char)
                != 0 as ::core::ffi::c_int;
        let mut retained: ::core::ffi::c_int = destination_retained(&raw mut job);
        if strcmp(
            &raw mut target.target_type as *mut ::core::ffi::c_char,
            b"s3\0".as_ptr() as *const ::core::ffi::c_char,
        ) == 0
        {
            result = storage_s3_probe(&raw mut target, r#false != 0);
            if result == 0 {
                result = storage_s3_abort_upload(
                    &raw mut target,
                    &raw mut job.destination_object_key as *mut ::core::ffi::c_char,
                    &raw mut upload as *mut ::core::ffi::c_char,
                    &raw mut error as *mut ::core::ffi::c_char,
                );
            }
            if result == 0 && retained <= 0 as ::core::ffi::c_int {
                let mut remote_size: uint64_t = 0 as uint64_t;
                let mut found: ::core::ffi::c_int = storage_s3_stat(
                    &raw mut target,
                    &raw mut job.destination_object_key as *mut ::core::ffi::c_char,
                    &raw mut remote_size,
                    &raw mut error as *mut ::core::ffi::c_char,
                );
                if retained < 0 as ::core::ffi::c_int
                    || found != C2Rust_Unnamed_1::STORAGE_S3_MISSING.0
                {
                    safe_strcpy(
                        &raw mut error as *mut ::core::ffi::c_char,
                        b"Final destination retained: migration ownership is not recorded\0"
                            .as_ptr() as *const ::core::ffi::c_char,
                        ::core::mem::size_of::<[::core::ffi::c_char; 256]>(),
                        0 as size_t,
                    );
                    _log_message_ctx(
                        log_level_t::LOG_LEVEL_WARN,
                        LOG_COMPONENT,
                        _log_stream_name,
                        b"Unowned migration destination retained for inspection: %s\0".as_ptr()
                            as *const ::core::ffi::c_char,
                        &raw mut job.destination_object_key as *mut ::core::ffi::c_char,
                    );
                    result = -1 as ::core::ffi::c_int;
                }
            }
        } else if db_storage_target_mount_guard_active(&raw mut target) as ::core::ffi::c_int != 0
            && db_storage_target_resolve_path(
                &raw mut target.uuid as *mut ::core::ffi::c_char,
                &raw mut job.destination_object_key as *mut ::core::ffi::c_char,
                &raw mut path as *mut ::core::ffi::c_char,
            ) == 0
        {
            let mut status: stat = stat {
                st_dev: 0,
                st_ino: 0,
                st_nlink: 0,
                st_mode: 0,
                st_uid: 0,
                st_gid: 0,
                __pad0: 0,
                st_rdev: 0,
                st_size: 0,
                st_blksize: 0,
                st_blocks: 0,
                st_atim: timespec {
                    tv_sec: 0,
                    tv_nsec: 0,
                },
                st_mtim: timespec {
                    tv_sec: 0,
                    tv_nsec: 0,
                },
                st_ctim: timespec {
                    tv_sec: 0,
                    tv_nsec: 0,
                },
                __glibc_reserved: [0; 3],
            };
            if retained < 0 as ::core::ffi::c_int {
                safe_strcpy(
                    &raw mut error as *mut ::core::ffi::c_char,
                    b"Cannot establish destination ownership; retained\0".as_ptr()
                        as *const ::core::ffi::c_char,
                    ::core::mem::size_of::<[::core::ffi::c_char; 256]>(),
                    0 as size_t,
                );
                result = -1 as ::core::ffi::c_int;
            } else if retained > 0 as ::core::ffi::c_int {
                result = 0 as ::core::ffi::c_int;
            } else if lstat(&raw mut path as *mut ::core::ffi::c_char, &raw mut status)
                != 0 as ::core::ffi::c_int
            {
                result = if *__errno_location() == ENOENT {
                    0 as ::core::ffi::c_int
                } else {
                    -1 as ::core::ffi::c_int
                };
                if result != 0 as ::core::ffi::c_int {
                    safe_strcpy(
                        &raw mut error as *mut ::core::ffi::c_char,
                        b"Cannot inspect unowned destination; retained\0".as_ptr()
                            as *const ::core::ffi::c_char,
                        ::core::mem::size_of::<[::core::ffi::c_char; 256]>(),
                        0 as size_t,
                    );
                }
            } else {
                safe_strcpy(
                    &raw mut error as *mut ::core::ffi::c_char,
                    b"Final destination retained: migration ownership is not recorded\0".as_ptr()
                        as *const ::core::ffi::c_char,
                    ::core::mem::size_of::<[::core::ffi::c_char; 256]>(),
                    0 as size_t,
                );
                _log_message_ctx(
                    log_level_t::LOG_LEVEL_WARN,
                    LOG_COMPONENT,
                    _log_stream_name,
                    b"Unowned migration destination retained for inspection: %s\0".as_ptr()
                        as *const ::core::ffi::c_char,
                    &raw mut path as *mut ::core::ffi::c_char,
                );
                result = -1 as ::core::ffi::c_int;
            }
            let mut old_prefix: [::core::ffi::c_char; 512] = [0; 512];
            let mut destination_leaf: *const ::core::ffi::c_char = strrchr(
                &raw mut path as *mut ::core::ffi::c_char,
                '/' as ::core::ffi::c_int,
            );
            destination_leaf = if !destination_leaf.is_null() {
                destination_leaf.offset(1 as ::core::ffi::c_int as isize)
            } else {
                &raw mut path as *mut ::core::ffi::c_char
            };
            let mut old_length: ::core::ffi::c_int = snprintf(
                &raw mut old_prefix as *mut ::core::ffi::c_char,
                ::core::mem::size_of::<[::core::ffi::c_char; 512]>(),
                b"%s.migration-%s\0".as_ptr() as *const ::core::ffi::c_char,
                destination_leaf,
                &raw mut uuid as *mut ::core::ffi::c_char,
            );
            if old_length <= 0 as ::core::ffi::c_int
                || old_length as size_t >= ::core::mem::size_of::<[::core::ffi::c_char; 512]>()
            {
                result = -1 as ::core::ffi::c_int;
            } else {
                let mut short_prefix: [::core::ffi::c_char; 53] = [0; 53];
                let mut short_length: ::core::ffi::c_int = snprintf(
                    &raw mut short_prefix as *mut ::core::ffi::c_char,
                    ::core::mem::size_of::<[::core::ffi::c_char; 53]>(),
                    b".migration-%s\0".as_ptr() as *const ::core::ffi::c_char,
                    &raw mut uuid as *mut ::core::ffi::c_char,
                );
                let mut parent_path: [::core::ffi::c_char; 512] = [0; 512];
                safe_strcpy(
                    &raw mut parent_path as *mut ::core::ffi::c_char,
                    &raw mut path as *mut ::core::ffi::c_char,
                    ::core::mem::size_of::<[::core::ffi::c_char; 512]>(),
                    0 as size_t,
                );
                let mut parent_name: *mut ::core::ffi::c_char =
                    dirname(&raw mut parent_path as *mut ::core::ffi::c_char);
                let mut directory: *mut DIR = if short_length > 0 as ::core::ffi::c_int
                    && (short_length as size_t)
                        < ::core::mem::size_of::<[::core::ffi::c_char; 53]>()
                {
                    opendir(parent_name)
                } else {
                    ::core::ptr::null_mut::<DIR>()
                };
                if directory.is_null() {
                    if short_length <= 0 as ::core::ffi::c_int
                        || short_length as size_t
                            >= ::core::mem::size_of::<[::core::ffi::c_char; 53]>()
                        || *__errno_location() != ENOENT
                    {
                        result = -1 as ::core::ffi::c_int;
                    }
                } else {
                    let mut entry: *mut dirent = ::core::ptr::null_mut::<dirent>();
                    *__errno_location() = 0 as ::core::ffi::c_int;
                    loop {
                        entry = readdir(directory);
                        if entry.is_null() {
                            break;
                        }
                        let mut old_attempt: bool = strncmp(
                            &raw mut (*entry).d_name as *mut ::core::ffi::c_char,
                            &raw mut old_prefix as *mut ::core::ffi::c_char,
                            old_length as size_t,
                        ) == 0
                            && (*entry).d_name[old_length as usize] as ::core::ffi::c_int
                                == '.' as ::core::ffi::c_int;
                        let mut short_attempt: bool = strncmp(
                            &raw mut (*entry).d_name as *mut ::core::ffi::c_char,
                            &raw mut short_prefix as *mut ::core::ffi::c_char,
                            short_length as size_t,
                        ) == 0
                            && (*entry).d_name[short_length as usize] as ::core::ffi::c_int
                                == '.' as ::core::ffi::c_int;
                        if old_attempt as ::core::ffi::c_int != 0
                            || short_attempt as ::core::ffi::c_int != 0
                        {
                            safe_strcpy(
                                &raw mut error as *mut ::core::ffi::c_char,
                                b"Temporary destination retained: migration ownership is not recorded\0"
                                    .as_ptr() as *const ::core::ffi::c_char,
                                ::core::mem::size_of::<[::core::ffi::c_char; 256]>(),
                                0 as size_t,
                            );
                            _log_message_ctx(
                                log_level_t::LOG_LEVEL_WARN,
                                LOG_COMPONENT,
                                _log_stream_name,
                                b"Unowned migration attempt retained for inspection: %s/%s\0"
                                    .as_ptr()
                                    as *const ::core::ffi::c_char,
                                parent_name,
                                &raw mut (*entry).d_name as *mut ::core::ffi::c_char,
                            );
                            result = -1 as ::core::ffi::c_int;
                        }
                        *__errno_location() = 0 as ::core::ffi::c_int;
                    }
                    if *__errno_location() != 0 as ::core::ffi::c_int {
                        result = -1 as ::core::ffi::c_int;
                    }
                    closedir(directory);
                }
            }
        }
    }
    if staging_cleanup_failed {
        result = -1 as ::core::ffi::c_int;
    }
    pthread_mutex_lock(mutex);
    stmt = ::core::ptr::null_mut::<sqlite3_stmt>();
    sql = if result == 0 as ::core::ffi::c_int {
        b"UPDATE storage_migration_jobs SET artifacts_cleaned=1,upload_id='',upload_parts='',state=CASE WHEN cancel_requested=1 THEN 'cancelled' ELSE state END WHERE uuid=?;\0"
            .as_ptr() as *const ::core::ffi::c_char
    } else {
        b"UPDATE storage_migration_jobs SET next_attempt_at=strftime('%s','now')+60,last_error=? WHERE uuid=?;\0"
            .as_ptr() as *const ::core::ffi::c_char
    };
    if sqlite3_prepare_v2(
        db,
        sql,
        -1 as ::core::ffi::c_int,
        &raw mut stmt,
        ::core::ptr::null_mut::<*const ::core::ffi::c_char>(),
    ) == SQLITE_OK
    {
        let mut parameter: ::core::ffi::c_int = 1 as ::core::ffi::c_int;
        if result != 0 as ::core::ffi::c_int {
            let c2rust_fresh0 = parameter;
            parameter += 1;
            sqlite3_bind_text(
                stmt,
                c2rust_fresh0,
                if error[0usize] as ::core::ffi::c_int != 0 {
                    &raw mut error as *mut ::core::ffi::c_char
                } else {
                    b"Unpublished transfer artifacts await cleanup\0".as_ptr()
                        as *const ::core::ffi::c_char
                },
                -1 as ::core::ffi::c_int,
                ::core::mem::transmute::<
                    ::libc::intptr_t,
                    Option<unsafe extern "C" fn(*mut ::core::ffi::c_void) -> ()>,
                >(-1 as ::core::ffi::c_int as ::libc::intptr_t),
            );
        }
        sqlite3_bind_text(
            stmt,
            parameter,
            &raw mut uuid as *mut ::core::ffi::c_char,
            -1 as ::core::ffi::c_int,
            ::core::mem::transmute::<
                ::libc::intptr_t,
                Option<unsafe extern "C" fn(*mut ::core::ffi::c_void) -> ()>,
            >(-1 as ::core::ffi::c_int as ::libc::intptr_t),
        );
        sqlite3_step(stmt);
    }
    if !stmt.is_null() {
        sqlite3_finalize(stmt);
    }
    pthread_mutex_unlock(mutex);
}
unsafe extern "C" fn bind_restore_staging(
    mut fd: ::core::ffi::c_int,
    mut context: *mut ::core::ffi::c_void,
) -> ::core::ffi::c_int {
    let mut binding: *mut restore_staging_binding_t = context as *mut restore_staging_binding_t;
    if fstat(fd, &raw mut (*binding).identity) != 0 as ::core::ffi::c_int
        || db_storage_migration_bind_staging(
            &raw mut (*(*binding).job).uuid as *mut ::core::ffi::c_char,
            (*binding).path,
            (*binding).identity.st_dev as uint64_t,
            (*binding).identity.st_ino as uint64_t,
        )
        .0 != db_storage_migration_result_t::DB_STORAGE_MIGRATION_OK.0
    {
        safe_strcpy(
            (*binding).error,
            b"Cannot persist restore staging ownership\0".as_ptr() as *const ::core::ffi::c_char,
            STORAGE_MIGRATION_ERROR_MAX as size_t,
            0 as size_t,
        );
        return -1 as ::core::ffi::c_int;
    }
    safe_strcpy(
        &raw mut (*(*binding).job).staging_path as *mut ::core::ffi::c_char,
        (*binding).path,
        ::core::mem::size_of::<[::core::ffi::c_char; 512]>(),
        0 as size_t,
    );
    (*(*binding).job).staging_dev = (*binding).identity.st_dev as uint64_t;
    (*(*binding).job).staging_ino = (*binding).identity.st_ino as uint64_t;
    (*binding).bound = r#true != 0;
    return 0 as ::core::ffi::c_int;
}
unsafe extern "C" fn restore_to_filesystem(
    mut job: *mut storage_migration_job_t,
    mut source: *const storage_target_t,
    mut destination: *const storage_target_t,
    mut path: *const ::core::ffi::c_char,
    mut publication: *mut migration_publication_t,
    mut checksum: *mut ::core::ffi::c_char,
    mut error: *mut ::core::ffi::c_char,
) -> ::core::ffi::c_int {
    let mut db: *mut sqlite3 = get_db_handle();
    let mut mutex: *mut pthread_mutex_t = get_db_mutex();
    pthread_mutex_lock(mutex);
    let mut stmt: *mut sqlite3_stmt = ::core::ptr::null_mut::<sqlite3_stmt>();
    *checksum.offset(0isize) = 0 as ::core::ffi::c_char;
    if sqlite3_prepare_v2(
        db,
        b"SELECT archive_checksum FROM recordings WHERE id=?1 AND storage_target_uuid=?2 AND object_key=?3 AND deletion_pending=0;\0"
            .as_ptr() as *const ::core::ffi::c_char,
        -1 as ::core::ffi::c_int,
        &raw mut stmt,
        ::core::ptr::null_mut::<*const ::core::ffi::c_char>(),
    ) == SQLITE_OK
    {
        sqlite3_bind_int64(
            stmt,
            1 as ::core::ffi::c_int,
            (*job).recording_id as sqlite3_int64,
        );
        sqlite3_bind_text(
            stmt,
            2 as ::core::ffi::c_int,
            &raw mut (*job).source_target_uuid as *mut ::core::ffi::c_char,
            -1 as ::core::ffi::c_int,
            ::core::mem::transmute::<
                ::libc::intptr_t,
                Option<unsafe extern "C" fn(*mut ::core::ffi::c_void) -> ()>,
            >(-1 as ::core::ffi::c_int as ::libc::intptr_t),
        );
        sqlite3_bind_text(
            stmt,
            3 as ::core::ffi::c_int,
            &raw mut (*job).source_object_key as *mut ::core::ffi::c_char,
            -1 as ::core::ffi::c_int,
            ::core::mem::transmute::<
                ::libc::intptr_t,
                Option<unsafe extern "C" fn(*mut ::core::ffi::c_void) -> ()>,
            >(-1 as ::core::ffi::c_int as ::libc::intptr_t),
        );
        if sqlite3_step(stmt) == SQLITE_ROW {
            safe_strcpy(
                checksum,
                sqlite3_column_text(stmt, 0 as ::core::ffi::c_int)
                    as *const ::core::ffi::c_char,
                65 as size_t,
                0 as size_t,
            );
        }
    }
    if !stmt.is_null() {
        sqlite3_finalize(stmt);
    }
    pthread_mutex_unlock(mutex);
    if strlen(checksum) != 64 as size_t {
        safe_strcpy(
            error,
            b"Archive source identity changed or has no checksum\0".as_ptr()
                as *const ::core::ffi::c_char,
            256 as size_t,
            0 as size_t,
        );
        return -2 as ::core::ffi::c_int;
    }
    let mut info: stat = stat {
        st_dev: 0,
        st_ino: 0,
        st_nlink: 0,
        st_mode: 0,
        st_uid: 0,
        st_gid: 0,
        __pad0: 0,
        st_rdev: 0,
        st_size: 0,
        st_blksize: 0,
        st_blocks: 0,
        st_atim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_mtim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_ctim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        __glibc_reserved: [0; 3],
    };
    if lstat(path, &raw mut info) == 0 as ::core::ffi::c_int {
        let mut staging_result: ::core::ffi::c_int = remove_owned_staging(job, error);
        if staging_result != 0 as ::core::ffi::c_int {
            return staging_result;
        }
        return bind_existing_destination(
            job,
            path,
            (*job).bytes_total,
            checksum,
            publication,
            error,
        );
    }
    if *__errno_location() != ENOENT {
        return -1 as ::core::ffi::c_int;
    }
    if (*destination).available_bytes <= (*destination).reserve_bytes
        || (*job).bytes_total
            > (*destination)
                .available_bytes
                .wrapping_sub((*destination).reserve_bytes)
    {
        safe_strcpy(
            error,
            b"Restore would exceed destination free-space reserve\0".as_ptr()
                as *const ::core::ffi::c_char,
            256 as size_t,
            0 as size_t,
        );
        return -1 as ::core::ffi::c_int;
    }
    let mut staging_result_0: ::core::ffi::c_int = remove_owned_staging(job, error);
    if staging_result_0 != 0 as ::core::ffi::c_int {
        return staging_result_0;
    }
    let mut temporary: [::core::ffi::c_char; 512] = [0; 512];
    let mut attempt_uuid: [::core::ffi::c_char; 37] = [0; 37];
    if lightnvr_uuid_generate_v4(&raw mut attempt_uuid as *mut ::core::ffi::c_char)
        != 0 as ::core::ffi::c_int
    {
        return -1 as ::core::ffi::c_int;
    }
    if migration_staging_path(
        path,
        &raw mut (*job).uuid as *mut ::core::ffi::c_char,
        &raw mut attempt_uuid as *mut ::core::ffi::c_char,
        &raw mut temporary as *mut ::core::ffi::c_char,
        ::core::mem::size_of::<[::core::ffi::c_char; 512]>(),
    ) != 0 as ::core::ffi::c_int
        || ensure_path(&raw mut temporary as *mut ::core::ffi::c_char) != 0 as ::core::ffi::c_int
    {
        return -1 as ::core::ffi::c_int;
    }
    let mut control: storage_transfer_control_t = storage_transfer_control_t {
        cancelled: Some(
            transfer_cancelled as unsafe extern "C" fn(*mut ::core::ffi::c_void) -> bool,
        ),
        context: job as *mut ::core::ffi::c_void,
        bandwidth_bps: (*job).bandwidth_limit_bps,
        job_uuid: ::core::ptr::null::<::core::ffi::c_char>(),
    };
    let mut temp_fd: ::core::ffi::c_int = -1 as ::core::ffi::c_int;
    let mut binding: restore_staging_binding_t = restore_staging_binding_t {
        job: job,
        path: &raw mut temporary as *mut ::core::ffi::c_char,
        error: error,
        identity: stat {
            st_dev: 0,
            st_ino: 0,
            st_nlink: 0,
            st_mode: 0,
            st_uid: 0,
            st_gid: 0,
            __pad0: 0,
            st_rdev: 0,
            st_size: 0,
            st_blksize: 0,
            st_blocks: 0,
            st_atim: timespec {
                tv_sec: 0,
                tv_nsec: 0,
            },
            st_mtim: timespec {
                tv_sec: 0,
                tv_nsec: 0,
            },
            st_ctim: timespec {
                tv_sec: 0,
                tv_nsec: 0,
            },
            __glibc_reserved: [0; 3],
        },
        bound: false,
    };
    let mut result: ::core::ffi::c_int = storage_s3_download_with_fd(
        source,
        &raw mut (*job).source_object_key as *mut ::core::ffi::c_char,
        &raw mut temporary as *mut ::core::ffi::c_char,
        (*job).bytes_total,
        checksum,
        &raw mut control,
        Some(
            bind_restore_staging
                as unsafe extern "C" fn(
                    ::core::ffi::c_int,
                    *mut ::core::ffi::c_void,
                ) -> ::core::ffi::c_int,
        ),
        &raw mut binding as *mut ::core::ffi::c_void,
        &raw mut temp_fd,
        error,
    );
    if result != 0 as ::core::ffi::c_int {
        if binding.bound {
            let mut cleanup_error: [::core::ffi::c_char; 256] = [
                0 as ::core::ffi::c_char,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                0,
            ];
            if remove_owned_staging(job, &raw mut cleanup_error as *mut ::core::ffi::c_char)
                != 0 as ::core::ffi::c_int
            {
                safe_strcpy(
                    error,
                    &raw mut cleanup_error as *mut ::core::ffi::c_char,
                    STORAGE_MIGRATION_ERROR_MAX as size_t,
                    0 as size_t,
                );
            }
        }
        return result;
    }
    let mut temp_fd_stat: stat = stat {
        st_dev: 0,
        st_ino: 0,
        st_nlink: 0,
        st_mode: 0,
        st_uid: 0,
        st_gid: 0,
        __pad0: 0,
        st_rdev: 0,
        st_size: 0,
        st_blksize: 0,
        st_blocks: 0,
        st_atim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_mtim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_ctim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        __glibc_reserved: [0; 3],
    };
    if fstat(temp_fd, &raw mut temp_fd_stat) != 0 as ::core::ffi::c_int
        || !(temp_fd_stat.st_mode & __S_IFMT as __mode_t == 0o100000 as __mode_t)
        || !same_inode(&raw mut binding.identity, &raw mut temp_fd_stat)
    {
        safe_strcpy(
            error,
            b"Restore staging identity changed during download\0".as_ptr()
                as *const ::core::ffi::c_char,
            STORAGE_MIGRATION_ERROR_MAX as size_t,
            0 as size_t,
        );
        close(temp_fd);
        return -1 as ::core::ffi::c_int;
    }
    if migration_cancel_requested(job) {
        safe_strcpy(
            error,
            b"Cancelled by operator\0".as_ptr() as *const ::core::ffi::c_char,
            STORAGE_MIGRATION_ERROR_MAX as size_t,
            0 as size_t,
        );
        result = -3 as ::core::ffi::c_int;
    } else if ::core::sync::atomic::AtomicBool::from_ptr(&raw mut stop_requested).load(::core::sync::atomic::Ordering::SeqCst) {
        safe_strcpy(
            error,
            b"Migration worker is shutting down\0".as_ptr() as *const ::core::ffi::c_char,
            STORAGE_MIGRATION_ERROR_MAX as size_t,
            0 as size_t,
        );
        result = -1 as ::core::ffi::c_int;
    }
    if result == 0 {
        let mut temp_fd_stat_after: stat = stat {
            st_dev: 0,
            st_ino: 0,
            st_nlink: 0,
            st_mode: 0,
            st_uid: 0,
            st_gid: 0,
            __pad0: 0,
            st_rdev: 0,
            st_size: 0,
            st_blksize: 0,
            st_blocks: 0,
            st_atim: timespec {
                tv_sec: 0,
                tv_nsec: 0,
            },
            st_mtim: timespec {
                tv_sec: 0,
                tv_nsec: 0,
            },
            st_ctim: timespec {
                tv_sec: 0,
                tv_nsec: 0,
            },
            __glibc_reserved: [0; 3],
        };
        let mut verified_bytes: uint64_t = 0 as uint64_t;
        let mut verified_hash: [::core::ffi::c_char; 65] = [0; 65];
        let mut verify_result: ::core::ffi::c_int = sha256_descriptor(
            temp_fd,
            &raw mut temporary as *mut ::core::ffi::c_char,
            &raw mut verified_bytes,
            job,
            &raw mut verified_hash as *mut ::core::ffi::c_char,
            error,
        );
        if verify_result != 0 as ::core::ffi::c_int {
            result = if verify_result == -3 as ::core::ffi::c_int {
                -3 as ::core::ffi::c_int
            } else {
                -1 as ::core::ffi::c_int
            };
        } else if verified_bytes != (*job).bytes_total
            || strcmp(&raw mut verified_hash as *mut ::core::ffi::c_char, checksum)
                != 0 as ::core::ffi::c_int
        {
            safe_strcpy(
                error,
                b"Restore staging checksum or size changed\0".as_ptr()
                    as *const ::core::ffi::c_char,
                STORAGE_MIGRATION_ERROR_MAX as size_t,
                0 as size_t,
            );
            result = -2 as ::core::ffi::c_int;
        } else if fstat(temp_fd, &raw mut temp_fd_stat_after) != 0 as ::core::ffi::c_int {
            set_error(
                error,
                b"Cannot stat restore staging after verification\0".as_ptr()
                    as *const ::core::ffi::c_char,
                &raw mut temporary as *mut ::core::ffi::c_char,
            );
            result = -1 as ::core::ffi::c_int;
        } else if !same_verified_file_unchanged(&raw mut temp_fd_stat, &raw mut temp_fd_stat_after)
        {
            safe_strcpy(
                error,
                b"Restore staging identity changed after verification\0".as_ptr()
                    as *const ::core::ffi::c_char,
                STORAGE_MIGRATION_ERROR_MAX as size_t,
                0 as size_t,
            );
            result = -2 as ::core::ffi::c_int;
        }
    }
    if result == 0 {
        result = publish_verified_temporary(
            temp_fd,
            &raw mut temp_fd_stat,
            &raw mut temporary as *mut ::core::ffi::c_char,
            path,
            job,
            (*job).bytes_total,
            checksum,
            publication,
            error,
        );
    }
    if result != 0 as ::core::ffi::c_int {
        close(temp_fd);
        remove_owned_staging(job, error);
    } else if db_storage_migration_clear_staging(
        &raw mut (*job).uuid as *mut ::core::ffi::c_char,
        &raw mut temporary as *mut ::core::ffi::c_char,
        (*job).staging_dev,
        (*job).staging_ino,
    )
    .0 != db_storage_migration_result_t::DB_STORAGE_MIGRATION_OK.0
    {
        safe_strcpy(
            error,
            b"Cannot clear published restore staging ownership\0".as_ptr()
                as *const ::core::ffi::c_char,
            256 as size_t,
            0 as size_t,
        );
        result = -1 as ::core::ffi::c_int;
    }
    return result;
}
unsafe extern "C" fn process_one_exclusive() -> ::core::ffi::c_int {
    let mut read_only: *const ::core::ffi::c_char =
        getenv(b"LIGHTNVR_STORAGE_READ_ONLY\0".as_ptr() as *const ::core::ffi::c_char);
    if !read_only.is_null() && strcmp(read_only, b"1\0".as_ptr() as *const ::core::ffi::c_char) == 0
    {
        return 0 as ::core::ffi::c_int;
    }
    cleanup_abandoned();
    let mut job: storage_migration_job_t = storage_migration_job_t {
        uuid: [0; 37],
        recording_id: 0,
        owner_user_id: 0,
        operation: [0; 8],
        source_target_uuid: [0; 37],
        source_object_key: [0; 512],
        destination_target_uuid: [0; 37],
        destination_object_key: [0; 512],
        state: [0; 24],
        checksum: [0; 65],
        bytes_total: 0,
        bytes_copied: 0,
        attempt_count: 0,
        max_attempts: 0,
        next_attempt_at: 0,
        last_error: [0; 256],
        cancel_requested: false,
        bandwidth_limit_bps: 0,
        window_start_minute: 0,
        window_end_minute: 0,
        revision: 0,
        created_at: 0,
        updated_at: 0,
        started_at: 0,
        completed_at: 0,
        source_identity_known: false,
        source_dev: 0,
        source_ino: 0,
        source_ctime_sec: 0,
        source_ctime_nsec: 0,
        source_etag: [0; 192],
        destination_identity_known: false,
        destination_dev: 0,
        destination_ino: 0,
        destination_ctime_sec: 0,
        destination_ctime_nsec: 0,
        staging_path: [0; 512],
        staging_dev: 0,
        staging_ino: 0,
    };
    let mut claimed: ::core::ffi::c_int = db_storage_migration_claim_interrupted(&raw mut job);
    if claimed == 0 as ::core::ffi::c_int {
        claimed = db_storage_migration_claim_due(&raw mut job);
    }
    if claimed <= 0 as ::core::ffi::c_int {
        return claimed;
    }
    let mut destination_target: storage_target_t = storage_target_t {
        uuid: [0; 37],
        name: [0; 128],
        target_type: [0; 24],
        root_path: [0; 512],
        enabled: false,
        is_default: false,
        storage_class: [0; 16],
        reserve_bytes: 0,
        high_watermark_pct: 0.,
        low_watermark_pct: 0.,
        health_status: [0; 16],
        capacity_bytes: 0,
        available_bytes: 0,
        filesystem_device: 0,
        last_probe_at: 0,
        last_success_at: 0,
        last_error: [0; 256],
        revision: 0,
        created_at: 0,
        updated_at: 0,
        recording_count: 0,
        recording_bytes: 0,
        mount_required: false,
        mount_guard_path: [0; 512],
        migration_bandwidth_bps: 0,
        archival_window_start_minute: 0,
        archival_window_end_minute: 0,
        replica_count: 0,
        replica_bytes: 0,
        endpoint: [0; 512],
        region: [0; 64],
        bucket: [0; 128],
        credential_ref: [0; 128],
        archive_budget_bytes: 0,
    };
    if db_storage_target_get(
        &raw mut job.destination_target_uuid as *mut ::core::ffi::c_char,
        &raw mut destination_target,
    )
    .0 != db_storage_target_result_t::DB_STORAGE_TARGET_OK.0
    {
        db_storage_migration_record_failure(
            &raw mut job,
            b"Destination target no longer exists\0".as_ptr() as *const ::core::ffi::c_char,
            r#false != 0,
        );
        return 1 as ::core::ffi::c_int;
    }
    let mut source_target: storage_target_t = storage_target_t {
        uuid: [0; 37],
        name: [0; 128],
        target_type: [0; 24],
        root_path: [0; 512],
        enabled: false,
        is_default: false,
        storage_class: [0; 16],
        reserve_bytes: 0,
        high_watermark_pct: 0.,
        low_watermark_pct: 0.,
        health_status: [0; 16],
        capacity_bytes: 0,
        available_bytes: 0,
        filesystem_device: 0,
        last_probe_at: 0,
        last_success_at: 0,
        last_error: [0; 256],
        revision: 0,
        created_at: 0,
        updated_at: 0,
        recording_count: 0,
        recording_bytes: 0,
        mount_required: false,
        mount_guard_path: [0; 512],
        migration_bandwidth_bps: 0,
        archival_window_start_minute: 0,
        archival_window_end_minute: 0,
        replica_count: 0,
        replica_bytes: 0,
        endpoint: [0; 512],
        region: [0; 64],
        bucket: [0; 128],
        credential_ref: [0; 128],
        archive_budget_bytes: 0,
    };
    if db_storage_target_get(
        &raw mut job.source_target_uuid as *mut ::core::ffi::c_char,
        &raw mut source_target,
    )
    .0 != db_storage_target_result_t::DB_STORAGE_TARGET_OK.0
    {
        db_storage_migration_record_failure(
            &raw mut job,
            b"Source target no longer exists\0".as_ptr() as *const ::core::ffi::c_char,
            r#false != 0,
        );
        return 1 as ::core::ffi::c_int;
    }
    let mut object_source: bool = strcmp(
        &raw mut source_target.target_type as *mut ::core::ffi::c_char,
        b"s3\0".as_ptr() as *const ::core::ffi::c_char,
    ) == 0;
    let mut object_destination: bool = strcmp(
        &raw mut destination_target.target_type as *mut ::core::ffi::c_char,
        b"s3\0".as_ptr() as *const ::core::ffi::c_char,
    ) == 0 as ::core::ffi::c_int;
    let mut source_path: [::core::ffi::c_char; 512] = [
        0 as ::core::ffi::c_char,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
    ];
    let mut destination_path: [::core::ffi::c_char; 512] = [
        0 as ::core::ffi::c_char,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
    ];
    if !object_source && !db_storage_target_mount_guard_active(&raw mut source_target) {
        if strcmp(
            &raw mut job.state as *mut ::core::ffi::c_char,
            b"cleanup_pending\0".as_ptr() as *const ::core::ffi::c_char,
        ) == 0
        {
            db_storage_migration_defer_cleanup(
                &raw mut job,
                b"Source mount is unavailable\0".as_ptr() as *const ::core::ffi::c_char,
            );
        } else {
            db_storage_migration_record_failure(
                &raw mut job,
                b"Source mount is unavailable\0".as_ptr() as *const ::core::ffi::c_char,
                r#true != 0,
            );
        }
        return 1 as ::core::ffi::c_int;
    }
    if !object_source
        && db_storage_target_resolve_path(
            &raw mut job.source_target_uuid as *mut ::core::ffi::c_char,
            &raw mut job.source_object_key as *mut ::core::ffi::c_char,
            &raw mut source_path as *mut ::core::ffi::c_char,
        ) != 0 as ::core::ffi::c_int
        || !object_destination
            && db_storage_target_resolve_path(
                &raw mut job.destination_target_uuid as *mut ::core::ffi::c_char,
                &raw mut job.destination_object_key as *mut ::core::ffi::c_char,
                &raw mut destination_path as *mut ::core::ffi::c_char,
            ) != 0 as ::core::ffi::c_int
    {
        db_storage_migration_record_failure(
            &raw mut job,
            b"Storage target identity no longer resolves\0".as_ptr() as *const ::core::ffi::c_char,
            r#false != 0,
        );
        return 1 as ::core::ffi::c_int;
    }
    if strcmp(
        &raw mut job.state as *mut ::core::ffi::c_char,
        b"cleanup_pending\0".as_ptr() as *const ::core::ffi::c_char,
    ) == 0 as ::core::ffi::c_int
    {
        finish_cleanup(
            &raw mut job,
            &raw mut source_path as *mut ::core::ffi::c_char,
            ::core::ptr::null_mut::<migration_publication_t>(),
        );
        return 1 as ::core::ffi::c_int;
    }
    let mut source_etag_before: [::core::ffi::c_char; 192] = [
        0 as ::core::ffi::c_char,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
    ];
    if object_source as ::core::ffi::c_int != 0
        && strcmp(
            &raw mut job.operation as *mut ::core::ffi::c_char,
            b"move\0".as_ptr() as *const ::core::ffi::c_char,
        ) == 0
    {
        let mut source_size_before: uint64_t = 0 as uint64_t;
        let mut source_error: [::core::ffi::c_char; 256] = [
            0 as ::core::ffi::c_char,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
        ];
        if storage_s3_stat_etag(
            &raw mut source_target,
            &raw mut job.source_object_key as *mut ::core::ffi::c_char,
            &raw mut source_size_before,
            &raw mut source_etag_before as *mut ::core::ffi::c_char,
            &raw mut source_error as *mut ::core::ffi::c_char,
        ) != C2Rust_Unnamed_1::STORAGE_S3_OK.0
        {
            db_storage_migration_record_failure(
                &raw mut job,
                if source_error[0usize] as ::core::ffi::c_int != 0 {
                    &raw mut source_error as *mut ::core::ffi::c_char
                } else {
                    b"Failed to stat archive source before migration\0".as_ptr()
                        as *const ::core::ffi::c_char
                },
                r#true != 0,
            );
            return 1 as ::core::ffi::c_int;
        }
        if job.source_etag[0usize] as ::core::ffi::c_int != 0
            && strcmp(
                &raw mut job.source_etag as *mut ::core::ffi::c_char,
                &raw mut source_etag_before as *mut ::core::ffi::c_char,
            ) != 0
        {
            db_storage_migration_record_failure(
                &raw mut job,
                b"Archive source identity changed before migration\0".as_ptr()
                    as *const ::core::ffi::c_char,
                r#false != 0,
            );
            return 1 as ::core::ffi::c_int;
        }
    }
    if !object_source
        && strcmp(
            &raw mut job.operation as *mut ::core::ffi::c_char,
            b"move\0".as_ptr() as *const ::core::ffi::c_char,
        ) == 0
    {
        let mut original_source_identity: stat = stat {
            st_dev: 0,
            st_ino: 0,
            st_nlink: 0,
            st_mode: 0,
            st_uid: 0,
            st_gid: 0,
            __pad0: 0,
            st_rdev: 0,
            st_size: 0,
            st_blksize: 0,
            st_blocks: 0,
            st_atim: timespec {
                tv_sec: 0,
                tv_nsec: 0,
            },
            st_mtim: timespec {
                tv_sec: 0,
                tv_nsec: 0,
            },
            st_ctim: timespec {
                tv_sec: 0,
                tv_nsec: 0,
            },
            __glibc_reserved: [0; 3],
        };
        if lstat(
            &raw mut source_path as *mut ::core::ffi::c_char,
            &raw mut original_source_identity,
        ) != 0 as ::core::ffi::c_int
            || !(original_source_identity.st_mode & __S_IFMT as __mode_t == 0o100000 as __mode_t)
        {
            db_storage_migration_record_failure(
                &raw mut job,
                b"Source is not a regular file\0".as_ptr() as *const ::core::ffi::c_char,
                r#true != 0,
            );
            return 1 as ::core::ffi::c_int;
        }
        if db_storage_migration_bind_source_identity(
            &raw mut job.uuid as *mut ::core::ffi::c_char,
            original_source_identity.st_dev as uint64_t,
            original_source_identity.st_ino as uint64_t,
            original_source_identity.st_ctim.tv_sec as int64_t,
            original_source_identity.st_ctim.tv_nsec as int64_t,
            &raw mut job,
        )
        .0 != db_storage_migration_result_t::DB_STORAGE_MIGRATION_OK.0
        {
            db_storage_migration_record_failure(
                &raw mut job,
                b"Source identity changed before migration\0".as_ptr()
                    as *const ::core::ffi::c_char,
                r#false != 0,
            );
            return 1 as ::core::ffi::c_int;
        }
    }
    if storage_target_probe_and_publish(
        &raw mut job.destination_target_uuid as *mut ::core::ffi::c_char,
        r#false != 0,
        &raw mut destination_target,
    )
    .0 != db_storage_target_result_t::DB_STORAGE_TARGET_OK.0
        || !destination_target.enabled
        || !db_storage_target_mount_guard_active(&raw mut destination_target)
    {
        db_storage_migration_record_failure(
            &raw mut job,
            b"Destination target is unavailable\0".as_ptr() as *const ::core::ffi::c_char,
            r#true != 0,
        );
        return 1 as ::core::ffi::c_int;
    }
    let mut checksum: [::core::ffi::c_char; 65] = [0; 65];
    let mut error: [::core::ffi::c_char; 256] = [
        0 as ::core::ffi::c_char,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
    ];
    let mut copied: ::core::ffi::c_int = 0;
    let mut publication: migration_publication_t = migration_publication_t {
        fd: -1 as ::core::ffi::c_int,
        parent: -1 as ::core::ffi::c_int,
        identity: stat {
            st_dev: 0,
            st_ino: 0,
            st_nlink: 0,
            st_mode: 0,
            st_uid: 0,
            st_gid: 0,
            __pad0: 0,
            st_rdev: 0,
            st_size: 0,
            st_blksize: 0,
            st_blocks: 0,
            st_atim: timespec {
                tv_sec: 0,
                tv_nsec: 0,
            },
            st_mtim: timespec {
                tv_sec: 0,
                tv_nsec: 0,
            },
            st_ctim: timespec {
                tv_sec: 0,
                tv_nsec: 0,
            },
            __glibc_reserved: [0; 3],
        },
        parent_identity: stat {
            st_dev: 0,
            st_ino: 0,
            st_nlink: 0,
            st_mode: 0,
            st_uid: 0,
            st_gid: 0,
            __pad0: 0,
            st_rdev: 0,
            st_size: 0,
            st_blksize: 0,
            st_blocks: 0,
            st_atim: timespec {
                tv_sec: 0,
                tv_nsec: 0,
            },
            st_mtim: timespec {
                tv_sec: 0,
                tv_nsec: 0,
            },
            st_ctim: timespec {
                tv_sec: 0,
                tv_nsec: 0,
            },
            __glibc_reserved: [0; 3],
        },
        parent_path: [0; 512],
        leaf: [0; 512],
    };
    if object_source as ::core::ffi::c_int != 0 && object_destination as ::core::ffi::c_int != 0 {
        let mut resolved: ::core::ffi::c_int = storage_source_resolve(
            job.recording_id,
            &raw mut source_path as *mut ::core::ffi::c_char,
            &raw mut error as *mut ::core::ffi::c_char,
        );
        if resolved != C2Rust_Unnamed_2::STORAGE_SOURCE_READY.0 {
            if resolved == C2Rust_Unnamed_2::STORAGE_SOURCE_PREPARING.0 {
                db_storage_migration_defer_source(&raw mut job.uuid as *mut ::core::ffi::c_char);
            } else {
                db_storage_migration_record_failure(
                    &raw mut job,
                    &raw mut error as *mut ::core::ffi::c_char,
                    r#true != 0,
                );
            }
            return 1 as ::core::ffi::c_int;
        }
    }
    let mut retained_destination: bool = destination_retained(&raw mut job) != 0;
    if object_destination {
        let mut control: storage_transfer_control_t = storage_transfer_control_t {
            cancelled: Some(
                transfer_cancelled as unsafe extern "C" fn(*mut ::core::ffi::c_void) -> bool,
            ),
            context: &raw mut job as *mut ::core::ffi::c_void,
            bandwidth_bps: job.bandwidth_limit_bps,
            job_uuid: &raw mut job.uuid as *mut ::core::ffi::c_char,
        };
        copied = sha256_file(
            &raw mut source_path as *mut ::core::ffi::c_char,
            &raw mut job.bytes_total,
            &raw mut job,
            !object_source,
            &raw mut checksum as *mut ::core::ffi::c_char,
            &raw mut error as *mut ::core::ffi::c_char,
        );
        let mut remote_size: uint64_t = 0 as uint64_t;
        if copied == 0 as ::core::ffi::c_int {
            let mut found: ::core::ffi::c_int = storage_s3_stat(
                &raw mut destination_target,
                &raw mut job.destination_object_key as *mut ::core::ffi::c_char,
                &raw mut remote_size,
                &raw mut error as *mut ::core::ffi::c_char,
            );
            if found == C2Rust_Unnamed_1::STORAGE_S3_OK.0 {
                copied = if remote_size == job.bytes_total {
                    storage_s3_verify(
                        &raw mut destination_target,
                        &raw mut job.destination_object_key as *mut ::core::ffi::c_char,
                        job.bytes_total,
                        &raw mut checksum as *mut ::core::ffi::c_char,
                        &raw mut control,
                        &raw mut error as *mut ::core::ffi::c_char,
                    )
                } else {
                    C2Rust_Unnamed_1::STORAGE_S3_CONFLICT.0
                };
                if copied == C2Rust_Unnamed_1::STORAGE_S3_CONFLICT.0 {
                    found = C2Rust_Unnamed_1::STORAGE_S3_OK.0;
                }
            } else if found != C2Rust_Unnamed_1::STORAGE_S3_MISSING.0 {
                copied = -1 as ::core::ffi::c_int;
            }
            if copied == 0 && found == C2Rust_Unnamed_1::STORAGE_S3_MISSING.0 {
                copied = storage_s3_upload_if_absent(
                    &raw mut destination_target,
                    &raw mut job.destination_object_key as *mut ::core::ffi::c_char,
                    &raw mut source_path as *mut ::core::ffi::c_char,
                    &raw mut checksum as *mut ::core::ffi::c_char,
                    &raw mut control,
                    &raw mut error as *mut ::core::ffi::c_char,
                );
            }
        }
        if copied == 0 as ::core::ffi::c_int {
            db_storage_migration_update_progress(
                &raw mut job.uuid as *mut ::core::ffi::c_char,
                b"verifying\0".as_ptr() as *const ::core::ffi::c_char,
                job.bytes_total,
                job.bytes_total,
            );
            copied = storage_s3_verify(
                &raw mut destination_target,
                &raw mut job.destination_object_key as *mut ::core::ffi::c_char,
                job.bytes_total,
                &raw mut checksum as *mut ::core::ffi::c_char,
                &raw mut control,
                &raw mut error as *mut ::core::ffi::c_char,
            );
        }
    } else if object_source {
        copied = restore_to_filesystem(
            &raw mut job,
            &raw mut source_target,
            &raw mut destination_target,
            &raw mut destination_path as *mut ::core::ffi::c_char,
            &raw mut publication,
            &raw mut checksum as *mut ::core::ffi::c_char,
            &raw mut error as *mut ::core::ffi::c_char,
        );
    } else {
        copied = copy_and_verify(
            &raw mut job,
            &raw mut source_path as *mut ::core::ffi::c_char,
            &raw mut destination_path as *mut ::core::ffi::c_char,
            &raw mut publication,
            &raw mut checksum as *mut ::core::ffi::c_char,
            &raw mut error as *mut ::core::ffi::c_char,
        );
    }
    if copied == 0 as ::core::ffi::c_int && source_etag_before[0usize] as ::core::ffi::c_int != 0 {
        let mut source_etag_after: [::core::ffi::c_char; 192] = [
            0 as ::core::ffi::c_char,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
            0,
        ];
        let mut source_size_after: uint64_t = 0 as uint64_t;
        let mut control_0: storage_transfer_control_t = storage_transfer_control_t {
            cancelled: Some(
                transfer_cancelled as unsafe extern "C" fn(*mut ::core::ffi::c_void) -> bool,
            ),
            context: &raw mut job as *mut ::core::ffi::c_void,
            bandwidth_bps: job.bandwidth_limit_bps,
            job_uuid: ::core::ptr::null::<::core::ffi::c_char>(),
        };
        if storage_s3_stat_etag(
            &raw mut source_target,
            &raw mut job.source_object_key as *mut ::core::ffi::c_char,
            &raw mut source_size_after,
            &raw mut source_etag_after as *mut ::core::ffi::c_char,
            &raw mut error as *mut ::core::ffi::c_char,
        ) != C2Rust_Unnamed_1::STORAGE_S3_OK.0
        {
            safe_strcpy(
                &raw mut error as *mut ::core::ffi::c_char,
                b"Failed to re-check archive source identity after migration\0".as_ptr()
                    as *const ::core::ffi::c_char,
                ::core::mem::size_of::<[::core::ffi::c_char; 256]>(),
                0 as size_t,
            );
            copied = -1 as ::core::ffi::c_int;
        } else if source_size_after != job.bytes_total
            || strcmp(
                &raw mut source_etag_before as *mut ::core::ffi::c_char,
                &raw mut source_etag_after as *mut ::core::ffi::c_char,
            ) != 0
        {
            safe_strcpy(
                &raw mut error as *mut ::core::ffi::c_char,
                b"Archive source identity/content changed during migration\0".as_ptr()
                    as *const ::core::ffi::c_char,
                ::core::mem::size_of::<[::core::ffi::c_char; 256]>(),
                0 as size_t,
            );
            copied = -2 as ::core::ffi::c_int;
        } else {
            let mut verify_result: ::core::ffi::c_int = storage_s3_verify(
                &raw mut source_target,
                &raw mut job.source_object_key as *mut ::core::ffi::c_char,
                job.bytes_total,
                &raw mut checksum as *mut ::core::ffi::c_char,
                &raw mut control_0,
                &raw mut error as *mut ::core::ffi::c_char,
            );
            if verify_result != C2Rust_Unnamed_1::STORAGE_S3_OK.0 {
                if migration_cancel_requested(&raw mut job) {
                    safe_strcpy(
                        &raw mut error as *mut ::core::ffi::c_char,
                        b"Migration cancelled during archive source verification\0".as_ptr()
                            as *const ::core::ffi::c_char,
                        ::core::mem::size_of::<[::core::ffi::c_char; 256]>(),
                        0 as size_t,
                    );
                    copied = -3 as ::core::ffi::c_int;
                } else if verify_result == C2Rust_Unnamed_1::STORAGE_S3_CONFLICT.0 {
                    safe_strcpy(
                        &raw mut error as *mut ::core::ffi::c_char,
                        b"Archive source verification conflict; source content does not match expected identity\0"
                            .as_ptr() as *const ::core::ffi::c_char,
                        ::core::mem::size_of::<[::core::ffi::c_char; 256]>(),
                        0 as size_t,
                    );
                    copied = -2 as ::core::ffi::c_int;
                } else {
                    safe_strcpy(
                        &raw mut error as *mut ::core::ffi::c_char,
                        b"Archive source verification failed; will retry\0".as_ptr()
                            as *const ::core::ffi::c_char,
                        ::core::mem::size_of::<[::core::ffi::c_char; 256]>(),
                        0 as size_t,
                    );
                    copied = -1 as ::core::ffi::c_int;
                }
            } else if db_storage_migration_bind_source_etag(
                &raw mut job.uuid as *mut ::core::ffi::c_char,
                &raw mut source_etag_before as *mut ::core::ffi::c_char,
                &raw mut job,
            )
            .0 != db_storage_migration_result_t::DB_STORAGE_MIGRATION_OK.0
            {
                safe_strcpy(
                    &raw mut error as *mut ::core::ffi::c_char,
                    b"Failed to persist archive source identity binding\0".as_ptr()
                        as *const ::core::ffi::c_char,
                    ::core::mem::size_of::<[::core::ffi::c_char; 256]>(),
                    0 as size_t,
                );
                copied = -1 as ::core::ffi::c_int;
            }
        }
    }
    if copied != 0 as ::core::ffi::c_int {
        if copied == -4 as ::core::ffi::c_int {
            db_storage_migration_defer_source(&raw mut job.uuid as *mut ::core::ffi::c_char);
            release_publication(&raw mut publication);
            return 1 as ::core::ffi::c_int;
        }
        if copied == -3 as ::core::ffi::c_int {
            db_storage_migration_mark_cancelled(
                &raw mut job.uuid as *mut ::core::ffi::c_char,
                &raw mut job,
            );
            release_publication(&raw mut publication);
            return 1 as ::core::ffi::c_int;
        }
        db_storage_migration_record_failure(
            &raw mut job,
            if error[0usize] as ::core::ffi::c_int != 0 {
                &raw mut error as *mut ::core::ffi::c_char
            } else {
                b"Recording copy failed\0".as_ptr() as *const ::core::ffi::c_char
            },
            copied != -2 as ::core::ffi::c_int,
        );
        release_publication(&raw mut publication);
        return 1 as ::core::ffi::c_int;
    }
    if migration_cancel_requested(&raw mut job) {
        if retained_destination {
            db_storage_migration_mark_cancelled(
                &raw mut job.uuid as *mut ::core::ffi::c_char,
                &raw mut job,
            );
            release_publication(&raw mut publication);
            return 1 as ::core::ffi::c_int;
        }
        if object_destination {
            _log_message_ctx(
                log_level_t::LOG_LEVEL_WARN,
                LOG_COMPONENT,
                _log_stream_name,
                b"Cancelled object destination retained to avoid deleting unowned object: %s\0"
                    .as_ptr() as *const ::core::ffi::c_char,
                &raw mut job.destination_object_key as *mut ::core::ffi::c_char,
            );
        } else {
            _log_message_ctx(
                log_level_t::LOG_LEVEL_WARN,
                LOG_COMPONENT,
                _log_stream_name,
                b"Cancelled filesystem destination retained for inspection: %s\0".as_ptr()
                    as *const ::core::ffi::c_char,
                &raw mut destination_path as *mut ::core::ffi::c_char,
            );
        }
        db_storage_migration_mark_cancelled(
            &raw mut job.uuid as *mut ::core::ffi::c_char,
            &raw mut job,
        );
        release_publication(&raw mut publication);
        return 1 as ::core::ffi::c_int;
    }
    if db_storage_migration_update_progress(
        &raw mut job.uuid as *mut ::core::ffi::c_char,
        b"committing\0".as_ptr() as *const ::core::ffi::c_char,
        job.bytes_total,
        job.bytes_total,
    )
    .0 != db_storage_migration_result_t::DB_STORAGE_MIGRATION_OK.0
    {
        db_storage_migration_record_failure(
            &raw mut job,
            b"Could not persist commit state\0".as_ptr() as *const ::core::ffi::c_char,
            r#true != 0,
        );
        release_publication(&raw mut publication);
        return 1 as ::core::ffi::c_int;
    }
    if storage_target_probe_and_publish(
        &raw mut job.destination_target_uuid as *mut ::core::ffi::c_char,
        r#false != 0,
        &raw mut destination_target,
    )
    .0 != db_storage_target_result_t::DB_STORAGE_TARGET_OK.0
        || !destination_target.enabled
        || !db_storage_target_mount_guard_active(&raw mut destination_target)
    {
        db_storage_migration_record_failure(
            &raw mut job,
            b"Destination target became unavailable before commit\0".as_ptr()
                as *const ::core::ffi::c_char,
            r#true != 0,
        );
        release_publication(&raw mut publication);
        return 1 as ::core::ffi::c_int;
    }
    if !object_source && !db_storage_target_mount_guard_active(&raw mut source_target) {
        db_storage_migration_record_failure(
            &raw mut job,
            b"Source mount became unavailable before commit\0".as_ptr()
                as *const ::core::ffi::c_char,
            r#true != 0,
        );
        release_publication(&raw mut publication);
        return 1 as ::core::ffi::c_int;
    }
    if object_destination {
        let mut final_verify_control: storage_transfer_control_t = storage_transfer_control_t {
            cancelled: Some(
                transfer_cancelled as unsafe extern "C" fn(*mut ::core::ffi::c_void) -> bool,
            ),
            context: &raw mut job as *mut ::core::ffi::c_void,
            bandwidth_bps: job.bandwidth_limit_bps,
            job_uuid: ::core::ptr::null::<::core::ffi::c_char>(),
        };
        let mut object_verified: ::core::ffi::c_int = storage_s3_verify(
            &raw mut destination_target,
            &raw mut job.destination_object_key as *mut ::core::ffi::c_char,
            job.bytes_total,
            &raw mut checksum as *mut ::core::ffi::c_char,
            &raw mut final_verify_control,
            &raw mut error as *mut ::core::ffi::c_char,
        );
        if object_verified != C2Rust_Unnamed_1::STORAGE_S3_OK.0 {
            if migration_cancel_requested(&raw mut job) {
                db_storage_migration_mark_cancelled(
                    &raw mut job.uuid as *mut ::core::ffi::c_char,
                    &raw mut job,
                );
            } else if object_verified == C2Rust_Unnamed_1::STORAGE_S3_CANCELLED.0 {
                db_storage_migration_record_failure(
                    &raw mut job,
                    if error[0usize] as ::core::ffi::c_int != 0 {
                        &raw mut error as *mut ::core::ffi::c_char
                    } else {
                        b"Final verification interrupted; retrying later\0".as_ptr()
                            as *const ::core::ffi::c_char
                    },
                    r#true != 0,
                );
            } else {
                db_storage_migration_record_failure(
                    &raw mut job,
                    if error[0usize] as ::core::ffi::c_int != 0 {
                        &raw mut error as *mut ::core::ffi::c_char
                    } else {
                        b"Published destination could not be reverified before commit\0".as_ptr()
                            as *const ::core::ffi::c_char
                    },
                    object_verified != C2Rust_Unnamed_1::STORAGE_S3_CONFLICT.0,
                );
            }
            release_publication(&raw mut publication);
            return 1 as ::core::ffi::c_int;
        }
    } else if !publication_still_verified(&raw mut publication) {
        if migration_cancel_requested(&raw mut job) {
            db_storage_migration_mark_cancelled(
                &raw mut job.uuid as *mut ::core::ffi::c_char,
                &raw mut job,
            );
        } else {
            db_storage_migration_record_failure(
                &raw mut job,
                b"Published destination identity changed before commit; retained\0".as_ptr()
                    as *const ::core::ffi::c_char,
                r#false != 0,
            );
        }
        release_publication(&raw mut publication);
        return 1 as ::core::ffi::c_int;
    }
    if !object_destination
        && strcmp(
            &raw mut job.operation as *mut ::core::ffi::c_char,
            b"move\0".as_ptr() as *const ::core::ffi::c_char,
        ) == 0
    {
        if publication.fd < 0 as ::core::ffi::c_int {
            db_storage_migration_record_failure(
                &raw mut job,
                b"Verified destination identity is unavailable before commit\0".as_ptr()
                    as *const ::core::ffi::c_char,
                r#true != 0,
            );
            release_publication(&raw mut publication);
            return 1 as ::core::ffi::c_int;
        }
        job.destination_identity_known = r#true != 0;
        job.destination_dev = publication.identity.st_dev as uint64_t;
        job.destination_ino = publication.identity.st_ino as uint64_t;
        job.destination_ctime_sec = publication.identity.st_ctim.tv_sec as int64_t;
        job.destination_ctime_nsec = publication.identity.st_ctim.tv_nsec as int64_t;
    }
    let mut committed: db_storage_migration_result_t = db_storage_migration_result_t(
        if strcmp(
            &raw mut job.operation as *mut ::core::ffi::c_char,
            b"copy\0".as_ptr() as *const ::core::ffi::c_char,
        ) == 0 as ::core::ffi::c_int
        {
            db_storage_migration_commit_copy(
                &raw mut job,
                &raw mut checksum as *mut ::core::ffi::c_char,
            )
            .0
        } else {
            db_storage_migration_commit_location(
                &raw mut job,
                &raw mut destination_path as *mut ::core::ffi::c_char,
                &raw mut checksum as *mut ::core::ffi::c_char,
            )
            .0
        },
    );
    if committed.0 != db_storage_migration_result_t::DB_STORAGE_MIGRATION_OK.0 {
        if !retained_destination && object_destination as ::core::ffi::c_int != 0 {
            _log_message_ctx(
                log_level_t::LOG_LEVEL_WARN,
                LOG_COMPONENT,
                _log_stream_name,
                b"Uncommitted archive destination retained for inspection: %s\0".as_ptr()
                    as *const ::core::ffi::c_char,
                &raw mut job.destination_object_key as *mut ::core::ffi::c_char,
            );
        } else if !retained_destination && publication.fd < 0 as ::core::ffi::c_int {
            _log_message_ctx(
                log_level_t::LOG_LEVEL_WARN,
                LOG_COMPONENT,
                _log_stream_name,
                b"Uncommitted filesystem destination retained for inspection: %s\0".as_ptr()
                    as *const ::core::ffi::c_char,
                &raw mut destination_path as *mut ::core::ffi::c_char,
            );
        } else if !retained_destination {
            _log_message_ctx(
                log_level_t::LOG_LEVEL_WARN,
                LOG_COMPONENT,
                _log_stream_name,
                b"Uncommitted filesystem destination retained for inspection: %s\0".as_ptr()
                    as *const ::core::ffi::c_char,
                &raw mut destination_path as *mut ::core::ffi::c_char,
            );
        }
        if migration_cancel_requested(&raw mut job) {
            db_storage_migration_mark_cancelled(
                &raw mut job.uuid as *mut ::core::ffi::c_char,
                &raw mut job,
            );
        } else if committed.0
            == db_storage_migration_result_t::DB_STORAGE_MIGRATION_SOURCE_CHANGED.0
        {
            db_storage_migration_record_failure(
                &raw mut job,
                b"Recording location changed before migration commit\0".as_ptr()
                    as *const ::core::ffi::c_char,
                r#false != 0,
            );
        } else {
            db_storage_migration_record_failure(
                &raw mut job,
                b"Could not atomically commit recording location\0".as_ptr()
                    as *const ::core::ffi::c_char,
                r#true != 0,
            );
        }
        release_publication(&raw mut publication);
        return 1 as ::core::ffi::c_int;
    }
    if strcmp(
        &raw mut job.operation as *mut ::core::ffi::c_char,
        b"move\0".as_ptr() as *const ::core::ffi::c_char,
    ) == 0 as ::core::ffi::c_int
    {
        safe_strcpy(
            &raw mut job.checksum as *mut ::core::ffi::c_char,
            &raw mut checksum as *mut ::core::ffi::c_char,
            ::core::mem::size_of::<[::core::ffi::c_char; 65]>(),
            0 as size_t,
        );
        finish_cleanup(
            &raw mut job,
            &raw mut source_path as *mut ::core::ffi::c_char,
            &raw mut publication,
        );
    } else {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_INFO,
            LOG_COMPONENT,
            _log_stream_name,
            b"Storage replication %s completed for recording %llu\0".as_ptr()
                as *const ::core::ffi::c_char,
            &raw mut job.uuid as *mut ::core::ffi::c_char,
            job.recording_id as ::core::ffi::c_ulonglong,
        );
    }
    release_publication(&raw mut publication);
    return 1 as ::core::ffi::c_int;
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn storage_migration_process_one() -> ::core::ffi::c_int {
    let mut read_only: *const ::core::ffi::c_char =
        getenv(b"LIGHTNVR_STORAGE_READ_ONLY\0".as_ptr() as *const ::core::ffi::c_char);
    if !read_only.is_null() && strcmp(read_only, b"1\0".as_ptr() as *const ::core::ffi::c_char) == 0
    {
        return 0 as ::core::ffi::c_int;
    }
    let mut lock_result: ::core::ffi::c_int =
        pthread_mutex_trylock(&raw mut migration_process_mutex);
    if lock_result != 0 as ::core::ffi::c_int {
        return if lock_result == EBUSY {
            0 as ::core::ffi::c_int
        } else {
            -1 as ::core::ffi::c_int
        };
    }
    let mut db: *mut sqlite3 = get_db_handle();
    let mut db_path: *const ::core::ffi::c_char = if !db.is_null() {
        sqlite3_db_filename(db, b"main\0".as_ptr() as *const ::core::ffi::c_char)
    } else {
        ::core::ptr::null::<::core::ffi::c_char>()
    };
    let mut lock_path: [::core::ffi::c_char; 512] = [0; 512];
    let mut length: ::core::ffi::c_int = if !db_path.is_null() {
        snprintf(
            &raw mut lock_path as *mut ::core::ffi::c_char,
            ::core::mem::size_of::<[::core::ffi::c_char; 512]>(),
            b"%s.migration-worker.lock\0".as_ptr() as *const ::core::ffi::c_char,
            db_path,
        )
    } else {
        -1 as ::core::ffi::c_int
    };
    if length < 0 as ::core::ffi::c_int
        || length as size_t >= ::core::mem::size_of::<[::core::ffi::c_char; 512]>()
    {
        pthread_mutex_unlock(&raw mut migration_process_mutex);
        return -1 as ::core::ffi::c_int;
    }
    let mut lock_fd: ::core::ffi::c_int = open(
        &raw mut lock_path as *mut ::core::ffi::c_char,
        O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW,
        0o600 as ::core::ffi::c_int,
    );
    let mut lock_stat: stat = stat {
        st_dev: 0,
        st_ino: 0,
        st_nlink: 0,
        st_mode: 0,
        st_uid: 0,
        st_gid: 0,
        __pad0: 0,
        st_rdev: 0,
        st_size: 0,
        st_blksize: 0,
        st_blocks: 0,
        st_atim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_mtim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        st_ctim: timespec {
            tv_sec: 0,
            tv_nsec: 0,
        },
        __glibc_reserved: [0; 3],
    };
    if lock_fd < 0 as ::core::ffi::c_int
        || fstat(lock_fd, &raw mut lock_stat) != 0 as ::core::ffi::c_int
        || !(lock_stat.st_mode & __S_IFMT as __mode_t == 0o100000 as __mode_t)
    {
        if lock_fd >= 0 as ::core::ffi::c_int {
            close(lock_fd);
        }
        pthread_mutex_unlock(&raw mut migration_process_mutex);
        return -1 as ::core::ffi::c_int;
    }
    if flock(lock_fd, LOCK_EX | LOCK_NB) != 0 as ::core::ffi::c_int {
        let mut saved_errno: ::core::ffi::c_int = *__errno_location();
        close(lock_fd);
        pthread_mutex_unlock(&raw mut migration_process_mutex);
        return if saved_errno == EWOULDBLOCK {
            0 as ::core::ffi::c_int
        } else {
            -1 as ::core::ffi::c_int
        };
    }
    let mut result: ::core::ffi::c_int = process_one_exclusive();
    flock(lock_fd, LOCK_UN);
    close(lock_fd);
    pthread_mutex_unlock(&raw mut migration_process_mutex);
    return result;
}
unsafe extern "C" fn maintenance_worker_main(
    mut unused: *mut ::core::ffi::c_void,
) -> *mut ::core::ffi::c_void {
    log_set_thread_context(
        b"StorageMaintenance\0".as_ptr() as *const ::core::ffi::c_char,
        ::core::ptr::null::<::core::ffi::c_char>(),
    );
    let mut last_lifecycle_check: time_t = 0 as time_t;
    let mut last_archive_budget_check: time_t = 0 as time_t;
    loop {
        pthread_mutex_lock(&raw mut worker.mutex);
        let mut running: bool = worker.running;
        pthread_mutex_unlock(&raw mut worker.mutex);
        if !running {
            break;
        }
        let mut deletion_result: ::core::ffi::c_int = storage_deletion_process_one();
        let mut now: time_t = time(::core::ptr::null_mut::<time_t>());
        if now - last_archive_budget_check >= 10 as time_t {
            last_archive_budget_check = now;
            db_storage_lifecycle_enforce_archive_budgets(128 as ::core::ffi::c_int);
        }
        if now - last_lifecycle_check >= 60 as time_t {
            last_lifecycle_check = now;
            let mut total: ::core::ffi::c_int = db_storage_target_count();
            let mut targets: *mut storage_target_t =
                (if total > 0 as ::core::ffi::c_int && total <= STORAGE_TARGET_MAX_COUNT {
                    calloc(total as size_t, ::core::mem::size_of::<storage_target_t>())
                } else {
                    NULL
                }) as *mut storage_target_t;
            if !targets.is_null() {
                let mut count: ::core::ffi::c_int = db_storage_target_list(targets, total);
                let mut i: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
                while i < count
                    && !::core::sync::atomic::AtomicBool::from_ptr(&raw mut stop_requested).load(::core::sync::atomic::Ordering::SeqCst)
                {
                    if (*targets.offset(i as isize)).enabled as ::core::ffi::c_int != 0
                        && strcmp(
                            &raw mut (*targets.offset(i as isize)).target_type
                                as *mut ::core::ffi::c_char,
                            b"s3\0".as_ptr() as *const ::core::ffi::c_char,
                        ) == 0
                    {
                        storage_target_probe_and_publish(
                            &raw mut (*targets.offset(i as isize)).uuid as *mut ::core::ffi::c_char,
                            r#false != 0,
                            targets.offset(i as isize),
                        );
                    }
                    i += 1;
                }
                free(targets as *mut ::core::ffi::c_void);
            }
            db_storage_lifecycle_expire(32 as ::core::ffi::c_int);
            let mut scheduled: ::core::ffi::c_int =
                db_storage_lifecycle_schedule(16 as ::core::ffi::c_int);
            let mut violations: ::core::ffi::c_int = db_storage_lifecycle_reconcile();
            if scheduled > 0 as ::core::ffi::c_int {
                _log_message_ctx(
                    log_level_t::LOG_LEVEL_INFO,
                    LOG_COMPONENT,
                    _log_stream_name,
                    b"Scheduled %d policy-driven storage lifecycle job(s)\0".as_ptr()
                        as *const ::core::ffi::c_char,
                    scheduled,
                );
            } else if scheduled < 0 as ::core::ffi::c_int || violations < 0 as ::core::ffi::c_int {
                _log_message_ctx(
                    log_level_t::LOG_LEVEL_WARN,
                    LOG_COMPONENT,
                    _log_stream_name,
                    b"Could not refresh storage lifecycle policy state\0".as_ptr()
                        as *const ::core::ffi::c_char,
                );
            }
        }
        pthread_mutex_lock(&raw mut worker.mutex);
        if worker.running {
            let mut deadline: timespec = timespec {
                tv_sec: 0,
                tv_nsec: 0,
            };
            clock_gettime(CLOCK_REALTIME, &raw mut deadline);
            deadline.tv_sec += (if deletion_result < 0 as ::core::ffi::c_int {
                5 as ::core::ffi::c_int
            } else {
                1 as ::core::ffi::c_int
            }) as __time_t;
            pthread_cond_timedwait(
                &raw mut worker.condition,
                &raw mut worker.mutex,
                &raw mut deadline,
            );
        }
        pthread_mutex_unlock(&raw mut worker.mutex);
    }
    return NULL;
}
unsafe extern "C" fn migration_worker_main(
    mut unused: *mut ::core::ffi::c_void,
) -> *mut ::core::ffi::c_void {
    log_set_thread_context(
        b"StorageMigration\0".as_ptr() as *const ::core::ffi::c_char,
        ::core::ptr::null::<::core::ffi::c_char>(),
    );
    loop {
        pthread_mutex_lock(&raw mut worker.mutex);
        let mut running: bool = worker.running;
        pthread_mutex_unlock(&raw mut worker.mutex);
        if !running {
            break;
        }
        let mut result: ::core::ffi::c_int = storage_migration_process_one();
        if result > 0 as ::core::ffi::c_int {
            continue;
        }
        pthread_mutex_lock(&raw mut worker.mutex);
        if worker.running {
            let mut deadline: timespec = timespec {
                tv_sec: 0,
                tv_nsec: 0,
            };
            clock_gettime(CLOCK_REALTIME, &raw mut deadline);
            deadline.tv_sec += (if result < 0 as ::core::ffi::c_int {
                5 as ::core::ffi::c_int
            } else {
                1 as ::core::ffi::c_int
            }) as __time_t;
            pthread_cond_timedwait(
                &raw mut worker.condition,
                &raw mut worker.mutex,
                &raw mut deadline,
            );
        }
        pthread_mutex_unlock(&raw mut worker.mutex);
    }
    pthread_mutex_lock(&raw mut worker.mutex);
    worker.exited = r#true != 0;
    pthread_mutex_unlock(&raw mut worker.mutex);
    return NULL;
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn storage_migration_worker_start() -> ::core::ffi::c_int {
    pthread_mutex_lock(&raw mut worker.mutex);
    while worker.stopping {
        pthread_cond_wait(&raw mut worker.condition, &raw mut worker.mutex);
    }
    if worker.running {
        pthread_mutex_unlock(&raw mut worker.mutex);
        return 0 as ::core::ffi::c_int;
    }
    ::core::sync::atomic::AtomicBool::from_ptr(&raw mut stop_requested).store(false, ::core::sync::atomic::Ordering::SeqCst);
    worker.running = r#true != 0;
    worker.exited = r#false != 0;
    if pthread_create(
        &raw mut worker.thread,
        ::core::ptr::null::<pthread_attr_t>(),
        Some(
            migration_worker_main
                as unsafe extern "C" fn(*mut ::core::ffi::c_void) -> *mut ::core::ffi::c_void,
        ),
        NULL,
    ) != 0 as ::core::ffi::c_int
    {
        worker.running = r#false != 0;
        worker.exited = r#true != 0;
        pthread_mutex_unlock(&raw mut worker.mutex);
        return -1 as ::core::ffi::c_int;
    }
    if pthread_create(
        &raw mut worker.maintenance_thread,
        ::core::ptr::null::<pthread_attr_t>(),
        Some(
            maintenance_worker_main
                as unsafe extern "C" fn(*mut ::core::ffi::c_void) -> *mut ::core::ffi::c_void,
        ),
        NULL,
    ) != 0 as ::core::ffi::c_int
    {
        worker.stopping = r#true != 0;
        ::core::sync::atomic::AtomicBool::from_ptr(&raw mut stop_requested).store(true, ::core::sync::atomic::Ordering::SeqCst);
        worker.running = r#false != 0;
        pthread_cond_broadcast(&raw mut worker.condition);
        let mut migration_thread: pthread_t = worker.thread;
        pthread_mutex_unlock(&raw mut worker.mutex);
        pthread_join(
            migration_thread,
            ::core::ptr::null_mut::<*mut ::core::ffi::c_void>(),
        );
        pthread_mutex_lock(&raw mut worker.mutex);
        worker.stopping = r#false != 0;
        worker.exited = r#true != 0;
        pthread_cond_broadcast(&raw mut worker.condition);
        pthread_mutex_unlock(&raw mut worker.mutex);
        return -1 as ::core::ffi::c_int;
    }
    pthread_mutex_unlock(&raw mut worker.mutex);
    _log_message_ctx(
        log_level_t::LOG_LEVEL_INFO,
        LOG_COMPONENT,
        _log_stream_name,
        b"Durable storage migration worker started\0".as_ptr() as *const ::core::ffi::c_char,
    );
    return 0 as ::core::ffi::c_int;
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn storage_migration_worker_wake() {
    pthread_mutex_lock(&raw mut worker.mutex);
    pthread_cond_broadcast(&raw mut worker.condition);
    pthread_mutex_unlock(&raw mut worker.mutex);
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn storage_migration_worker_shutdown() {
    pthread_mutex_lock(&raw mut worker.mutex);
    while worker.stopping {
        pthread_cond_wait(&raw mut worker.condition, &raw mut worker.mutex);
    }
    if !worker.running {
        pthread_mutex_unlock(&raw mut worker.mutex);
        return;
    }
    worker.stopping = r#true != 0;
    let mut thread_to_join: pthread_t = worker.thread;
    let mut maintenance_thread_to_join: pthread_t = worker.maintenance_thread;
    ::core::sync::atomic::AtomicBool::from_ptr(&raw mut stop_requested).store(true, ::core::sync::atomic::Ordering::SeqCst);
    worker.running = r#false != 0;
    pthread_cond_broadcast(&raw mut worker.condition);
    pthread_mutex_unlock(&raw mut worker.mutex);
    pthread_join(
        thread_to_join,
        ::core::ptr::null_mut::<*mut ::core::ffi::c_void>(),
    );
    pthread_join(
        maintenance_thread_to_join,
        ::core::ptr::null_mut::<*mut ::core::ffi::c_void>(),
    );
    pthread_mutex_lock(&raw mut worker.mutex);
    worker.stopping = r#false != 0;
    worker.exited = r#true != 0;
    pthread_cond_broadcast(&raw mut worker.condition);
    pthread_mutex_unlock(&raw mut worker.mutex);
    _log_message_ctx(
        log_level_t::LOG_LEVEL_INFO,
        LOG_COMPONENT,
        _log_stream_name,
        b"Durable storage migration worker stopped\0".as_ptr() as *const ::core::ffi::c_char,
    );
}
pub const NULL: *mut ::core::ffi::c_void = ::core::ptr::null_mut::<::core::ffi::c_void>();
pub const r#true: ::core::ffi::c_int = 1 as ::core::ffi::c_int;
pub const r#false: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
pub const ENOTSUP: ::core::ffi::c_int = EOPNOTSUPP;
pub const __ATOMIC_SEQ_CST: ::core::ffi::c_int = 5 as ::core::ffi::c_int;
