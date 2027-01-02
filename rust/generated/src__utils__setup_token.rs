use ::c2rust_bitfields;
unsafe extern "C" {
    pub type _IO_wide_data;
    pub type _IO_codecvt;
    pub type _IO_marker;
    unsafe fn __errno_location() -> *mut ::core::ffi::c_int;
    unsafe fn pthread_mutex_lock(__mutex: *mut pthread_mutex_t) -> ::core::ffi::c_int;
    unsafe fn pthread_mutex_unlock(__mutex: *mut pthread_mutex_t) -> ::core::ffi::c_int;
    unsafe fn fclose(__stream: *mut FILE) -> ::core::ffi::c_int;
    unsafe fn fopen(
        __filename: *const ::core::ffi::c_char,
        __modes: *const ::core::ffi::c_char,
    ) -> *mut FILE;
    unsafe fn fread(
        __ptr: *mut ::core::ffi::c_void,
        __size: size_t,
        __n: size_t,
        __stream: *mut FILE,
    ) -> ::core::ffi::c_ulong;
    unsafe fn getrandom(
        __buffer: *mut ::core::ffi::c_void,
        __length: size_t,
        __flags: ::core::ffi::c_uint,
    ) -> ssize_t;
    unsafe fn mbedtls_sha256(
        input: *const ::core::ffi::c_uchar,
        ilen: size_t,
        output: *mut ::core::ffi::c_uchar,
        is224: ::core::ffi::c_int,
    ) -> ::core::ffi::c_int;
    unsafe fn memcpy(
        __dest: *mut ::core::ffi::c_void,
        __src: *const ::core::ffi::c_void,
        __n: size_t,
    ) -> *mut ::core::ffi::c_void;
    unsafe fn memset(
        __s: *mut ::core::ffi::c_void,
        __c: ::core::ffi::c_int,
        __n: size_t,
    ) -> *mut ::core::ffi::c_void;
    unsafe fn strlen(__s: *const ::core::ffi::c_char) -> size_t;
}
pub type size_t = usize;
pub type __uint64_t = u64;
pub type __off_t = ::core::ffi::c_long;
pub type __off64_t = ::core::ffi::c_long;
pub type ssize_t = isize;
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
pub union pthread_mutex_t {
    pub __data: __pthread_mutex_s,
    pub __size: [::core::ffi::c_char; 40],
    pub __align: ::core::ffi::c_long,
}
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
#[derive(Clone, Copy, PartialEq, Eq)]
#[repr(transparent)]
pub struct C2Rust_Unnamed(pub ::core::ffi::c_uint);
impl C2Rust_Unnamed {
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
pub const EINTR: ::core::ffi::c_int = 4 as ::core::ffi::c_int;
pub const SETUP_TOKEN_BYTES: ::core::ffi::c_int = 32 as ::core::ffi::c_int;
pub const SETUP_TOKEN_HEX_LEN: ::core::ffi::c_int = SETUP_TOKEN_BYTES * 2 as ::core::ffi::c_int;
static mut g_setup_token_mutex: pthread_mutex_t = pthread_mutex_t {
    __data: __pthread_mutex_s {
        __lock: 0 as ::core::ffi::c_int,
        __count: 0 as ::core::ffi::c_uint,
        __owner: 0 as ::core::ffi::c_int,
        __nusers: 0 as ::core::ffi::c_uint,
        __kind: C2Rust_Unnamed::PTHREAD_MUTEX_TIMED_NP.0 as ::core::ffi::c_int,
        __spins: 0 as ::core::ffi::c_short,
        __glibc_reserved: 0 as ::core::ffi::c_short,
        __list: __pthread_internal_list {
            __prev: ::core::ptr::null_mut::<__pthread_internal_list>(),
            __next: ::core::ptr::null_mut::<__pthread_internal_list>(),
        },
    },
};
static mut g_setup_token_hash: [::core::ffi::c_uchar; 32] = [0; 32];
static mut g_setup_token_active: bool = r#false != 0;
unsafe extern "C" fn random_bytes(
    mut buffer: *mut ::core::ffi::c_uchar,
    mut length: size_t,
) -> ::core::ffi::c_int {
    let mut offset: size_t = 0 as size_t;
    while offset < length {
        let mut count: ssize_t = getrandom(
            buffer.offset(offset as isize) as *mut ::core::ffi::c_void,
            length.wrapping_sub(offset),
            0 as ::core::ffi::c_uint,
        );
        if count > 0 as ssize_t {
            offset = offset.wrapping_add(count as size_t);
        } else if !(count < 0 as ssize_t && *__errno_location() == EINTR) {
            break;
        }
    }
    if offset == length {
        return 0 as ::core::ffi::c_int;
    }
    let mut random: *mut FILE = fopen(
        b"/dev/urandom\0".as_ptr() as *const ::core::ffi::c_char,
        b"rb\0".as_ptr() as *const ::core::ffi::c_char,
    );
    if random.is_null() {
        return -1 as ::core::ffi::c_int;
    }
    let mut count_0: size_t = fread(
        buffer as *mut ::core::ffi::c_void,
        1 as size_t,
        length,
        random,
    ) as size_t;
    fclose(random);
    return if count_0 == length {
        0 as ::core::ffi::c_int
    } else {
        -1 as ::core::ffi::c_int
    };
}
unsafe extern "C" fn sha256_bytes(
    mut input: *const ::core::ffi::c_uchar,
    mut length: size_t,
    mut output: *mut ::core::ffi::c_uchar,
) {
    mbedtls_sha256(input, length, output, 0 as ::core::ffi::c_int);
}
unsafe extern "C" fn constant_time_equal(
    mut a: *const ::core::ffi::c_uchar,
    mut b: *const ::core::ffi::c_uchar,
    mut length: size_t,
) -> bool {
    let mut diff: ::core::ffi::c_uchar = 0 as ::core::ffi::c_uchar;
    let mut i: size_t = 0 as size_t;
    while i < length {
        diff = (diff as ::core::ffi::c_int
            | (*a.offset(i as isize) as ::core::ffi::c_int
                ^ *b.offset(i as isize) as ::core::ffi::c_int) as ::core::ffi::c_uchar
                as ::core::ffi::c_int) as ::core::ffi::c_uchar;
        i = i.wrapping_add(1);
    }
    return diff as ::core::ffi::c_int == 0 as ::core::ffi::c_int;
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn setup_token_generate(
    mut out: *mut ::core::ffi::c_char,
) -> ::core::ffi::c_int {
    if out.is_null() {
        return -1 as ::core::ffi::c_int;
    }
    let mut raw: [::core::ffi::c_uchar; 32] = [0; 32];
    if random_bytes(
        &raw mut raw as *mut ::core::ffi::c_uchar,
        ::core::mem::size_of::<[::core::ffi::c_uchar; 32]>(),
    ) != 0 as ::core::ffi::c_int
    {
        memset(
            &raw mut raw as *mut ::core::ffi::c_uchar as *mut ::core::ffi::c_void,
            0 as ::core::ffi::c_int,
            ::core::mem::size_of::<[::core::ffi::c_uchar; 32]>(),
        );
        return -1 as ::core::ffi::c_int;
    }
    static mut hex: [::core::ffi::c_char; 17] = unsafe {
        ::core::mem::transmute::<[u8; 17], [::core::ffi::c_char; 17]>(*b"0123456789abcdef\0")
    };
    let mut i: size_t = 0 as size_t;
    while i < ::core::mem::size_of::<[::core::ffi::c_uchar; 32]>() {
        *out.offset(i.wrapping_mul(2 as size_t) as isize) =
            hex[(raw[i] as ::core::ffi::c_int >> 4 as ::core::ffi::c_int) as usize];
        *out.offset(i.wrapping_mul(2 as size_t).wrapping_add(1 as size_t) as isize) =
            hex[(raw[i] as ::core::ffi::c_int & 0xf as ::core::ffi::c_int) as usize];
        i = i.wrapping_add(1);
    }
    *out.offset(SETUP_TOKEN_HEX_LEN as isize) = '\0' as ::core::ffi::c_char;
    memset(
        &raw mut raw as *mut ::core::ffi::c_uchar as *mut ::core::ffi::c_void,
        0 as ::core::ffi::c_int,
        ::core::mem::size_of::<[::core::ffi::c_uchar; 32]>(),
    );
    let mut hash: [::core::ffi::c_uchar; 32] = [0; 32];
    sha256_bytes(
        out as *const ::core::ffi::c_uchar,
        SETUP_TOKEN_HEX_LEN as size_t,
        &raw mut hash as *mut ::core::ffi::c_uchar,
    );
    pthread_mutex_lock(&raw mut g_setup_token_mutex);
    memcpy(
        &raw mut g_setup_token_hash as *mut ::core::ffi::c_uchar as *mut ::core::ffi::c_void,
        &raw mut hash as *mut ::core::ffi::c_uchar as *const ::core::ffi::c_void,
        ::core::mem::size_of::<[::core::ffi::c_uchar; 32]>(),
    );
    g_setup_token_active = r#true != 0;
    pthread_mutex_unlock(&raw mut g_setup_token_mutex);
    memset(
        &raw mut hash as *mut ::core::ffi::c_uchar as *mut ::core::ffi::c_void,
        0 as ::core::ffi::c_int,
        ::core::mem::size_of::<[::core::ffi::c_uchar; 32]>(),
    );
    return 0 as ::core::ffi::c_int;
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn setup_token_active() -> bool {
    pthread_mutex_lock(&raw mut g_setup_token_mutex);
    let mut active: bool = g_setup_token_active;
    pthread_mutex_unlock(&raw mut g_setup_token_mutex);
    return active;
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn setup_token_check(mut token: *const ::core::ffi::c_char) -> bool {
    if token.is_null() || strlen(token) != SETUP_TOKEN_HEX_LEN as size_t {
        return r#false != 0;
    }
    let mut presented_hash: [::core::ffi::c_uchar; 32] = [0; 32];
    sha256_bytes(
        token as *const ::core::ffi::c_uchar,
        SETUP_TOKEN_HEX_LEN as size_t,
        &raw mut presented_hash as *mut ::core::ffi::c_uchar,
    );
    pthread_mutex_lock(&raw mut g_setup_token_mutex);
    let mut active: bool = g_setup_token_active;
    let mut stored: [::core::ffi::c_uchar; 32] = [0; 32];
    memcpy(
        &raw mut stored as *mut ::core::ffi::c_uchar as *mut ::core::ffi::c_void,
        &raw mut g_setup_token_hash as *mut ::core::ffi::c_uchar as *const ::core::ffi::c_void,
        ::core::mem::size_of::<[::core::ffi::c_uchar; 32]>(),
    );
    pthread_mutex_unlock(&raw mut g_setup_token_mutex);
    let mut r#match: bool = active as ::core::ffi::c_int != 0
        && constant_time_equal(
            &raw mut presented_hash as *mut ::core::ffi::c_uchar,
            &raw mut stored as *mut ::core::ffi::c_uchar,
            ::core::mem::size_of::<[::core::ffi::c_uchar; 32]>(),
        ) as ::core::ffi::c_int
            != 0;
    memset(
        &raw mut presented_hash as *mut ::core::ffi::c_uchar as *mut ::core::ffi::c_void,
        0 as ::core::ffi::c_int,
        ::core::mem::size_of::<[::core::ffi::c_uchar; 32]>(),
    );
    memset(
        &raw mut stored as *mut ::core::ffi::c_uchar as *mut ::core::ffi::c_void,
        0 as ::core::ffi::c_int,
        ::core::mem::size_of::<[::core::ffi::c_uchar; 32]>(),
    );
    return r#match;
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn setup_token_clear() {
    pthread_mutex_lock(&raw mut g_setup_token_mutex);
    memset(
        &raw mut g_setup_token_hash as *mut ::core::ffi::c_uchar as *mut ::core::ffi::c_void,
        0 as ::core::ffi::c_int,
        ::core::mem::size_of::<[::core::ffi::c_uchar; 32]>(),
    );
    g_setup_token_active = r#false != 0;
    pthread_mutex_unlock(&raw mut g_setup_token_mutex);
}
pub const NULL: *mut ::core::ffi::c_void = ::core::ptr::null_mut::<::core::ffi::c_void>();
pub const r#true: ::core::ffi::c_int = 1 as ::core::ffi::c_int;
pub const r#false: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
