use ::c2rust_bitfields;
unsafe extern "C" {
    pub type _IO_wide_data;
    pub type _IO_codecvt;
    pub type _IO_marker;
    unsafe fn pthread_mutex_lock(__mutex: *mut pthread_mutex_t) -> ::core::ffi::c_int;
    unsafe fn pthread_mutex_unlock(__mutex: *mut pthread_mutex_t) -> ::core::ffi::c_int;
    unsafe fn yaml_document_delete(document: *mut yaml_document_t);
    unsafe fn yaml_document_get_node(
        document: *mut yaml_document_t,
        index: ::core::ffi::c_int,
    ) -> *mut yaml_node_t;
    unsafe fn yaml_document_get_root_node(document: *mut yaml_document_t) -> *mut yaml_node_t;
    unsafe fn yaml_parser_initialize(parser: *mut yaml_parser_t) -> ::core::ffi::c_int;
    unsafe fn yaml_parser_delete(parser: *mut yaml_parser_t);
    unsafe fn yaml_parser_set_input_string(
        parser: *mut yaml_parser_t,
        input: *const ::core::ffi::c_uchar,
        size: size_t,
    );
    unsafe fn yaml_parser_load(
        parser: *mut yaml_parser_t,
        document: *mut yaml_document_t,
    ) -> ::core::ffi::c_int;
    unsafe fn memcpy(
        __dest: *mut ::core::ffi::c_void,
        __src: *const ::core::ffi::c_void,
        __n: size_t,
    ) -> *mut ::core::ffi::c_void;
    unsafe fn strcmp(
        __s1: *const ::core::ffi::c_char,
        __s2: *const ::core::ffi::c_char,
    ) -> ::core::ffi::c_int;
    unsafe fn strchr(
        __s: *const ::core::ffi::c_char,
        __c: ::core::ffi::c_int,
    ) -> *mut ::core::ffi::c_char;
    unsafe fn strstr(
        __haystack: *const ::core::ffi::c_char,
        __needle: *const ::core::ffi::c_char,
    ) -> *mut ::core::ffi::c_char;
}
pub type size_t = usize;
pub type __uint64_t = u64;
pub type __off_t = ::core::ffi::c_long;
pub type __off64_t = ::core::ffi::c_long;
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
pub type yaml_document_t = yaml_document_s;
#[derive(Copy, Clone)]
#[repr(C)]
pub struct yaml_document_s {
    pub nodes: C2Rust_Unnamed_0,
    pub version_directive: *mut yaml_version_directive_t,
    pub tag_directives: C2Rust_Unnamed,
    pub start_implicit: ::core::ffi::c_int,
    pub end_implicit: ::core::ffi::c_int,
    pub start_mark: yaml_mark_t,
    pub end_mark: yaml_mark_t,
}
pub type yaml_mark_t = yaml_mark_s;
#[derive(Copy, Clone)]
#[repr(C)]
pub struct yaml_mark_s {
    pub index: size_t,
    pub line: size_t,
    pub column: size_t,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed {
    pub start: *mut yaml_tag_directive_t,
    pub end: *mut yaml_tag_directive_t,
}
pub type yaml_tag_directive_t = yaml_tag_directive_s;
#[derive(Copy, Clone)]
#[repr(C)]
pub struct yaml_tag_directive_s {
    pub handle: *mut yaml_char_t,
    pub prefix: *mut yaml_char_t,
}
pub type yaml_char_t = ::core::ffi::c_uchar;
pub type yaml_version_directive_t = yaml_version_directive_s;
#[derive(Copy, Clone)]
#[repr(C)]
pub struct yaml_version_directive_s {
    pub major: ::core::ffi::c_int,
    pub minor: ::core::ffi::c_int,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_0 {
    pub start: *mut yaml_node_t,
    pub end: *mut yaml_node_t,
    pub top: *mut yaml_node_t,
}
pub type yaml_node_t = yaml_node_s;
#[derive(Copy, Clone)]
#[repr(C)]
pub struct yaml_node_s {
    pub r#type: yaml_node_type_t,
    pub tag: *mut yaml_char_t,
    pub data: C2Rust_Unnamed_1,
    pub start_mark: yaml_mark_t,
    pub end_mark: yaml_mark_t,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub union C2Rust_Unnamed_1 {
    pub scalar: C2Rust_Unnamed_6,
    pub sequence: C2Rust_Unnamed_4,
    pub mapping: C2Rust_Unnamed_2,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_2 {
    pub pairs: C2Rust_Unnamed_3,
    pub style: yaml_mapping_style_t,
}
pub type yaml_mapping_style_t = yaml_mapping_style_e;
#[derive(Clone, Copy, PartialEq, Eq)]
#[repr(transparent)]
pub struct yaml_mapping_style_e(pub ::core::ffi::c_uint);
impl yaml_mapping_style_e {
    pub const YAML_ANY_MAPPING_STYLE: Self = Self(0);
    pub const YAML_BLOCK_MAPPING_STYLE: Self = Self(1);
    pub const YAML_FLOW_MAPPING_STYLE: Self = Self(2);
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_3 {
    pub start: *mut yaml_node_pair_t,
    pub end: *mut yaml_node_pair_t,
    pub top: *mut yaml_node_pair_t,
}
pub type yaml_node_pair_t = yaml_node_pair_s;
#[derive(Copy, Clone)]
#[repr(C)]
pub struct yaml_node_pair_s {
    pub key: ::core::ffi::c_int,
    pub value: ::core::ffi::c_int,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_4 {
    pub items: C2Rust_Unnamed_5,
    pub style: yaml_sequence_style_t,
}
pub type yaml_sequence_style_t = yaml_sequence_style_e;
#[derive(Clone, Copy, PartialEq, Eq)]
#[repr(transparent)]
pub struct yaml_sequence_style_e(pub ::core::ffi::c_uint);
impl yaml_sequence_style_e {
    pub const YAML_ANY_SEQUENCE_STYLE: Self = Self(0);
    pub const YAML_BLOCK_SEQUENCE_STYLE: Self = Self(1);
    pub const YAML_FLOW_SEQUENCE_STYLE: Self = Self(2);
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_5 {
    pub start: *mut yaml_node_item_t,
    pub end: *mut yaml_node_item_t,
    pub top: *mut yaml_node_item_t,
}
pub type yaml_node_item_t = ::core::ffi::c_int;
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_6 {
    pub value: *mut yaml_char_t,
    pub length: size_t,
    pub style: yaml_scalar_style_t,
}
pub type yaml_scalar_style_t = yaml_scalar_style_e;
#[derive(Clone, Copy, PartialEq, Eq)]
#[repr(transparent)]
pub struct yaml_scalar_style_e(pub ::core::ffi::c_uint);
impl yaml_scalar_style_e {
    pub const YAML_ANY_SCALAR_STYLE: Self = Self(0);
    pub const YAML_PLAIN_SCALAR_STYLE: Self = Self(1);
    pub const YAML_SINGLE_QUOTED_SCALAR_STYLE: Self = Self(2);
    pub const YAML_DOUBLE_QUOTED_SCALAR_STYLE: Self = Self(3);
    pub const YAML_LITERAL_SCALAR_STYLE: Self = Self(4);
    pub const YAML_FOLDED_SCALAR_STYLE: Self = Self(5);
}
pub type yaml_node_type_t = yaml_node_type_e;
#[derive(Clone, Copy, PartialEq, Eq)]
#[repr(transparent)]
pub struct yaml_node_type_e(pub ::core::ffi::c_uint);
impl yaml_node_type_e {
    pub const YAML_NO_NODE: Self = Self(0);
    pub const YAML_SCALAR_NODE: Self = Self(1);
    pub const YAML_SEQUENCE_NODE: Self = Self(2);
    pub const YAML_MAPPING_NODE: Self = Self(3);
}
pub type yaml_parser_t = yaml_parser_s;
#[derive(Copy, Clone)]
#[repr(C)]
pub struct yaml_parser_s {
    pub error: yaml_error_type_t,
    pub problem: *const ::core::ffi::c_char,
    pub problem_offset: size_t,
    pub problem_value: ::core::ffi::c_int,
    pub problem_mark: yaml_mark_t,
    pub context: *const ::core::ffi::c_char,
    pub context_mark: yaml_mark_t,
    pub read_handler: Option<yaml_read_handler_t>,
    pub read_handler_data: *mut ::core::ffi::c_void,
    pub input: C2Rust_Unnamed_24,
    pub eof: ::core::ffi::c_int,
    pub buffer: C2Rust_Unnamed_23,
    pub unread: size_t,
    pub raw_buffer: C2Rust_Unnamed_22,
    pub encoding: yaml_encoding_t,
    pub offset: size_t,
    pub mark: yaml_mark_t,
    pub stream_start_produced: ::core::ffi::c_int,
    pub stream_end_produced: ::core::ffi::c_int,
    pub flow_level: ::core::ffi::c_int,
    pub tokens: C2Rust_Unnamed_13,
    pub tokens_parsed: size_t,
    pub token_available: ::core::ffi::c_int,
    pub indents: C2Rust_Unnamed_12,
    pub indent: ::core::ffi::c_int,
    pub simple_key_allowed: ::core::ffi::c_int,
    pub simple_keys: C2Rust_Unnamed_11,
    pub states: C2Rust_Unnamed_10,
    pub state: yaml_parser_state_t,
    pub marks: C2Rust_Unnamed_9,
    pub tag_directives: C2Rust_Unnamed_8,
    pub aliases: C2Rust_Unnamed_7,
    pub document: *mut yaml_document_t,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_7 {
    pub start: *mut yaml_alias_data_t,
    pub end: *mut yaml_alias_data_t,
    pub top: *mut yaml_alias_data_t,
}
pub type yaml_alias_data_t = yaml_alias_data_s;
#[derive(Copy, Clone)]
#[repr(C)]
pub struct yaml_alias_data_s {
    pub anchor: *mut yaml_char_t,
    pub index: ::core::ffi::c_int,
    pub mark: yaml_mark_t,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_8 {
    pub start: *mut yaml_tag_directive_t,
    pub end: *mut yaml_tag_directive_t,
    pub top: *mut yaml_tag_directive_t,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_9 {
    pub start: *mut yaml_mark_t,
    pub end: *mut yaml_mark_t,
    pub top: *mut yaml_mark_t,
}
pub type yaml_parser_state_t = yaml_parser_state_e;
#[derive(Clone, Copy, PartialEq, Eq)]
#[repr(transparent)]
pub struct yaml_parser_state_e(pub ::core::ffi::c_uint);
impl yaml_parser_state_e {
    pub const YAML_PARSE_STREAM_START_STATE: Self = Self(0);
    pub const YAML_PARSE_IMPLICIT_DOCUMENT_START_STATE: Self = Self(1);
    pub const YAML_PARSE_DOCUMENT_START_STATE: Self = Self(2);
    pub const YAML_PARSE_DOCUMENT_CONTENT_STATE: Self = Self(3);
    pub const YAML_PARSE_DOCUMENT_END_STATE: Self = Self(4);
    pub const YAML_PARSE_BLOCK_NODE_STATE: Self = Self(5);
    pub const YAML_PARSE_BLOCK_NODE_OR_INDENTLESS_SEQUENCE_STATE: Self = Self(6);
    pub const YAML_PARSE_FLOW_NODE_STATE: Self = Self(7);
    pub const YAML_PARSE_BLOCK_SEQUENCE_FIRST_ENTRY_STATE: Self = Self(8);
    pub const YAML_PARSE_BLOCK_SEQUENCE_ENTRY_STATE: Self = Self(9);
    pub const YAML_PARSE_INDENTLESS_SEQUENCE_ENTRY_STATE: Self = Self(10);
    pub const YAML_PARSE_BLOCK_MAPPING_FIRST_KEY_STATE: Self = Self(11);
    pub const YAML_PARSE_BLOCK_MAPPING_KEY_STATE: Self = Self(12);
    pub const YAML_PARSE_BLOCK_MAPPING_VALUE_STATE: Self = Self(13);
    pub const YAML_PARSE_FLOW_SEQUENCE_FIRST_ENTRY_STATE: Self = Self(14);
    pub const YAML_PARSE_FLOW_SEQUENCE_ENTRY_STATE: Self = Self(15);
    pub const YAML_PARSE_FLOW_SEQUENCE_ENTRY_MAPPING_KEY_STATE: Self = Self(16);
    pub const YAML_PARSE_FLOW_SEQUENCE_ENTRY_MAPPING_VALUE_STATE: Self = Self(17);
    pub const YAML_PARSE_FLOW_SEQUENCE_ENTRY_MAPPING_END_STATE: Self = Self(18);
    pub const YAML_PARSE_FLOW_MAPPING_FIRST_KEY_STATE: Self = Self(19);
    pub const YAML_PARSE_FLOW_MAPPING_KEY_STATE: Self = Self(20);
    pub const YAML_PARSE_FLOW_MAPPING_VALUE_STATE: Self = Self(21);
    pub const YAML_PARSE_FLOW_MAPPING_EMPTY_VALUE_STATE: Self = Self(22);
    pub const YAML_PARSE_END_STATE: Self = Self(23);
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_10 {
    pub start: *mut yaml_parser_state_t,
    pub end: *mut yaml_parser_state_t,
    pub top: *mut yaml_parser_state_t,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_11 {
    pub start: *mut yaml_simple_key_t,
    pub end: *mut yaml_simple_key_t,
    pub top: *mut yaml_simple_key_t,
}
pub type yaml_simple_key_t = yaml_simple_key_s;
#[derive(Copy, Clone)]
#[repr(C)]
pub struct yaml_simple_key_s {
    pub possible: ::core::ffi::c_int,
    pub required: ::core::ffi::c_int,
    pub token_number: size_t,
    pub mark: yaml_mark_t,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_12 {
    pub start: *mut ::core::ffi::c_int,
    pub end: *mut ::core::ffi::c_int,
    pub top: *mut ::core::ffi::c_int,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_13 {
    pub start: *mut yaml_token_t,
    pub end: *mut yaml_token_t,
    pub head: *mut yaml_token_t,
    pub tail: *mut yaml_token_t,
}
pub type yaml_token_t = yaml_token_s;
#[derive(Copy, Clone)]
#[repr(C)]
pub struct yaml_token_s {
    pub r#type: yaml_token_type_t,
    pub data: C2Rust_Unnamed_14,
    pub start_mark: yaml_mark_t,
    pub end_mark: yaml_mark_t,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub union C2Rust_Unnamed_14 {
    pub stream_start: C2Rust_Unnamed_21,
    pub alias: C2Rust_Unnamed_20,
    pub anchor: C2Rust_Unnamed_19,
    pub tag: C2Rust_Unnamed_18,
    pub scalar: C2Rust_Unnamed_17,
    pub version_directive: C2Rust_Unnamed_16,
    pub tag_directive: C2Rust_Unnamed_15,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_15 {
    pub handle: *mut yaml_char_t,
    pub prefix: *mut yaml_char_t,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_16 {
    pub major: ::core::ffi::c_int,
    pub minor: ::core::ffi::c_int,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_17 {
    pub value: *mut yaml_char_t,
    pub length: size_t,
    pub style: yaml_scalar_style_t,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_18 {
    pub handle: *mut yaml_char_t,
    pub suffix: *mut yaml_char_t,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_19 {
    pub value: *mut yaml_char_t,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_20 {
    pub value: *mut yaml_char_t,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_21 {
    pub encoding: yaml_encoding_t,
}
pub type yaml_encoding_t = yaml_encoding_e;
#[derive(Clone, Copy, PartialEq, Eq)]
#[repr(transparent)]
pub struct yaml_encoding_e(pub ::core::ffi::c_uint);
impl yaml_encoding_e {
    pub const YAML_ANY_ENCODING: Self = Self(0);
    pub const YAML_UTF8_ENCODING: Self = Self(1);
    pub const YAML_UTF16LE_ENCODING: Self = Self(2);
    pub const YAML_UTF16BE_ENCODING: Self = Self(3);
}
pub type yaml_token_type_t = yaml_token_type_e;
#[derive(Clone, Copy, PartialEq, Eq)]
#[repr(transparent)]
pub struct yaml_token_type_e(pub ::core::ffi::c_uint);
impl yaml_token_type_e {
    pub const YAML_NO_TOKEN: Self = Self(0);
    pub const YAML_STREAM_START_TOKEN: Self = Self(1);
    pub const YAML_STREAM_END_TOKEN: Self = Self(2);
    pub const YAML_VERSION_DIRECTIVE_TOKEN: Self = Self(3);
    pub const YAML_TAG_DIRECTIVE_TOKEN: Self = Self(4);
    pub const YAML_DOCUMENT_START_TOKEN: Self = Self(5);
    pub const YAML_DOCUMENT_END_TOKEN: Self = Self(6);
    pub const YAML_BLOCK_SEQUENCE_START_TOKEN: Self = Self(7);
    pub const YAML_BLOCK_MAPPING_START_TOKEN: Self = Self(8);
    pub const YAML_BLOCK_END_TOKEN: Self = Self(9);
    pub const YAML_FLOW_SEQUENCE_START_TOKEN: Self = Self(10);
    pub const YAML_FLOW_SEQUENCE_END_TOKEN: Self = Self(11);
    pub const YAML_FLOW_MAPPING_START_TOKEN: Self = Self(12);
    pub const YAML_FLOW_MAPPING_END_TOKEN: Self = Self(13);
    pub const YAML_BLOCK_ENTRY_TOKEN: Self = Self(14);
    pub const YAML_FLOW_ENTRY_TOKEN: Self = Self(15);
    pub const YAML_KEY_TOKEN: Self = Self(16);
    pub const YAML_VALUE_TOKEN: Self = Self(17);
    pub const YAML_ALIAS_TOKEN: Self = Self(18);
    pub const YAML_ANCHOR_TOKEN: Self = Self(19);
    pub const YAML_TAG_TOKEN: Self = Self(20);
    pub const YAML_SCALAR_TOKEN: Self = Self(21);
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_22 {
    pub start: *mut ::core::ffi::c_uchar,
    pub end: *mut ::core::ffi::c_uchar,
    pub pointer: *mut ::core::ffi::c_uchar,
    pub last: *mut ::core::ffi::c_uchar,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_23 {
    pub start: *mut yaml_char_t,
    pub end: *mut yaml_char_t,
    pub pointer: *mut yaml_char_t,
    pub last: *mut yaml_char_t,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub union C2Rust_Unnamed_24 {
    pub string: C2Rust_Unnamed_25,
    pub file: *mut FILE,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_25 {
    pub start: *const ::core::ffi::c_uchar,
    pub end: *const ::core::ffi::c_uchar,
    pub current: *const ::core::ffi::c_uchar,
}
pub type yaml_read_handler_t = unsafe extern "C" fn(
    *mut ::core::ffi::c_void,
    *mut ::core::ffi::c_uchar,
    size_t,
    *mut size_t,
) -> ::core::ffi::c_int;
pub type yaml_error_type_t = yaml_error_type_e;
#[derive(Clone, Copy, PartialEq, Eq)]
#[repr(transparent)]
pub struct yaml_error_type_e(pub ::core::ffi::c_uint);
impl yaml_error_type_e {
    pub const YAML_NO_ERROR: Self = Self(0);
    pub const YAML_MEMORY_ERROR: Self = Self(1);
    pub const YAML_READER_ERROR: Self = Self(2);
    pub const YAML_SCANNER_ERROR: Self = Self(3);
    pub const YAML_PARSER_ERROR: Self = Self(4);
    pub const YAML_COMPOSER_ERROR: Self = Self(5);
    pub const YAML_WRITER_ERROR: Self = Self(6);
    pub const YAML_EMITTER_ERROR: Self = Self(7);
}
#[derive(Clone, Copy, PartialEq, Eq)]
#[repr(transparent)]
pub struct C2Rust_Unnamed_26(pub ::core::ffi::c_uint);
impl C2Rust_Unnamed_26 {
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
pub const GO2RTC_BASE_PATH: [::core::ffi::c_char; 512] = unsafe {
    ::core::mem::transmute::<
        [u8; 512],
        [::core::ffi::c_char; 512],
    >(
        *b"/go2rtc\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0",
    )
};
static mut base_path_mutex: pthread_mutex_t = pthread_mutex_t {
    __data: __pthread_mutex_s {
        __lock: 0 as ::core::ffi::c_int,
        __count: 0 as ::core::ffi::c_uint,
        __owner: 0 as ::core::ffi::c_int,
        __nusers: 0 as ::core::ffi::c_uint,
        __kind: C2Rust_Unnamed_26::PTHREAD_MUTEX_TIMED_NP.0 as ::core::ffi::c_int,
        __spins: 0 as ::core::ffi::c_short,
        __glibc_reserved: 0 as ::core::ffi::c_short,
        __list: __pthread_internal_list {
            __prev: ::core::ptr::null_mut::<__pthread_internal_list>(),
            __next: ::core::ptr::null_mut::<__pthread_internal_list>(),
        },
    },
};
static mut active_base_path: [::core::ffi::c_char; 512] = GO2RTC_BASE_PATH;
#[unsafe(no_mangle)]
pub unsafe extern "C" fn go2rtc_api_get_base_path() -> *const ::core::ffi::c_char {
    #[thread_local]
    static mut copy: [::core::ffi::c_char; 512] = [0; 512];
    pthread_mutex_lock(&raw mut base_path_mutex);
    memcpy(
        &raw mut copy as *mut ::core::ffi::c_char as *mut ::core::ffi::c_void,
        &raw mut active_base_path as *mut ::core::ffi::c_char as *const ::core::ffi::c_void,
        ::core::mem::size_of::<[::core::ffi::c_char; 512]>(),
    );
    pthread_mutex_unlock(&raw mut base_path_mutex);
    return &raw mut copy as *mut ::core::ffi::c_char;
}
unsafe extern "C" fn mapping_value(
    mut doc: *mut yaml_document_t,
    mut map: *mut yaml_node_t,
    mut key: *const ::core::ffi::c_char,
) -> *mut yaml_node_t {
    if map.is_null() || (*map).r#type.0 != yaml_node_type_e::YAML_MAPPING_NODE.0 {
        return ::core::ptr::null_mut::<yaml_node_t>();
    }
    let mut pair: *mut yaml_node_pair_t = (*map).data.mapping.pairs.start;
    while pair < (*map).data.mapping.pairs.top {
        let mut name: *mut yaml_node_t = yaml_document_get_node(doc, (*pair).key);
        if !name.is_null()
            && (*name).r#type.0 == yaml_node_type_e::YAML_SCALAR_NODE.0
            && strcmp((*name).data.scalar.value as *const ::core::ffi::c_char, key)
                == 0 as ::core::ffi::c_int
        {
            return yaml_document_get_node(doc, (*pair).value);
        }
        pair = pair.offset(1);
    }
    return ::core::ptr::null_mut::<yaml_node_t>();
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn go2rtc_api_apply_base_path_override(
    mut yaml: *const ::core::ffi::c_char,
    mut length: size_t,
) -> bool {
    let mut path: [::core::ffi::c_char; 512] = GO2RTC_BASE_PATH;
    if !yaml.is_null() && length != 0 {
        let mut parser: yaml_parser_t = yaml_parser_t {
            error: yaml_error_type_e::YAML_NO_ERROR,
            problem: ::core::ptr::null::<::core::ffi::c_char>(),
            problem_offset: 0,
            problem_value: 0,
            problem_mark: yaml_mark_t {
                index: 0,
                line: 0,
                column: 0,
            },
            context: ::core::ptr::null::<::core::ffi::c_char>(),
            context_mark: yaml_mark_t {
                index: 0,
                line: 0,
                column: 0,
            },
            read_handler: None,
            read_handler_data: ::core::ptr::null_mut::<::core::ffi::c_void>(),
            input: C2Rust_Unnamed_24 {
                string: C2Rust_Unnamed_25 {
                    start: ::core::ptr::null::<::core::ffi::c_uchar>(),
                    end: ::core::ptr::null::<::core::ffi::c_uchar>(),
                    current: ::core::ptr::null::<::core::ffi::c_uchar>(),
                },
            },
            eof: 0,
            buffer: C2Rust_Unnamed_23 {
                start: ::core::ptr::null_mut::<yaml_char_t>(),
                end: ::core::ptr::null_mut::<yaml_char_t>(),
                pointer: ::core::ptr::null_mut::<yaml_char_t>(),
                last: ::core::ptr::null_mut::<yaml_char_t>(),
            },
            unread: 0,
            raw_buffer: C2Rust_Unnamed_22 {
                start: ::core::ptr::null_mut::<::core::ffi::c_uchar>(),
                end: ::core::ptr::null_mut::<::core::ffi::c_uchar>(),
                pointer: ::core::ptr::null_mut::<::core::ffi::c_uchar>(),
                last: ::core::ptr::null_mut::<::core::ffi::c_uchar>(),
            },
            encoding: yaml_encoding_e::YAML_ANY_ENCODING,
            offset: 0,
            mark: yaml_mark_t {
                index: 0,
                line: 0,
                column: 0,
            },
            stream_start_produced: 0,
            stream_end_produced: 0,
            flow_level: 0,
            tokens: C2Rust_Unnamed_13 {
                start: ::core::ptr::null_mut::<yaml_token_t>(),
                end: ::core::ptr::null_mut::<yaml_token_t>(),
                head: ::core::ptr::null_mut::<yaml_token_t>(),
                tail: ::core::ptr::null_mut::<yaml_token_t>(),
            },
            tokens_parsed: 0,
            token_available: 0,
            indents: C2Rust_Unnamed_12 {
                start: ::core::ptr::null_mut::<::core::ffi::c_int>(),
                end: ::core::ptr::null_mut::<::core::ffi::c_int>(),
                top: ::core::ptr::null_mut::<::core::ffi::c_int>(),
            },
            indent: 0,
            simple_key_allowed: 0,
            simple_keys: C2Rust_Unnamed_11 {
                start: ::core::ptr::null_mut::<yaml_simple_key_t>(),
                end: ::core::ptr::null_mut::<yaml_simple_key_t>(),
                top: ::core::ptr::null_mut::<yaml_simple_key_t>(),
            },
            states: C2Rust_Unnamed_10 {
                start: ::core::ptr::null_mut::<yaml_parser_state_t>(),
                end: ::core::ptr::null_mut::<yaml_parser_state_t>(),
                top: ::core::ptr::null_mut::<yaml_parser_state_t>(),
            },
            state: yaml_parser_state_e::YAML_PARSE_STREAM_START_STATE,
            marks: C2Rust_Unnamed_9 {
                start: ::core::ptr::null_mut::<yaml_mark_t>(),
                end: ::core::ptr::null_mut::<yaml_mark_t>(),
                top: ::core::ptr::null_mut::<yaml_mark_t>(),
            },
            tag_directives: C2Rust_Unnamed_8 {
                start: ::core::ptr::null_mut::<yaml_tag_directive_t>(),
                end: ::core::ptr::null_mut::<yaml_tag_directive_t>(),
                top: ::core::ptr::null_mut::<yaml_tag_directive_t>(),
            },
            aliases: C2Rust_Unnamed_7 {
                start: ::core::ptr::null_mut::<yaml_alias_data_t>(),
                end: ::core::ptr::null_mut::<yaml_alias_data_t>(),
                top: ::core::ptr::null_mut::<yaml_alias_data_t>(),
            },
            document: ::core::ptr::null_mut::<yaml_document_t>(),
        };
        let mut doc: yaml_document_t = yaml_document_t {
            nodes: C2Rust_Unnamed_0 {
                start: ::core::ptr::null_mut::<yaml_node_t>(),
                end: ::core::ptr::null_mut::<yaml_node_t>(),
                top: ::core::ptr::null_mut::<yaml_node_t>(),
            },
            version_directive: ::core::ptr::null_mut::<yaml_version_directive_t>(),
            tag_directives: C2Rust_Unnamed {
                start: ::core::ptr::null_mut::<yaml_tag_directive_t>(),
                end: ::core::ptr::null_mut::<yaml_tag_directive_t>(),
            },
            start_implicit: 0,
            end_implicit: 0,
            start_mark: yaml_mark_t {
                index: 0,
                line: 0,
                column: 0,
            },
            end_mark: yaml_mark_t {
                index: 0,
                line: 0,
                column: 0,
            },
        };
        if yaml_parser_initialize(&raw mut parser) == 0 {
            return r#false != 0;
        }
        yaml_parser_set_input_string(&raw mut parser, yaml as *const ::core::ffi::c_uchar, length);
        let mut loaded: ::core::ffi::c_int = yaml_parser_load(&raw mut parser, &raw mut doc);
        yaml_parser_delete(&raw mut parser);
        if loaded == 0 {
            return r#false != 0;
        }
        let mut api: *mut yaml_node_t = mapping_value(
            &raw mut doc,
            yaml_document_get_root_node(&raw mut doc),
            b"api\0".as_ptr() as *const ::core::ffi::c_char,
        );
        let mut prefix: *mut yaml_node_t = mapping_value(
            &raw mut doc,
            api,
            b"base_path\0".as_ptr() as *const ::core::ffi::c_char,
        );
        if !prefix.is_null()
            && (*prefix).r#type.0 == yaml_node_type_e::YAML_SCALAR_NODE.0
            && (*prefix).data.scalar.style.0 == yaml_scalar_style_e::YAML_PLAIN_SCALAR_STYLE.0
        {
            let mut value: *const ::core::ffi::c_char =
                (*prefix).data.scalar.value as *const ::core::ffi::c_char;
            if *value == 0
                || strcmp(value, b"~\0".as_ptr() as *const ::core::ffi::c_char) == 0
                || strcmp(value, b"null\0".as_ptr() as *const ::core::ffi::c_char) == 0
                || strcmp(value, b"Null\0".as_ptr() as *const ::core::ffi::c_char) == 0
                || strcmp(value, b"NULL\0".as_ptr() as *const ::core::ffi::c_char) == 0
            {
                prefix = ::core::ptr::null_mut::<yaml_node_t>();
            }
        }
        let mut valid: bool = r#true != 0;
        if !prefix.is_null() {
            valid = (*prefix).r#type.0 == yaml_node_type_e::YAML_SCALAR_NODE.0
                && (*prefix).data.scalar.length
                    < ::core::mem::size_of::<[::core::ffi::c_char; 512]>();
            if valid {
                let mut n: size_t = (*prefix).data.scalar.length;
                memcpy(
                    &raw mut path as *mut ::core::ffi::c_char as *mut ::core::ffi::c_void,
                    (*prefix).data.scalar.value as *const ::core::ffi::c_void,
                    n,
                );
                path[n] = '\0' as ::core::ffi::c_char;
                valid = n == 0
                    || path[0usize] as ::core::ffi::c_int == '/' as ::core::ffi::c_int
                        && path[n.wrapping_sub(1 as size_t)] as ::core::ffi::c_int
                            != '/' as ::core::ffi::c_int;
                let mut i: size_t = 0 as size_t;
                while valid as ::core::ffi::c_int != 0 && i < n {
                    let mut c: ::core::ffi::c_uchar = path[i] as ::core::ffi::c_uchar;
                    valid = c as ::core::ffi::c_int >= 'a' as ::core::ffi::c_int
                        && c as ::core::ffi::c_int <= 'z' as ::core::ffi::c_int
                        || c as ::core::ffi::c_int >= 'A' as ::core::ffi::c_int
                            && c as ::core::ffi::c_int <= 'Z' as ::core::ffi::c_int
                        || c as ::core::ffi::c_int >= '0' as ::core::ffi::c_int
                            && c as ::core::ffi::c_int <= '9' as ::core::ffi::c_int
                        || !strchr(
                            b"/-._~\0".as_ptr() as *const ::core::ffi::c_char,
                            c as ::core::ffi::c_int,
                        )
                        .is_null();
                    if c == 0 {
                        valid = r#false != 0;
                    }
                    i = i.wrapping_add(1);
                }
                if !strstr(
                    &raw mut path as *mut ::core::ffi::c_char,
                    b"//\0".as_ptr() as *const ::core::ffi::c_char,
                )
                .is_null()
                    || !strstr(
                        &raw mut path as *mut ::core::ffi::c_char,
                        b"/../\0".as_ptr() as *const ::core::ffi::c_char,
                    )
                    .is_null()
                    || !strstr(
                        &raw mut path as *mut ::core::ffi::c_char,
                        b"/./\0".as_ptr() as *const ::core::ffi::c_char,
                    )
                    .is_null()
                    || n >= 3 as size_t
                        && strcmp(
                            (&raw mut path as *mut ::core::ffi::c_char)
                                .offset(n as isize)
                                .offset(-(3 as ::core::ffi::c_int as isize)),
                            b"/..\0".as_ptr() as *const ::core::ffi::c_char,
                        ) == 0
                    || n >= 2 as size_t
                        && strcmp(
                            (&raw mut path as *mut ::core::ffi::c_char)
                                .offset(n as isize)
                                .offset(-(2 as ::core::ffi::c_int as isize)),
                            b"/.\0".as_ptr() as *const ::core::ffi::c_char,
                        ) == 0
                {
                    valid = r#false != 0;
                }
            }
        }
        yaml_document_delete(&raw mut doc);
        if !valid {
            return r#false != 0;
        }
    }
    pthread_mutex_lock(&raw mut base_path_mutex);
    memcpy(
        &raw mut active_base_path as *mut ::core::ffi::c_char as *mut ::core::ffi::c_void,
        &raw mut path as *mut ::core::ffi::c_char as *const ::core::ffi::c_void,
        ::core::mem::size_of::<[::core::ffi::c_char; 512]>(),
    );
    pthread_mutex_unlock(&raw mut base_path_mutex);
    return r#true != 0;
}
pub const NULL: *mut ::core::ffi::c_void = ::core::ptr::null_mut::<::core::ffi::c_void>();
pub const r#true: ::core::ffi::c_int = 1 as ::core::ffi::c_int;
pub const r#false: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
