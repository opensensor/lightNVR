use ::c2rust_bitfields;
unsafe extern "C" {
    pub type _IO_wide_data;
    pub type _IO_codecvt;
    pub type _IO_marker;
    unsafe fn snprintf(
        __s: *mut ::core::ffi::c_char,
        __maxlen: size_t,
        __format: *const ::core::ffi::c_char,
        ...
    ) -> ::core::ffi::c_int;
    unsafe fn vsnprintf(
        __s: *mut ::core::ffi::c_char,
        __maxlen: size_t,
        __format: *const ::core::ffi::c_char,
        __arg: ::core::ffi::VaList,
    ) -> ::core::ffi::c_int;
    unsafe fn yaml_event_delete(event: *mut yaml_event_t);
    unsafe fn yaml_parser_initialize(parser: *mut yaml_parser_t) -> ::core::ffi::c_int;
    unsafe fn yaml_parser_delete(parser: *mut yaml_parser_t);
    unsafe fn yaml_parser_set_input_string(
        parser: *mut yaml_parser_t,
        input: *const ::core::ffi::c_uchar,
        size: size_t,
    );
    unsafe fn yaml_parser_parse(
        parser: *mut yaml_parser_t,
        event: *mut yaml_event_t,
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
    unsafe fn strcmp(
        __s1: *const ::core::ffi::c_char,
        __s2: *const ::core::ffi::c_char,
    ) -> ::core::ffi::c_int;
    unsafe fn strncmp(
        __s1: *const ::core::ffi::c_char,
        __s2: *const ::core::ffi::c_char,
        __n: size_t,
    ) -> ::core::ffi::c_int;
    unsafe fn strlen(__s: *const ::core::ffi::c_char) -> size_t;
}
pub type __builtin_va_list = [__va_list_tag; 1];
#[derive(Copy, Clone)]
#[repr(C)]
pub struct __va_list_tag {
    pub gp_offset: ::core::ffi::c_uint,
    pub fp_offset: ::core::ffi::c_uint,
    pub overflow_arg_area: *mut ::core::ffi::c_void,
    pub reg_save_area: *mut ::core::ffi::c_void,
}
pub type size_t = usize;
pub type __uint64_t = u64;
pub type __off_t = ::core::ffi::c_long;
pub type __off64_t = ::core::ffi::c_long;
pub type __gnuc_va_list = __builtin_va_list;
pub type va_list = __gnuc_va_list;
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
pub type yaml_event_type_t = yaml_event_type_e;
#[derive(Clone, Copy, PartialEq, Eq)]
#[repr(transparent)]
pub struct yaml_event_type_e(pub ::core::ffi::c_uint);
impl yaml_event_type_e {
    pub const YAML_NO_EVENT: Self = Self(0);
    pub const YAML_STREAM_START_EVENT: Self = Self(1);
    pub const YAML_STREAM_END_EVENT: Self = Self(2);
    pub const YAML_DOCUMENT_START_EVENT: Self = Self(3);
    pub const YAML_DOCUMENT_END_EVENT: Self = Self(4);
    pub const YAML_ALIAS_EVENT: Self = Self(5);
    pub const YAML_SCALAR_EVENT: Self = Self(6);
    pub const YAML_SEQUENCE_START_EVENT: Self = Self(7);
    pub const YAML_SEQUENCE_END_EVENT: Self = Self(8);
    pub const YAML_MAPPING_START_EVENT: Self = Self(9);
    pub const YAML_MAPPING_END_EVENT: Self = Self(10);
}
pub type yaml_event_t = yaml_event_s;
#[derive(Copy, Clone)]
#[repr(C)]
pub struct yaml_event_s {
    pub r#type: yaml_event_type_t,
    pub data: C2Rust_Unnamed_26,
    pub start_mark: yaml_mark_t,
    pub end_mark: yaml_mark_t,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub union C2Rust_Unnamed_26 {
    pub stream_start: C2Rust_Unnamed_34,
    pub document_start: C2Rust_Unnamed_32,
    pub document_end: C2Rust_Unnamed_31,
    pub alias: C2Rust_Unnamed_30,
    pub scalar: C2Rust_Unnamed_29,
    pub sequence_start: C2Rust_Unnamed_28,
    pub mapping_start: C2Rust_Unnamed_27,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_27 {
    pub anchor: *mut yaml_char_t,
    pub tag: *mut yaml_char_t,
    pub implicit: ::core::ffi::c_int,
    pub style: yaml_mapping_style_t,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_28 {
    pub anchor: *mut yaml_char_t,
    pub tag: *mut yaml_char_t,
    pub implicit: ::core::ffi::c_int,
    pub style: yaml_sequence_style_t,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_29 {
    pub anchor: *mut yaml_char_t,
    pub tag: *mut yaml_char_t,
    pub value: *mut yaml_char_t,
    pub length: size_t,
    pub plain_implicit: ::core::ffi::c_int,
    pub quoted_implicit: ::core::ffi::c_int,
    pub style: yaml_scalar_style_t,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_30 {
    pub anchor: *mut yaml_char_t,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_31 {
    pub implicit: ::core::ffi::c_int,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_32 {
    pub version_directive: *mut yaml_version_directive_t,
    pub tag_directives: C2Rust_Unnamed_33,
    pub implicit: ::core::ffi::c_int,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_33 {
    pub start: *mut yaml_tag_directive_t,
    pub end: *mut yaml_tag_directive_t,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_34 {
    pub encoding: yaml_encoding_t,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct yaml_validation_result_t {
    pub valid: ::core::ffi::c_int,
    pub err_message: [::core::ffi::c_char; 256],
    pub err_line: ::core::ffi::c_int,
    pub err_column: ::core::ffi::c_int,
    pub duplicate_keys: ::core::ffi::c_int,
    pub non_mapping_root: ::core::ffi::c_int,
    pub parse_error: ::core::ffi::c_int,
    pub warnings: [[::core::ffi::c_char; 192]; 16],
    pub warning_count: ::core::ffi::c_int,
}
pub const YAML_VALIDATE_MAX_WARNINGS: ::core::ffi::c_int = 16 as ::core::ffi::c_int;
pub const YAML_VALIDATE_WARN_LEN: ::core::ffi::c_int = 192 as ::core::ffi::c_int;
unsafe extern "C" fn set_err(
    mut err_buf: *mut ::core::ffi::c_char,
    mut err_size: size_t,
    mut msg: *const ::core::ffi::c_char,
) {
    if err_buf.is_null() || err_size == 0 as size_t || msg.is_null() {
        return;
    }
    let mut n: size_t = strlen(msg);
    if n >= err_size {
        n = err_size.wrapping_sub(1 as size_t);
    }
    memcpy(
        err_buf as *mut ::core::ffi::c_void,
        msg as *const ::core::ffi::c_void,
        n,
    );
    *err_buf.offset(n as isize) = '\0' as ::core::ffi::c_char;
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn yaml_validate_is_available() -> ::core::ffi::c_int {
    return 1 as ::core::ffi::c_int;
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn yaml_validate_str(
    mut src: *const ::core::ffi::c_char,
    mut len: size_t,
    mut err_buf: *mut ::core::ffi::c_char,
    mut err_size: size_t,
) -> ::core::ffi::c_int {
    if !err_buf.is_null() && err_size > 0 as size_t {
        *err_buf.offset(0isize) = '\0' as ::core::ffi::c_char;
    }
    if src.is_null() || len == 0 as size_t {
        return 0 as ::core::ffi::c_int;
    }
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
    if yaml_parser_initialize(&raw mut parser) == 0 {
        set_err(
            err_buf,
            err_size,
            b"failed to initialize YAML parser\0".as_ptr() as *const ::core::ffi::c_char,
        );
        return -1 as ::core::ffi::c_int;
    }
    yaml_parser_set_input_string(&raw mut parser, src as *const ::core::ffi::c_uchar, len);
    let mut rc: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
    loop {
        let mut event: yaml_event_t = yaml_event_t {
            r#type: yaml_event_type_e::YAML_NO_EVENT,
            data: C2Rust_Unnamed_26 {
                stream_start: C2Rust_Unnamed_34 {
                    encoding: yaml_encoding_e::YAML_ANY_ENCODING,
                },
            },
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
        if yaml_parser_parse(&raw mut parser, &raw mut event) == 0 {
            let mut problem: *const ::core::ffi::c_char = if !parser.problem.is_null() {
                parser.problem
            } else {
                b"YAML parse error\0".as_ptr() as *const ::core::ffi::c_char
            };
            let mut context: *const ::core::ffi::c_char = if !parser.context.is_null() {
                parser.context
            } else {
                ::core::ptr::null::<::core::ffi::c_char>()
            };
            let mut line: size_t = parser.problem_mark.line.wrapping_add(1 as size_t);
            let mut column: size_t = parser.problem_mark.column.wrapping_add(1 as size_t);
            if !err_buf.is_null() && err_size > 0 as size_t {
                if !context.is_null() {
                    snprintf(
                        err_buf,
                        err_size,
                        b"YAML parse error: %s (%s) at line %zu, column %zu\0".as_ptr()
                            as *const ::core::ffi::c_char,
                        problem,
                        context,
                        line,
                        column,
                    );
                } else {
                    snprintf(
                        err_buf,
                        err_size,
                        b"YAML parse error: %s at line %zu, column %zu\0".as_ptr()
                            as *const ::core::ffi::c_char,
                        problem,
                        line,
                        column,
                    );
                }
            }
            rc = -1 as ::core::ffi::c_int;
            break;
        } else {
            let mut done: ::core::ffi::c_int = (event.r#type.0
                == yaml_event_type_e::YAML_STREAM_END_EVENT.0)
                as ::core::ffi::c_int;
            yaml_event_delete(&raw mut event);
            if done != 0 {
                break;
            }
        }
    }
    yaml_parser_delete(&raw mut parser);
    return rc;
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn yaml_is_mapping_root(
    mut src: *const ::core::ffi::c_char,
    mut len: size_t,
) -> ::core::ffi::c_int {
    if src.is_null() || len == 0 as size_t {
        return 0 as ::core::ffi::c_int;
    }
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
    if yaml_parser_initialize(&raw mut parser) == 0 {
        return -1 as ::core::ffi::c_int;
    }
    yaml_parser_set_input_string(&raw mut parser, src as *const ::core::ffi::c_uchar, len);
    let mut result: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
    let mut saw_stream_start: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
    let mut saw_document_start: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
    loop {
        let mut event: yaml_event_t = yaml_event_t {
            r#type: yaml_event_type_e::YAML_NO_EVENT,
            data: C2Rust_Unnamed_26 {
                stream_start: C2Rust_Unnamed_34 {
                    encoding: yaml_encoding_e::YAML_ANY_ENCODING,
                },
            },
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
        if yaml_parser_parse(&raw mut parser, &raw mut event) == 0 {
            result = -1 as ::core::ffi::c_int;
            break;
        } else {
            let mut t: yaml_event_type_t = event.r#type;
            yaml_event_delete(&raw mut event);
            match t {
                yaml_event_type_e::YAML_STREAM_START_EVENT => {
                    saw_stream_start = 1 as ::core::ffi::c_int;
                }
                yaml_event_type_e::YAML_DOCUMENT_START_EVENT => {
                    saw_document_start = 1 as ::core::ffi::c_int;
                }
                yaml_event_type_e::YAML_MAPPING_START_EVENT => {
                    if saw_stream_start != 0 && saw_document_start != 0 {
                        result = 1 as ::core::ffi::c_int;
                    }
                    break;
                }
                yaml_event_type_e::YAML_SCALAR_EVENT
                | yaml_event_type_e::YAML_SEQUENCE_START_EVENT
                | yaml_event_type_e::YAML_ALIAS_EVENT => {
                    break;
                }
                yaml_event_type_e::YAML_DOCUMENT_END_EVENT
                | yaml_event_type_e::YAML_STREAM_END_EVENT => {
                    break;
                }
                _ => {}
            }
        }
    }
    yaml_parser_delete(&raw mut parser);
    return result;
}
static mut k_known_go2rtc_sections: [*const ::core::ffi::c_char; 19] = [
    b"api\0".as_ptr() as *const ::core::ffi::c_char,
    b"app\0".as_ptr() as *const ::core::ffi::c_char,
    b"echo\0".as_ptr() as *const ::core::ffi::c_char,
    b"ffmpeg\0".as_ptr() as *const ::core::ffi::c_char,
    b"hass\0".as_ptr() as *const ::core::ffi::c_char,
    b"hls\0".as_ptr() as *const ::core::ffi::c_char,
    b"homekit\0".as_ptr() as *const ::core::ffi::c_char,
    b"log\0".as_ptr() as *const ::core::ffi::c_char,
    b"mqtt\0".as_ptr() as *const ::core::ffi::c_char,
    b"ngrok\0".as_ptr() as *const ::core::ffi::c_char,
    b"pinggy\0".as_ptr() as *const ::core::ffi::c_char,
    b"preload\0".as_ptr() as *const ::core::ffi::c_char,
    b"publish\0".as_ptr() as *const ::core::ffi::c_char,
    b"rtsp\0".as_ptr() as *const ::core::ffi::c_char,
    b"srtp\0".as_ptr() as *const ::core::ffi::c_char,
    b"streams\0".as_ptr() as *const ::core::ffi::c_char,
    b"webrtc\0".as_ptr() as *const ::core::ffi::c_char,
    b"webtorrent\0".as_ptr() as *const ::core::ffi::c_char,
    ::core::ptr::null::<::core::ffi::c_char>(),
];
unsafe extern "C" fn section_is_known(mut name: *const ::core::ffi::c_char) -> ::core::ffi::c_int {
    if name.is_null() {
        return 0 as ::core::ffi::c_int;
    }
    let mut i: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
    while !k_known_go2rtc_sections[i as usize].is_null() {
        if strcmp(name, k_known_go2rtc_sections[i as usize]) == 0 as ::core::ffi::c_int {
            return 1 as ::core::ffi::c_int;
        }
        i += 1;
    }
    return 0 as ::core::ffi::c_int;
}
unsafe extern "C" fn result_add_warning(
    mut r: *mut yaml_validation_result_t,
    mut fmt: *const ::core::ffi::c_char,
    mut c2rust_args: ...
) {
    if r.is_null() || (*r).warning_count >= YAML_VALIDATE_MAX_WARNINGS {
        return;
    }
    let mut ap: ::core::ffi::VaList;
    ap = c2rust_args.clone();
    vsnprintf(
        &raw mut *(&raw mut (*r).warnings as *mut [::core::ffi::c_char; 192])
            .offset((*r).warning_count as isize) as *mut ::core::ffi::c_char,
        YAML_VALIDATE_WARN_LEN as size_t,
        fmt,
        ap.clone(),
    );
    (*r).warning_count += 1;
}
pub const SEEN_KEYS_MAX: ::core::ffi::c_int = 64 as ::core::ffi::c_int;
pub const SEEN_KEY_LEN: ::core::ffi::c_int = 96 as ::core::ffi::c_int;
#[unsafe(no_mangle)]
pub unsafe extern "C" fn yaml_validate_go2rtc_override(
    mut src: *const ::core::ffi::c_char,
    mut len: size_t,
    mut out: *mut yaml_validation_result_t,
) {
    if out.is_null() {
        return;
    }
    memset(
        out as *mut ::core::ffi::c_void,
        0 as ::core::ffi::c_int,
        ::core::mem::size_of::<yaml_validation_result_t>(),
    );
    (*out).valid = 1 as ::core::ffi::c_int;
    if src.is_null() || len == 0 as size_t {
        return;
    }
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
    if yaml_parser_initialize(&raw mut parser) == 0 {
        (*out).valid = 0 as ::core::ffi::c_int;
        (*out).parse_error = 1 as ::core::ffi::c_int;
        snprintf(
            &raw mut (*out).err_message as *mut ::core::ffi::c_char,
            ::core::mem::size_of::<[::core::ffi::c_char; 256]>(),
            b"failed to initialize YAML parser\0".as_ptr() as *const ::core::ffi::c_char,
        );
        return;
    }
    yaml_parser_set_input_string(&raw mut parser, src as *const ::core::ffi::c_uchar, len);
    let mut depth: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
    let mut saw_root_mapping: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
    let mut saw_any_root_node: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
    let mut expecting_key_at_depth_1: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
    let mut seen: [[::core::ffi::c_char; 96]; 64] = [[0; 96]; 64];
    let mut seen_count: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
    let mut rc: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
    loop {
        let mut event: yaml_event_t = yaml_event_t {
            r#type: yaml_event_type_e::YAML_NO_EVENT,
            data: C2Rust_Unnamed_26 {
                stream_start: C2Rust_Unnamed_34 {
                    encoding: yaml_encoding_e::YAML_ANY_ENCODING,
                },
            },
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
        if yaml_parser_parse(&raw mut parser, &raw mut event) == 0 {
            let mut problem: *const ::core::ffi::c_char = if !parser.problem.is_null() {
                parser.problem
            } else {
                b"YAML parse error\0".as_ptr() as *const ::core::ffi::c_char
            };
            let mut context: *const ::core::ffi::c_char = if !parser.context.is_null() {
                parser.context
            } else {
                ::core::ptr::null::<::core::ffi::c_char>()
            };
            let mut line: size_t = parser.problem_mark.line.wrapping_add(1 as size_t);
            let mut column: size_t = parser.problem_mark.column.wrapping_add(1 as size_t);
            (*out).valid = 0 as ::core::ffi::c_int;
            (*out).parse_error = 1 as ::core::ffi::c_int;
            (*out).err_line = line as ::core::ffi::c_int;
            (*out).err_column = column as ::core::ffi::c_int;
            if !context.is_null() {
                snprintf(
                    &raw mut (*out).err_message as *mut ::core::ffi::c_char,
                    ::core::mem::size_of::<[::core::ffi::c_char; 256]>(),
                    b"YAML parse error: %s (%s) at line %zu, column %zu\0".as_ptr()
                        as *const ::core::ffi::c_char,
                    problem,
                    context,
                    line,
                    column,
                );
            } else {
                snprintf(
                    &raw mut (*out).err_message as *mut ::core::ffi::c_char,
                    ::core::mem::size_of::<[::core::ffi::c_char; 256]>(),
                    b"YAML parse error: %s at line %zu, column %zu\0".as_ptr()
                        as *const ::core::ffi::c_char,
                    problem,
                    line,
                    column,
                );
            }
            rc = -1 as ::core::ffi::c_int;
            break;
        } else {
            match event.r#type {
                yaml_event_type_e::YAML_MAPPING_START_EVENT => {
                    depth += 1;
                    if depth == 1 as ::core::ffi::c_int {
                        saw_root_mapping = 1 as ::core::ffi::c_int;
                        saw_any_root_node = 1 as ::core::ffi::c_int;
                        expecting_key_at_depth_1 = 1 as ::core::ffi::c_int;
                    }
                }
                yaml_event_type_e::YAML_MAPPING_END_EVENT => {
                    depth -= 1;
                    if depth == 1 as ::core::ffi::c_int {
                        expecting_key_at_depth_1 = 1 as ::core::ffi::c_int;
                    }
                }
                yaml_event_type_e::YAML_SEQUENCE_START_EVENT => {
                    depth += 1;
                    if depth == 1 as ::core::ffi::c_int {
                        saw_any_root_node = 1 as ::core::ffi::c_int;
                    }
                }
                yaml_event_type_e::YAML_SEQUENCE_END_EVENT => {
                    depth -= 1;
                    if depth == 1 as ::core::ffi::c_int {
                        expecting_key_at_depth_1 = 1 as ::core::ffi::c_int;
                    }
                }
                yaml_event_type_e::YAML_SCALAR_EVENT => {
                    if depth == 1 as ::core::ffi::c_int && expecting_key_at_depth_1 != 0 {
                        let mut key: *const ::core::ffi::c_char =
                            event.data.scalar.value as *const ::core::ffi::c_char;
                        let mut key_len: size_t = event.data.scalar.length;
                        let mut klen: size_t =
                            if key_len < (SEEN_KEY_LEN - 1 as ::core::ffi::c_int) as size_t {
                                key_len
                            } else {
                                (SEEN_KEY_LEN - 1 as ::core::ffi::c_int) as size_t
                            };
                        let mut dup: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
                        let mut i: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
                        while i < seen_count {
                            if strncmp(
                                &raw mut *(&raw mut seen as *mut [::core::ffi::c_char; 96])
                                    .offset(i as isize)
                                    as *mut ::core::ffi::c_char,
                                key,
                                klen,
                            ) == 0 as ::core::ffi::c_int
                                && seen[i as usize][klen] as ::core::ffi::c_int
                                    == '\0' as ::core::ffi::c_int
                            {
                                dup = 1 as ::core::ffi::c_int;
                                break;
                            } else {
                                i += 1;
                            }
                        }
                        if dup != 0 {
                            (*out).duplicate_keys = 1 as ::core::ffi::c_int;
                            if (*out).valid != 0 {
                                (*out).valid = 0 as ::core::ffi::c_int;
                                (*out).err_line = event.start_mark.line.wrapping_add(1 as size_t)
                                    as ::core::ffi::c_int;
                                (*out).err_column =
                                    event.start_mark.column.wrapping_add(1 as size_t)
                                        as ::core::ffi::c_int;
                                snprintf(
                                    &raw mut (*out).err_message as *mut ::core::ffi::c_char,
                                    ::core::mem::size_of::<[::core::ffi::c_char; 256]>(),
                                    b"duplicate top-level key '%.*s' at line %d, column %d \xE2\x80\x94 go2rtc's YAML parser rejects duplicate mapping keys\0"
                                        .as_ptr() as *const ::core::ffi::c_char,
                                    klen as ::core::ffi::c_int,
                                    key,
                                    (*out).err_line,
                                    (*out).err_column,
                                );
                            }
                        } else if seen_count < SEEN_KEYS_MAX {
                            memcpy(
                                &raw mut *(&raw mut seen as *mut [::core::ffi::c_char; 96])
                                    .offset(seen_count as isize)
                                    as *mut ::core::ffi::c_char
                                    as *mut ::core::ffi::c_void,
                                key as *const ::core::ffi::c_void,
                                klen,
                            );
                            seen[seen_count as usize][klen] = '\0' as ::core::ffi::c_char;
                            if section_is_known(
                                &raw mut *(&raw mut seen as *mut [::core::ffi::c_char; 96])
                                    .offset(seen_count as isize)
                                    as *mut ::core::ffi::c_char,
                            ) == 0
                            {
                                result_add_warning(
                                    out,
                                    b"unknown top-level section '%s' (not in known go2rtc sections; will be passed through but may be a typo)\0"
                                        .as_ptr() as *const ::core::ffi::c_char,
                                    &raw mut *(&raw mut seen as *mut [::core::ffi::c_char; 96])
                                        .offset(seen_count as isize) as *mut ::core::ffi::c_char,
                                );
                            }
                            seen_count += 1;
                        }
                        expecting_key_at_depth_1 = 0 as ::core::ffi::c_int;
                    } else if depth == 1 as ::core::ffi::c_int && expecting_key_at_depth_1 == 0 {
                        expecting_key_at_depth_1 = 1 as ::core::ffi::c_int;
                    } else if depth == 0 as ::core::ffi::c_int {
                        saw_any_root_node = 1 as ::core::ffi::c_int;
                        (*out).non_mapping_root = 1 as ::core::ffi::c_int;
                        if (*out).valid != 0 {
                            (*out).valid = 0 as ::core::ffi::c_int;
                            snprintf(
                                &raw mut (*out).err_message as *mut ::core::ffi::c_char,
                                ::core::mem::size_of::<[::core::ffi::c_char; 256]>(),
                                b"go2rtc override must be a top-level YAML mapping (got a scalar)\0"
                                    .as_ptr()
                                    as *const ::core::ffi::c_char,
                            );
                        }
                    }
                }
                yaml_event_type_e::YAML_ALIAS_EVENT => {
                    if depth == 1 as ::core::ffi::c_int && expecting_key_at_depth_1 != 0 {
                        result_add_warning(
                            out,
                            b"YAML alias used as a top-level key \xE2\x80\x94 duplicate-key detection cannot follow this\0"
                                .as_ptr() as *const ::core::ffi::c_char,
                        );
                        expecting_key_at_depth_1 = 0 as ::core::ffi::c_int;
                    } else if depth == 1 as ::core::ffi::c_int {
                        expecting_key_at_depth_1 = 1 as ::core::ffi::c_int;
                    } else if depth == 0 as ::core::ffi::c_int {
                        saw_any_root_node = 1 as ::core::ffi::c_int;
                    }
                }
                yaml_event_type_e::YAML_DOCUMENT_END_EVENT => {
                    if saw_any_root_node != 0 && saw_root_mapping == 0 && (*out).valid != 0 {
                        (*out).non_mapping_root = 1 as ::core::ffi::c_int;
                        (*out).valid = 0 as ::core::ffi::c_int;
                        snprintf(
                            &raw mut (*out).err_message as *mut ::core::ffi::c_char,
                            ::core::mem::size_of::<[::core::ffi::c_char; 256]>(),
                            b"go2rtc override must be a top-level YAML mapping (got a non-mapping document)\0"
                                .as_ptr() as *const ::core::ffi::c_char,
                        );
                    }
                }
                yaml_event_type_e::YAML_STREAM_END_EVENT => {
                    yaml_event_delete(&raw mut event);
                    break;
                }
                yaml_event_type_e::YAML_STREAM_START_EVENT
                | yaml_event_type_e::YAML_DOCUMENT_START_EVENT
                | _ => {}
            }
            yaml_event_delete(&raw mut event);
        }
    }
    yaml_parser_delete(&raw mut parser);
}
pub const NULL: *mut ::core::ffi::c_void = ::core::ptr::null_mut::<::core::ffi::c_void>();
