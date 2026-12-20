use ::c2rust_bitfields;
use ::libc;
unsafe extern "C" {
    pub type _IO_wide_data;
    pub type _IO_codecvt;
    pub type _IO_marker;
    pub type __dirstream;
    pub type sqlite3;
    pub type sqlite3_stmt;
    unsafe fn rename(
        __old: *const ::core::ffi::c_char,
        __new: *const ::core::ffi::c_char,
    ) -> ::core::ffi::c_int;
    unsafe fn fclose(__stream: *mut FILE) -> ::core::ffi::c_int;
    unsafe fn fopen(
        __filename: *const ::core::ffi::c_char,
        __modes: *const ::core::ffi::c_char,
    ) -> *mut FILE;
    unsafe fn snprintf(
        __s: *mut ::core::ffi::c_char,
        __maxlen: size_t,
        __format: *const ::core::ffi::c_char,
        ...
    ) -> ::core::ffi::c_int;
    unsafe fn time(__timer: *mut time_t) -> time_t;
    unsafe fn strftime(
        __s: *mut ::core::ffi::c_char,
        __maxsize: size_t,
        __format: *const ::core::ffi::c_char,
        __tp: *const tm,
    ) -> size_t;
    unsafe fn gmtime_r(__timer: *const time_t, __tp: *mut tm) -> *mut tm;
    unsafe fn clock_gettime(__clock_id: clockid_t, __tp: *mut timespec) -> ::core::ffi::c_int;
    unsafe fn closedir(__dirp: *mut DIR) -> ::core::ffi::c_int;
    unsafe fn opendir(__name: *const ::core::ffi::c_char) -> *mut DIR;
    unsafe fn fdopendir(__fd: ::core::ffi::c_int) -> *mut DIR;
    unsafe fn readdir(__dirp: *mut DIR) -> *mut dirent;
    unsafe fn dirfd(__dirp: *mut DIR) -> ::core::ffi::c_int;
    unsafe fn sqlite3_close_v2(_: *mut sqlite3) -> ::core::ffi::c_int;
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
    unsafe fn sqlite3_initialize() -> ::core::ffi::c_int;
    unsafe fn sqlite3_shutdown() -> ::core::ffi::c_int;
    unsafe fn sqlite3_config(_: ::core::ffi::c_int, ...) -> ::core::ffi::c_int;
    unsafe fn sqlite3_busy_timeout(_: *mut sqlite3, ms: ::core::ffi::c_int) -> ::core::ffi::c_int;
    unsafe fn sqlite3_free(_: *mut ::core::ffi::c_void);
    unsafe fn sqlite3_open_v2(
        filename: *const ::core::ffi::c_char,
        ppDb: *mut *mut sqlite3,
        flags: ::core::ffi::c_int,
        zVfs: *const ::core::ffi::c_char,
    ) -> ::core::ffi::c_int;
    unsafe fn sqlite3_errmsg(_: *mut sqlite3) -> *const ::core::ffi::c_char;
    unsafe fn sqlite3_errstr(_: ::core::ffi::c_int) -> *const ::core::ffi::c_char;
    unsafe fn sqlite3_prepare_v2(
        db_0: *mut sqlite3,
        zSql: *const ::core::ffi::c_char,
        nByte: ::core::ffi::c_int,
        ppStmt: *mut *mut sqlite3_stmt,
        pzTail: *mut *const ::core::ffi::c_char,
    ) -> ::core::ffi::c_int;
    unsafe fn sqlite3_bind_text(
        _: *mut sqlite3_stmt,
        _: ::core::ffi::c_int,
        _: *const ::core::ffi::c_char,
        _: ::core::ffi::c_int,
        _: Option<unsafe extern "C" fn(*mut ::core::ffi::c_void) -> ()>,
    ) -> ::core::ffi::c_int;
    unsafe fn sqlite3_step(_: *mut sqlite3_stmt) -> ::core::ffi::c_int;
    unsafe fn sqlite3_column_int(
        _: *mut sqlite3_stmt,
        iCol: ::core::ffi::c_int,
    ) -> ::core::ffi::c_int;
    unsafe fn sqlite3_column_text(
        _: *mut sqlite3_stmt,
        iCol: ::core::ffi::c_int,
    ) -> *const ::core::ffi::c_uchar;
    unsafe fn sqlite3_finalize(pStmt: *mut sqlite3_stmt) -> ::core::ffi::c_int;
    unsafe fn sqlite3_next_stmt(pDb: *mut sqlite3, pStmt: *mut sqlite3_stmt) -> *mut sqlite3_stmt;
    unsafe fn sqlite3_release_memory(_: ::core::ffi::c_int) -> ::core::ffi::c_int;
    unsafe fn sqlite3_soft_heap_limit64(N: sqlite3_int64) -> sqlite3_int64;
    unsafe fn sqlite3_file_control(
        _: *mut sqlite3,
        zDbName: *const ::core::ffi::c_char,
        op: ::core::ffi::c_int,
        _: *mut ::core::ffi::c_void,
    ) -> ::core::ffi::c_int;
    unsafe fn sqlite3_wal_checkpoint_v2(
        db_0: *mut sqlite3,
        zDb: *const ::core::ffi::c_char,
        eMode: ::core::ffi::c_int,
        pnLog: *mut ::core::ffi::c_int,
        pnCkpt: *mut ::core::ffi::c_int,
    ) -> ::core::ffi::c_int;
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
    unsafe fn pthread_detach(__th: pthread_t) -> ::core::ffi::c_int;
    unsafe fn pthread_once(
        __once_control: *mut pthread_once_t,
        __init_routine: Option<unsafe extern "C" fn() -> ()>,
    ) -> ::core::ffi::c_int;
    unsafe fn pthread_mutex_init(
        __mutex: *mut pthread_mutex_t,
        __mutexattr: *const pthread_mutexattr_t,
    ) -> ::core::ffi::c_int;
    unsafe fn pthread_mutex_lock(__mutex: *mut pthread_mutex_t) -> ::core::ffi::c_int;
    unsafe fn pthread_mutex_unlock(__mutex: *mut pthread_mutex_t) -> ::core::ffi::c_int;
    unsafe fn pthread_mutexattr_init(__attr: *mut pthread_mutexattr_t) -> ::core::ffi::c_int;
    unsafe fn pthread_mutexattr_destroy(__attr: *mut pthread_mutexattr_t) -> ::core::ffi::c_int;
    unsafe fn pthread_mutexattr_settype(
        __attr: *mut pthread_mutexattr_t,
        __kind: ::core::ffi::c_int,
    ) -> ::core::ffi::c_int;
    unsafe fn pthread_cond_init(
        __cond: *mut pthread_cond_t,
        __cond_attr: *const pthread_condattr_t,
    ) -> ::core::ffi::c_int;
    unsafe fn pthread_cond_broadcast(__cond: *mut pthread_cond_t) -> ::core::ffi::c_int;
    unsafe fn pthread_cond_timedwait(
        __cond: *mut pthread_cond_t,
        __mutex: *mut pthread_mutex_t,
        __abstime: *const timespec,
    ) -> ::core::ffi::c_int;
    unsafe fn pthread_condattr_init(__attr: *mut pthread_condattr_t) -> ::core::ffi::c_int;
    unsafe fn pthread_condattr_destroy(__attr: *mut pthread_condattr_t) -> ::core::ffi::c_int;
    unsafe fn pthread_condattr_setclock(
        __attr: *mut pthread_condattr_t,
        __clock_id: __clockid_t,
    ) -> ::core::ffi::c_int;
    unsafe fn access(
        __name: *const ::core::ffi::c_char,
        __type: ::core::ffi::c_int,
    ) -> ::core::ffi::c_int;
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
    unsafe fn execv(
        __path: *const ::core::ffi::c_char,
        __argv: *const *mut ::core::ffi::c_char,
    ) -> ::core::ffi::c_int;
    unsafe fn _exit(__status: ::core::ffi::c_int) -> !;
    unsafe fn geteuid() -> __uid_t;
    unsafe fn fork() -> __pid_t;
    unsafe fn link(
        __from: *const ::core::ffi::c_char,
        __to: *const ::core::ffi::c_char,
    ) -> ::core::ffi::c_int;
    unsafe fn readlink(
        __path: *const ::core::ffi::c_char,
        __buf: *mut ::core::ffi::c_char,
        __len: size_t,
    ) -> ssize_t;
    unsafe fn unlink(__name: *const ::core::ffi::c_char) -> ::core::ffi::c_int;
    unsafe fn unlinkat(
        __fd: ::core::ffi::c_int,
        __name: *const ::core::ffi::c_char,
        __flag: ::core::ffi::c_int,
    ) -> ::core::ffi::c_int;
    unsafe fn fsync(__fd: ::core::ffi::c_int) -> ::core::ffi::c_int;
    unsafe fn syscall(__sysno: ::core::ffi::c_long, ...) -> ::core::ffi::c_long;
    unsafe fn stat(__file: *const ::core::ffi::c_char, __buf: *mut stat) -> ::core::ffi::c_int;
    unsafe fn fstat(__fd: ::core::ffi::c_int, __buf: *mut stat) -> ::core::ffi::c_int;
    unsafe fn fstatat(
        __fd: ::core::ffi::c_int,
        __file: *const ::core::ffi::c_char,
        __buf: *mut stat,
        __flag: ::core::ffi::c_int,
    ) -> ::core::ffi::c_int;
    unsafe fn fchmod(__fd: ::core::ffi::c_int, __mode: __mode_t) -> ::core::ffi::c_int;
    unsafe fn mkdirat(
        __fd: ::core::ffi::c_int,
        __path: *const ::core::ffi::c_char,
        __mode: __mode_t,
    ) -> ::core::ffi::c_int;
    unsafe fn waitpid(
        __pid: __pid_t,
        __stat_loc: *mut ::core::ffi::c_int,
        __options: ::core::ffi::c_int,
    ) -> __pid_t;
    unsafe fn __errno_location() -> *mut ::core::ffi::c_int;
    unsafe fn dirname(__path: *mut ::core::ffi::c_char) -> *mut ::core::ffi::c_char;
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
    unsafe fn backup_database(
        source_path: *const ::core::ffi::c_char,
        dest_path: *const ::core::ffi::c_char,
        abortable: bool,
    ) -> ::core::ffi::c_int;
    unsafe fn db_backup_request_cancel();
    unsafe fn db_backup_clear_cancel();
    unsafe fn restore_database_from_backup(
        backup_path: *const ::core::ffi::c_char,
        db_path: *const ::core::ffi::c_char,
    ) -> ::core::ffi::c_int;
    unsafe fn run_database_migrations() -> ::core::ffi::c_int;
    static mut g_config: config_t;
    unsafe fn db_camera_tags_backfill_legacy_once() -> ::core::ffi::c_int;
    unsafe fn _log_message_ctx(
        level: log_level_t,
        component: *const ::core::ffi::c_char,
        stream: *const ::core::ffi::c_char,
        format: *const ::core::ffi::c_char,
        ...
    );
    unsafe fn mkdir_recursive(path: *const ::core::ffi::c_char) -> ::core::ffi::c_int;
    unsafe fn is_background_abort_requested() -> bool;
    unsafe fn safe_strcpy(
        dest: *mut ::core::ffi::c_char,
        src: *const ::core::ffi::c_char,
        dst_size: size_t,
        src_size: size_t,
    ) -> ::core::ffi::c_int;
    unsafe fn lightnvr_uuid_generate_v4(output: *mut ::core::ffi::c_char) -> ::core::ffi::c_int;
    unsafe fn memset(
        __s: *mut ::core::ffi::c_void,
        __c: ::core::ffi::c_int,
        __n: size_t,
    ) -> *mut ::core::ffi::c_void;
    unsafe fn strcmp(
        __s1: *const ::core::ffi::c_char,
        __s2: *const ::core::ffi::c_char,
    ) -> ::core::ffi::c_int;
    unsafe fn strncmp(
        __s1: *const ::core::ffi::c_char,
        __s2: *const ::core::ffi::c_char,
        __n: size_t,
    ) -> ::core::ffi::c_int;
    unsafe fn strdup(__s: *const ::core::ffi::c_char) -> *mut ::core::ffi::c_char;
    unsafe fn strlen(__s: *const ::core::ffi::c_char) -> size_t;
    unsafe fn strerror(__errnum: ::core::ffi::c_int) -> *mut ::core::ffi::c_char;
    unsafe fn strtoul(
        __nptr: *const ::core::ffi::c_char,
        __endptr: *mut *mut ::core::ffi::c_char,
        __base: ::core::ffi::c_int,
    ) -> ::core::ffi::c_ulong;
    unsafe fn realloc(__ptr: *mut ::core::ffi::c_void, __size: size_t) -> *mut ::core::ffi::c_void;
    unsafe fn free(__ptr: *mut ::core::ffi::c_void);
    unsafe fn abort() -> !;
    unsafe fn qsort(
        __base: *mut ::core::ffi::c_void,
        __nmemb: size_t,
        __size: size_t,
        __compar: __compar_fn_t,
    );
}
pub type size_t = usize;
pub type __uint64_t = u64;
pub type __dev_t = ::core::ffi::c_ulong;
pub type __uid_t = ::core::ffi::c_uint;
pub type __gid_t = ::core::ffi::c_uint;
pub type __ino_t = ::core::ffi::c_ulong;
pub type __mode_t = ::core::ffi::c_uint;
pub type __nlink_t = ::core::ffi::c_ulong;
pub type __off_t = ::core::ffi::c_long;
pub type __off64_t = ::core::ffi::c_long;
pub type __pid_t = ::core::ffi::c_int;
pub type __time_t = ::core::ffi::c_long;
pub type __clockid_t = ::core::ffi::c_int;
pub type __blksize_t = ::core::ffi::c_long;
pub type __blkcnt_t = ::core::ffi::c_long;
pub type __syscall_slong_t = ::core::ffi::c_long;
pub type pid_t = __pid_t;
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
pub union pthread_mutexattr_t {
    pub __size: [::core::ffi::c_char; 4],
    pub __align: ::core::ffi::c_int,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub union pthread_condattr_t {
    pub __size: [::core::ffi::c_char; 4],
    pub __align: ::core::ffi::c_int,
}
pub type pthread_once_t = ::core::ffi::c_int;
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
pub type __compar_fn_t = Option<
    unsafe extern "C" fn(
        *const ::core::ffi::c_void,
        *const ::core::ffi::c_void,
    ) -> ::core::ffi::c_int,
>;
#[derive(Copy, Clone, ::c2rust_bitfields::BitfieldStruct)]
#[repr(C)]
pub struct _IO_FILE {
    pub _flags: ::core::ffi::c_int,
    pub _IO_read_ptr: *mut ::core::ffi::c_char,
    pub _IO_read_end: *mut ::core::ffi::c_char,
    pub _IO_read_base: *mut ::core::ffi::c_char,
    pub _IO_write_base: *mut ::core::ffi::c_char,
    pub _IO_write_ptr: *mut ::core::ffi::c_char,
    pub _IO_write_end: *mut ::core::ffi::c_char,
    pub _IO_buf_base: *mut ::core::ffi::c_char,
    pub _IO_buf_end: *mut ::core::ffi::c_char,
    pub _IO_save_base: *mut ::core::ffi::c_char,
    pub _IO_backup_base: *mut ::core::ffi::c_char,
    pub _IO_save_end: *mut ::core::ffi::c_char,
    pub _markers: *mut _IO_marker,
    pub _chain: *mut _IO_FILE,
    pub _fileno: ::core::ffi::c_int,
    #[bitfield(name = "_flags2", ty = "::core::ffi::c_int", bits = "0..=23")]
    pub _flags2: [u8; 3],
    pub _short_backupbuf: [::core::ffi::c_char; 1],
    pub _old_offset: __off_t,
    pub _cur_column: ::core::ffi::c_ushort,
    pub _vtable_offset: ::core::ffi::c_schar,
    pub _shortbuf: [::core::ffi::c_char; 1],
    pub _lock: *mut ::core::ffi::c_void,
    pub _offset: __off64_t,
    pub _codecvt: *mut _IO_codecvt,
    pub _wide_data: *mut _IO_wide_data,
    pub _freeres_list: *mut _IO_FILE,
    pub _freeres_buf: *mut ::core::ffi::c_void,
    pub _prevchain: *mut *mut _IO_FILE,
    pub _mode: ::core::ffi::c_int,
    pub _unused3: ::core::ffi::c_int,
    pub _total_written: __uint64_t,
    pub _unused2: [::core::ffi::c_char; 8],
}
pub type _IO_lock_t = ();
pub type FILE = _IO_FILE;
#[derive(Copy, Clone)]
#[repr(C)]
pub struct tm {
    pub tm_sec: ::core::ffi::c_int,
    pub tm_min: ::core::ffi::c_int,
    pub tm_hour: ::core::ffi::c_int,
    pub tm_mday: ::core::ffi::c_int,
    pub tm_mon: ::core::ffi::c_int,
    pub tm_year: ::core::ffi::c_int,
    pub tm_wday: ::core::ffi::c_int,
    pub tm_yday: ::core::ffi::c_int,
    pub tm_isdst: ::core::ffi::c_int,
    pub tm_gmtoff: ::core::ffi::c_long,
    pub tm_zone: *const ::core::ffi::c_char,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct dirent {
    pub d_ino: __ino_t,
    pub d_off: __off_t,
    pub d_reclen: ::core::ffi::c_ushort,
    pub d_type: ::core::ffi::c_uchar,
    pub d_name: [::core::ffi::c_char; 256],
}
pub type DIR = __dirstream;
pub type sqlite_int64 = ::core::ffi::c_longlong;
pub type sqlite3_int64 = sqlite_int64;
pub type sqlite3_destructor_type = Option<unsafe extern "C" fn(*mut ::core::ffi::c_void) -> ()>;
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
pub type uint8_t = u8;
pub type uint32_t = u32;
pub type uint64_t = u64;
pub type uintmax_t = ::libc::uintmax_t;
#[derive(Clone, Copy, PartialEq, Eq)]
#[repr(transparent)]
pub struct C2Rust_Unnamed_1(pub ::core::ffi::c_uint);
impl C2Rust_Unnamed_1 {
    pub const DB_INIT_DEFAULT: Self = Self(0);
    pub const DB_INIT_NO_CHECK: Self = Self(1);
    pub const DB_INIT_NO_MIGRATE: Self = Self(2);
    pub const DB_INIT_NO_BACKUP: Self = Self(4);
    pub const DB_INIT_READ_ONLY: Self = Self(7);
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
pub struct config_t {
    pub pid_file: [::core::ffi::c_char; 512],
    pub log_file: [::core::ffi::c_char; 512],
    pub log_level: ::core::ffi::c_int,
    pub syslog_enabled: bool,
    pub syslog_ident: [::core::ffi::c_char; 64],
    pub syslog_facility: ::core::ffi::c_int,
    pub storage_path: [::core::ffi::c_char; 512],
    pub storage_path_hls: [::core::ffi::c_char; 512],
    pub max_storage_size: uint64_t,
    pub retention_days: ::core::ffi::c_int,
    pub auto_delete_oldest: bool,
    pub mp4_faststart: bool,
    pub storage_min_free_pct: ::core::ffi::c_int,
    pub storage_pressure_warning_pct: ::core::ffi::c_double,
    pub storage_pressure_critical_pct: ::core::ffi::c_double,
    pub storage_pressure_emergency_pct: ::core::ffi::c_double,
    pub generate_thumbnails: bool,
    pub thumbnails_per_recording: ::core::ffi::c_int,
    pub record_mp4_directly: bool,
    pub mp4_storage_path: [::core::ffi::c_char; 512],
    pub mp4_directory_format: [::core::ffi::c_char; 32],
    pub mp4_segment_duration: ::core::ffi::c_int,
    pub mp4_retention_days: ::core::ffi::c_int,
    pub models_path: [::core::ffi::c_char; 512],
    pub api_detection_url: [::core::ffi::c_char; 512],
    pub api_detection_backend: [::core::ffi::c_char; 32],
    pub api_detection_format: [::core::ffi::c_char; 32],
    pub api_detection_detector_name: [::core::ffi::c_char; 64],
    pub default_detection_threshold: ::core::ffi::c_int,
    pub default_pre_detection_buffer: ::core::ffi::c_int,
    pub default_post_detection_buffer: ::core::ffi::c_int,
    pub default_playback_transport: [::core::ffi::c_char; 24],
    pub detection_grace_period: ::core::ffi::c_int,
    pub db_path: [::core::ffi::c_char; 512],
    pub db_backup_interval_minutes: ::core::ffi::c_int,
    pub db_backup_retention_count: ::core::ffi::c_int,
    pub db_post_backup_script: [::core::ffi::c_char; 512],
    pub db_startup_check: ::core::ffi::c_int,
    pub db_backup_verify: ::core::ffi::c_int,
    pub web_thread_pool_size: ::core::ffi::c_int,
    pub web_port: ::core::ffi::c_int,
    pub web_bind_ip: [::core::ffi::c_char; 32],
    pub web_root: [::core::ffi::c_char; 512],
    pub web_ssl_enabled: bool,
    pub web_ssl_cert_path: [::core::ffi::c_char; 512],
    pub web_ssl_key_path: [::core::ffi::c_char; 512],
    pub web_auth_enabled: bool,
    pub web_username: [::core::ffi::c_char; 32],
    pub web_password: [::core::ffi::c_char; 32],
    pub audio_disabled: bool,
    pub auto_disabled: bool,
    pub webrtc_disabled: bool,
    pub hls_disabled: bool,
    pub mse_disabled: bool,
    pub auth_timeout_hours: ::core::ffi::c_int,
    pub auth_absolute_timeout_hours: ::core::ffi::c_int,
    pub trusted_device_days: ::core::ffi::c_int,
    pub trusted_proxy_cidrs: [::core::ffi::c_char; 1024],
    pub demo_mode: bool,
    pub force_mfa_on_login: bool,
    pub login_rate_limit_enabled: bool,
    pub login_rate_limit_max_attempts: ::core::ffi::c_int,
    pub login_rate_limit_window_seconds: ::core::ffi::c_int,
    pub web_compression_enabled: bool,
    pub web_use_minified_assets: bool,
    pub web_cache_max_age_html: ::core::ffi::c_int,
    pub web_cache_max_age_css: ::core::ffi::c_int,
    pub web_cache_max_age_js: ::core::ffi::c_int,
    pub web_cache_max_age_images: ::core::ffi::c_int,
    pub web_cache_max_age_fonts: ::core::ffi::c_int,
    pub web_cache_max_age_default: ::core::ffi::c_int,
    pub onvif_discovery_enabled: bool,
    pub onvif_discovery_interval: ::core::ffi::c_int,
    pub onvif_discovery_network: [::core::ffi::c_char; 64],
    pub max_streams: ::core::ffi::c_int,
    pub streams: *mut stream_config_t,
    pub buffer_size: ::core::ffi::c_int,
    pub use_swap: bool,
    pub swap_file: [::core::ffi::c_char; 512],
    pub swap_size: uint64_t,
    pub memory_constrained: bool,
    pub hw_accel_enabled: bool,
    pub hw_accel_device: [::core::ffi::c_char; 32],
    pub go2rtc_enabled: bool,
    pub go2rtc_binary_path: [::core::ffi::c_char; 512],
    pub go2rtc_config_dir: [::core::ffi::c_char; 512],
    pub go2rtc_api_port: ::core::ffi::c_int,
    pub go2rtc_rtsp_port: ::core::ffi::c_int,
    pub go2rtc_force_native_hls: bool,
    pub go2rtc_direct_playback: bool,
    pub go2rtc_direct_playback_demo: bool,
    pub go2rtc_playback_http_port: ::core::ffi::c_int,
    pub go2rtc_playback_rtsp_port: ::core::ffi::c_int,
    pub go2rtc_proxy_max_inflight: ::core::ffi::c_int,
    pub go2rtc_webrtc_enabled: bool,
    pub go2rtc_webrtc_listen_port: ::core::ffi::c_int,
    pub go2rtc_stun_enabled: bool,
    pub go2rtc_stun_server: [::core::ffi::c_char; 256],
    pub go2rtc_external_ip: [::core::ffi::c_char; 256],
    pub go2rtc_ice_servers: [::core::ffi::c_char; 512],
    pub webrtc_connection_timeout_ms: ::core::ffi::c_int,
    pub webrtc_ice_recovery_timeout_ms: ::core::ffi::c_int,
    pub turn_enabled: bool,
    pub turn_server_url: [::core::ffi::c_char; 256],
    pub turn_username: [::core::ffi::c_char; 64],
    pub turn_password: [::core::ffi::c_char; 64],
    pub mqtt_enabled: bool,
    pub mqtt_broker_host: [::core::ffi::c_char; 256],
    pub mqtt_broker_port: ::core::ffi::c_int,
    pub mqtt_username: [::core::ffi::c_char; 64],
    pub mqtt_password: [::core::ffi::c_char; 128],
    pub mqtt_client_id: [::core::ffi::c_char; 64],
    pub mqtt_topic_prefix: [::core::ffi::c_char; 128],
    pub mqtt_tls_enabled: bool,
    pub mqtt_keepalive: ::core::ffi::c_int,
    pub mqtt_qos: ::core::ffi::c_int,
    pub mqtt_retain: bool,
    pub mqtt_ha_discovery: bool,
    pub mqtt_ha_discovery_prefix: [::core::ffi::c_char; 128],
    pub mqtt_ha_snapshot_interval: ::core::ffi::c_int,
    pub health: system_health_policy_settings_t,
    pub detection_engine: detection_engine_config_t,
    pub playback_detection_limit: ::core::ffi::c_int,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct detection_engine_config_t {
    pub enabled: bool,
    pub num_threads: ::core::ffi::c_int,
    pub delegate: [::core::ffi::c_char; 16],
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct system_health_policy_settings_t {
    pub enabled: bool,
    pub profile: [::core::ffi::c_char; 16],
    pub fast_interval_seconds: uint32_t,
    pub normal_interval_seconds: uint32_t,
    pub slow_interval_seconds: uint32_t,
    pub device_interval_seconds: uint32_t,
    pub write_probe_enabled: bool,
    pub hardware_provider: [::core::ffi::c_char; 16],
    pub presence_interval_seconds: uint32_t,
    pub incident_retention_days: uint32_t,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct stream_config_t {
    pub camera_uuid: [::core::ffi::c_char; 37],
    pub location_uuid: [::core::ffi::c_char; 37],
    pub name: [::core::ffi::c_char; 256],
    pub url: [::core::ffi::c_char; 512],
    pub enabled: bool,
    pub width: ::core::ffi::c_int,
    pub height: ::core::ffi::c_int,
    pub fps: ::core::ffi::c_int,
    pub codec: [::core::ffi::c_char; 16],
    pub priority: ::core::ffi::c_int,
    pub record: bool,
    pub segment_duration: ::core::ffi::c_int,
    pub detection_based_recording: bool,
    pub detection_model: [::core::ffi::c_char; 512],
    pub detection_interval: ::core::ffi::c_int,
    pub detection_threshold: ::core::ffi::c_float,
    pub pre_detection_buffer: ::core::ffi::c_int,
    pub post_detection_buffer: ::core::ffi::c_int,
    pub detection_api_url: [::core::ffi::c_char; 512],
    pub detection_object_filter: [::core::ffi::c_char; 16],
    pub detection_object_filter_list: [::core::ffi::c_char; 256],
    pub streaming_enabled: bool,
    pub protocol: stream_protocol_t,
    pub record_audio: bool,
    pub audio_voice_enhancement: bool,
    pub onvif_username: [::core::ffi::c_char; 64],
    pub onvif_password: [::core::ffi::c_char; 64],
    pub onvif_profile: [::core::ffi::c_char; 64],
    pub onvif_port: ::core::ffi::c_int,
    pub onvif_discovery_enabled: bool,
    pub is_onvif: bool,
    pub backchannel_enabled: bool,
    pub retention_days: ::core::ffi::c_int,
    pub detection_retention_days: ::core::ffi::c_int,
    pub max_storage_mb: ::core::ffi::c_int,
    pub tier_critical_multiplier: ::core::ffi::c_double,
    pub tier_important_multiplier: ::core::ffi::c_double,
    pub tier_ephemeral_multiplier: ::core::ffi::c_double,
    pub storage_priority: ::core::ffi::c_int,
    pub ptz_enabled: bool,
    pub ptz_max_x: ::core::ffi::c_int,
    pub ptz_max_y: ::core::ffi::c_int,
    pub ptz_max_z: ::core::ffi::c_int,
    pub ptz_has_home: bool,
    pub record_on_schedule: bool,
    pub recording_schedule: [uint8_t; 168],
    pub detection_record_on_schedule: bool,
    pub detection_recording_schedule: [uint8_t; 168],
    pub tags: [::core::ffi::c_char; 256],
    pub admin_url: [::core::ffi::c_char; 512],
    pub privacy_mode: bool,
    pub motion_trigger_source: [::core::ffi::c_char; 256],
    pub go2rtc_source_override: [::core::ffi::c_char; 8192],
    pub sub_stream_url: [::core::ffi::c_char; 512],
    pub detection_url: [::core::ffi::c_char; 512],
    pub publish_url: [::core::ffi::c_char; 512],
    pub playback_transport: [::core::ffi::c_char; 24],
    pub eptz_config: [::core::ffi::c_char; 1024],
    pub observation_evidence_enabled: bool,
    pub observation_labels: [::core::ffi::c_char; 512],
    pub observation_max_age_days: ::core::ffi::c_int,
    pub observation_max_bytes: int64_t,
}
#[derive(Clone, Copy, PartialEq, Eq)]
#[repr(transparent)]
pub struct stream_protocol_t(pub ::core::ffi::c_uint);
impl stream_protocol_t {
    pub const STREAM_PROTOCOL_TCP: Self = Self(0);
    pub const STREAM_PROTOCOL_UDP: Self = Self(1);
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct selected_backup_t {
    pub name: *mut ::core::ffi::c_char,
    pub selected: stat,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct backup_cleanup_quarantine_t {
    pub fd: ::core::ffi::c_int,
    pub name: [::core::ffi::c_char; 64],
    pub identity: stat,
    pub identity_known: bool,
}
pub type scheduled_backup_cycle_fn = Option<
    unsafe extern "C" fn(
        Option<unsafe extern "C" fn() -> ::core::ffi::c_int>,
    ) -> ::core::ffi::c_int,
>;
pub const CLOCK_REALTIME: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
pub const CLOCK_MONOTONIC: ::core::ffi::c_int = 1 as ::core::ffi::c_int;
pub const ETIMEDOUT: ::core::ffi::c_int = 110 as ::core::ffi::c_int;
pub const SQLITE_OK: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
pub const SQLITE_BUSY: ::core::ffi::c_int = 5 as ::core::ffi::c_int;
pub const SQLITE_LOCKED: ::core::ffi::c_int = 6 as ::core::ffi::c_int;
pub const SQLITE_CORRUPT: ::core::ffi::c_int = 11 as ::core::ffi::c_int;
pub const SQLITE_NOTFOUND: ::core::ffi::c_int = 12 as ::core::ffi::c_int;
pub const SQLITE_NOTADB: ::core::ffi::c_int = 26 as ::core::ffi::c_int;
pub const SQLITE_ROW: ::core::ffi::c_int = 100 as ::core::ffi::c_int;
pub const SQLITE_DONE: ::core::ffi::c_int = 101 as ::core::ffi::c_int;
pub const SQLITE_OPEN_READONLY: ::core::ffi::c_int = 0x1 as ::core::ffi::c_int;
pub const SQLITE_OPEN_READWRITE: ::core::ffi::c_int = 0x2 as ::core::ffi::c_int;
pub const SQLITE_OPEN_NOMUTEX: ::core::ffi::c_int = 0x8000 as ::core::ffi::c_int;
pub const SQLITE_OPEN_FULLMUTEX: ::core::ffi::c_int = 0x10000 as ::core::ffi::c_int;
pub const SQLITE_OPEN_PRIVATECACHE: ::core::ffi::c_int = 0x40000 as ::core::ffi::c_int;
pub const SQLITE_FCNTL_PERSIST_WAL: ::core::ffi::c_int = 10 as ::core::ffi::c_int;
pub const SQLITE_CONFIG_PAGECACHE: ::core::ffi::c_int = 7 as ::core::ffi::c_int;
pub const SQLITE_CONFIG_MEMSTATUS: ::core::ffi::c_int = 9 as ::core::ffi::c_int;
pub const SQLITE_CHECKPOINT_FULL: ::core::ffi::c_int = 1 as ::core::ffi::c_int;
pub const PTHREAD_ONCE_INIT: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
pub const STDERR_FILENO: ::core::ffi::c_int = 2 as ::core::ffi::c_int;
pub const F_OK: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
pub const ENOENT: ::core::ffi::c_int = 2 as ::core::ffi::c_int;
pub const EINTR: ::core::ffi::c_int = 4 as ::core::ffi::c_int;
pub const EIO: ::core::ffi::c_int = 5 as ::core::ffi::c_int;
pub const EEXIST: ::core::ffi::c_int = 17 as ::core::ffi::c_int;
pub const __O_CLOEXEC: ::core::ffi::c_int = 0o2000000 as ::core::ffi::c_int;
pub const r#true: ::core::ffi::c_int = 1 as ::core::ffi::c_int;
pub const r#false: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
pub const INT_MAX: ::core::ffi::c_int = __INT_MAX__;
pub const O_RDONLY: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
pub const O_WRONLY: ::core::ffi::c_int = 0o1 as ::core::ffi::c_int;
pub const O_RDWR: ::core::ffi::c_int = 0o2 as ::core::ffi::c_int;
pub const O_CREAT: ::core::ffi::c_int = 0o100 as ::core::ffi::c_int;
pub const O_EXCL: ::core::ffi::c_int = 0o200 as ::core::ffi::c_int;
pub const O_NONBLOCK: ::core::ffi::c_int = 0o4000 as ::core::ffi::c_int;
pub const __O_DIRECTORY: ::core::ffi::c_int = 0o200000 as ::core::ffi::c_int;
pub const __O_NOFOLLOW: ::core::ffi::c_int = 0o400000 as ::core::ffi::c_int;
pub const __NR_renameat2: ::core::ffi::c_int = 316 as ::core::ffi::c_int;
pub const __O_PATH: ::core::ffi::c_int = 0o10000000 as ::core::ffi::c_int;
pub const O_DIRECTORY: ::core::ffi::c_int = __O_DIRECTORY;
pub const O_NOFOLLOW: ::core::ffi::c_int = __O_NOFOLLOW;
pub const O_CLOEXEC: ::core::ffi::c_int = __O_CLOEXEC;
pub const O_PATH: ::core::ffi::c_int = __O_PATH;
pub const AT_SYMLINK_NOFOLLOW: ::core::ffi::c_int = 0x100 as ::core::ffi::c_int;
pub const AT_REMOVEDIR: ::core::ffi::c_int = 0x200 as ::core::ffi::c_int;
pub const SYS_renameat2: ::core::ffi::c_int = __NR_renameat2;
pub const SIZE_MAX: ::core::ffi::c_ulong = 18446744073709551615 as ::core::ffi::c_ulong;
pub const DB_SCHEDULED_BACKUP_JOIN_TIMEOUT_MS: ::core::ffi::c_int =
    60 as ::core::ffi::c_int * 1000 as ::core::ffi::c_int;
pub const DB_STARTUP_CHECK_OFF: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
pub const DB_STARTUP_CHECK_FULL: ::core::ffi::c_int = 2 as ::core::ffi::c_int;
pub const LOG_COMPONENT: *const ::core::ffi::c_char = NULL as *const ::core::ffi::c_char;
pub const _log_stream_name: *const ::core::ffi::c_char = NULL as *const ::core::ffi::c_char;
static mut db: *mut sqlite3 = ::core::ptr::null_mut::<sqlite3>();
static mut db_mutex: pthread_mutex_t = pthread_mutex_t {
    __data: __pthread_mutex_s {
        __lock: 0,
        __count: 0,
        __owner: 0,
        __nusers: 0,
        __kind: 0,
        __spins: 0,
        __glibc_reserved: 0,
        __list: __pthread_list_t {
            __prev: ::core::ptr::null_mut::<__pthread_internal_list>(),
            __next: ::core::ptr::null_mut::<__pthread_internal_list>(),
        },
    },
};
static mut db_mutex_once: pthread_once_t = PTHREAD_ONCE_INIT;
unsafe extern "C" fn init_db_mutex() {
    let mut attr: pthread_mutexattr_t = pthread_mutexattr_t { __size: [0; 4] };
    if pthread_mutexattr_init(&raw mut attr) != 0 as ::core::ffi::c_int
        || pthread_mutexattr_settype(
            &raw mut attr,
            C2Rust_Unnamed_0::PTHREAD_MUTEX_RECURSIVE.0 as ::core::ffi::c_int,
        ) != 0 as ::core::ffi::c_int
        || pthread_mutex_init(&raw mut db_mutex, &raw mut attr) != 0 as ::core::ffi::c_int
    {
        abort();
    }
    pthread_mutexattr_destroy(&raw mut attr);
}
static mut db_file_path: [::core::ffi::c_char; 4096] = [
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
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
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
static mut db_backup_path: [::core::ffi::c_char; 4096] = [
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
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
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
static mut last_backup_time: time_t = 0 as time_t;
static mut last_scheduled_backup_finished: time_t = 0 as time_t;
static mut scheduled_backup_lock: pthread_mutex_t = pthread_mutex_t {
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
static mut scheduled_backup_cond: pthread_cond_t = pthread_cond_t {
    __data: __pthread_cond_s {
        __wseq: __atomic_wide_counter { __value64: 0 },
        __g1_start: __atomic_wide_counter { __value64: 0 },
        __g_size: [0; 2],
        __g1_orig_size: 0,
        __wrefs: 0,
        __g_signals: [0; 2],
        __unused_initialized_1: 0,
        __unused_initialized_2: 0,
    },
};
static mut scheduled_backup_cond_once: pthread_once_t = PTHREAD_ONCE_INIT;
static mut scheduled_backup_cond_clock: clockid_t = CLOCK_REALTIME;
static mut scheduled_backup_thread: pthread_t = 0;
static mut scheduled_backup_thread_joinable: bool = r#false != 0;
static mut scheduled_backup_in_flight: bool = r#false != 0;
static mut scheduled_backup_abandoned: bool = r#false != 0;
static mut scheduled_backup_draining: bool = r#false != 0;
static mut scheduled_backup_cycle_override: scheduled_backup_cycle_fn = None;
#[unsafe(no_mangle)]
pub unsafe extern "C" fn db_scheduled_backup_set_cycle_fn_for_testing(
    mut r#fn: scheduled_backup_cycle_fn,
) {
    scheduled_backup_cycle_override = r#fn;
}
static mut wal_mode_enabled: bool = r#false != 0;
static mut db_init_flags: ::core::ffi::c_uint = C2Rust_Unnamed_1::DB_INIT_DEFAULT.0;
unsafe extern "C" fn sync_path_if_exists(
    mut path: *const ::core::ffi::c_char,
) -> ::core::ffi::c_int {
    let mut fd: ::core::ffi::c_int = open(path, O_RDONLY);
    if fd < 0 as ::core::ffi::c_int {
        if *__errno_location() == ENOENT {
            return 0 as ::core::ffi::c_int;
        }
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Failed to open path for sync: %s (%s)\0".as_ptr() as *const ::core::ffi::c_char,
            path,
            strerror(*__errno_location()),
        );
        return -1 as ::core::ffi::c_int;
    }
    if fsync(fd) != 0 as ::core::ffi::c_int {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Failed to fsync path: %s (%s)\0".as_ptr() as *const ::core::ffi::c_char,
            path,
            strerror(*__errno_location()),
        );
        close(fd);
        return -1 as ::core::ffi::c_int;
    }
    close(fd);
    return 0 as ::core::ffi::c_int;
}
unsafe extern "C" fn sync_parent_directory(
    mut path: *const ::core::ffi::c_char,
) -> ::core::ffi::c_int {
    let mut path_copy: [::core::ffi::c_char; 4096] = [0; 4096];
    if snprintf(
        &raw mut path_copy as *mut ::core::ffi::c_char,
        ::core::mem::size_of::<[::core::ffi::c_char; 4096]>(),
        b"%s\0".as_ptr() as *const ::core::ffi::c_char,
        path,
    ) >= ::core::mem::size_of::<[::core::ffi::c_char; 4096]>() as ::core::ffi::c_int
    {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Path too long while syncing parent directory: %s\0".as_ptr()
                as *const ::core::ffi::c_char,
            path,
        );
        return -1 as ::core::ffi::c_int;
    }
    let mut dir_name: *mut ::core::ffi::c_char =
        dirname(&raw mut path_copy as *mut ::core::ffi::c_char);
    let mut dir_fd: ::core::ffi::c_int = open(dir_name, O_RDONLY | O_DIRECTORY);
    if dir_fd < 0 as ::core::ffi::c_int {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Failed to open parent directory for sync: %s (%s)\0".as_ptr()
                as *const ::core::ffi::c_char,
            dir_name,
            strerror(*__errno_location()),
        );
        return -1 as ::core::ffi::c_int;
    }
    if fsync(dir_fd) != 0 as ::core::ffi::c_int {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Failed to fsync parent directory: %s (%s)\0".as_ptr() as *const ::core::ffi::c_char,
            dir_name,
            strerror(*__errno_location()),
        );
        close(dir_fd);
        return -1 as ::core::ffi::c_int;
    }
    close(dir_fd);
    return 0 as ::core::ffi::c_int;
}
unsafe extern "C" fn get_backup_directory(
    mut backup_dir: *mut ::core::ffi::c_char,
    mut backup_dir_size: size_t,
) -> ::core::ffi::c_int {
    if snprintf(
        backup_dir,
        backup_dir_size,
        b"%s.backups\0".as_ptr() as *const ::core::ffi::c_char,
        &raw mut db_file_path as *mut ::core::ffi::c_char,
    ) >= backup_dir_size as ::core::ffi::c_int
    {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Backup directory path is too long for database %s\0".as_ptr()
                as *const ::core::ffi::c_char,
            &raw mut db_file_path as *mut ::core::ffi::c_char,
        );
        return -1 as ::core::ffi::c_int;
    }
    if mkdir_recursive(backup_dir) != 0 as ::core::ffi::c_int {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Failed to create backup directory: %s\0".as_ptr() as *const ::core::ffi::c_char,
            backup_dir,
        );
        return -1 as ::core::ffi::c_int;
    }
    let mut directory_fd: ::core::ffi::c_int =
        open(backup_dir, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if directory_fd < 0 as ::core::ffi::c_int {
        return -1 as ::core::ffi::c_int;
    }
    let mut private_result: ::core::ffi::c_int = fchmod(directory_fd, 0o700 as __mode_t);
    close(directory_fd);
    if private_result != 0 as ::core::ffi::c_int {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Cannot restrict database backup directory permissions\0".as_ptr()
                as *const ::core::ffi::c_char,
        );
        return -1 as ::core::ffi::c_int;
    }
    return 0 as ::core::ffi::c_int;
}
unsafe extern "C" fn build_timestamped_backup_path(
    mut backup_dir: *const ::core::ffi::c_char,
    mut backup_path: *mut ::core::ffi::c_char,
    mut backup_path_size: size_t,
) -> ::core::ffi::c_int {
    let mut now: time_t = time(::core::ptr::null_mut::<time_t>());
    let mut utc_tm: tm = tm {
        tm_sec: 0,
        tm_min: 0,
        tm_hour: 0,
        tm_mday: 0,
        tm_mon: 0,
        tm_year: 0,
        tm_wday: 0,
        tm_yday: 0,
        tm_isdst: 0,
        tm_gmtoff: 0,
        tm_zone: ::core::ptr::null::<::core::ffi::c_char>(),
    };
    let mut timestamp: [::core::ffi::c_char; 32] = [0; 32];
    if gmtime_r(&raw mut now, &raw mut utc_tm).is_null() {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Failed to format backup timestamp\0".as_ptr() as *const ::core::ffi::c_char,
        );
        return -1 as ::core::ffi::c_int;
    }
    if strftime(
        &raw mut timestamp as *mut ::core::ffi::c_char,
        ::core::mem::size_of::<[::core::ffi::c_char; 32]>(),
        b"%Y%m%dT%H%M%SZ\0".as_ptr() as *const ::core::ffi::c_char,
        &raw mut utc_tm,
    ) == 0 as size_t
    {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Failed to build backup timestamp string\0".as_ptr() as *const ::core::ffi::c_char,
        );
        return -1 as ::core::ffi::c_int;
    }
    let mut suffix: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
    while suffix < 100 as ::core::ffi::c_int {
        let mut written: ::core::ffi::c_int = if suffix == 0 as ::core::ffi::c_int {
            snprintf(
                backup_path,
                backup_path_size,
                b"%s/%s.sqlite3\0".as_ptr() as *const ::core::ffi::c_char,
                backup_dir,
                &raw mut timestamp as *mut ::core::ffi::c_char,
            )
        } else {
            snprintf(
                backup_path,
                backup_path_size,
                b"%s/%s-%d.sqlite3\0".as_ptr() as *const ::core::ffi::c_char,
                backup_dir,
                &raw mut timestamp as *mut ::core::ffi::c_char,
                suffix,
            )
        };
        if written < 0 as ::core::ffi::c_int || written >= backup_path_size as ::core::ffi::c_int {
            _log_message_ctx(
                log_level_t::LOG_LEVEL_ERROR,
                LOG_COMPONENT,
                _log_stream_name,
                b"Backup file path is too long for directory %s\0".as_ptr()
                    as *const ::core::ffi::c_char,
                backup_dir,
            );
            return -1 as ::core::ffi::c_int;
        }
        if access(backup_path, F_OK) != 0 as ::core::ffi::c_int {
            return 0 as ::core::ffi::c_int;
        }
        suffix += 1;
    }
    _log_message_ctx(
        log_level_t::LOG_LEVEL_ERROR,
        LOG_COMPONENT,
        _log_stream_name,
        b"Failed to generate a unique backup filename in %s\0".as_ptr()
            as *const ::core::ffi::c_char,
        backup_dir,
    );
    return -1 as ::core::ffi::c_int;
}
unsafe extern "C" fn has_suffix(
    mut value: *const ::core::ffi::c_char,
    mut suffix: *const ::core::ffi::c_char,
) -> bool {
    let mut value_len: size_t = strlen(value);
    let mut suffix_len: size_t = strlen(suffix);
    return value_len >= suffix_len
        && strcmp(
            value
                .offset(value_len as isize)
                .offset(-(suffix_len as isize)),
            suffix,
        ) == 0 as ::core::ffi::c_int;
}
unsafe extern "C" fn is_temporary_backup_artifact(mut name: *const ::core::ffi::c_char) -> bool {
    return has_suffix(
        name,
        b".sqlite3.tmp\0".as_ptr() as *const ::core::ffi::c_char,
    ) as ::core::ffi::c_int
        != 0
        || has_suffix(
            name,
            b".sqlite3.tmp-wal\0".as_ptr() as *const ::core::ffi::c_char,
        ) as ::core::ffi::c_int
            != 0
        || has_suffix(
            name,
            b".sqlite3.tmp-shm\0".as_ptr() as *const ::core::ffi::c_char,
        ) as ::core::ffi::c_int
            != 0
        || has_suffix(
            name,
            b".sqlite3.tmp-journal\0".as_ptr() as *const ::core::ffi::c_char,
        ) as ::core::ffi::c_int
            != 0;
}
unsafe extern "C" fn same_backup_inode(mut left: *const stat, mut right: *const stat) -> bool {
    return (*left).st_dev == (*right).st_dev && (*left).st_ino == (*right).st_ino;
}
unsafe extern "C" fn private_backup_directory(mut info: *const stat) -> bool {
    return (*info).st_mode & __S_IFMT as __mode_t == 0o40000 as __mode_t
        && (*info).st_uid == geteuid()
        && (*info).st_mode & 0o777 as __mode_t == 0o700 as __mode_t;
}
unsafe extern "C" fn report_backup_quarantine(
    mut backup_dir: *const ::core::ffi::c_char,
    mut quarantine: *const backup_cleanup_quarantine_t,
    mut name: *const ::core::ffi::c_char,
) {
    let mut actual: [::core::ffi::c_char; 4096] = [0; 4096];
    let mut descriptor: [::core::ffi::c_char; 64] = [0; 64];
    let mut length: ssize_t = -1 as ssize_t;
    if (*quarantine).fd >= 0 as ::core::ffi::c_int {
        snprintf(
            &raw mut descriptor as *mut ::core::ffi::c_char,
            ::core::mem::size_of::<[::core::ffi::c_char; 64]>(),
            b"/proc/self/fd/%d\0".as_ptr() as *const ::core::ffi::c_char,
            (*quarantine).fd,
        );
        length = readlink(
            &raw mut descriptor as *mut ::core::ffi::c_char,
            &raw mut actual as *mut ::core::ffi::c_char,
            ::core::mem::size_of::<[::core::ffi::c_char; 4096]>().wrapping_sub(1 as size_t),
        );
    }
    if length >= 0 as ssize_t {
        actual[length as usize] = '\0' as ::core::ffi::c_char;
        _log_message_ctx(
            log_level_t::LOG_LEVEL_WARN,
            LOG_COMPONENT,
            _log_stream_name,
            b"Retained backup cleanup quarantine: %s/%s\0".as_ptr() as *const ::core::ffi::c_char,
            &raw mut actual as *mut ::core::ffi::c_char,
            name,
        );
    } else {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_WARN,
            LOG_COMPONENT,
            _log_stream_name,
            b"Retained backup cleanup quarantine: %s/%s/%s (parent may have moved; directory device=%ju inode=%ju)\0"
                .as_ptr() as *const ::core::ffi::c_char,
            backup_dir,
            &raw const (*quarantine).name as *const ::core::ffi::c_char,
            name,
            (*quarantine).identity.st_dev as uintmax_t,
            (*quarantine).identity.st_ino as uintmax_t,
        );
    };
}
unsafe extern "C" fn finish_backup_quarantine(
    mut parent: ::core::ffi::c_int,
    mut backup_dir: *const ::core::ffi::c_char,
    mut quarantine: *mut backup_cleanup_quarantine_t,
    mut retained: bool,
    mut name: *const ::core::ffi::c_char,
) -> ::core::ffi::c_int {
    let mut result: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
    if (*quarantine).name[0usize] != 0 {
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
        if retained as ::core::ffi::c_int != 0
            || !(*quarantine).identity_known
            || fstatat(
                parent,
                &raw mut (*quarantine).name as *mut ::core::ffi::c_char,
                &raw mut current,
                AT_SYMLINK_NOFOLLOW,
            ) != 0 as ::core::ffi::c_int
            || !same_backup_inode(&raw mut current, &raw mut (*quarantine).identity)
            || !private_backup_directory(&raw mut current)
            || unlinkat(
                parent,
                &raw mut (*quarantine).name as *mut ::core::ffi::c_char,
                AT_REMOVEDIR,
            ) != 0 as ::core::ffi::c_int
        {
            report_backup_quarantine(backup_dir, quarantine, name);
            result = -1 as ::core::ffi::c_int;
        }
    }
    if (*quarantine).fd >= 0 as ::core::ffi::c_int {
        close((*quarantine).fd);
    }
    (*quarantine).fd = -1 as ::core::ffi::c_int;
    return result;
}
unsafe extern "C" fn create_backup_quarantine(
    mut parent: ::core::ffi::c_int,
    mut quarantine: *mut backup_cleanup_quarantine_t,
) -> ::core::ffi::c_int {
    memset(
        quarantine as *mut ::core::ffi::c_void,
        0 as ::core::ffi::c_int,
        ::core::mem::size_of::<backup_cleanup_quarantine_t>(),
    );
    (*quarantine).fd = -1 as ::core::ffi::c_int;
    let mut attempt: ::core::ffi::c_uint = 0 as ::core::ffi::c_uint;
    while attempt < 4 as ::core::ffi::c_uint {
        let mut uuid: [::core::ffi::c_char; 37] = [0; 37];
        if lightnvr_uuid_generate_v4(&raw mut uuid as *mut ::core::ffi::c_char)
            != 0 as ::core::ffi::c_int
        {
            return -1 as ::core::ffi::c_int;
        }
        snprintf(
            &raw mut (*quarantine).name as *mut ::core::ffi::c_char,
            ::core::mem::size_of::<[::core::ffi::c_char; 64]>(),
            b".cleanup-%s\0".as_ptr() as *const ::core::ffi::c_char,
            &raw mut uuid as *mut ::core::ffi::c_char,
        );
        if mkdirat(
            parent,
            &raw mut (*quarantine).name as *mut ::core::ffi::c_char,
            0o700 as __mode_t,
        ) == 0 as ::core::ffi::c_int
        {
            break;
        }
        (*quarantine).name[0usize] = '\0' as ::core::ffi::c_char;
        if *__errno_location() != EEXIST || attempt == 3 as ::core::ffi::c_uint {
            return -1 as ::core::ffi::c_int;
        }
        attempt = attempt.wrapping_add(1);
    }
    if fstatat(
        parent,
        &raw mut (*quarantine).name as *mut ::core::ffi::c_char,
        &raw mut (*quarantine).identity,
        AT_SYMLINK_NOFOLLOW,
    ) != 0 as ::core::ffi::c_int
    {
        return -1 as ::core::ffi::c_int;
    }
    (*quarantine).identity_known = r#true != 0;
    if !private_backup_directory(&raw mut (*quarantine).identity) {
        return -1 as ::core::ffi::c_int;
    }
    (*quarantine).fd = openat(
        parent,
        &raw mut (*quarantine).name as *mut ::core::ffi::c_char,
        O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC,
    );
    if (*quarantine).fd < 0 as ::core::ffi::c_int {
        return -1 as ::core::ffi::c_int;
    }
    let mut opened: stat = stat {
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
    if fstat((*quarantine).fd, &raw mut opened) != 0 as ::core::ffi::c_int
        || !private_backup_directory(&raw mut opened)
        || !same_backup_inode(&raw mut opened, &raw mut (*quarantine).identity)
    {
        return -1 as ::core::ffi::c_int;
    }
    return 0 as ::core::ffi::c_int;
}
unsafe extern "C" fn move_backup_noreplace(
    mut from: ::core::ffi::c_int,
    mut to: ::core::ffi::c_int,
    mut name: *const ::core::ffi::c_char,
) -> ::core::ffi::c_int {
    return syscall(
        SYS_renameat2 as ::core::ffi::c_long,
        from,
        name,
        to,
        name,
        1 as ::core::ffi::c_uint,
    ) as ::core::ffi::c_int;
}
unsafe extern "C" fn same_backup_snapshot(
    mut selected: *const stat,
    mut current: *const stat,
) -> bool {
    return (*current).st_mode & __S_IFMT as __mode_t == 0o100000 as __mode_t
        && same_backup_inode(selected, current) as ::core::ffi::c_int != 0
        && (*selected).st_size == (*current).st_size
        && (*selected).st_mtim.tv_sec == (*current).st_mtim.tv_sec
        && (*selected).st_mtim.tv_nsec == (*current).st_mtim.tv_nsec;
}
unsafe extern "C" fn remove_pinned_backup_entry(
    mut parent: ::core::ffi::c_int,
    mut backup_dir: *const ::core::ffi::c_char,
    mut name: *const ::core::ffi::c_char,
    mut candidate: ::core::ffi::c_int,
    mut selected: *const stat,
    mut missing_ok: bool,
) -> ::core::ffi::c_int {
    let mut pinned: stat = stat {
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
    if fstat(candidate, &raw mut pinned) != 0 as ::core::ffi::c_int
        || !same_backup_snapshot(selected, &raw mut pinned)
    {
        return -1 as ::core::ffi::c_int;
    }
    let mut quarantine: backup_cleanup_quarantine_t = backup_cleanup_quarantine_t {
        fd: 0,
        name: [0; 64],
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
        identity_known: false,
    };
    if create_backup_quarantine(parent, &raw mut quarantine) != 0 as ::core::ffi::c_int {
        finish_backup_quarantine(parent, backup_dir, &raw mut quarantine, r#false != 0, name);
        return -1 as ::core::ffi::c_int;
    }
    let mut result: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
    let mut retained: bool = r#false != 0;
    if move_backup_noreplace(parent, quarantine.fd, name) != 0 as ::core::ffi::c_int {
        result = if missing_ok as ::core::ffi::c_int != 0 && *__errno_location() == ENOENT {
            0 as ::core::ffi::c_int
        } else {
            -1 as ::core::ffi::c_int
        };
    } else {
        let mut moved: stat = stat {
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
        let mut unchanged: bool = fstatat(quarantine.fd, name, &raw mut moved, AT_SYMLINK_NOFOLLOW)
            == 0 as ::core::ffi::c_int
            && same_backup_snapshot(selected, &raw mut moved) as ::core::ffi::c_int != 0;
        if unchanged as ::core::ffi::c_int != 0
            && unlinkat(quarantine.fd, name, 0 as ::core::ffi::c_int) == 0 as ::core::ffi::c_int
        {
            _log_message_ctx(
                log_level_t::LOG_LEVEL_INFO,
                LOG_COMPONENT,
                _log_stream_name,
                b"Removed inspected database backup: %s/%s\0".as_ptr()
                    as *const ::core::ffi::c_char,
                backup_dir,
                name,
            );
        } else {
            result = -1 as ::core::ffi::c_int;
            _log_message_ctx(
                log_level_t::LOG_LEVEL_WARN,
                LOG_COMPONENT,
                _log_stream_name,
                b"Backup changed or could not be removed; restoring %s/%s\0".as_ptr()
                    as *const ::core::ffi::c_char,
                backup_dir,
                name,
            );
            if move_backup_noreplace(quarantine.fd, parent, name) != 0 as ::core::ffi::c_int {
                retained = r#true != 0;
                _log_message_ctx(
                    log_level_t::LOG_LEVEL_WARN,
                    LOG_COMPONENT,
                    _log_stream_name,
                    b"Cannot restore quarantined backup without overwriting: %s\0".as_ptr()
                        as *const ::core::ffi::c_char,
                    strerror(*__errno_location()),
                );
            }
        }
    }
    if finish_backup_quarantine(parent, backup_dir, &raw mut quarantine, retained, name)
        != 0 as ::core::ffi::c_int
    {
        result = -1 as ::core::ffi::c_int;
    }
    return result;
}
unsafe extern "C" fn cleanup_stale_backup_entry(
    mut parent: ::core::ffi::c_int,
    mut backup_dir: *const ::core::ffi::c_char,
    mut name: *const ::core::ffi::c_char,
) -> ::core::ffi::c_int {
    let mut candidate: ::core::ffi::c_int = openat(parent, name, O_PATH | O_NOFOLLOW | O_CLOEXEC);
    if candidate < 0 as ::core::ffi::c_int {
        return if *__errno_location() == ENOENT {
            0 as ::core::ffi::c_int
        } else {
            -1 as ::core::ffi::c_int
        };
    }
    let mut inspected: stat = stat {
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
    if fstat(candidate, &raw mut inspected) != 0 as ::core::ffi::c_int {
        close(candidate);
        return -1 as ::core::ffi::c_int;
    }
    let mut result: ::core::ffi::c_int =
        if inspected.st_mode & __S_IFMT as __mode_t == 0o100000 as __mode_t {
            remove_pinned_backup_entry(
                parent,
                backup_dir,
                name,
                candidate,
                &raw mut inspected,
                r#true != 0,
            )
        } else {
            0 as ::core::ffi::c_int
        };
    close(candidate);
    return result;
}
unsafe extern "C" fn cleanup_stale_backup_artifacts(
    mut backup_dir: *const ::core::ffi::c_char,
) -> ::core::ffi::c_int {
    let mut dfd: ::core::ffi::c_int = open(backup_dir, O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if dfd < 0 as ::core::ffi::c_int {
        return if *__errno_location() == ENOENT {
            0 as ::core::ffi::c_int
        } else {
            -1 as ::core::ffi::c_int
        };
    }
    let mut dir_st: stat = stat {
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
    if fstat(dfd, &raw mut dir_st) != 0 as ::core::ffi::c_int
        || !(dir_st.st_mode & __S_IFMT as __mode_t == 0o40000 as __mode_t)
        || dir_st.st_uid != geteuid()
        || dir_st.st_mode & 0o77 as __mode_t != 0 as __mode_t
    {
        close(dfd);
        return -1 as ::core::ffi::c_int;
    }
    let mut dir: *mut DIR = fdopendir(dfd);
    if dir.is_null() {
        close(dfd);
        return -1 as ::core::ffi::c_int;
    }
    let mut result: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
    let mut parent: ::core::ffi::c_int = dirfd(dir);
    if parent < 0 as ::core::ffi::c_int {
        closedir(dir);
        return -1 as ::core::ffi::c_int;
    }
    let mut entry: *mut dirent = ::core::ptr::null_mut::<dirent>();
    loop {
        *__errno_location() = 0 as ::core::ffi::c_int;
        entry = readdir(dir);
        if entry.is_null() {
            if *__errno_location() != 0 as ::core::ffi::c_int {
                _log_message_ctx(
                    log_level_t::LOG_LEVEL_WARN,
                    LOG_COMPONENT,
                    _log_stream_name,
                    b"Failed to enumerate backup directory %s (%s)\0".as_ptr()
                        as *const ::core::ffi::c_char,
                    backup_dir,
                    strerror(*__errno_location()),
                );
                result = -1 as ::core::ffi::c_int;
            }
            break;
        } else {
            if !(is_temporary_backup_artifact(&raw mut (*entry).d_name as *mut ::core::ffi::c_char)
                as ::core::ffi::c_int
                != 0
                && cleanup_stale_backup_entry(
                    parent,
                    backup_dir,
                    &raw mut (*entry).d_name as *mut ::core::ffi::c_char,
                ) != 0 as ::core::ffi::c_int)
            {
                continue;
            }
            _log_message_ctx(
                log_level_t::LOG_LEVEL_WARN,
                LOG_COMPONENT,
                _log_stream_name,
                b"Incomplete stale backup cleanup: %s/%s\0".as_ptr() as *const ::core::ffi::c_char,
                backup_dir,
                &raw mut (*entry).d_name as *mut ::core::ffi::c_char,
            );
            result = -1 as ::core::ffi::c_int;
            break;
        }
    }
    if closedir(dir) != 0 as ::core::ffi::c_int {
        result = -1 as ::core::ffi::c_int;
    }
    return result;
}
unsafe extern "C" fn copy_file_contents(
    mut source_path: *const ::core::ffi::c_char,
    mut dest_path: *const ::core::ffi::c_char,
) -> ::core::ffi::c_int {
    let mut src_fd: ::core::ffi::c_int = -1 as ::core::ffi::c_int;
    let mut dst_fd: ::core::ffi::c_int = -1 as ::core::ffi::c_int;
    let mut buffer: [::core::ffi::c_char; 8192] = [0; 8192];
    src_fd = open(source_path, O_RDONLY);
    if src_fd < 0 as ::core::ffi::c_int {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Failed to open source file for copy: %s (%s)\0".as_ptr()
                as *const ::core::ffi::c_char,
            source_path,
            strerror(*__errno_location()),
        );
        return -1 as ::core::ffi::c_int;
    }
    dst_fd = open(
        dest_path,
        O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW,
        0o600 as ::core::ffi::c_int,
    );
    if dst_fd < 0 as ::core::ffi::c_int {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Failed to open destination file for copy: %s (%s)\0".as_ptr()
                as *const ::core::ffi::c_char,
            dest_path,
            strerror(*__errno_location()),
        );
        close(src_fd);
        return -1 as ::core::ffi::c_int;
    }
    loop {
        let mut bytes_read: ssize_t = read(
            src_fd,
            &raw mut buffer as *mut ::core::ffi::c_char as *mut ::core::ffi::c_void,
            ::core::mem::size_of::<[::core::ffi::c_char; 8192]>(),
        );
        if bytes_read == 0 as ssize_t {
            break;
        }
        if bytes_read < 0 as ssize_t {
            if *__errno_location() == EINTR {
                continue;
            }
            _log_message_ctx(
                log_level_t::LOG_LEVEL_ERROR,
                LOG_COMPONENT,
                _log_stream_name,
                b"Failed to read source file during copy: %s (%s)\0".as_ptr()
                    as *const ::core::ffi::c_char,
                source_path,
                strerror(*__errno_location()),
            );
            close(src_fd);
            close(dst_fd);
            return -1 as ::core::ffi::c_int;
        } else {
            let mut total_written: ssize_t = 0 as ssize_t;
            while total_written < bytes_read {
                let mut bytes_written: ssize_t = write(
                    dst_fd,
                    (&raw mut buffer as *mut ::core::ffi::c_char).offset(total_written as isize)
                        as *const ::core::ffi::c_void,
                    (bytes_read - total_written) as size_t,
                );
                if bytes_written <= 0 as ssize_t {
                    if bytes_written < 0 as ssize_t && *__errno_location() == EINTR {
                        continue;
                    }
                    if bytes_written == 0 as ssize_t {
                        *__errno_location() = EIO;
                    }
                    _log_message_ctx(
                        log_level_t::LOG_LEVEL_ERROR,
                        LOG_COMPONENT,
                        _log_stream_name,
                        b"Failed to write destination file during copy: %s (%s)\0".as_ptr()
                            as *const ::core::ffi::c_char,
                        dest_path,
                        strerror(*__errno_location()),
                    );
                    close(src_fd);
                    close(dst_fd);
                    return -1 as ::core::ffi::c_int;
                } else {
                    total_written += bytes_written;
                }
            }
        }
    }
    close(src_fd);
    close(dst_fd);
    return 0 as ::core::ffi::c_int;
}
unsafe extern "C" fn refresh_latest_backup(
    mut timestamped_backup_path: *const ::core::ffi::c_char,
) -> ::core::ffi::c_int {
    let mut temp_latest_path: [::core::ffi::c_char; 4096] = [0; 4096];
    if snprintf(
        &raw mut temp_latest_path as *mut ::core::ffi::c_char,
        ::core::mem::size_of::<[::core::ffi::c_char; 4096]>(),
        b"%s.tmp\0".as_ptr() as *const ::core::ffi::c_char,
        &raw mut db_backup_path as *mut ::core::ffi::c_char,
    ) >= ::core::mem::size_of::<[::core::ffi::c_char; 4096]>() as ::core::ffi::c_int
    {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Latest backup temp path is too long: %s\0".as_ptr() as *const ::core::ffi::c_char,
            &raw mut db_backup_path as *mut ::core::ffi::c_char,
        );
        return -1 as ::core::ffi::c_int;
    }
    unlink(&raw mut temp_latest_path as *mut ::core::ffi::c_char);
    if link(
        timestamped_backup_path,
        &raw mut temp_latest_path as *mut ::core::ffi::c_char,
    ) != 0 as ::core::ffi::c_int
    {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_WARN,
            LOG_COMPONENT,
            _log_stream_name,
            b"Failed to hard-link latest backup, falling back to copy: %s\0".as_ptr()
                as *const ::core::ffi::c_char,
            strerror(*__errno_location()),
        );
        if copy_file_contents(
            timestamped_backup_path,
            &raw mut temp_latest_path as *mut ::core::ffi::c_char,
        ) != 0 as ::core::ffi::c_int
        {
            unlink(&raw mut temp_latest_path as *mut ::core::ffi::c_char);
            return -1 as ::core::ffi::c_int;
        }
        if sync_path_if_exists(&raw mut temp_latest_path as *mut ::core::ffi::c_char)
            != 0 as ::core::ffi::c_int
        {
            _log_message_ctx(
                log_level_t::LOG_LEVEL_ERROR,
                LOG_COMPONENT,
                _log_stream_name,
                b"Failed to sync temporary latest backup before publish: %s\0".as_ptr()
                    as *const ::core::ffi::c_char,
                &raw mut temp_latest_path as *mut ::core::ffi::c_char,
            );
            unlink(&raw mut temp_latest_path as *mut ::core::ffi::c_char);
            return -1 as ::core::ffi::c_int;
        }
    }
    if rename(
        &raw mut temp_latest_path as *mut ::core::ffi::c_char,
        &raw mut db_backup_path as *mut ::core::ffi::c_char,
    ) != 0 as ::core::ffi::c_int
    {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Failed to publish latest backup %s -> %s: %s\0".as_ptr()
                as *const ::core::ffi::c_char,
            &raw mut temp_latest_path as *mut ::core::ffi::c_char,
            &raw mut db_backup_path as *mut ::core::ffi::c_char,
            strerror(*__errno_location()),
        );
        unlink(&raw mut temp_latest_path as *mut ::core::ffi::c_char);
        return -1 as ::core::ffi::c_int;
    }
    if sync_path_if_exists(&raw mut db_backup_path as *mut ::core::ffi::c_char)
        != 0 as ::core::ffi::c_int
        || sync_parent_directory(&raw mut db_backup_path as *mut ::core::ffi::c_char)
            != 0 as ::core::ffi::c_int
    {
        return -1 as ::core::ffi::c_int;
    }
    return 0 as ::core::ffi::c_int;
}
unsafe extern "C" fn parse_backup_name_components(
    mut name: *const ::core::ffi::c_char,
    mut ts_start: *mut *const ::core::ffi::c_char,
    mut ts_len: *mut size_t,
    mut suffix: *mut ::core::ffi::c_ulong,
) -> ::core::ffi::c_int {
    static mut ext: [::core::ffi::c_char; 9] =
        unsafe { ::core::mem::transmute::<[u8; 9], [::core::ffi::c_char; 9]>(*b".sqlite3\0") };
    let mut ext_len: size_t =
        ::core::mem::size_of::<[::core::ffi::c_char; 9]>().wrapping_sub(1 as size_t);
    let mut len: size_t = 0;
    let mut dot: *const ::core::ffi::c_char = ::core::ptr::null::<::core::ffi::c_char>();
    let mut suffix_start: *const ::core::ffi::c_char = ::core::ptr::null::<::core::ffi::c_char>();
    let mut endptr: *mut ::core::ffi::c_char = ::core::ptr::null_mut::<::core::ffi::c_char>();
    let mut parsed_suffix: ::core::ffi::c_ulong = 0 as ::core::ffi::c_ulong;
    if name.is_null() || ts_start.is_null() || ts_len.is_null() || suffix.is_null() {
        return -1 as ::core::ffi::c_int;
    }
    len = strlen(name);
    if len < (16 as size_t).wrapping_add(ext_len) {
        return -1 as ::core::ffi::c_int;
    }
    dot = name.offset(len.wrapping_sub(ext_len) as isize);
    if strcmp(dot, &raw const ext as *const ::core::ffi::c_char) != 0 as ::core::ffi::c_int {
        return -1 as ::core::ffi::c_int;
    }
    let mut i: size_t = 0 as size_t;
    while i < 16 as size_t {
        if i == 8 as size_t || i == 15 as size_t {
            if *name.offset(i as isize) as ::core::ffi::c_int
                != if i == 8 as size_t {
                    'T' as ::core::ffi::c_int
                } else {
                    'Z' as ::core::ffi::c_int
                }
            {
                return -1 as ::core::ffi::c_int;
            }
        } else if (*name.offset(i as isize) as ::core::ffi::c_int) < '0' as ::core::ffi::c_int
            || *name.offset(i as isize) as ::core::ffi::c_int > '9' as ::core::ffi::c_int
        {
            return -1 as ::core::ffi::c_int;
        }
        i = i.wrapping_add(1);
    }
    suffix_start = name.offset(16 as ::core::ffi::c_int as isize);
    if suffix_start != dot {
        if *suffix_start as ::core::ffi::c_int != '-' as ::core::ffi::c_int
            || suffix_start.offset(1 as ::core::ffi::c_int as isize) == dot
        {
            return -1 as ::core::ffi::c_int;
        }
        let mut p: *const ::core::ffi::c_char =
            suffix_start.offset(1 as ::core::ffi::c_int as isize);
        while p < dot {
            if (*p as ::core::ffi::c_int) < '0' as ::core::ffi::c_int
                || *p as ::core::ffi::c_int > '9' as ::core::ffi::c_int
            {
                return -1 as ::core::ffi::c_int;
            }
            p = p.offset(1);
        }
        *__errno_location() = 0 as ::core::ffi::c_int;
        parsed_suffix = strtoul(
            suffix_start.offset(1 as ::core::ffi::c_int as isize),
            &raw mut endptr,
            10 as ::core::ffi::c_int,
        );
        if *__errno_location() != 0 as ::core::ffi::c_int
            || endptr != dot as *mut ::core::ffi::c_char
        {
            return -1 as ::core::ffi::c_int;
        }
    }
    *ts_start = name;
    *ts_len = 16 as size_t;
    *suffix = parsed_suffix;
    return 0 as ::core::ffi::c_int;
}
unsafe extern "C" fn compare_selected_backups(
    mut lhs: *const ::core::ffi::c_void,
    mut rhs: *const ::core::ffi::c_void,
) -> ::core::ffi::c_int {
    let mut left: *const selected_backup_t = lhs as *const selected_backup_t;
    let mut right: *const selected_backup_t = rhs as *const selected_backup_t;
    let mut left_ts: *const ::core::ffi::c_char = ::core::ptr::null::<::core::ffi::c_char>();
    let mut right_ts: *const ::core::ffi::c_char = ::core::ptr::null::<::core::ffi::c_char>();
    let mut left_ts_len: size_t = 0 as size_t;
    let mut right_ts_len: size_t = 0 as size_t;
    let mut left_suffix: ::core::ffi::c_ulong = 0 as ::core::ffi::c_ulong;
    let mut right_suffix: ::core::ffi::c_ulong = 0 as ::core::ffi::c_ulong;
    let mut min_len: size_t = 0;
    let mut cmp: ::core::ffi::c_int = 0;
    let mut left_generated: bool = parse_backup_name_components(
        (*left).name,
        &raw mut left_ts,
        &raw mut left_ts_len,
        &raw mut left_suffix,
    ) == 0 as ::core::ffi::c_int;
    let mut right_generated: bool = parse_backup_name_components(
        (*right).name,
        &raw mut right_ts,
        &raw mut right_ts_len,
        &raw mut right_suffix,
    ) == 0 as ::core::ffi::c_int;
    if left_generated as ::core::ffi::c_int != right_generated as ::core::ffi::c_int {
        return if left_generated as ::core::ffi::c_int != 0 {
            1 as ::core::ffi::c_int
        } else {
            -1 as ::core::ffi::c_int
        };
    }
    if !left_generated {
        return strcmp((*left).name, (*right).name);
    }
    min_len = if left_ts_len < right_ts_len {
        left_ts_len
    } else {
        right_ts_len
    };
    cmp = strncmp(left_ts, right_ts, min_len);
    if cmp != 0 as ::core::ffi::c_int {
        return cmp;
    }
    if left_ts_len != right_ts_len {
        return if left_ts_len < right_ts_len {
            -1 as ::core::ffi::c_int
        } else {
            1 as ::core::ffi::c_int
        };
    }
    if left_suffix < right_suffix {
        return -1 as ::core::ffi::c_int;
    }
    if left_suffix > right_suffix {
        return 1 as ::core::ffi::c_int;
    }
    return strcmp((*left).name, (*right).name);
}
unsafe extern "C" fn prune_timestamped_backups(
    mut backup_dir: *const ::core::ffi::c_char,
    mut retention_count: ::core::ffi::c_int,
) -> ::core::ffi::c_int {
    let mut dir: *mut DIR = opendir(backup_dir);
    if dir.is_null() {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Failed to open backup directory for pruning: %s (%s)\0".as_ptr()
                as *const ::core::ffi::c_char,
            backup_dir,
            strerror(*__errno_location()),
        );
        return -1 as ::core::ffi::c_int;
    }
    let mut parent: ::core::ffi::c_int = dirfd(dir);
    if parent < 0 as ::core::ffi::c_int {
        closedir(dir);
        return -1 as ::core::ffi::c_int;
    }
    let mut backups: *mut selected_backup_t = ::core::ptr::null_mut::<selected_backup_t>();
    let mut backup_count: size_t = 0 as size_t;
    let mut backup_capacity: size_t = 0 as size_t;
    let mut result: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
    loop {
        *__errno_location() = 0 as ::core::ffi::c_int;
        let mut entry: *mut dirent = readdir(dir);
        if entry.is_null() {
            if *__errno_location() != 0 as ::core::ffi::c_int {
                result = -1 as ::core::ffi::c_int;
            }
            break;
        } else {
            if (*entry).d_name[0usize] as ::core::ffi::c_int == '.' as ::core::ffi::c_int
                || !has_suffix(
                    &raw mut (*entry).d_name as *mut ::core::ffi::c_char,
                    b".sqlite3\0".as_ptr() as *const ::core::ffi::c_char,
                )
            {
                continue;
            }
            let mut candidate: ::core::ffi::c_int = openat(
                parent,
                &raw mut (*entry).d_name as *mut ::core::ffi::c_char,
                O_PATH | O_NOFOLLOW | O_CLOEXEC,
            );
            if candidate < 0 as ::core::ffi::c_int {
                result = -1 as ::core::ffi::c_int;
                break;
            } else {
                let mut selected: stat = stat {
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
                if fstat(candidate, &raw mut selected) != 0 as ::core::ffi::c_int {
                    close(candidate);
                    result = -1 as ::core::ffi::c_int;
                    break;
                } else if !(selected.st_mode & __S_IFMT as __mode_t == 0o100000 as __mode_t) {
                    close(candidate);
                } else {
                    close(candidate);
                    if backup_count == backup_capacity {
                        if backup_capacity > (SIZE_MAX as size_t).wrapping_div(2 as size_t) {
                            result = -1 as ::core::ffi::c_int;
                            break;
                        } else {
                            let mut capacity: size_t = if backup_capacity != 0 {
                                backup_capacity.wrapping_mul(2 as size_t)
                            } else {
                                8 as size_t
                            };
                            if capacity
                                > (SIZE_MAX as usize)
                                    .wrapping_div(::core::mem::size_of::<selected_backup_t>())
                            {
                                result = -1 as ::core::ffi::c_int;
                                break;
                            } else {
                                let mut grown: *mut selected_backup_t = realloc(
                                    backups as *mut ::core::ffi::c_void,
                                    capacity
                                        .wrapping_mul(::core::mem::size_of::<selected_backup_t>()),
                                )
                                    as *mut selected_backup_t;
                                if grown.is_null() {
                                    result = -1 as ::core::ffi::c_int;
                                    break;
                                } else {
                                    backups = grown;
                                    backup_capacity = capacity;
                                }
                            }
                        }
                    }
                    let mut name: *mut ::core::ffi::c_char =
                        strdup(&raw mut (*entry).d_name as *mut ::core::ffi::c_char);
                    if name.is_null() {
                        result = -1 as ::core::ffi::c_int;
                        break;
                    } else {
                        let c2rust_fresh0 = backup_count;
                        backup_count = backup_count.wrapping_add(1);
                        *backups.offset(c2rust_fresh0 as isize) = selected_backup_t {
                            name: name,
                            selected: selected,
                        };
                    }
                }
            }
        }
    }
    if result == 0 as ::core::ffi::c_int && backup_count > 1 as size_t {
        qsort(
            backups as *mut ::core::ffi::c_void,
            backup_count,
            ::core::mem::size_of::<selected_backup_t>(),
            Some(
                compare_selected_backups
                    as unsafe extern "C" fn(
                        *const ::core::ffi::c_void,
                        *const ::core::ffi::c_void,
                    ) -> ::core::ffi::c_int,
            ),
        );
        let mut i: size_t = 1 as size_t;
        while i < backup_count {
            if strcmp(
                (*backups.offset(i.wrapping_sub(1 as size_t) as isize)).name,
                (*backups.offset(i as isize)).name,
            ) == 0 as ::core::ffi::c_int
            {
                result = -1 as ::core::ffi::c_int;
                break;
            } else {
                i = i.wrapping_add(1);
            }
        }
    }
    if result == 0 as ::core::ffi::c_int && backup_count > retention_count as size_t {
        let mut remove_count: size_t = backup_count.wrapping_sub(retention_count as size_t);
        let mut i_0: size_t = 0 as size_t;
        while i_0 < remove_count {
            let mut candidate_0: ::core::ffi::c_int = openat(
                parent,
                (*backups.offset(i_0 as isize)).name,
                O_PATH | O_NOFOLLOW | O_CLOEXEC,
            );
            if candidate_0 < 0 as ::core::ffi::c_int {
                result = -1 as ::core::ffi::c_int;
                break;
            } else if remove_pinned_backup_entry(
                parent,
                backup_dir,
                (*backups.offset(i_0 as isize)).name,
                candidate_0,
                &raw mut (*backups.offset(i_0 as isize)).selected,
                r#false != 0,
            ) != 0 as ::core::ffi::c_int
            {
                close(candidate_0);
                result = -1 as ::core::ffi::c_int;
                break;
            } else {
                close(candidate_0);
                i_0 = i_0.wrapping_add(1);
            }
        }
    }
    let mut i_1: size_t = 0 as size_t;
    while i_1 < backup_count {
        free((*backups.offset(i_1 as isize)).name as *mut ::core::ffi::c_void);
        i_1 = i_1.wrapping_add(1);
    }
    free(backups as *mut ::core::ffi::c_void);
    if closedir(dir) != 0 as ::core::ffi::c_int {
        result = -1 as ::core::ffi::c_int;
    }
    if result != 0 as ::core::ffi::c_int {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_WARN,
            LOG_COMPONENT,
            _log_stream_name,
            b"Incomplete published backup retention: %s\0".as_ptr() as *const ::core::ffi::c_char,
            backup_dir,
        );
    }
    return result;
}
unsafe extern "C" fn run_post_backup_script(
    mut backup_path: *const ::core::ffi::c_char,
    mut backup_dir: *const ::core::ffi::c_char,
) -> ::core::ffi::c_int {
    if g_config.db_post_backup_script[0usize] as ::core::ffi::c_int == '\0' as ::core::ffi::c_int {
        return 0 as ::core::ffi::c_int;
    }
    _log_message_ctx(
        log_level_t::LOG_LEVEL_INFO,
        LOG_COMPONENT,
        _log_stream_name,
        b"Running post-backup script: %s\0".as_ptr() as *const ::core::ffi::c_char,
        &raw mut g_config.db_post_backup_script as *mut ::core::ffi::c_char,
    );
    let mut pid: pid_t = fork();
    if pid < 0 as ::core::ffi::c_int {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Failed to fork post-backup script process: %s\0".as_ptr()
                as *const ::core::ffi::c_char,
            strerror(*__errno_location()),
        );
        return -1 as ::core::ffi::c_int;
    }
    if pid == 0 as ::core::ffi::c_int {
        let mut argv: [*const ::core::ffi::c_char; 5] = [
            &raw mut g_config.db_post_backup_script as *mut ::core::ffi::c_char
                as *const ::core::ffi::c_char,
            backup_path,
            &raw mut db_file_path as *mut ::core::ffi::c_char as *const ::core::ffi::c_char,
            backup_dir,
            ::core::ptr::null::<::core::ffi::c_char>(),
        ];
        execv(
            &raw mut g_config.db_post_backup_script as *mut ::core::ffi::c_char,
            &raw mut argv as *mut *const ::core::ffi::c_char as *const *mut ::core::ffi::c_char,
        );
        static mut msg: [::core::ffi::c_char; 38] = unsafe {
            ::core::mem::transmute::<[u8; 38], [::core::ffi::c_char; 38]>(
                *b"Failed to execute post-backup script\n\0",
            )
        };
        write(
            STDERR_FILENO,
            &raw const msg as *const ::core::ffi::c_char as *const ::core::ffi::c_void,
            ::core::mem::size_of::<[::core::ffi::c_char; 38]>().wrapping_sub(1 as size_t),
        );
        _exit(127 as ::core::ffi::c_int);
    }
    let mut status: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
    while waitpid(pid, &raw mut status, 0 as ::core::ffi::c_int) < 0 as ::core::ffi::c_int {
        if *__errno_location() != EINTR {
            _log_message_ctx(
                log_level_t::LOG_LEVEL_ERROR,
                LOG_COMPONENT,
                _log_stream_name,
                b"waitpid failed for post-backup script: %s\0".as_ptr()
                    as *const ::core::ffi::c_char,
                strerror(*__errno_location()),
            );
            return -1 as ::core::ffi::c_int;
        }
    }
    if status & 0x7f as ::core::ffi::c_int == 0 as ::core::ffi::c_int
        && (status & 0xff00 as ::core::ffi::c_int) >> 8 as ::core::ffi::c_int
            == 0 as ::core::ffi::c_int
    {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_INFO,
            LOG_COMPONENT,
            _log_stream_name,
            b"Post-backup script completed successfully\0".as_ptr() as *const ::core::ffi::c_char,
        );
        return 0 as ::core::ffi::c_int;
    }
    if status & 0x7f as ::core::ffi::c_int == 0 as ::core::ffi::c_int {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Post-backup script failed with exit code %d\0".as_ptr() as *const ::core::ffi::c_char,
            (status & 0xff00 as ::core::ffi::c_int) >> 8 as ::core::ffi::c_int,
        );
    } else if ((status & 0x7f as ::core::ffi::c_int) + 1 as ::core::ffi::c_int)
        as ::core::ffi::c_schar as ::core::ffi::c_int
        >> 1 as ::core::ffi::c_int
        > 0 as ::core::ffi::c_int
    {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Post-backup script terminated by signal %d\0".as_ptr() as *const ::core::ffi::c_char,
            status & 0x7f as ::core::ffi::c_int,
        );
    } else {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Post-backup script did not complete successfully\0".as_ptr()
                as *const ::core::ffi::c_char,
        );
    }
    return -1 as ::core::ffi::c_int;
}
unsafe extern "C" fn perform_database_backup_cycle(
    mut reason: *const ::core::ffi::c_char,
    mut run_post_backup_hook: bool,
    mut abortable: bool,
) -> ::core::ffi::c_int {
    let mut backup_dir: [::core::ffi::c_char; 4096] = [0; 4096];
    let mut timestamped_backup_path: [::core::ffi::c_char; 4096] = [0; 4096];
    if db.is_null() || db_file_path[0usize] as ::core::ffi::c_int == '\0' as ::core::ffi::c_int {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Database not initialized, cannot create %s backup\0".as_ptr()
                as *const ::core::ffi::c_char,
            reason,
        );
        return -1 as ::core::ffi::c_int;
    }
    _log_message_ctx(
        log_level_t::LOG_LEVEL_INFO,
        LOG_COMPONENT,
        _log_stream_name,
        b"Starting %s database backup cycle\0".as_ptr() as *const ::core::ffi::c_char,
        reason,
    );
    if get_backup_directory(
        &raw mut backup_dir as *mut ::core::ffi::c_char,
        ::core::mem::size_of::<[::core::ffi::c_char; 4096]>(),
    ) != 0 as ::core::ffi::c_int
    {
        return -1 as ::core::ffi::c_int;
    }
    if build_timestamped_backup_path(
        &raw mut backup_dir as *mut ::core::ffi::c_char,
        &raw mut timestamped_backup_path as *mut ::core::ffi::c_char,
        ::core::mem::size_of::<[::core::ffi::c_char; 4096]>(),
    ) != 0 as ::core::ffi::c_int
    {
        return -1 as ::core::ffi::c_int;
    }
    if backup_database(
        &raw mut db_file_path as *mut ::core::ffi::c_char,
        &raw mut timestamped_backup_path as *mut ::core::ffi::c_char,
        abortable,
    ) != 0 as ::core::ffi::c_int
    {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Failed to create %s database backup\0".as_ptr() as *const ::core::ffi::c_char,
            reason,
        );
        return -1 as ::core::ffi::c_int;
    }
    if refresh_latest_backup(&raw mut timestamped_backup_path as *mut ::core::ffi::c_char)
        != 0 as ::core::ffi::c_int
    {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Failed to refresh latest backup link for %s backup\0".as_ptr()
                as *const ::core::ffi::c_char,
            reason,
        );
        return -1 as ::core::ffi::c_int;
    }
    if run_post_backup_hook as ::core::ffi::c_int != 0
        && g_config.db_post_backup_script[0usize] as ::core::ffi::c_int
            != '\0' as ::core::ffi::c_int
        && run_post_backup_script(
            &raw mut timestamped_backup_path as *mut ::core::ffi::c_char,
            &raw mut backup_dir as *mut ::core::ffi::c_char,
        ) != 0 as ::core::ffi::c_int
    {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_WARN,
            LOG_COMPONENT,
            _log_stream_name,
            b"Post-backup script failed after %s backup\0".as_ptr() as *const ::core::ffi::c_char,
            reason,
        );
    }
    if prune_timestamped_backups(
        &raw mut backup_dir as *mut ::core::ffi::c_char,
        g_config.db_backup_retention_count,
    ) != 0 as ::core::ffi::c_int
    {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_WARN,
            LOG_COMPONENT,
            _log_stream_name,
            b"Failed to fully enforce backup retention after %s backup\0".as_ptr()
                as *const ::core::ffi::c_char,
            reason,
        );
    }
    _log_message_ctx(
        log_level_t::LOG_LEVEL_INFO,
        LOG_COMPONENT,
        _log_stream_name,
        b"Completed %s database backup cycle: %s\0".as_ptr() as *const ::core::ffi::c_char,
        reason,
        &raw mut timestamped_backup_path as *mut ::core::ffi::c_char,
    );
    return 0 as ::core::ffi::c_int;
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn checkpoint_database() -> ::core::ffi::c_int {
    let mut rc: ::core::ffi::c_int = SQLITE_OK;
    let mut log_frames: ::core::ffi::c_int = -1 as ::core::ffi::c_int;
    let mut ckpt_frames: ::core::ffi::c_int = -1 as ::core::ffi::c_int;
    if db.is_null() {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Database not initialized\0".as_ptr() as *const ::core::ffi::c_char,
        );
        return -1 as ::core::ffi::c_int;
    }
    if !wal_mode_enabled {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_INFO,
            LOG_COMPONENT,
            _log_stream_name,
            b"WAL mode not enabled, no checkpoint needed\0".as_ptr() as *const ::core::ffi::c_char,
        );
        return 0 as ::core::ffi::c_int;
    }
    pthread_mutex_lock(get_db_mutex());
    _log_message_ctx(
        log_level_t::LOG_LEVEL_INFO,
        LOG_COMPONENT,
        _log_stream_name,
        b"Checkpointing WAL file\0".as_ptr() as *const ::core::ffi::c_char,
    );
    rc = sqlite3_wal_checkpoint_v2(
        db,
        ::core::ptr::null::<::core::ffi::c_char>(),
        SQLITE_CHECKPOINT_FULL,
        &raw mut log_frames,
        &raw mut ckpt_frames,
    );
    if rc != SQLITE_OK {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Failed to checkpoint WAL: %s\0".as_ptr() as *const ::core::ffi::c_char,
            sqlite3_errmsg(db),
        );
        pthread_mutex_unlock(get_db_mutex());
        return -1 as ::core::ffi::c_int;
    }
    if log_frames >= 0 as ::core::ffi::c_int
        && ckpt_frames >= 0 as ::core::ffi::c_int
        && ckpt_frames < log_frames
    {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_WARN,
            LOG_COMPONENT,
            _log_stream_name,
            b"WAL checkpoint incomplete: checkpointed %d of %d frame(s), active readers may have prevented completion\0"
                .as_ptr() as *const ::core::ffi::c_char,
            ckpt_frames,
            log_frames,
        );
        pthread_mutex_unlock(get_db_mutex());
        return -1 as ::core::ffi::c_int;
    }
    _log_message_ctx(
        log_level_t::LOG_LEVEL_INFO,
        LOG_COMPONENT,
        _log_stream_name,
        b"WAL checkpoint successful\0".as_ptr() as *const ::core::ffi::c_char,
    );
    pthread_mutex_unlock(get_db_mutex());
    return 0 as ::core::ffi::c_int;
}
unsafe extern "C" fn scheduled_backup_cond_init() {
    let mut attr: pthread_condattr_t = pthread_condattr_t { __size: [0; 4] };
    pthread_condattr_init(&raw mut attr);
    if pthread_condattr_setclock(&raw mut attr, CLOCK_MONOTONIC) == 0 as ::core::ffi::c_int {
        scheduled_backup_cond_clock = CLOCK_MONOTONIC as clockid_t;
    }
    pthread_cond_init(&raw mut scheduled_backup_cond, &raw mut attr);
    pthread_condattr_destroy(&raw mut attr);
}
unsafe extern "C" fn run_real_scheduled_backup_cycle() -> ::core::ffi::c_int {
    return perform_database_backup_cycle(
        b"scheduled\0".as_ptr() as *const ::core::ffi::c_char,
        r#true != 0,
        r#true != 0,
    );
}
unsafe extern "C" fn scheduled_backup_thread_main(
    mut arg: *mut ::core::ffi::c_void,
) -> *mut ::core::ffi::c_void {
    let mut started: timespec = timespec {
        tv_sec: 0,
        tv_nsec: 0,
    };
    clock_gettime(CLOCK_MONOTONIC, &raw mut started);
    let mut result: ::core::ffi::c_int = if (&raw const scheduled_backup_cycle_override).read().is_some() {
        scheduled_backup_cycle_override.expect("non-null function pointer")(Some(
            run_real_scheduled_backup_cycle as unsafe extern "C" fn() -> ::core::ffi::c_int,
        ))
    } else {
        run_real_scheduled_backup_cycle()
    };
    let mut ended: timespec = timespec {
        tv_sec: 0,
        tv_nsec: 0,
    };
    clock_gettime(CLOCK_MONOTONIC, &raw mut ended);
    let mut elapsed_seconds: ::core::ffi::c_double = (ended.tv_sec - started.tv_sec)
        as ::core::ffi::c_double
        + (ended.tv_nsec - started.tv_nsec) as ::core::ffi::c_double / 1e9f64;
    let mut finished: time_t = time(::core::ptr::null_mut::<time_t>());
    if result == 0 as ::core::ffi::c_int {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_INFO,
            LOG_COMPONENT,
            _log_stream_name,
            b"Scheduled database backup completed in background after %.1f s\0".as_ptr()
                as *const ::core::ffi::c_char,
            elapsed_seconds,
        );
    } else {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_WARN,
            LOG_COMPONENT,
            _log_stream_name,
            b"Scheduled database backup failed or was aborted in background after %.1f s; next attempt after the configured interval\0"
                .as_ptr() as *const ::core::ffi::c_char,
            elapsed_seconds,
        );
    }
    pthread_mutex_lock(&raw mut scheduled_backup_lock);
    last_scheduled_backup_finished = finished;
    if result == 0 as ::core::ffi::c_int {
        last_backup_time = finished;
    }
    scheduled_backup_in_flight = r#false != 0;
    scheduled_backup_abandoned = r#false != 0;
    pthread_cond_broadcast(&raw mut scheduled_backup_cond);
    pthread_mutex_unlock(&raw mut scheduled_backup_lock);
    return NULL;
}
unsafe extern "C" fn reap_scheduled_backup_worker_locked() {
    if scheduled_backup_thread_joinable as ::core::ffi::c_int != 0 && !scheduled_backup_in_flight {
        pthread_join(
            scheduled_backup_thread,
            ::core::ptr::null_mut::<*mut ::core::ffi::c_void>(),
        );
        scheduled_backup_thread_joinable = r#false != 0;
    }
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn db_scheduled_backup_in_flight() -> bool {
    pthread_mutex_lock(&raw mut scheduled_backup_lock);
    let mut in_flight: bool = scheduled_backup_in_flight;
    pthread_mutex_unlock(&raw mut scheduled_backup_lock);
    return in_flight;
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn db_scheduled_backup_wait_idle(mut timeout_ms: ::core::ffi::c_int) -> bool {
    pthread_once(
        &raw mut scheduled_backup_cond_once,
        Some(scheduled_backup_cond_init as unsafe extern "C" fn() -> ()),
    );
    let mut deadline: timespec = timespec {
        tv_sec: 0,
        tv_nsec: 0,
    };
    clock_gettime(scheduled_backup_cond_clock, &raw mut deadline);
    if timeout_ms > 0 as ::core::ffi::c_int {
        deadline.tv_sec += (timeout_ms / 1000 as ::core::ffi::c_int) as __time_t;
        deadline.tv_nsec += (timeout_ms % 1000 as ::core::ffi::c_int) as ::core::ffi::c_long
            * 1000000 as ::core::ffi::c_long;
        if deadline.tv_nsec >= 1000000000 as ::core::ffi::c_long {
            deadline.tv_sec += 1 as __time_t;
            deadline.tv_nsec -= 1000000000 as ::core::ffi::c_long;
        }
    }
    pthread_mutex_lock(&raw mut scheduled_backup_lock);
    while scheduled_backup_in_flight as ::core::ffi::c_int != 0
        && !scheduled_backup_abandoned
        && timeout_ms > 0 as ::core::ffi::c_int
    {
        if pthread_cond_timedwait(
            &raw mut scheduled_backup_cond,
            &raw mut scheduled_backup_lock,
            &raw mut deadline,
        ) == ETIMEDOUT
        {
            break;
        }
    }
    let mut idle: bool = !scheduled_backup_in_flight;
    if idle {
        reap_scheduled_backup_worker_locked();
    } else if timeout_ms > 0 as ::core::ffi::c_int && !scheduled_backup_abandoned {
        scheduled_backup_abandoned = r#true != 0;
        if scheduled_backup_thread_joinable {
            pthread_detach(scheduled_backup_thread);
            scheduled_backup_thread_joinable = r#false != 0;
        }
    }
    pthread_mutex_unlock(&raw mut scheduled_backup_lock);
    return idle;
}
unsafe extern "C" fn quiesce_scheduled_backup_worker() -> bool {
    pthread_mutex_lock(&raw mut scheduled_backup_lock);
    scheduled_backup_draining = r#true != 0;
    let mut in_flight: bool = scheduled_backup_in_flight;
    pthread_mutex_unlock(&raw mut scheduled_backup_lock);
    if in_flight {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_INFO,
            LOG_COMPONENT,
            _log_stream_name,
            b"Scheduled database backup still in flight; waiting up to %d s for it to stop\0"
                .as_ptr() as *const ::core::ffi::c_char,
            60 as ::core::ffi::c_int * 1000 as ::core::ffi::c_int / 1000 as ::core::ffi::c_int,
        );
        db_backup_request_cancel();
        if !db_scheduled_backup_wait_idle(DB_SCHEDULED_BACKUP_JOIN_TIMEOUT_MS) {
            _log_message_ctx(
                log_level_t::LOG_LEVEL_ERROR,
                LOG_COMPONENT,
                _log_stream_name,
                b"Scheduled database backup worker has not stopped within its %d s budget; deferring database close/reinitialization until worker exits\0"
                    .as_ptr() as *const ::core::ffi::c_char,
                60 as ::core::ffi::c_int * 1000 as ::core::ffi::c_int
                    / 1000 as ::core::ffi::c_int,
            );
            return r#false != 0;
        }
        _log_message_ctx(
            log_level_t::LOG_LEVEL_INFO,
            LOG_COMPONENT,
            _log_stream_name,
            b"In-flight scheduled database backup stopped\0".as_ptr() as *const ::core::ffi::c_char,
        );
    } else {
        db_scheduled_backup_wait_idle(0 as ::core::ffi::c_int);
    }
    db_backup_clear_cancel();
    return r#true != 0;
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn maybe_run_scheduled_database_backup() -> ::core::ffi::c_int {
    if db.is_null() || db_file_path[0usize] as ::core::ffi::c_int == '\0' as ::core::ffi::c_int {
        return 0 as ::core::ffi::c_int;
    }
    if db_init_flags & C2Rust_Unnamed_1::DB_INIT_NO_BACKUP.0 != 0 {
        return 0 as ::core::ffi::c_int;
    }
    if g_config.db_backup_interval_minutes <= 0 as ::core::ffi::c_int {
        return 0 as ::core::ffi::c_int;
    }
    if is_background_abort_requested() {
        return 0 as ::core::ffi::c_int;
    }
    pthread_once(
        &raw mut scheduled_backup_cond_once,
        Some(scheduled_backup_cond_init as unsafe extern "C" fn() -> ()),
    );
    pthread_mutex_lock(&raw mut scheduled_backup_lock);
    if scheduled_backup_in_flight {
        pthread_mutex_unlock(&raw mut scheduled_backup_lock);
        return 0 as ::core::ffi::c_int;
    }
    reap_scheduled_backup_worker_locked();
    if scheduled_backup_draining {
        pthread_mutex_unlock(&raw mut scheduled_backup_lock);
        return 0 as ::core::ffi::c_int;
    }
    let mut now: time_t = time(::core::ptr::null_mut::<time_t>());
    let mut interval_seconds: time_t = g_config.db_backup_interval_minutes as time_t * 60 as time_t;
    let mut last_cycle: time_t = if last_scheduled_backup_finished > last_backup_time {
        last_scheduled_backup_finished
    } else {
        last_backup_time
    };
    if last_cycle != 0 as time_t {
        if now < last_cycle {
            pthread_mutex_unlock(&raw mut scheduled_backup_lock);
            return 0 as ::core::ffi::c_int;
        }
        if now - last_cycle < interval_seconds {
            pthread_mutex_unlock(&raw mut scheduled_backup_lock);
            return 0 as ::core::ffi::c_int;
        }
    }
    db_backup_clear_cancel();
    scheduled_backup_in_flight = r#true != 0;
    scheduled_backup_abandoned = r#false != 0;
    let mut rc: ::core::ffi::c_int = pthread_create(
        &raw mut scheduled_backup_thread,
        ::core::ptr::null::<pthread_attr_t>(),
        Some(
            scheduled_backup_thread_main
                as unsafe extern "C" fn(*mut ::core::ffi::c_void) -> *mut ::core::ffi::c_void,
        ),
        NULL,
    );
    if rc != 0 as ::core::ffi::c_int {
        scheduled_backup_in_flight = r#false != 0;
        last_scheduled_backup_finished = now;
        pthread_mutex_unlock(&raw mut scheduled_backup_lock);
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Failed to start scheduled database backup thread: %s\0".as_ptr()
                as *const ::core::ffi::c_char,
            strerror(rc),
        );
        return -1 as ::core::ffi::c_int;
    }
    scheduled_backup_thread_joinable = r#true != 0;
    pthread_mutex_unlock(&raw mut scheduled_backup_lock);
    _log_message_ctx(
        log_level_t::LOG_LEVEL_INFO,
        LOG_COMPONENT,
        _log_stream_name,
        b"Scheduled database backup started in background\0".as_ptr() as *const ::core::ffi::c_char,
    );
    return 1 as ::core::ffi::c_int;
}
unsafe extern "C" fn private_database_file(
    mut path: *const ::core::ffi::c_char,
    mut create: bool,
) -> ::core::ffi::c_int {
    let mut flags: ::core::ffi::c_int = O_RDWR | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK;
    let mut fd: ::core::ffi::c_int = open(
        path,
        flags
            | if create as ::core::ffi::c_int != 0 {
                O_CREAT
            } else {
                0 as ::core::ffi::c_int
            },
        0o600 as ::core::ffi::c_int,
    );
    if fd < 0 as ::core::ffi::c_int {
        return if !create && *__errno_location() == ENOENT {
            0 as ::core::ffi::c_int
        } else {
            -1 as ::core::ffi::c_int
        };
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
    let mut result: ::core::ffi::c_int = -1 as ::core::ffi::c_int;
    if fstat(fd, &raw mut info) == 0 as ::core::ffi::c_int
        && info.st_mode & __S_IFMT as __mode_t == 0o100000 as __mode_t
        && info.st_nlink == 1 as __nlink_t
        && fchmod(fd, 0o600 as __mode_t) == 0 as ::core::ffi::c_int
    {
        result = 0 as ::core::ffi::c_int;
    }
    close(fd);
    return result;
}
unsafe extern "C" fn private_existing_database_files(
    mut path: *const ::core::ffi::c_char,
) -> ::core::ffi::c_int {
    static mut suffixes: [*const ::core::ffi::c_char; 4] = [
        b"\0".as_ptr() as *const ::core::ffi::c_char,
        b"-wal\0".as_ptr() as *const ::core::ffi::c_char,
        b"-shm\0".as_ptr() as *const ::core::ffi::c_char,
        b"-journal\0".as_ptr() as *const ::core::ffi::c_char,
    ];
    let mut file: [::core::ffi::c_char; 4096] = [0; 4096];
    let mut i: size_t = 0 as size_t;
    while i < ::core::mem::size_of::<[*const ::core::ffi::c_char; 4]>()
        .wrapping_div(::core::mem::size_of::<*const ::core::ffi::c_char>())
    {
        let mut length: ::core::ffi::c_int = snprintf(
            &raw mut file as *mut ::core::ffi::c_char,
            ::core::mem::size_of::<[::core::ffi::c_char; 4096]>(),
            b"%s%s\0".as_ptr() as *const ::core::ffi::c_char,
            path,
            suffixes[i],
        );
        if length < 0 as ::core::ffi::c_int
            || length as size_t >= ::core::mem::size_of::<[::core::ffi::c_char; 4096]>()
            || private_database_file(&raw mut file as *mut ::core::ffi::c_char, r#false != 0)
                != 0 as ::core::ffi::c_int
        {
            return -1 as ::core::ffi::c_int;
        }
        i = i.wrapping_add(1);
    }
    return 0 as ::core::ffi::c_int;
}
unsafe extern "C" fn regenerate_observation_epoch_after_restore() -> ::core::ffi::c_int {
    let mut epoch: [::core::ffi::c_char; 37] = [0; 37];
    if db.is_null()
        || lightnvr_uuid_generate_v4(&raw mut epoch as *mut ::core::ffi::c_char)
            != 0 as ::core::ffi::c_int
    {
        return -1 as ::core::ffi::c_int;
    }
    let mut stmt: *mut sqlite3_stmt = ::core::ptr::null_mut::<sqlite3_stmt>();
    let mut rc: ::core::ffi::c_int = -1 as ::core::ffi::c_int;
    if sqlite3_prepare_v2(
        db,
        b"UPDATE observation_meta SET epoch_uuid = ? WHERE id = 1;\0".as_ptr()
            as *const ::core::ffi::c_char,
        -1 as ::core::ffi::c_int,
        &raw mut stmt,
        ::core::ptr::null_mut::<*const ::core::ffi::c_char>(),
    ) == SQLITE_OK
    {
        sqlite3_bind_text(
            stmt,
            1 as ::core::ffi::c_int,
            &raw mut epoch as *mut ::core::ffi::c_char,
            -1 as ::core::ffi::c_int,
            ::core::mem::transmute::<
                ::libc::intptr_t,
                Option<unsafe extern "C" fn(*mut ::core::ffi::c_void) -> ()>,
            >(-1 as ::core::ffi::c_int as ::libc::intptr_t),
        );
        if sqlite3_step(stmt) == SQLITE_DONE {
            rc = 0 as ::core::ffi::c_int;
        }
    }
    sqlite3_finalize(stmt);
    if rc == 0 as ::core::ffi::c_int {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_INFO,
            LOG_COMPONENT,
            _log_stream_name,
            b"Regenerated observation cursor epoch after database restore\0".as_ptr()
                as *const ::core::ffi::c_char,
        );
    }
    return rc;
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn init_database(
    mut db_path: *const ::core::ffi::c_char,
) -> ::core::ffi::c_int {
    return init_database_ex(db_path, C2Rust_Unnamed_1::DB_INIT_DEFAULT.0);
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn init_database_ex(
    mut db_path: *const ::core::ffi::c_char,
    mut flags: ::core::ffi::c_uint,
) -> ::core::ffi::c_int {
    let mut rc: ::core::ffi::c_int = 0;
    let mut err_msg: *mut ::core::ffi::c_char = ::core::ptr::null_mut::<::core::ffi::c_char>();
    let mut is_new_database: bool = r#false != 0;
    let mut restored_from_backup: bool = r#false != 0;
    let mut test_db: *mut sqlite3 = ::core::ptr::null_mut::<sqlite3>();
    let mut stmt: *mut sqlite3_stmt = ::core::ptr::null_mut::<sqlite3_stmt>();
    if !db.is_null() {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Refusing to initialize a second database while one is open\0".as_ptr()
                as *const ::core::ffi::c_char,
        );
        return -1 as ::core::ffi::c_int;
    }
    if db_path.is_null() || *db_path.offset(0isize) == 0 {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Database path is empty\0".as_ptr() as *const ::core::ffi::c_char,
        );
        return -1 as ::core::ffi::c_int;
    }
    let mut db_path_len: size_t = strlen(db_path);
    if db_path_len >= ::core::mem::size_of::<[::core::ffi::c_char; 4096]>()
        || db_path_len
            > ::core::mem::size_of::<[::core::ffi::c_char; 4096]>()
                .wrapping_sub(::core::mem::size_of::<[::core::ffi::c_char; 5]>())
    {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Database path is too long for database and backup paths\0".as_ptr()
                as *const ::core::ffi::c_char,
        );
        return -1 as ::core::ffi::c_int;
    }
    wal_mode_enabled = r#false != 0;
    db_init_flags = flags;
    _log_message_ctx(
        log_level_t::LOG_LEVEL_INFO,
        LOG_COMPONENT,
        _log_stream_name,
        b"Initializing database at path: %s\0".as_ptr() as *const ::core::ffi::c_char,
        db_path,
    );
    sqlite3_shutdown();
    rc = sqlite3_config(SQLITE_CONFIG_MEMSTATUS, 1 as ::core::ffi::c_int);
    if rc != SQLITE_OK {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_WARN,
            LOG_COMPONENT,
            _log_stream_name,
            b"Failed to enable memory status tracking: %d\0".as_ptr() as *const ::core::ffi::c_char,
            rc,
        );
    }
    rc = sqlite3_config(
        SQLITE_CONFIG_PAGECACHE,
        NULL,
        0 as ::core::ffi::c_int,
        0 as ::core::ffi::c_int,
    );
    if rc != SQLITE_OK {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_WARN,
            LOG_COMPONENT,
            _log_stream_name,
            b"Failed to configure page cache: %d\0".as_ptr() as *const ::core::ffi::c_char,
            rc,
        );
    }
    rc = sqlite3_initialize();
    if rc != SQLITE_OK {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Failed to initialize SQLite: %d\0".as_ptr() as *const ::core::ffi::c_char,
            rc,
        );
        return -1 as ::core::ffi::c_int;
    }
    sqlite3_soft_heap_limit64(
        8 as ::core::ffi::c_int as sqlite3_int64 * 1024 as sqlite3_int64 * 1024 as sqlite3_int64,
    );
    safe_strcpy(
        &raw mut db_file_path as *mut ::core::ffi::c_char,
        db_path,
        ::core::mem::size_of::<[::core::ffi::c_char; 4096]>(),
        0 as size_t,
    );
    snprintf(
        &raw mut db_backup_path as *mut ::core::ffi::c_char,
        ::core::mem::size_of::<[::core::ffi::c_char; 4096]>(),
        b"%s.bak\0".as_ptr() as *const ::core::ffi::c_char,
        db_path,
    );
    _log_message_ctx(
        log_level_t::LOG_LEVEL_INFO,
        LOG_COMPONENT,
        _log_stream_name,
        b"Backup path set to: %s\0".as_ptr() as *const ::core::ffi::c_char,
        &raw mut db_backup_path as *mut ::core::ffi::c_char,
    );
    let mut backup_stat: stat = stat {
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
    pthread_mutex_lock(&raw mut scheduled_backup_lock);
    last_scheduled_backup_finished = 0 as time_t;
    if stat(
        &raw mut db_backup_path as *mut ::core::ffi::c_char,
        &raw mut backup_stat,
    ) == 0 as ::core::ffi::c_int
    {
        last_backup_time = backup_stat.st_mtim.tv_sec as time_t;
    } else {
        last_backup_time = 0 as time_t;
    }
    pthread_mutex_unlock(&raw mut scheduled_backup_lock);
    let mut read_only: bool =
        flags & C2Rust_Unnamed_1::DB_INIT_READ_ONLY.0 == C2Rust_Unnamed_1::DB_INIT_READ_ONLY.0;
    if !read_only {
        let mut backup_dir: [::core::ffi::c_char; 4096] = [0; 4096];
        if snprintf(
            &raw mut backup_dir as *mut ::core::ffi::c_char,
            ::core::mem::size_of::<[::core::ffi::c_char; 4096]>(),
            b"%s.backups\0".as_ptr() as *const ::core::ffi::c_char,
            &raw mut db_file_path as *mut ::core::ffi::c_char,
        ) >= ::core::mem::size_of::<[::core::ffi::c_char; 4096]>() as ::core::ffi::c_int
        {
            _log_message_ctx(
                log_level_t::LOG_LEVEL_WARN,
                LOG_COMPONENT,
                _log_stream_name,
                b"Backup directory path is too long for stale-file cleanup\0".as_ptr()
                    as *const ::core::ffi::c_char,
            );
        } else if cleanup_stale_backup_artifacts(&raw mut backup_dir as *mut ::core::ffi::c_char)
            != 0 as ::core::ffi::c_int
        {
            _log_message_ctx(
                log_level_t::LOG_LEVEL_WARN,
                LOG_COMPONENT,
                _log_stream_name,
                b"Failed to remove every stale temporary database backup\0".as_ptr()
                    as *const ::core::ffi::c_char,
            );
        }
    }
    if read_only {
        rc = sqlite3_open_v2(
            db_path,
            &raw mut db,
            SQLITE_OPEN_READONLY | SQLITE_OPEN_FULLMUTEX | SQLITE_OPEN_PRIVATECACHE,
            ::core::ptr::null::<::core::ffi::c_char>(),
        );
        if rc != SQLITE_OK {
            _log_message_ctx(
                log_level_t::LOG_LEVEL_ERROR,
                LOG_COMPONENT,
                _log_stream_name,
                b"Failed to open database read-only: %s\0".as_ptr() as *const ::core::ffi::c_char,
                if !db.is_null() {
                    sqlite3_errmsg(db)
                } else {
                    sqlite3_errstr(rc)
                },
            );
            if !db.is_null() {
                sqlite3_close_v2(db);
                db = ::core::ptr::null_mut::<sqlite3>();
            }
            return -1 as ::core::ffi::c_int;
        }
        let mut persist_wal: ::core::ffi::c_int = 1 as ::core::ffi::c_int;
        let mut persist_rc: ::core::ffi::c_int = sqlite3_file_control(
            db,
            b"main\0".as_ptr() as *const ::core::ffi::c_char,
            SQLITE_FCNTL_PERSIST_WAL,
            &raw mut persist_wal as *mut ::core::ffi::c_void,
        );
        if persist_rc != SQLITE_OK && persist_rc != SQLITE_NOTFOUND {
            _log_message_ctx(
                log_level_t::LOG_LEVEL_WARN,
                LOG_COMPONENT,
                _log_stream_name,
                b"Failed to preserve WAL sidecars for read-only initialization: %s\0".as_ptr()
                    as *const ::core::ffi::c_char,
                sqlite3_errstr(persist_rc),
            );
        }
        sqlite3_busy_timeout(db, 10000 as ::core::ffi::c_int);
        rc = sqlite3_exec(
            db,
            b"PRAGMA query_only=ON;\0".as_ptr() as *const ::core::ffi::c_char,
            None,
            NULL,
            ::core::ptr::null_mut::<*mut ::core::ffi::c_char>(),
        );
        if rc != SQLITE_OK {
            _log_message_ctx(
                log_level_t::LOG_LEVEL_ERROR,
                LOG_COMPONENT,
                _log_stream_name,
                b"Failed to configure read-only database initialization: %s\0".as_ptr()
                    as *const ::core::ffi::c_char,
                sqlite3_errmsg(db),
            );
            sqlite3_close_v2(db);
            db = ::core::ptr::null_mut::<sqlite3>();
            return -1 as ::core::ffi::c_int;
        }
        _log_message_ctx(
            log_level_t::LOG_LEVEL_INFO,
            LOG_COMPONENT,
            _log_stream_name,
            b"Database initialized successfully (read-only)\0".as_ptr()
                as *const ::core::ffi::c_char,
        );
        pthread_mutex_lock(&raw mut scheduled_backup_lock);
        scheduled_backup_draining = r#false != 0;
        pthread_mutex_unlock(&raw mut scheduled_backup_lock);
        return 0 as ::core::ffi::c_int;
    }
    if private_existing_database_files(db_path) != 0 as ::core::ffi::c_int {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Cannot restrict database/sidecar permissions; refusing writable initialization\0"
                .as_ptr() as *const ::core::ffi::c_char,
        );
        return -1 as ::core::ffi::c_int;
    }
    let mut test_file: *mut FILE = fopen(db_path, b"r\0".as_ptr() as *const ::core::ffi::c_char);
    if !test_file.is_null() {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_INFO,
            LOG_COMPONENT,
            _log_stream_name,
            b"Database file already exists\0".as_ptr() as *const ::core::ffi::c_char,
        );
        fclose(test_file);
        rc = sqlite3_open_v2(
            db_path,
            &raw mut test_db,
            SQLITE_OPEN_READONLY,
            ::core::ptr::null::<::core::ffi::c_char>(),
        );
        if rc != SQLITE_OK {
            _log_message_ctx(
                log_level_t::LOG_LEVEL_ERROR,
                LOG_COMPONENT,
                _log_stream_name,
                b"Database file exists but appears to be corrupt: %s\0".as_ptr()
                    as *const ::core::ffi::c_char,
                if !test_db.is_null() {
                    sqlite3_errmsg(test_db)
                } else {
                    b"unknown error\0".as_ptr() as *const ::core::ffi::c_char
                },
            );
            if !test_db.is_null() {
                sqlite3_close_v2(test_db);
                test_db = ::core::ptr::null_mut::<sqlite3>();
            }
            test_file = fopen(
                &raw mut db_backup_path as *mut ::core::ffi::c_char,
                b"r\0".as_ptr() as *const ::core::ffi::c_char,
            ) as *mut FILE;
            if !test_file.is_null() {
                _log_message_ctx(
                    log_level_t::LOG_LEVEL_INFO,
                    LOG_COMPONENT,
                    _log_stream_name,
                    b"Backup database file exists, attempting recovery\0".as_ptr()
                        as *const ::core::ffi::c_char,
                );
                fclose(test_file);
                if restore_database_from_backup(
                    &raw mut db_backup_path as *mut ::core::ffi::c_char,
                    db_path,
                ) != 0 as ::core::ffi::c_int
                {
                    _log_message_ctx(
                        log_level_t::LOG_LEVEL_ERROR,
                        LOG_COMPONENT,
                        _log_stream_name,
                        b"Failed to restore database from backup\0".as_ptr()
                            as *const ::core::ffi::c_char,
                    );
                } else {
                    _log_message_ctx(
                        log_level_t::LOG_LEVEL_INFO,
                        LOG_COMPONENT,
                        _log_stream_name,
                        b"Successfully restored database from backup\0".as_ptr()
                            as *const ::core::ffi::c_char,
                    );
                    restored_from_backup = r#true != 0;
                }
            } else {
                _log_message_ctx(
                    log_level_t::LOG_LEVEL_WARN,
                    LOG_COMPONENT,
                    _log_stream_name,
                    b"No backup database file found, will create a new database\0".as_ptr()
                        as *const ::core::ffi::c_char,
                );
            }
        } else {
            let mut check_mode: ::core::ffi::c_int = g_config.db_startup_check;
            if check_mode < DB_STARTUP_CHECK_OFF || check_mode > DB_STARTUP_CHECK_FULL {
                check_mode = DB_STARTUP_CHECK_OFF;
            }
            if db_init_flags & C2Rust_Unnamed_1::DB_INIT_NO_CHECK.0 != 0 {
                check_mode = DB_STARTUP_CHECK_OFF;
            }
            let mut check_sql: *const ::core::ffi::c_char = if check_mode == DB_STARTUP_CHECK_FULL {
                b"PRAGMA integrity_check;\0".as_ptr() as *const ::core::ffi::c_char
            } else {
                b"PRAGMA quick_check;\0".as_ptr() as *const ::core::ffi::c_char
            };
            let mut check_label: *const ::core::ffi::c_char = if check_mode == DB_STARTUP_CHECK_FULL
            {
                b"full\0".as_ptr() as *const ::core::ffi::c_char
            } else {
                b"quick\0".as_ptr() as *const ::core::ffi::c_char
            };
            rc = if check_mode == DB_STARTUP_CHECK_OFF {
                SQLITE_DONE
            } else {
                sqlite3_prepare_v2(
                    test_db,
                    check_sql,
                    -1 as ::core::ffi::c_int,
                    &raw mut stmt,
                    ::core::ptr::null_mut::<*const ::core::ffi::c_char>(),
                )
            };
            if check_mode == DB_STARTUP_CHECK_OFF {
                _log_message_ctx(
                    log_level_t::LOG_LEVEL_INFO,
                    LOG_COMPONENT,
                    _log_stream_name,
                    b"Skipping database startup consistency check\0".as_ptr()
                        as *const ::core::ffi::c_char,
                );
            } else if rc == SQLITE_OK {
                _log_message_ctx(
                    log_level_t::LOG_LEVEL_INFO,
                    LOG_COMPONENT,
                    _log_stream_name,
                    b"Starting database %s check\0".as_ptr() as *const ::core::ffi::c_char,
                    check_label,
                );
                let mut check_started: time_t = time(::core::ptr::null_mut::<time_t>());
                let mut step_rc: ::core::ffi::c_int = sqlite3_step(stmt);
                let mut check_failed: bool = r#false != 0;
                let mut failure_reason: *const ::core::ffi::c_char =
                    ::core::ptr::null::<::core::ffi::c_char>();
                if step_rc == SQLITE_ROW {
                    let mut result: *const ::core::ffi::c_char =
                        sqlite3_column_text(stmt, 0 as ::core::ffi::c_int)
                            as *const ::core::ffi::c_char;
                    if result.is_null()
                        || strcmp(result, b"ok\0".as_ptr() as *const ::core::ffi::c_char)
                            != 0 as ::core::ffi::c_int
                    {
                        check_failed = r#true != 0;
                        failure_reason = if !result.is_null() {
                            result
                        } else {
                            b"empty check result\0".as_ptr() as *const ::core::ffi::c_char
                        };
                    } else {
                        _log_message_ctx(
                            log_level_t::LOG_LEVEL_INFO,
                            LOG_COMPONENT,
                            _log_stream_name,
                            b"Database %s check passed (%ld s)\0".as_ptr()
                                as *const ::core::ffi::c_char,
                            check_label,
                            time(::core::ptr::null_mut::<time_t>()) - check_started,
                        );
                    }
                } else if step_rc == SQLITE_BUSY || step_rc == SQLITE_LOCKED {
                    failure_reason = sqlite3_errmsg(test_db);
                    _log_message_ctx(
                        log_level_t::LOG_LEVEL_WARN,
                        LOG_COMPONENT,
                        _log_stream_name,
                        b"Database %s check could not run due to lock contention (rc=%d): %s\0"
                            .as_ptr() as *const ::core::ffi::c_char,
                        check_label,
                        step_rc,
                        if !failure_reason.is_null() {
                            failure_reason
                        } else {
                            b"unknown error\0".as_ptr() as *const ::core::ffi::c_char
                        },
                    );
                } else {
                    let mut primary_rc: ::core::ffi::c_int = step_rc & 0xff as ::core::ffi::c_int;
                    failure_reason = sqlite3_errmsg(test_db);
                    if primary_rc == SQLITE_CORRUPT || primary_rc == SQLITE_NOTADB {
                        check_failed = r#true != 0;
                        _log_message_ctx(
                            log_level_t::LOG_LEVEL_ERROR,
                            LOG_COMPONENT,
                            _log_stream_name,
                            b"Database %s check reported corruption (rc=%d): %s\0".as_ptr()
                                as *const ::core::ffi::c_char,
                            check_label,
                            step_rc,
                            if !failure_reason.is_null() {
                                failure_reason
                            } else {
                                b"unknown error\0".as_ptr() as *const ::core::ffi::c_char
                            },
                        );
                    } else {
                        _log_message_ctx(
                            log_level_t::LOG_LEVEL_WARN,
                            LOG_COMPONENT,
                            _log_stream_name,
                            b"Database %s check execution was inconclusive (rc=%d): %s\0".as_ptr()
                                as *const ::core::ffi::c_char,
                            check_label,
                            step_rc,
                            if !failure_reason.is_null() {
                                failure_reason
                            } else {
                                b"unknown error\0".as_ptr() as *const ::core::ffi::c_char
                            },
                        );
                    }
                }
                if check_failed {
                    _log_message_ctx(
                        log_level_t::LOG_LEVEL_ERROR,
                        LOG_COMPONENT,
                        _log_stream_name,
                        b"Database %s check failed: %s\0".as_ptr() as *const ::core::ffi::c_char,
                        check_label,
                        if !failure_reason.is_null() {
                            failure_reason
                        } else {
                            b"unknown error\0".as_ptr() as *const ::core::ffi::c_char
                        },
                    );
                    if !stmt.is_null() {
                        sqlite3_finalize(stmt);
                        stmt = ::core::ptr::null_mut::<sqlite3_stmt>();
                    }
                    if !test_db.is_null() {
                        sqlite3_close_v2(test_db);
                        test_db = ::core::ptr::null_mut::<sqlite3>();
                    }
                    test_file = fopen(
                        &raw mut db_backup_path as *mut ::core::ffi::c_char,
                        b"r\0".as_ptr() as *const ::core::ffi::c_char,
                    ) as *mut FILE;
                    if !test_file.is_null() {
                        _log_message_ctx(
                            log_level_t::LOG_LEVEL_INFO,
                            LOG_COMPONENT,
                            _log_stream_name,
                            b"Backup database file exists, attempting recovery\0".as_ptr()
                                as *const ::core::ffi::c_char,
                        );
                        fclose(test_file);
                        if restore_database_from_backup(
                            &raw mut db_backup_path as *mut ::core::ffi::c_char,
                            db_path,
                        ) != 0 as ::core::ffi::c_int
                        {
                            _log_message_ctx(
                                log_level_t::LOG_LEVEL_ERROR,
                                LOG_COMPONENT,
                                _log_stream_name,
                                b"Failed to restore database from backup\0".as_ptr()
                                    as *const ::core::ffi::c_char,
                            );
                        } else {
                            _log_message_ctx(
                                log_level_t::LOG_LEVEL_INFO,
                                LOG_COMPONENT,
                                _log_stream_name,
                                b"Successfully restored database from backup\0".as_ptr()
                                    as *const ::core::ffi::c_char,
                            );
                            restored_from_backup = r#true != 0;
                        }
                    } else {
                        _log_message_ctx(
                            log_level_t::LOG_LEVEL_WARN,
                            LOG_COMPONENT,
                            _log_stream_name,
                            b"No backup database file found, will attempt to repair\0".as_ptr()
                                as *const ::core::ffi::c_char,
                        );
                    }
                }
            } else {
                _log_message_ctx(
                    log_level_t::LOG_LEVEL_ERROR,
                    LOG_COMPONENT,
                    _log_stream_name,
                    b"Failed to prepare database %s check (rc=%d): %s\0".as_ptr()
                        as *const ::core::ffi::c_char,
                    check_label,
                    rc,
                    sqlite3_errmsg(test_db),
                );
                if !stmt.is_null() {
                    sqlite3_finalize(stmt);
                    stmt = ::core::ptr::null_mut::<sqlite3_stmt>();
                }
                if !test_db.is_null() {
                    sqlite3_close_v2(test_db);
                    test_db = ::core::ptr::null_mut::<sqlite3>();
                }
                let mut primary_rc_0: ::core::ffi::c_int = rc & 0xff as ::core::ffi::c_int;
                if primary_rc_0 == SQLITE_CORRUPT || primary_rc_0 == SQLITE_NOTADB {
                    test_file = fopen(
                        &raw mut db_backup_path as *mut ::core::ffi::c_char,
                        b"r\0".as_ptr() as *const ::core::ffi::c_char,
                    ) as *mut FILE;
                    if !test_file.is_null() {
                        _log_message_ctx(
                            log_level_t::LOG_LEVEL_INFO,
                            LOG_COMPONENT,
                            _log_stream_name,
                            b"Backup database file exists, attempting recovery\0".as_ptr()
                                as *const ::core::ffi::c_char,
                        );
                        fclose(test_file);
                        if restore_database_from_backup(
                            &raw mut db_backup_path as *mut ::core::ffi::c_char,
                            db_path,
                        ) != 0 as ::core::ffi::c_int
                        {
                            _log_message_ctx(
                                log_level_t::LOG_LEVEL_ERROR,
                                LOG_COMPONENT,
                                _log_stream_name,
                                b"Failed to restore database from backup\0".as_ptr()
                                    as *const ::core::ffi::c_char,
                            );
                        } else {
                            _log_message_ctx(
                                log_level_t::LOG_LEVEL_INFO,
                                LOG_COMPONENT,
                                _log_stream_name,
                                b"Successfully restored database from backup\0".as_ptr()
                                    as *const ::core::ffi::c_char,
                            );
                            restored_from_backup = r#true != 0;
                        }
                    } else {
                        _log_message_ctx(
                            log_level_t::LOG_LEVEL_WARN,
                            LOG_COMPONENT,
                            _log_stream_name,
                            b"No backup database file found, will attempt to repair\0".as_ptr()
                                as *const ::core::ffi::c_char,
                        );
                    }
                } else {
                    _log_message_ctx(
                        log_level_t::LOG_LEVEL_WARN,
                        LOG_COMPONENT,
                        _log_stream_name,
                        b"Skipping automatic restore: prepare failure was not a corruption indicator (rc=%d)\0"
                            .as_ptr() as *const ::core::ffi::c_char,
                        rc,
                    );
                }
            }
            if !stmt.is_null() {
                sqlite3_finalize(stmt);
                stmt = ::core::ptr::null_mut::<sqlite3_stmt>();
            }
            if !test_db.is_null() {
                sqlite3_exec(
                    test_db,
                    b"PRAGMA schema_version;\0".as_ptr() as *const ::core::ffi::c_char,
                    None,
                    NULL,
                    ::core::ptr::null_mut::<*mut ::core::ffi::c_char>(),
                );
                sqlite3_close_v2(test_db);
                test_db = ::core::ptr::null_mut::<sqlite3>();
            }
        }
    } else {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_INFO,
            LOG_COMPONENT,
            _log_stream_name,
            b"Database file does not exist, will be created\0".as_ptr()
                as *const ::core::ffi::c_char,
        );
        is_new_database = r#true != 0;
    }
    let mut dir_path: *mut ::core::ffi::c_char = strdup(db_path);
    if dir_path.is_null() {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Failed to allocate memory for database directory path\0".as_ptr()
                as *const ::core::ffi::c_char,
        );
        return -1 as ::core::ffi::c_int;
    }
    let mut dir: *mut ::core::ffi::c_char = dirname(dir_path);
    _log_message_ctx(
        log_level_t::LOG_LEVEL_INFO,
        LOG_COMPONENT,
        _log_stream_name,
        b"Creating database directory if needed: %s\0".as_ptr() as *const ::core::ffi::c_char,
        dir,
    );
    if mkdir_recursive(dir) != 0 as ::core::ffi::c_int {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Failed to create database directory: %s\0".as_ptr() as *const ::core::ffi::c_char,
            dir,
        );
        free(dir_path as *mut ::core::ffi::c_void);
        return -1 as ::core::ffi::c_int;
    }
    let mut st: stat = stat {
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
    if stat(dir, &raw mut st) == 0 as ::core::ffi::c_int {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_INFO,
            LOG_COMPONENT,
            _log_stream_name,
            b"Database directory permissions: %o\0".as_ptr() as *const ::core::ffi::c_char,
            st.st_mode & 0o777 as __mode_t,
        );
        if st.st_mode & 0o200 as __mode_t == 0 as __mode_t {
            _log_message_ctx(
                log_level_t::LOG_LEVEL_WARN,
                LOG_COMPONENT,
                _log_stream_name,
                b"Database directory is not writable\0".as_ptr() as *const ::core::ffi::c_char,
            );
        }
    }
    free(dir_path as *mut ::core::ffi::c_void);
    if private_database_file(db_path, r#true != 0) != 0 as ::core::ffi::c_int {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Cannot create private database file\0".as_ptr() as *const ::core::ffi::c_char,
        );
        return -1 as ::core::ffi::c_int;
    }
    _log_message_ctx(
        log_level_t::LOG_LEVEL_INFO,
        LOG_COMPONENT,
        _log_stream_name,
        b"Opening database at: %s\0".as_ptr() as *const ::core::ffi::c_char,
        db_path,
    );
    rc = sqlite3_open_v2(
        db_path,
        &raw mut db,
        SQLITE_OPEN_READWRITE | SQLITE_OPEN_FULLMUTEX | SQLITE_OPEN_PRIVATECACHE,
        ::core::ptr::null::<::core::ffi::c_char>(),
    );
    if rc != SQLITE_OK {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Failed to open database: %s\0".as_ptr() as *const ::core::ffi::c_char,
            if !db.is_null() {
                sqlite3_errmsg(db)
            } else {
                b"unknown error\0".as_ptr() as *const ::core::ffi::c_char
            },
        );
        if !db.is_null() {
            sqlite3_close_v2(db);
            db = ::core::ptr::null_mut::<sqlite3>();
        }
        return -1 as ::core::ffi::c_int;
    }
    rc = sqlite3_busy_timeout(db, 10000 as ::core::ffi::c_int);
    if rc != SQLITE_OK {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_WARN,
            LOG_COMPONENT,
            _log_stream_name,
            b"Failed to set busy timeout: %s\0".as_ptr() as *const ::core::ffi::c_char,
            sqlite3_errmsg(db),
        );
    }
    _log_message_ctx(
        log_level_t::LOG_LEVEL_INFO,
        LOG_COMPONENT,
        _log_stream_name,
        b"Enabling WAL mode for better crash resistance\0".as_ptr() as *const ::core::ffi::c_char,
    );
    rc = sqlite3_exec(
        db,
        b"PRAGMA journal_mode=WAL;\0".as_ptr() as *const ::core::ffi::c_char,
        None,
        NULL,
        &raw mut err_msg,
    );
    if rc != SQLITE_OK {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Failed to enable WAL mode: %s\0".as_ptr() as *const ::core::ffi::c_char,
            err_msg,
        );
        if !err_msg.is_null() {
            sqlite3_free(err_msg as *mut ::core::ffi::c_void);
            err_msg = ::core::ptr::null_mut::<::core::ffi::c_char>();
        }
    } else {
        let mut wal_stmt: *mut sqlite3_stmt = ::core::ptr::null_mut::<sqlite3_stmt>();
        rc = sqlite3_prepare_v2(
            db,
            b"PRAGMA journal_mode;\0".as_ptr() as *const ::core::ffi::c_char,
            -1 as ::core::ffi::c_int,
            &raw mut wal_stmt,
            ::core::ptr::null_mut::<*const ::core::ffi::c_char>(),
        );
        if rc == SQLITE_OK && sqlite3_step(wal_stmt) == SQLITE_ROW {
            let mut mode: *const ::core::ffi::c_char =
                sqlite3_column_text(wal_stmt, 0 as ::core::ffi::c_int)
                    as *const ::core::ffi::c_char;
            if !mode.is_null()
                && strcmp(mode, b"wal\0".as_ptr() as *const ::core::ffi::c_char)
                    == 0 as ::core::ffi::c_int
            {
                _log_message_ctx(
                    log_level_t::LOG_LEVEL_INFO,
                    LOG_COMPONENT,
                    _log_stream_name,
                    b"WAL mode successfully enabled\0".as_ptr() as *const ::core::ffi::c_char,
                );
                wal_mode_enabled = r#true != 0;
                let mut persist_wal_0: ::core::ffi::c_int = 1 as ::core::ffi::c_int;
                let mut persist_rc_0: ::core::ffi::c_int = sqlite3_file_control(
                    db,
                    b"main\0".as_ptr() as *const ::core::ffi::c_char,
                    SQLITE_FCNTL_PERSIST_WAL,
                    &raw mut persist_wal_0 as *mut ::core::ffi::c_void,
                );
                if persist_rc_0 != SQLITE_OK && persist_rc_0 != SQLITE_NOTFOUND {
                    _log_message_ctx(
                        log_level_t::LOG_LEVEL_WARN,
                        LOG_COMPONENT,
                        _log_stream_name,
                        b"Failed to enable persistent WAL sidecars: %s\0".as_ptr()
                            as *const ::core::ffi::c_char,
                        sqlite3_errstr(persist_rc_0),
                    );
                }
                sqlite3_exec(
                    db,
                    b"PRAGMA journal_size_limit=-1;\0".as_ptr() as *const ::core::ffi::c_char,
                    None,
                    NULL,
                    ::core::ptr::null_mut::<*mut ::core::ffi::c_char>(),
                );
            } else {
                _log_message_ctx(
                    log_level_t::LOG_LEVEL_WARN,
                    LOG_COMPONENT,
                    _log_stream_name,
                    b"WAL mode not enabled, current mode: %s\0".as_ptr()
                        as *const ::core::ffi::c_char,
                    if !mode.is_null() {
                        mode
                    } else {
                        b"unknown\0".as_ptr() as *const ::core::ffi::c_char
                    },
                );
            }
        }
        if !wal_stmt.is_null() {
            sqlite3_finalize(wal_stmt);
        }
    }
    _log_message_ctx(
        log_level_t::LOG_LEVEL_INFO,
        LOG_COMPONENT,
        _log_stream_name,
        b"Setting synchronous mode to NORMAL\0".as_ptr() as *const ::core::ffi::c_char,
    );
    rc = sqlite3_exec(
        db,
        b"PRAGMA synchronous=NORMAL;\0".as_ptr() as *const ::core::ffi::c_char,
        None,
        NULL,
        &raw mut err_msg,
    );
    if rc != SQLITE_OK {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_WARN,
            LOG_COMPONENT,
            _log_stream_name,
            b"Failed to set synchronous mode: %s\0".as_ptr() as *const ::core::ffi::c_char,
            err_msg,
        );
        if !err_msg.is_null() {
            sqlite3_free(err_msg as *mut ::core::ffi::c_void);
            err_msg = ::core::ptr::null_mut::<::core::ffi::c_char>();
        }
    }
    _log_message_ctx(
        log_level_t::LOG_LEVEL_INFO,
        LOG_COMPONENT,
        _log_stream_name,
        b"Checking auto_vacuum mode\0".as_ptr() as *const ::core::ffi::c_char,
    );
    let mut auto_vacuum_before: ::core::ffi::c_int = -1 as ::core::ffi::c_int;
    let mut auto_vacuum_after: ::core::ffi::c_int = -1 as ::core::ffi::c_int;
    let mut av_stmt: *mut sqlite3_stmt = ::core::ptr::null_mut::<sqlite3_stmt>();
    rc = sqlite3_prepare_v2(
        db,
        b"PRAGMA auto_vacuum;\0".as_ptr() as *const ::core::ffi::c_char,
        -1 as ::core::ffi::c_int,
        &raw mut av_stmt,
        ::core::ptr::null_mut::<*const ::core::ffi::c_char>(),
    );
    if rc == SQLITE_OK {
        if sqlite3_step(av_stmt) == SQLITE_ROW {
            auto_vacuum_before = sqlite3_column_int(av_stmt, 0 as ::core::ffi::c_int);
        }
    } else {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_WARN,
            LOG_COMPONENT,
            _log_stream_name,
            b"Failed to read current auto_vacuum mode: %s\0".as_ptr() as *const ::core::ffi::c_char,
            sqlite3_errmsg(db),
        );
    }
    if !av_stmt.is_null() {
        sqlite3_finalize(av_stmt);
        av_stmt = ::core::ptr::null_mut::<sqlite3_stmt>();
    }
    if auto_vacuum_before == 0 as ::core::ffi::c_int && !is_new_database {
        auto_vacuum_after = auto_vacuum_before;
        _log_message_ctx(
            log_level_t::LOG_LEVEL_INFO,
            LOG_COMPONENT,
            _log_stream_name,
            b"Deferring incremental auto_vacuum conversion for existing database; VACUUM must be run during scheduled maintenance\0"
                .as_ptr() as *const ::core::ffi::c_char,
        );
    } else {
        rc = sqlite3_exec(
            db,
            b"PRAGMA auto_vacuum=INCREMENTAL;\0".as_ptr() as *const ::core::ffi::c_char,
            None,
            NULL,
            &raw mut err_msg,
        );
        if rc != SQLITE_OK {
            _log_message_ctx(
                log_level_t::LOG_LEVEL_WARN,
                LOG_COMPONENT,
                _log_stream_name,
                b"Failed to request auto_vacuum=INCREMENTAL: %s\0".as_ptr()
                    as *const ::core::ffi::c_char,
                err_msg,
            );
            if !err_msg.is_null() {
                sqlite3_free(err_msg as *mut ::core::ffi::c_void);
                err_msg = ::core::ptr::null_mut::<::core::ffi::c_char>();
            }
        }
        rc = sqlite3_prepare_v2(
            db,
            b"PRAGMA auto_vacuum;\0".as_ptr() as *const ::core::ffi::c_char,
            -1 as ::core::ffi::c_int,
            &raw mut av_stmt,
            ::core::ptr::null_mut::<*const ::core::ffi::c_char>(),
        );
        if rc == SQLITE_OK {
            if sqlite3_step(av_stmt) == SQLITE_ROW {
                auto_vacuum_after = sqlite3_column_int(av_stmt, 0 as ::core::ffi::c_int);
            }
        } else {
            _log_message_ctx(
                log_level_t::LOG_LEVEL_WARN,
                LOG_COMPONENT,
                _log_stream_name,
                b"Failed to verify auto_vacuum mode after PRAGMA: %s\0".as_ptr()
                    as *const ::core::ffi::c_char,
                sqlite3_errmsg(db),
            );
        }
        if !av_stmt.is_null() {
            sqlite3_finalize(av_stmt);
            av_stmt = ::core::ptr::null_mut::<sqlite3_stmt>();
        }
        if is_new_database as ::core::ffi::c_int != 0
            && auto_vacuum_before == 0 as ::core::ffi::c_int
            && auto_vacuum_after != 2 as ::core::ffi::c_int
        {
            rc = sqlite3_exec(
                db,
                b"VACUUM;\0".as_ptr() as *const ::core::ffi::c_char,
                None,
                NULL,
                &raw mut err_msg,
            );
            if rc != SQLITE_OK {
                _log_message_ctx(
                    log_level_t::LOG_LEVEL_WARN,
                    LOG_COMPONENT,
                    _log_stream_name,
                    b"VACUUM failed while initializing auto_vacuum: %s\0".as_ptr()
                        as *const ::core::ffi::c_char,
                    err_msg,
                );
                if !err_msg.is_null() {
                    sqlite3_free(err_msg as *mut ::core::ffi::c_void);
                    err_msg = ::core::ptr::null_mut::<::core::ffi::c_char>();
                }
            } else {
                rc = sqlite3_prepare_v2(
                    db,
                    b"PRAGMA auto_vacuum;\0".as_ptr() as *const ::core::ffi::c_char,
                    -1 as ::core::ffi::c_int,
                    &raw mut av_stmt,
                    ::core::ptr::null_mut::<*const ::core::ffi::c_char>(),
                );
                if rc == SQLITE_OK && sqlite3_step(av_stmt) == SQLITE_ROW {
                    auto_vacuum_after = sqlite3_column_int(av_stmt, 0 as ::core::ffi::c_int);
                }
                if !av_stmt.is_null() {
                    sqlite3_finalize(av_stmt);
                    av_stmt = ::core::ptr::null_mut::<sqlite3_stmt>();
                }
            }
        }
    }
    if auto_vacuum_after == 2 as ::core::ffi::c_int {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_INFO,
            LOG_COMPONENT,
            _log_stream_name,
            b"auto_vacuum is enabled in INCREMENTAL mode\0".as_ptr() as *const ::core::ffi::c_char,
        );
    } else if auto_vacuum_before == 0 as ::core::ffi::c_int && !is_new_database {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_INFO,
            LOG_COMPONENT,
            _log_stream_name,
            b"auto_vacuum remains NONE until scheduled conversion\0".as_ptr()
                as *const ::core::ffi::c_char,
        );
    } else {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_WARN,
            LOG_COMPONENT,
            _log_stream_name,
            b"auto_vacuum is not INCREMENTAL after configuration attempt (mode=%d)\0".as_ptr()
                as *const ::core::ffi::c_char,
            auto_vacuum_after,
        );
    }
    _log_message_ctx(
        log_level_t::LOG_LEVEL_INFO,
        LOG_COMPONENT,
        _log_stream_name,
        b"Testing database write capability\0".as_ptr() as *const ::core::ffi::c_char,
    );
    rc = sqlite3_exec(
        db,
        b"BEGIN IMMEDIATE;\0".as_ptr() as *const ::core::ffi::c_char,
        None,
        NULL,
        &raw mut err_msg,
    );
    if rc != SQLITE_OK {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Failed to begin write probe transaction: %s\0".as_ptr() as *const ::core::ffi::c_char,
            err_msg,
        );
        if !err_msg.is_null() {
            sqlite3_free(err_msg as *mut ::core::ffi::c_void);
            err_msg = ::core::ptr::null_mut::<::core::ffi::c_char>();
        }
        sqlite3_close_v2(db);
        db = ::core::ptr::null_mut::<sqlite3>();
        return -1 as ::core::ffi::c_int;
    }
    rc = sqlite3_exec(
        db,
        b"CREATE TABLE __lightnvr_write_probe__ (id INTEGER);\0".as_ptr()
            as *const ::core::ffi::c_char,
        None,
        NULL,
        &raw mut err_msg,
    );
    if rc == SQLITE_OK {
        rc = sqlite3_exec(
            db,
            b"INSERT INTO __lightnvr_write_probe__ (id) VALUES (1);\0".as_ptr()
                as *const ::core::ffi::c_char,
            None,
            NULL,
            &raw mut err_msg,
        );
    }
    let mut rollback_rc: ::core::ffi::c_int = sqlite3_exec(
        db,
        b"ROLLBACK;\0".as_ptr() as *const ::core::ffi::c_char,
        None,
        NULL,
        ::core::ptr::null_mut::<*mut ::core::ffi::c_char>(),
    );
    if rollback_rc != SQLITE_OK {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Write probe rollback failed: %s\0".as_ptr() as *const ::core::ffi::c_char,
            sqlite3_errmsg(db),
        );
        if rc == SQLITE_OK {
            rc = rollback_rc;
        }
    }
    if rc != SQLITE_OK {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Database write probe failed: %s\0".as_ptr() as *const ::core::ffi::c_char,
            if !err_msg.is_null() {
                err_msg
            } else {
                sqlite3_errmsg(db)
            },
        );
        if !err_msg.is_null() {
            sqlite3_free(err_msg as *mut ::core::ffi::c_void);
            err_msg = ::core::ptr::null_mut::<::core::ffi::c_char>();
        }
        sqlite3_close_v2(db);
        db = ::core::ptr::null_mut::<sqlite3>();
        return -1 as ::core::ffi::c_int;
    } else {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_INFO,
            LOG_COMPONENT,
            _log_stream_name,
            b"Database write test successful\0".as_ptr() as *const ::core::ffi::c_char,
        );
    }
    rc = sqlite3_exec(
        db,
        b"PRAGMA foreign_keys = ON;\0".as_ptr() as *const ::core::ffi::c_char,
        None,
        NULL,
        &raw mut err_msg,
    );
    if rc != SQLITE_OK {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Failed to enable foreign keys: %s\0".as_ptr() as *const ::core::ffi::c_char,
            err_msg,
        );
        if !err_msg.is_null() {
            sqlite3_free(err_msg as *mut ::core::ffi::c_void);
            err_msg = ::core::ptr::null_mut::<::core::ffi::c_char>();
        }
        sqlite3_close_v2(db);
        db = ::core::ptr::null_mut::<sqlite3>();
        return -1 as ::core::ffi::c_int;
    }
    if db_init_flags & C2Rust_Unnamed_1::DB_INIT_NO_MIGRATE.0 != 0 {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_INFO,
            LOG_COMPONENT,
            _log_stream_name,
            b"Skipping database migrations (read-only initialization)\0".as_ptr()
                as *const ::core::ffi::c_char,
        );
        rc = 0 as ::core::ffi::c_int;
    } else {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_INFO,
            LOG_COMPONENT,
            _log_stream_name,
            b"Running database migrations\0".as_ptr() as *const ::core::ffi::c_char,
        );
        rc = run_database_migrations();
    }
    if rc != 0 as ::core::ffi::c_int {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Failed to run database migrations\0".as_ptr() as *const ::core::ffi::c_char,
        );
        let mut cleanup_stmt: *mut sqlite3_stmt = ::core::ptr::null_mut::<sqlite3_stmt>();
        loop {
            cleanup_stmt = sqlite3_next_stmt(db, ::core::ptr::null_mut::<sqlite3_stmt>());
            if cleanup_stmt.is_null() {
                break;
            }
            _log_message_ctx(
                log_level_t::LOG_LEVEL_INFO,
                LOG_COMPONENT,
                _log_stream_name,
                b"Finalizing statement during error cleanup\0".as_ptr()
                    as *const ::core::ffi::c_char,
            );
            sqlite3_finalize(cleanup_stmt);
        }
        sqlite3_close_v2(db);
        db = ::core::ptr::null_mut::<sqlite3>();
        return -1 as ::core::ffi::c_int;
    }
    if restored_from_backup as ::core::ffi::c_int != 0
        && db_init_flags & C2Rust_Unnamed_1::DB_INIT_NO_MIGRATE.0 == 0
        && regenerate_observation_epoch_after_restore() != 0 as ::core::ffi::c_int
    {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Failed to regenerate the observation cursor epoch after restore\0".as_ptr()
                as *const ::core::ffi::c_char,
        );
        sqlite3_close_v2(db);
        db = ::core::ptr::null_mut::<sqlite3>();
        return -1 as ::core::ffi::c_int;
    }
    if db_camera_tags_backfill_legacy_once() != 0 as ::core::ffi::c_int {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Failed to backfill normalized camera tags\0".as_ptr() as *const ::core::ffi::c_char,
        );
        sqlite3_close_v2(db);
        db = ::core::ptr::null_mut::<sqlite3>();
        return -1 as ::core::ffi::c_int;
    }
    rc = sqlite3_exec(
        db,
        b"UPDATE detections SET event_end_time = timestamp WHERE source = 'external_motion' AND event_end_time IS NULL;\0"
            .as_ptr() as *const ::core::ffi::c_char,
        None,
        NULL,
        &raw mut err_msg,
    );
    if rc != SQLITE_OK {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_WARN,
            LOG_COMPONENT,
            _log_stream_name,
            b"Failed to close interrupted external motion intervals: %s\0".as_ptr()
                as *const ::core::ffi::c_char,
            if !err_msg.is_null() {
                err_msg
            } else {
                sqlite3_errmsg(db)
            },
        );
        if !err_msg.is_null() {
            sqlite3_free(err_msg as *mut ::core::ffi::c_void);
            err_msg = ::core::ptr::null_mut::<::core::ffi::c_char>();
        }
    }
    _log_message_ctx(
        log_level_t::LOG_LEVEL_INFO,
        LOG_COMPONENT,
        _log_stream_name,
        b"Database initialized successfully\0".as_ptr() as *const ::core::ffi::c_char,
    );
    if is_new_database as ::core::ffi::c_int != 0
        && flags & C2Rust_Unnamed_1::DB_INIT_NO_BACKUP.0 == 0
    {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_INFO,
            LOG_COMPONENT,
            _log_stream_name,
            b"Creating initial backup of new database\0".as_ptr() as *const ::core::ffi::c_char,
        );
        if perform_database_backup_cycle(
            b"initial\0".as_ptr() as *const ::core::ffi::c_char,
            r#true != 0,
            r#true != 0,
        ) == 0 as ::core::ffi::c_int
        {
            _log_message_ctx(
                log_level_t::LOG_LEVEL_INFO,
                LOG_COMPONENT,
                _log_stream_name,
                b"Initial backup created successfully\0".as_ptr() as *const ::core::ffi::c_char,
            );
            pthread_mutex_lock(&raw mut scheduled_backup_lock);
            last_backup_time = time(::core::ptr::null_mut::<time_t>());
            pthread_mutex_unlock(&raw mut scheduled_backup_lock);
        } else {
            _log_message_ctx(
                log_level_t::LOG_LEVEL_WARN,
                LOG_COMPONENT,
                _log_stream_name,
                b"Failed to create initial backup\0".as_ptr() as *const ::core::ffi::c_char,
            );
        }
    }
    pthread_mutex_lock(&raw mut scheduled_backup_lock);
    scheduled_backup_draining = r#false != 0;
    pthread_mutex_unlock(&raw mut scheduled_backup_lock);
    return 0 as ::core::ffi::c_int;
}
unsafe extern "C" fn reset_sqlite_internal_state() {
    _log_message_ctx(
        log_level_t::LOG_LEVEL_INFO,
        LOG_COMPONENT,
        _log_stream_name,
        b"Releasing unused SQLite memory\0".as_ptr() as *const ::core::ffi::c_char,
    );
    sqlite3_release_memory(INT_MAX);
    _log_message_ctx(
        log_level_t::LOG_LEVEL_INFO,
        LOG_COMPONENT,
        _log_stream_name,
        b"SQLite memory release request complete\0".as_ptr() as *const ::core::ffi::c_char,
    );
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn shutdown_database() {
    _log_message_ctx(
        log_level_t::LOG_LEVEL_INFO,
        LOG_COMPONENT,
        _log_stream_name,
        b"Starting database shutdown process\0".as_ptr() as *const ::core::ffi::c_char,
    );
    if !quiesce_scheduled_backup_worker() {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Database shutdown deferred while scheduled backup is active\0".as_ptr()
                as *const ::core::ffi::c_char,
        );
        return;
    }
    let mut backup_interval_seconds: time_t =
        if g_config.db_backup_interval_minutes > 0 as ::core::ffi::c_int {
            g_config.db_backup_interval_minutes as time_t * 60 as time_t
        } else {
            0 as time_t
        };
    let mut now: time_t = time(::core::ptr::null_mut::<time_t>());
    pthread_mutex_lock(&raw mut scheduled_backup_lock);
    let mut last_backup_snapshot: time_t = last_backup_time;
    pthread_mutex_unlock(&raw mut scheduled_backup_lock);
    let mut recent_backup_exists: bool = backup_interval_seconds > 0 as time_t
        && last_backup_snapshot != 0 as time_t
        && now >= last_backup_snapshot
        && now - last_backup_snapshot < backup_interval_seconds;
    if db_init_flags & C2Rust_Unnamed_1::DB_INIT_NO_BACKUP.0 != 0 {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_INFO,
            LOG_COMPONENT,
            _log_stream_name,
            b"Skipping shutdown backup (read-only initialization)\0".as_ptr()
                as *const ::core::ffi::c_char,
        );
    } else if recent_backup_exists {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_INFO,
            LOG_COMPONENT,
            _log_stream_name,
            b"Skipping final backup: last backup was %ld seconds ago, within the %d-minute scheduled interval\0"
                .as_ptr() as *const ::core::ffi::c_char,
            now - last_backup_snapshot,
            g_config.db_backup_interval_minutes,
        );
    } else if !db.is_null()
        && db_file_path[0usize] as ::core::ffi::c_int != '\0' as ::core::ffi::c_int
    {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_INFO,
            LOG_COMPONENT,
            _log_stream_name,
            b"Creating final backup before shutdown\0".as_ptr() as *const ::core::ffi::c_char,
        );
        if perform_database_backup_cycle(
            b"shutdown\0".as_ptr() as *const ::core::ffi::c_char,
            r#true != 0,
            r#false != 0,
        ) == 0 as ::core::ffi::c_int
        {
            _log_message_ctx(
                log_level_t::LOG_LEVEL_INFO,
                LOG_COMPONENT,
                _log_stream_name,
                b"Final backup created successfully\0".as_ptr() as *const ::core::ffi::c_char,
            );
        } else {
            _log_message_ctx(
                log_level_t::LOG_LEVEL_WARN,
                LOG_COMPONENT,
                _log_stream_name,
                b"Failed to create final backup\0".as_ptr() as *const ::core::ffi::c_char,
            );
        }
    }
    _log_message_ctx(
        log_level_t::LOG_LEVEL_INFO,
        LOG_COMPONENT,
        _log_stream_name,
        b"Waiting for in-flight database operations before shutdown\0".as_ptr()
            as *const ::core::ffi::c_char,
    );
    pthread_mutex_lock(get_db_mutex());
    if !db.is_null() {
        let mut db_to_close: *mut sqlite3 = db;
        if wal_mode_enabled {
            _log_message_ctx(
                log_level_t::LOG_LEVEL_INFO,
                LOG_COMPONENT,
                _log_stream_name,
                b"Checkpointing WAL before closing database\0".as_ptr()
                    as *const ::core::ffi::c_char,
            );
            let mut log_frames: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
            let mut ckpt_frames: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
            let mut rc: ::core::ffi::c_int = sqlite3_wal_checkpoint_v2(
                db_to_close,
                ::core::ptr::null::<::core::ffi::c_char>(),
                SQLITE_CHECKPOINT_FULL,
                &raw mut log_frames,
                &raw mut ckpt_frames,
            );
            if rc != SQLITE_OK {
                _log_message_ctx(
                    log_level_t::LOG_LEVEL_WARN,
                    LOG_COMPONENT,
                    _log_stream_name,
                    b"Failed to checkpoint WAL: %s\0".as_ptr() as *const ::core::ffi::c_char,
                    sqlite3_errmsg(db_to_close),
                );
            } else if ckpt_frames < log_frames {
                _log_message_ctx(
                    log_level_t::LOG_LEVEL_WARN,
                    LOG_COMPONENT,
                    _log_stream_name,
                    b"WAL checkpoint incomplete before shutdown (checkpointed %d of %d frames)\0"
                        .as_ptr() as *const ::core::ffi::c_char,
                    ckpt_frames,
                    log_frames,
                );
            } else {
                _log_message_ctx(
                    log_level_t::LOG_LEVEL_INFO,
                    LOG_COMPONENT,
                    _log_stream_name,
                    b"WAL checkpoint successful (%d of %d frames checkpointed)\0".as_ptr()
                        as *const ::core::ffi::c_char,
                    ckpt_frames,
                    log_frames,
                );
            }
        }
        let mut stmt_count: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
        let mut stmt: *mut sqlite3_stmt = ::core::ptr::null_mut::<sqlite3_stmt>();
        _log_message_ctx(
            log_level_t::LOG_LEVEL_INFO,
            LOG_COMPONENT,
            _log_stream_name,
            b"Finalizing all prepared statements\0".as_ptr() as *const ::core::ffi::c_char,
        );
        loop {
            stmt = sqlite3_next_stmt(db_to_close, ::core::ptr::null_mut::<sqlite3_stmt>());
            if stmt.is_null() {
                break;
            }
            stmt_count += 1;
            _log_message_ctx(
                log_level_t::LOG_LEVEL_INFO,
                LOG_COMPONENT,
                _log_stream_name,
                b"Finalizing prepared statement %d during database shutdown\0".as_ptr()
                    as *const ::core::ffi::c_char,
                stmt_count,
            );
            sqlite3_finalize(stmt);
        }
        _log_message_ctx(
            log_level_t::LOG_LEVEL_INFO,
            LOG_COMPONENT,
            _log_stream_name,
            b"Finalized %d prepared statements\0".as_ptr() as *const ::core::ffi::c_char,
            stmt_count,
        );
        stmt_count = 0 as ::core::ffi::c_int;
        loop {
            stmt = sqlite3_next_stmt(db_to_close, ::core::ptr::null_mut::<sqlite3_stmt>());
            if stmt.is_null() {
                break;
            }
            stmt_count += 1;
            _log_message_ctx(
                log_level_t::LOG_LEVEL_INFO,
                LOG_COMPONENT,
                _log_stream_name,
                b"Finalizing remaining statement %d in second pass\0".as_ptr()
                    as *const ::core::ffi::c_char,
                stmt_count,
            );
            sqlite3_finalize(stmt);
        }
        if stmt_count > 0 as ::core::ffi::c_int {
            _log_message_ctx(
                log_level_t::LOG_LEVEL_INFO,
                LOG_COMPONENT,
                _log_stream_name,
                b"Finalized %d additional statements in second pass\0".as_ptr()
                    as *const ::core::ffi::c_char,
                stmt_count,
            );
        }
        _log_message_ctx(
            log_level_t::LOG_LEVEL_INFO,
            LOG_COMPONENT,
            _log_stream_name,
            b"Releasing cached schema resources\0".as_ptr() as *const ::core::ffi::c_char,
        );
        sqlite3_exec(
            db_to_close,
            b"PRAGMA schema_version;\0".as_ptr() as *const ::core::ffi::c_char,
            None,
            NULL,
            ::core::ptr::null_mut::<*mut ::core::ffi::c_char>(),
        );
        _log_message_ctx(
            log_level_t::LOG_LEVEL_INFO,
            LOG_COMPONENT,
            _log_stream_name,
            b"Closing database with sqlite3_close_v2\0".as_ptr() as *const ::core::ffi::c_char,
        );
        let mut rc_0: ::core::ffi::c_int = sqlite3_close_v2(db_to_close);
        if rc_0 != SQLITE_OK {
            _log_message_ctx(
                log_level_t::LOG_LEVEL_WARN,
                LOG_COMPONENT,
                _log_stream_name,
                b"Error closing database: %s (code: %d)\0".as_ptr() as *const ::core::ffi::c_char,
                sqlite3_errmsg(db_to_close),
                rc_0,
            );
            _log_message_ctx(
                log_level_t::LOG_LEVEL_INFO,
                LOG_COMPONENT,
                _log_stream_name,
                b"Attempting to finalize any remaining statements\0".as_ptr()
                    as *const ::core::ffi::c_char,
            );
            stmt_count = 0 as ::core::ffi::c_int;
            loop {
                stmt = sqlite3_next_stmt(db_to_close, ::core::ptr::null_mut::<sqlite3_stmt>());
                if stmt.is_null() {
                    break;
                }
                stmt_count += 1;
                _log_message_ctx(
                    log_level_t::LOG_LEVEL_INFO,
                    LOG_COMPONENT,
                    _log_stream_name,
                    b"Finalizing remaining statement %d in error recovery\0".as_ptr()
                        as *const ::core::ffi::c_char,
                    stmt_count,
                );
                sqlite3_finalize(stmt);
            }
            _log_message_ctx(
                log_level_t::LOG_LEVEL_INFO,
                LOG_COMPONENT,
                _log_stream_name,
                b"Retrying database close\0".as_ptr() as *const ::core::ffi::c_char,
            );
            rc_0 = sqlite3_close_v2(db_to_close);
            if rc_0 != SQLITE_OK {
                _log_message_ctx(
                    log_level_t::LOG_LEVEL_ERROR,
                    LOG_COMPONENT,
                    _log_stream_name,
                    b"Failed to close database after retry: %s (code: %d)\0".as_ptr()
                        as *const ::core::ffi::c_char,
                    sqlite3_errmsg(db_to_close),
                    rc_0,
                );
            } else {
                _log_message_ctx(
                    log_level_t::LOG_LEVEL_INFO,
                    LOG_COMPONENT,
                    _log_stream_name,
                    b"Successfully closed database on retry\0".as_ptr()
                        as *const ::core::ffi::c_char,
                );
            }
        } else {
            _log_message_ctx(
                log_level_t::LOG_LEVEL_INFO,
                LOG_COMPONENT,
                _log_stream_name,
                b"Successfully closed database\0".as_ptr() as *const ::core::ffi::c_char,
            );
        }
        db = ::core::ptr::null_mut::<sqlite3>();
        reset_sqlite_internal_state();
    } else {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_WARN,
            LOG_COMPONENT,
            _log_stream_name,
            b"Database handle is already NULL during shutdown\0".as_ptr()
                as *const ::core::ffi::c_char,
        );
    }
    pthread_mutex_unlock(get_db_mutex());
    sqlite3_shutdown();
    _log_message_ctx(
        log_level_t::LOG_LEVEL_INFO,
        LOG_COMPONENT,
        _log_stream_name,
        b"Database shutdown complete\0".as_ptr() as *const ::core::ffi::c_char,
    );
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn get_db_handle() -> *mut sqlite3 {
    return db;
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn get_db_mutex() -> *mut pthread_mutex_t {
    if pthread_once(
        &raw mut db_mutex_once,
        Some(init_db_mutex as unsafe extern "C" fn() -> ()),
    ) != 0 as ::core::ffi::c_int
    {
        abort();
    }
    return &raw mut db_mutex;
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn db_open_readonly_connection(
    mut connection: *mut *mut sqlite3,
) -> ::core::ffi::c_int {
    if connection.is_null() {
        return -1 as ::core::ffi::c_int;
    }
    *connection = ::core::ptr::null_mut::<sqlite3>();
    if db_file_path[0usize] as ::core::ffi::c_int == '\0' as ::core::ffi::c_int {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Cannot open read-only database connection before initialization\0".as_ptr()
                as *const ::core::ffi::c_char,
        );
        return -1 as ::core::ffi::c_int;
    }
    let mut rc: ::core::ffi::c_int = sqlite3_open_v2(
        &raw mut db_file_path as *mut ::core::ffi::c_char,
        connection,
        SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX | SQLITE_OPEN_PRIVATECACHE,
        ::core::ptr::null::<::core::ffi::c_char>(),
    );
    if rc != SQLITE_OK {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Failed to open read-only database connection: %s\0".as_ptr()
                as *const ::core::ffi::c_char,
            if !(*connection).is_null() {
                sqlite3_errmsg(*connection)
            } else {
                b"unknown error\0".as_ptr() as *const ::core::ffi::c_char
            },
        );
        if !(*connection).is_null() {
            sqlite3_close_v2(*connection);
        }
        *connection = ::core::ptr::null_mut::<sqlite3>();
        return -1 as ::core::ffi::c_int;
    }
    let mut persist_wal: ::core::ffi::c_int = 1 as ::core::ffi::c_int;
    let mut persist_rc: ::core::ffi::c_int = sqlite3_file_control(
        *connection,
        b"main\0".as_ptr() as *const ::core::ffi::c_char,
        SQLITE_FCNTL_PERSIST_WAL,
        &raw mut persist_wal as *mut ::core::ffi::c_void,
    );
    if persist_rc != SQLITE_OK && persist_rc != SQLITE_NOTFOUND {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_WARN,
            LOG_COMPONENT,
            _log_stream_name,
            b"Failed to preserve WAL sidecars for read-only connection: %s\0".as_ptr()
                as *const ::core::ffi::c_char,
            sqlite3_errstr(persist_rc),
        );
    }
    sqlite3_busy_timeout(*connection, 10000 as ::core::ffi::c_int);
    rc = sqlite3_exec(
        *connection,
        b"PRAGMA query_only=ON;\0".as_ptr() as *const ::core::ffi::c_char,
        None,
        NULL,
        ::core::ptr::null_mut::<*mut ::core::ffi::c_char>(),
    );
    if rc != SQLITE_OK {
        _log_message_ctx(
            log_level_t::LOG_LEVEL_ERROR,
            LOG_COMPONENT,
            _log_stream_name,
            b"Failed to configure read-only database connection: %s\0".as_ptr()
                as *const ::core::ffi::c_char,
            sqlite3_errmsg(*connection),
        );
        sqlite3_close_v2(*connection);
        *connection = ::core::ptr::null_mut::<sqlite3>();
        return -1 as ::core::ffi::c_int;
    }
    return 0 as ::core::ffi::c_int;
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn db_close_readonly_connection(mut connection: *mut sqlite3) {
    if !connection.is_null() {
        sqlite3_close_v2(connection);
    }
}
pub const NULL: *mut ::core::ffi::c_void = ::core::ptr::null_mut::<::core::ffi::c_void>();
pub const __S_IFMT: ::core::ffi::c_int = 0o170000 as ::core::ffi::c_int;
pub const __INT_MAX__: ::core::ffi::c_int = 2147483647 as ::core::ffi::c_int;
