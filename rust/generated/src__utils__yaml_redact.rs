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
    unsafe fn yaml_emitter_initialize(emitter: *mut yaml_emitter_t) -> ::core::ffi::c_int;
    unsafe fn yaml_emitter_delete(emitter: *mut yaml_emitter_t);
    unsafe fn yaml_emitter_set_output(
        emitter: *mut yaml_emitter_t,
        handler: Option<yaml_write_handler_t>,
        data: *mut ::core::ffi::c_void,
    );
    unsafe fn yaml_emitter_set_canonical(
        emitter: *mut yaml_emitter_t,
        canonical: ::core::ffi::c_int,
    );
    unsafe fn yaml_emitter_set_indent(emitter: *mut yaml_emitter_t, indent: ::core::ffi::c_int);
    unsafe fn yaml_emitter_set_unicode(emitter: *mut yaml_emitter_t, unicode: ::core::ffi::c_int);
    unsafe fn yaml_emitter_emit(
        emitter: *mut yaml_emitter_t,
        event: *mut yaml_event_t,
    ) -> ::core::ffi::c_int;
    unsafe fn yaml_emitter_flush(emitter: *mut yaml_emitter_t) -> ::core::ffi::c_int;
    unsafe fn memcpy(
        __dest: *mut ::core::ffi::c_void,
        __src: *const ::core::ffi::c_void,
        __n: size_t,
    ) -> *mut ::core::ffi::c_void;
    unsafe fn strncmp(
        __s1: *const ::core::ffi::c_char,
        __s2: *const ::core::ffi::c_char,
        __n: size_t,
    ) -> ::core::ffi::c_int;
    unsafe fn strdup(__s: *const ::core::ffi::c_char) -> *mut ::core::ffi::c_char;
    unsafe fn strstr(
        __haystack: *const ::core::ffi::c_char,
        __needle: *const ::core::ffi::c_char,
    ) -> *mut ::core::ffi::c_char;
    unsafe fn strlen(__s: *const ::core::ffi::c_char) -> size_t;
    unsafe fn malloc(__size: size_t) -> *mut ::core::ffi::c_void;
    unsafe fn realloc(__ptr: *mut ::core::ffi::c_void, __size: size_t) -> *mut ::core::ffi::c_void;
    unsafe fn free(__ptr: *mut ::core::ffi::c_void);
}
pub type size_t = usize;
pub type __uint64_t = u64;
pub type __off_t = ::core::ffi::c_long;
pub type __off64_t = ::core::ffi::c_long;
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
pub struct growbuf_t {
    pub buf: *mut ::core::ffi::c_char,
    pub len: size_t,
    pub cap: size_t,
    pub oom: ::core::ffi::c_int,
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
pub type yaml_emitter_t = yaml_emitter_s;
#[derive(Copy, Clone)]
#[repr(C)]
pub struct yaml_emitter_s {
    pub error: yaml_error_type_t,
    pub problem: *const ::core::ffi::c_char,
    pub write_handler: Option<yaml_write_handler_t>,
    pub write_handler_data: *mut ::core::ffi::c_void,
    pub output: C2Rust_Unnamed_44,
    pub buffer: C2Rust_Unnamed_43,
    pub raw_buffer: C2Rust_Unnamed_42,
    pub encoding: yaml_encoding_t,
    pub canonical: ::core::ffi::c_int,
    pub best_indent: ::core::ffi::c_int,
    pub best_width: ::core::ffi::c_int,
    pub unicode: ::core::ffi::c_int,
    pub line_break: yaml_break_t,
    pub states: C2Rust_Unnamed_41,
    pub state: yaml_emitter_state_t,
    pub events: C2Rust_Unnamed_31,
    pub indents: C2Rust_Unnamed_30,
    pub tag_directives: C2Rust_Unnamed_29,
    pub indent: ::core::ffi::c_int,
    pub flow_level: ::core::ffi::c_int,
    pub root_context: ::core::ffi::c_int,
    pub sequence_context: ::core::ffi::c_int,
    pub mapping_context: ::core::ffi::c_int,
    pub simple_key_context: ::core::ffi::c_int,
    pub line: ::core::ffi::c_int,
    pub column: ::core::ffi::c_int,
    pub whitespace: ::core::ffi::c_int,
    pub indention: ::core::ffi::c_int,
    pub open_ended: ::core::ffi::c_int,
    pub anchor_data: C2Rust_Unnamed_28,
    pub tag_data: C2Rust_Unnamed_27,
    pub scalar_data: C2Rust_Unnamed_26,
    pub opened: ::core::ffi::c_int,
    pub closed: ::core::ffi::c_int,
    pub anchors: *mut yaml_anchors_t,
    pub last_anchor_id: ::core::ffi::c_int,
    pub document: *mut yaml_document_t,
}
pub type yaml_anchors_t = yaml_anchors_s;
#[derive(Copy, Clone)]
#[repr(C)]
pub struct yaml_anchors_s {
    pub references: ::core::ffi::c_int,
    pub anchor: ::core::ffi::c_int,
    pub serialized: ::core::ffi::c_int,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_26 {
    pub value: *mut yaml_char_t,
    pub length: size_t,
    pub multiline: ::core::ffi::c_int,
    pub flow_plain_allowed: ::core::ffi::c_int,
    pub block_plain_allowed: ::core::ffi::c_int,
    pub single_quoted_allowed: ::core::ffi::c_int,
    pub block_allowed: ::core::ffi::c_int,
    pub style: yaml_scalar_style_t,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_27 {
    pub handle: *mut yaml_char_t,
    pub handle_length: size_t,
    pub suffix: *mut yaml_char_t,
    pub suffix_length: size_t,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_28 {
    pub anchor: *mut yaml_char_t,
    pub anchor_length: size_t,
    pub alias: ::core::ffi::c_int,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_29 {
    pub start: *mut yaml_tag_directive_t,
    pub end: *mut yaml_tag_directive_t,
    pub top: *mut yaml_tag_directive_t,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_30 {
    pub start: *mut ::core::ffi::c_int,
    pub end: *mut ::core::ffi::c_int,
    pub top: *mut ::core::ffi::c_int,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_31 {
    pub start: *mut yaml_event_t,
    pub end: *mut yaml_event_t,
    pub head: *mut yaml_event_t,
    pub tail: *mut yaml_event_t,
}
pub type yaml_event_t = yaml_event_s;
#[derive(Copy, Clone)]
#[repr(C)]
pub struct yaml_event_s {
    pub r#type: yaml_event_type_t,
    pub data: C2Rust_Unnamed_32,
    pub start_mark: yaml_mark_t,
    pub end_mark: yaml_mark_t,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub union C2Rust_Unnamed_32 {
    pub stream_start: C2Rust_Unnamed_40,
    pub document_start: C2Rust_Unnamed_38,
    pub document_end: C2Rust_Unnamed_37,
    pub alias: C2Rust_Unnamed_36,
    pub scalar: C2Rust_Unnamed_35,
    pub sequence_start: C2Rust_Unnamed_34,
    pub mapping_start: C2Rust_Unnamed_33,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_33 {
    pub anchor: *mut yaml_char_t,
    pub tag: *mut yaml_char_t,
    pub implicit: ::core::ffi::c_int,
    pub style: yaml_mapping_style_t,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_34 {
    pub anchor: *mut yaml_char_t,
    pub tag: *mut yaml_char_t,
    pub implicit: ::core::ffi::c_int,
    pub style: yaml_sequence_style_t,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_35 {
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
pub struct C2Rust_Unnamed_36 {
    pub anchor: *mut yaml_char_t,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_37 {
    pub implicit: ::core::ffi::c_int,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_38 {
    pub version_directive: *mut yaml_version_directive_t,
    pub tag_directives: C2Rust_Unnamed_39,
    pub implicit: ::core::ffi::c_int,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_39 {
    pub start: *mut yaml_tag_directive_t,
    pub end: *mut yaml_tag_directive_t,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_40 {
    pub encoding: yaml_encoding_t,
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
pub type yaml_emitter_state_t = yaml_emitter_state_e;
#[derive(Clone, Copy, PartialEq, Eq)]
#[repr(transparent)]
pub struct yaml_emitter_state_e(pub ::core::ffi::c_uint);
impl yaml_emitter_state_e {
    pub const YAML_EMIT_STREAM_START_STATE: Self = Self(0);
    pub const YAML_EMIT_FIRST_DOCUMENT_START_STATE: Self = Self(1);
    pub const YAML_EMIT_DOCUMENT_START_STATE: Self = Self(2);
    pub const YAML_EMIT_DOCUMENT_CONTENT_STATE: Self = Self(3);
    pub const YAML_EMIT_DOCUMENT_END_STATE: Self = Self(4);
    pub const YAML_EMIT_FLOW_SEQUENCE_FIRST_ITEM_STATE: Self = Self(5);
    pub const YAML_EMIT_FLOW_SEQUENCE_ITEM_STATE: Self = Self(6);
    pub const YAML_EMIT_FLOW_MAPPING_FIRST_KEY_STATE: Self = Self(7);
    pub const YAML_EMIT_FLOW_MAPPING_KEY_STATE: Self = Self(8);
    pub const YAML_EMIT_FLOW_MAPPING_SIMPLE_VALUE_STATE: Self = Self(9);
    pub const YAML_EMIT_FLOW_MAPPING_VALUE_STATE: Self = Self(10);
    pub const YAML_EMIT_BLOCK_SEQUENCE_FIRST_ITEM_STATE: Self = Self(11);
    pub const YAML_EMIT_BLOCK_SEQUENCE_ITEM_STATE: Self = Self(12);
    pub const YAML_EMIT_BLOCK_MAPPING_FIRST_KEY_STATE: Self = Self(13);
    pub const YAML_EMIT_BLOCK_MAPPING_KEY_STATE: Self = Self(14);
    pub const YAML_EMIT_BLOCK_MAPPING_SIMPLE_VALUE_STATE: Self = Self(15);
    pub const YAML_EMIT_BLOCK_MAPPING_VALUE_STATE: Self = Self(16);
    pub const YAML_EMIT_END_STATE: Self = Self(17);
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_41 {
    pub start: *mut yaml_emitter_state_t,
    pub end: *mut yaml_emitter_state_t,
    pub top: *mut yaml_emitter_state_t,
}
pub type yaml_break_t = yaml_break_e;
#[derive(Clone, Copy, PartialEq, Eq)]
#[repr(transparent)]
pub struct yaml_break_e(pub ::core::ffi::c_uint);
impl yaml_break_e {
    pub const YAML_ANY_BREAK: Self = Self(0);
    pub const YAML_CR_BREAK: Self = Self(1);
    pub const YAML_LN_BREAK: Self = Self(2);
    pub const YAML_CRLN_BREAK: Self = Self(3);
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_42 {
    pub start: *mut ::core::ffi::c_uchar,
    pub end: *mut ::core::ffi::c_uchar,
    pub pointer: *mut ::core::ffi::c_uchar,
    pub last: *mut ::core::ffi::c_uchar,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_43 {
    pub start: *mut yaml_char_t,
    pub end: *mut yaml_char_t,
    pub pointer: *mut yaml_char_t,
    pub last: *mut yaml_char_t,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub union C2Rust_Unnamed_44 {
    pub string: C2Rust_Unnamed_45,
    pub file: *mut FILE,
}
#[derive(Copy, Clone)]
#[repr(C)]
pub struct C2Rust_Unnamed_45 {
    pub buffer: *mut ::core::ffi::c_uchar,
    pub size: size_t,
    pub size_written: *mut size_t,
}
pub type yaml_write_handler_t = unsafe extern "C" fn(
    *mut ::core::ffi::c_void,
    *mut ::core::ffi::c_uchar,
    size_t,
) -> ::core::ffi::c_int;
#[derive(Copy, Clone)]
#[repr(C)]
pub struct stack_frame_t {
    pub r#type: frame_type_t,
    pub key: [::core::ffi::c_char; 128],
    pub expecting_key: ::core::ffi::c_int,
    pub seq_index: ::core::ffi::c_int,
}
#[derive(Clone, Copy, PartialEq, Eq)]
#[repr(transparent)]
pub struct frame_type_t(pub ::core::ffi::c_uint);
impl frame_type_t {
    pub const FRAME_MAP: Self = Self(0);
    pub const FRAME_SEQ: Self = Self(1);
}
pub const REDACTED_LITERAL: [::core::ffi::c_char; 11] =
    unsafe { ::core::mem::transmute::<[u8; 11], [::core::ffi::c_char; 11]>(*b"<redacted>\0") };
pub const STACK_MAX: ::core::ffi::c_int = 32 as ::core::ffi::c_int;
pub const KEY_LEN: ::core::ffi::c_int = 128 as ::core::ffi::c_int;
unsafe extern "C" fn frame_keys_equal(
    mut f: *const stack_frame_t,
    mut literal: *const ::core::ffi::c_char,
) -> ::core::ffi::c_int {
    return ((*f).r#type.0 == frame_type_t::FRAME_MAP.0
        && strncmp(
            &raw const (*f).key as *const ::core::ffi::c_char,
            literal,
            KEY_LEN as size_t,
        ) == 0 as ::core::ffi::c_int) as ::core::ffi::c_int;
}
unsafe extern "C" fn path_matches_full_redact(
    mut stack: *const stack_frame_t,
    mut depth: ::core::ffi::c_int,
) -> ::core::ffi::c_int {
    if depth < 2 as ::core::ffi::c_int {
        return 0 as ::core::ffi::c_int;
    }
    if depth == 2 as ::core::ffi::c_int {
        let mut root: *const stack_frame_t = stack.offset(0isize);
        let mut sub: *const stack_frame_t = stack.offset(1isize);
        if (*root).r#type.0 != frame_type_t::FRAME_MAP.0
            || (*sub).r#type.0 != frame_type_t::FRAME_MAP.0
        {
            return 0 as ::core::ffi::c_int;
        }
        if (frame_keys_equal(root, b"api\0".as_ptr() as *const ::core::ffi::c_char) != 0
            || frame_keys_equal(root, b"rtsp\0".as_ptr() as *const ::core::ffi::c_char) != 0)
            && (frame_keys_equal(sub, b"password\0".as_ptr() as *const ::core::ffi::c_char) != 0
                || frame_keys_equal(sub, b"username\0".as_ptr() as *const ::core::ffi::c_char) != 0)
        {
            return 1 as ::core::ffi::c_int;
        }
        if frame_keys_equal(root, b"mqtt\0".as_ptr() as *const ::core::ffi::c_char) != 0
            && frame_keys_equal(sub, b"password\0".as_ptr() as *const ::core::ffi::c_char) != 0
        {
            return 1 as ::core::ffi::c_int;
        }
    }
    if depth == 4 as ::core::ffi::c_int
        && (*stack.offset(0isize)).r#type.0 == frame_type_t::FRAME_MAP.0
        && (*stack.offset(1isize)).r#type.0 == frame_type_t::FRAME_MAP.0
        && (*stack.offset(2isize)).r#type.0 == frame_type_t::FRAME_SEQ.0
        && (*stack.offset(3isize)).r#type.0 == frame_type_t::FRAME_MAP.0
        && frame_keys_equal(
            stack.offset(0isize),
            b"webrtc\0".as_ptr() as *const ::core::ffi::c_char,
        ) != 0
        && frame_keys_equal(
            stack.offset(1isize),
            b"ice_servers\0".as_ptr() as *const ::core::ffi::c_char,
        ) != 0
        && (frame_keys_equal(
            stack.offset(3isize),
            b"credential\0".as_ptr() as *const ::core::ffi::c_char,
        ) != 0
            || frame_keys_equal(
                stack.offset(3isize),
                b"username\0".as_ptr() as *const ::core::ffi::c_char,
            ) != 0)
    {
        return 1 as ::core::ffi::c_int;
    }
    return 0 as ::core::ffi::c_int;
}
unsafe extern "C" fn path_is_streams_value(
    mut stack: *const stack_frame_t,
    mut depth: ::core::ffi::c_int,
) -> ::core::ffi::c_int {
    return (depth == 2 as ::core::ffi::c_int
        && (*stack.offset(0isize)).r#type.0 == frame_type_t::FRAME_MAP.0
        && frame_keys_equal(
            stack.offset(0isize),
            b"streams\0".as_ptr() as *const ::core::ffi::c_char,
        ) != 0
        && (*stack.offset(1isize)).r#type.0 == frame_type_t::FRAME_MAP.0)
        as ::core::ffi::c_int;
}
unsafe extern "C" fn mask_url_userinfo_alloc(
    mut src: *const ::core::ffi::c_char,
) -> *mut ::core::ffi::c_char {
    if src.is_null() {
        return ::core::ptr::null_mut::<::core::ffi::c_char>();
    }
    let mut in_len: size_t = strlen(src);
    let mut cap: size_t = in_len
        .wrapping_add(::core::mem::size_of::<[::core::ffi::c_char; 11]>())
        .wrapping_add(1 as size_t);
    let mut out: *mut ::core::ffi::c_char = malloc(cap) as *mut ::core::ffi::c_char;
    if out.is_null() {
        return ::core::ptr::null_mut::<::core::ffi::c_char>();
    }
    let mut p: *const ::core::ffi::c_char = src;
    let mut o: *mut ::core::ffi::c_char = out;
    let mut remaining: size_t = cap;
    let mut scheme_end: *const ::core::ffi::c_char =
        strstr(p, b"://\0".as_ptr() as *const ::core::ffi::c_char);
    if scheme_end.is_null() {
        snprintf(
            out,
            cap,
            b"%s\0".as_ptr() as *const ::core::ffi::c_char,
            src,
        );
        return out;
    }
    let mut prefix_len: size_t = (scheme_end.offset_from(p) as size_t).wrapping_add(3 as size_t);
    if prefix_len >= remaining {
        free(out as *mut ::core::ffi::c_void);
        return ::core::ptr::null_mut::<::core::ffi::c_char>();
    }
    memcpy(
        o as *mut ::core::ffi::c_void,
        p as *const ::core::ffi::c_void,
        prefix_len,
    );
    o = o.offset(prefix_len as isize);
    remaining = remaining.wrapping_sub(prefix_len);
    p = p.offset(prefix_len as isize);
    let mut authority_end: *const ::core::ffi::c_char = p;
    while *authority_end as ::core::ffi::c_int != 0
        && *authority_end as ::core::ffi::c_int != '/' as ::core::ffi::c_int
        && *authority_end as ::core::ffi::c_int != '?' as ::core::ffi::c_int
        && *authority_end as ::core::ffi::c_int != '#' as ::core::ffi::c_int
    {
        authority_end = authority_end.offset(1);
    }
    let mut at: *const ::core::ffi::c_char = ::core::ptr::null::<::core::ffi::c_char>();
    let mut q: *const ::core::ffi::c_char = p;
    while q < authority_end {
        if *q as ::core::ffi::c_int == '@' as ::core::ffi::c_int {
            at = q;
            break;
        } else {
            q = q.offset(1);
        }
    }
    if at.is_null() {
        let mut rest_len: size_t = strlen(p);
        if rest_len.wrapping_add(1 as size_t) > remaining {
            free(out as *mut ::core::ffi::c_void);
            return ::core::ptr::null_mut::<::core::ffi::c_char>();
        }
        memcpy(
            o as *mut ::core::ffi::c_void,
            p as *const ::core::ffi::c_void,
            rest_len,
        );
        *o.offset(rest_len as isize) = '\0' as ::core::ffi::c_char;
        return out;
    }
    let mut has_colon: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
    let mut q_0: *const ::core::ffi::c_char = p;
    while q_0 < at {
        if *q_0 as ::core::ffi::c_int == ':' as ::core::ffi::c_int {
            has_colon = 1 as ::core::ffi::c_int;
            break;
        } else {
            q_0 = q_0.offset(1);
        }
    }
    if has_colon != 0 {
        let mut replacement: *const ::core::ffi::c_char = REDACTED_LITERAL.as_ptr();
        let mut rep_len: size_t = strlen(replacement);
        if rep_len.wrapping_add(1 as size_t) > remaining {
            free(out as *mut ::core::ffi::c_void);
            return ::core::ptr::null_mut::<::core::ffi::c_char>();
        }
        memcpy(
            o as *mut ::core::ffi::c_void,
            replacement as *const ::core::ffi::c_void,
            rep_len,
        );
        o = o.offset(rep_len as isize);
        remaining = remaining.wrapping_sub(rep_len);
    } else {
        let mut user_len: size_t = at.offset_from(p) as size_t;
        if user_len.wrapping_add(1 as size_t) > remaining {
            free(out as *mut ::core::ffi::c_void);
            return ::core::ptr::null_mut::<::core::ffi::c_char>();
        }
        memcpy(
            o as *mut ::core::ffi::c_void,
            p as *const ::core::ffi::c_void,
            user_len,
        );
        o = o.offset(user_len as isize);
        remaining = remaining.wrapping_sub(user_len);
    }
    let mut tail_len: size_t = strlen(at);
    if tail_len.wrapping_add(1 as size_t) > remaining {
        free(out as *mut ::core::ffi::c_void);
        return ::core::ptr::null_mut::<::core::ffi::c_char>();
    }
    memcpy(
        o as *mut ::core::ffi::c_void,
        at as *const ::core::ffi::c_void,
        tail_len,
    );
    *o.offset(tail_len as isize) = '\0' as ::core::ffi::c_char;
    return out;
}
unsafe extern "C" fn growbuf_write(
    mut data: *mut ::core::ffi::c_void,
    mut buffer: *mut ::core::ffi::c_uchar,
    mut size: size_t,
) -> ::core::ffi::c_int {
    let mut g: *mut growbuf_t = data as *mut growbuf_t;
    if (*g).oom != 0 {
        return 0 as ::core::ffi::c_int;
    }
    if (*g).len.wrapping_add(size).wrapping_add(1 as size_t) > (*g).cap {
        let mut new_cap: size_t = if (*g).cap != 0 {
            (*g).cap.wrapping_mul(2 as size_t)
        } else {
            4096 as size_t
        };
        while new_cap < (*g).len.wrapping_add(size).wrapping_add(1 as size_t) {
            new_cap = new_cap.wrapping_mul(2 as size_t);
        }
        let mut p: *mut ::core::ffi::c_char =
            realloc((*g).buf as *mut ::core::ffi::c_void, new_cap) as *mut ::core::ffi::c_char;
        if p.is_null() {
            (*g).oom = 1 as ::core::ffi::c_int;
            return 0 as ::core::ffi::c_int;
        }
        (*g).buf = p;
        (*g).cap = new_cap;
    }
    memcpy(
        (*g).buf.offset((*g).len as isize) as *mut ::core::ffi::c_void,
        buffer as *const ::core::ffi::c_void,
        size,
    );
    (*g).len = (*g).len.wrapping_add(size);
    *(*g).buf.offset((*g).len as isize) = '\0' as ::core::ffi::c_char;
    return 1 as ::core::ffi::c_int;
}
unsafe extern "C" fn after_value_emitted(
    mut stack: *mut stack_frame_t,
    mut depth: ::core::ffi::c_int,
) {
    if depth <= 0 as ::core::ffi::c_int {
        return;
    }
    let mut top: *mut stack_frame_t = stack.offset((depth - 1 as ::core::ffi::c_int) as isize);
    if (*top).r#type.0 == frame_type_t::FRAME_MAP.0 {
        (*top).expecting_key = 1 as ::core::ffi::c_int;
    } else {
        (*top).seq_index += 1;
    };
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn yaml_redact_alloc(
    mut src: *const ::core::ffi::c_char,
    mut len: size_t,
    mut out_len: *mut size_t,
) -> *mut ::core::ffi::c_char {
    if !out_len.is_null() {
        *out_len = 0 as size_t;
    }
    if src.is_null() || len == 0 as size_t {
        let mut empty: *mut ::core::ffi::c_char = malloc(1 as size_t) as *mut ::core::ffi::c_char;
        if empty.is_null() {
            return ::core::ptr::null_mut::<::core::ffi::c_char>();
        }
        *empty.offset(0isize) = '\0' as ::core::ffi::c_char;
        if !out_len.is_null() {
            *out_len = 0 as size_t;
        }
        return empty;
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
    let mut emitter: yaml_emitter_t = yaml_emitter_t {
        error: yaml_error_type_e::YAML_NO_ERROR,
        problem: ::core::ptr::null::<::core::ffi::c_char>(),
        write_handler: None,
        write_handler_data: ::core::ptr::null_mut::<::core::ffi::c_void>(),
        output: C2Rust_Unnamed_44 {
            string: C2Rust_Unnamed_45 {
                buffer: ::core::ptr::null_mut::<::core::ffi::c_uchar>(),
                size: 0,
                size_written: ::core::ptr::null_mut::<size_t>(),
            },
        },
        buffer: C2Rust_Unnamed_43 {
            start: ::core::ptr::null_mut::<yaml_char_t>(),
            end: ::core::ptr::null_mut::<yaml_char_t>(),
            pointer: ::core::ptr::null_mut::<yaml_char_t>(),
            last: ::core::ptr::null_mut::<yaml_char_t>(),
        },
        raw_buffer: C2Rust_Unnamed_42 {
            start: ::core::ptr::null_mut::<::core::ffi::c_uchar>(),
            end: ::core::ptr::null_mut::<::core::ffi::c_uchar>(),
            pointer: ::core::ptr::null_mut::<::core::ffi::c_uchar>(),
            last: ::core::ptr::null_mut::<::core::ffi::c_uchar>(),
        },
        encoding: yaml_encoding_e::YAML_ANY_ENCODING,
        canonical: 0,
        best_indent: 0,
        best_width: 0,
        unicode: 0,
        line_break: yaml_break_e::YAML_ANY_BREAK,
        states: C2Rust_Unnamed_41 {
            start: ::core::ptr::null_mut::<yaml_emitter_state_t>(),
            end: ::core::ptr::null_mut::<yaml_emitter_state_t>(),
            top: ::core::ptr::null_mut::<yaml_emitter_state_t>(),
        },
        state: yaml_emitter_state_e::YAML_EMIT_STREAM_START_STATE,
        events: C2Rust_Unnamed_31 {
            start: ::core::ptr::null_mut::<yaml_event_t>(),
            end: ::core::ptr::null_mut::<yaml_event_t>(),
            head: ::core::ptr::null_mut::<yaml_event_t>(),
            tail: ::core::ptr::null_mut::<yaml_event_t>(),
        },
        indents: C2Rust_Unnamed_30 {
            start: ::core::ptr::null_mut::<::core::ffi::c_int>(),
            end: ::core::ptr::null_mut::<::core::ffi::c_int>(),
            top: ::core::ptr::null_mut::<::core::ffi::c_int>(),
        },
        tag_directives: C2Rust_Unnamed_29 {
            start: ::core::ptr::null_mut::<yaml_tag_directive_t>(),
            end: ::core::ptr::null_mut::<yaml_tag_directive_t>(),
            top: ::core::ptr::null_mut::<yaml_tag_directive_t>(),
        },
        indent: 0,
        flow_level: 0,
        root_context: 0,
        sequence_context: 0,
        mapping_context: 0,
        simple_key_context: 0,
        line: 0,
        column: 0,
        whitespace: 0,
        indention: 0,
        open_ended: 0,
        anchor_data: C2Rust_Unnamed_28 {
            anchor: ::core::ptr::null_mut::<yaml_char_t>(),
            anchor_length: 0,
            alias: 0,
        },
        tag_data: C2Rust_Unnamed_27 {
            handle: ::core::ptr::null_mut::<yaml_char_t>(),
            handle_length: 0,
            suffix: ::core::ptr::null_mut::<yaml_char_t>(),
            suffix_length: 0,
        },
        scalar_data: C2Rust_Unnamed_26 {
            value: ::core::ptr::null_mut::<yaml_char_t>(),
            length: 0,
            multiline: 0,
            flow_plain_allowed: 0,
            block_plain_allowed: 0,
            single_quoted_allowed: 0,
            block_allowed: 0,
            style: yaml_scalar_style_e::YAML_ANY_SCALAR_STYLE,
        },
        opened: 0,
        closed: 0,
        anchors: ::core::ptr::null_mut::<yaml_anchors_t>(),
        last_anchor_id: 0,
        document: ::core::ptr::null_mut::<yaml_document_t>(),
    };
    if yaml_parser_initialize(&raw mut parser) == 0 {
        return ::core::ptr::null_mut::<::core::ffi::c_char>();
    }
    if yaml_emitter_initialize(&raw mut emitter) == 0 {
        yaml_parser_delete(&raw mut parser);
        return ::core::ptr::null_mut::<::core::ffi::c_char>();
    }
    yaml_parser_set_input_string(&raw mut parser, src as *const ::core::ffi::c_uchar, len);
    let mut out: growbuf_t = growbuf_t {
        buf: ::core::ptr::null_mut::<::core::ffi::c_char>(),
        len: 0,
        cap: 0,
        oom: 0,
    };
    yaml_emitter_set_output(
        &raw mut emitter,
        Some(
            growbuf_write
                as unsafe extern "C" fn(
                    *mut ::core::ffi::c_void,
                    *mut ::core::ffi::c_uchar,
                    size_t,
                ) -> ::core::ffi::c_int,
        ),
        &raw mut out as *mut ::core::ffi::c_void,
    );
    yaml_emitter_set_canonical(&raw mut emitter, 0 as ::core::ffi::c_int);
    yaml_emitter_set_indent(&raw mut emitter, 2 as ::core::ffi::c_int);
    yaml_emitter_set_unicode(&raw mut emitter, 1 as ::core::ffi::c_int);
    let mut stack: [stack_frame_t; 32] = [stack_frame_t {
        r#type: frame_type_t::FRAME_MAP,
        key: [0; 128],
        expecting_key: 0,
        seq_index: 0,
    }; 32];
    let mut depth: ::core::ffi::c_int = 0 as ::core::ffi::c_int;
    let mut ok: ::core::ffi::c_int = 1 as ::core::ffi::c_int;
    loop {
        let mut event: yaml_event_t = yaml_event_t {
            r#type: yaml_event_type_e::YAML_NO_EVENT,
            data: C2Rust_Unnamed_32 {
                stream_start: C2Rust_Unnamed_40 {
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
            ok = 0 as ::core::ffi::c_int;
            break;
        } else {
            match event.r#type {
                yaml_event_type_e::YAML_MAPPING_START_EVENT => {
                    if depth >= STACK_MAX {
                        ok = 0 as ::core::ffi::c_int;
                    } else {
                        stack[depth as usize].r#type = frame_type_t::FRAME_MAP;
                        stack[depth as usize].key[0usize] = '\0' as ::core::ffi::c_char;
                        stack[depth as usize].expecting_key = 1 as ::core::ffi::c_int;
                        depth += 1;
                    }
                }
                yaml_event_type_e::YAML_SEQUENCE_START_EVENT => {
                    if depth >= STACK_MAX {
                        ok = 0 as ::core::ffi::c_int;
                    } else {
                        stack[depth as usize].r#type = frame_type_t::FRAME_SEQ;
                        stack[depth as usize].seq_index = 0 as ::core::ffi::c_int;
                        depth += 1;
                    }
                }
                yaml_event_type_e::YAML_MAPPING_END_EVENT
                | yaml_event_type_e::YAML_SEQUENCE_END_EVENT => {
                    if depth > 0 as ::core::ffi::c_int {
                        depth -= 1;
                    }
                    after_value_emitted(&raw mut stack as *mut stack_frame_t, depth);
                }
                yaml_event_type_e::YAML_SCALAR_EVENT => {
                    if depth > 0 as ::core::ffi::c_int {
                        let mut top: *mut stack_frame_t = (&raw mut stack as *mut stack_frame_t)
                            .offset((depth - 1 as ::core::ffi::c_int) as isize);
                        if (*top).r#type.0 == frame_type_t::FRAME_MAP.0 && (*top).expecting_key != 0
                        {
                            let mut klen: size_t = event.data.scalar.length;
                            if klen >= KEY_LEN as size_t {
                                klen = (KEY_LEN - 1 as ::core::ffi::c_int) as size_t;
                            }
                            memcpy(
                                &raw mut (*top).key as *mut ::core::ffi::c_char
                                    as *mut ::core::ffi::c_void,
                                event.data.scalar.value as *const ::core::ffi::c_void,
                                klen,
                            );
                            (*top).key[klen] = '\0' as ::core::ffi::c_char;
                            (*top).expecting_key = 0 as ::core::ffi::c_int;
                        } else {
                            if path_matches_full_redact(&raw mut stack as *mut stack_frame_t, depth)
                                != 0
                            {
                                let mut replacement: *mut ::core::ffi::c_char =
                                    strdup(REDACTED_LITERAL.as_ptr());
                                if replacement.is_null() {
                                    ok = 0 as ::core::ffi::c_int;
                                    yaml_event_delete(&raw mut event);
                                    break;
                                } else {
                                    free(event.data.scalar.value as *mut ::core::ffi::c_void);
                                    event.data.scalar.value = replacement as *mut yaml_char_t;
                                    event.data.scalar.length = strlen(REDACTED_LITERAL.as_ptr());
                                    event.data.scalar.style =
                                        yaml_scalar_style_e::YAML_PLAIN_SCALAR_STYLE;
                                }
                            } else if path_is_streams_value(
                                &raw mut stack as *mut stack_frame_t,
                                depth,
                            ) != 0
                            {
                                let mut masked: *mut ::core::ffi::c_char = mask_url_userinfo_alloc(
                                    event.data.scalar.value as *const ::core::ffi::c_char,
                                );
                                if masked.is_null() {
                                    ok = 0 as ::core::ffi::c_int;
                                    yaml_event_delete(&raw mut event);
                                    break;
                                } else {
                                    free(event.data.scalar.value as *mut ::core::ffi::c_void);
                                    event.data.scalar.value = masked as *mut yaml_char_t;
                                    event.data.scalar.length = strlen(masked);
                                }
                            }
                            after_value_emitted(&raw mut stack as *mut stack_frame_t, depth);
                        }
                    }
                }
                _ => {}
            }
            if ok == 0 {
                yaml_event_delete(&raw mut event);
                break;
            } else {
                let mut is_end: ::core::ffi::c_int = (event.r#type.0
                    == yaml_event_type_e::YAML_STREAM_END_EVENT.0)
                    as ::core::ffi::c_int;
                if yaml_emitter_emit(&raw mut emitter, &raw mut event) == 0 {
                    ok = 0 as ::core::ffi::c_int;
                    break;
                } else if is_end != 0 {
                    break;
                }
            }
        }
    }
    yaml_emitter_flush(&raw mut emitter);
    yaml_emitter_delete(&raw mut emitter);
    yaml_parser_delete(&raw mut parser);
    if ok == 0 || out.oom != 0 {
        free(out.buf as *mut ::core::ffi::c_void);
        return ::core::ptr::null_mut::<::core::ffi::c_char>();
    }
    if out.buf.is_null() {
        out.buf = malloc(1 as size_t) as *mut ::core::ffi::c_char;
        if out.buf.is_null() {
            return ::core::ptr::null_mut::<::core::ffi::c_char>();
        }
        *out.buf.offset(0isize) = '\0' as ::core::ffi::c_char;
    }
    if !out_len.is_null() {
        *out_len = out.len;
    }
    return out.buf;
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn yaml_redact_is_available() -> ::core::ffi::c_int {
    return 1 as ::core::ffi::c_int;
}
pub const NULL: *mut ::core::ffi::c_void = ::core::ptr::null_mut::<::core::ffi::c_void>();
