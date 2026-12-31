/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2025-2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#ifndef LIGHTNVR_CONFIG_H
#define LIGHTNVR_CONFIG_H

#include <stdint.h>
#include <stdbool.h>

#include "telemetry/system_health_policy.h"

// Wire formats supported by the external detection API client (api_detection.c).
#define API_DETECTION_FORMAT_MAX 32
#define API_DETECTION_BACKEND_MAX 32
#define API_DETECTION_DETECTOR_NAME_MAX 64
#define API_DETECTION_FORMAT_NAME_LIGHT_OBJECT_DETECT "light-object-detect"
#define API_DETECTION_FORMAT_NAME_DOODS2 "doods2"

typedef enum {
    API_DETECTION_FORMAT_LIGHT_OBJECT_DETECT = 0, // multipart "file" upload + query params
    API_DETECTION_FORMAT_DOODS2 = 1,              // JSON body with base64 "data"
} api_detection_format_t;


// Maximum length for path strings
#define MAX_PATH_LENGTH 512
// Maximum length for stream names
#define MAX_STREAM_NAME 256
// Canonical UUID string plus null terminator
#define CAMERA_UUID_STRING_SIZE 37
// Maximum length for URLs
#define MAX_URL_LENGTH 512
// Compile-time ceiling for per-stream static arrays (pointer arrays, watchdog trackers, etc.).
// The actual operational limit is g_config.max_streams (default 32 or this
// ceiling, whichever is lower; configurable up to this value).
#ifndef LIGHTNVR_MAX_STREAMS
#define LIGHTNVR_MAX_STREAMS 1024
#endif
#define MAX_STREAMS LIGHTNVR_MAX_STREAMS
#define DEFAULT_PLAYBACK_DETECTION_LIMIT 200
#define DEFAULT_MAX_STREAMS ((MAX_STREAMS < 32) ? MAX_STREAMS : 32)
#define WEB_TRUSTED_PROXY_CIDRS_MAX 1024

// Consistency check run against an existing database at startup.
//
// FULL is `PRAGMA integrity_check`, which cross-verifies every index against
// its table. QUICK is `PRAGMA quick_check`, which performs page-level
// structural validation without the index cross-check. Both scan the database
// before the HTTP listener binds, so they are opt-in boot diagnostics rather
// than the default; run integrity checks during a maintenance window instead.
#define DB_STARTUP_CHECK_OFF   0
#define DB_STARTUP_CHECK_QUICK 1
#define DB_STARTUP_CHECK_FULL  2

/* Verification applied to the destination file after a database backup copy.
 * full  = PRAGMA integrity_check (default; also cross-checks every index)
 * quick = PRAGMA quick_check (page-level structure only, far less seeking)
 * off   = no post-copy scan */
#define DB_BACKUP_VERIFY_OFF   0
#define DB_BACKUP_VERIFY_QUICK 1
#define DB_BACKUP_VERIFY_FULL  2

// Stream protocol enum
typedef enum {
    STREAM_PROTOCOL_TCP = 0,
    STREAM_PROTOCOL_UDP = 1
} stream_protocol_t;

#define PLAYBACK_TRANSPORT_MAX 24
#define EPTZ_CONFIG_MAX 1024
// <= 16 labels of <= 31 bytes, comma separated (contract section 13).
#define OBSERVATION_LABELS_MAX 512
#define OBSERVATION_DEFAULT_MAX_AGE_DAYS 7
#define OBSERVATION_DEFAULT_MAX_BYTES 2147483648LL
/* JSON object bound for per-stream sight-health overrides (migration 0108). */
#define SIGHT_HEALTH_CONFIG_MAX 512

/** Return true when value is one of the persisted playback transport values. */
bool playback_transport_is_valid(const char *value);

// Stream configuration structure
typedef struct {
    char camera_uuid[CAMERA_UUID_STRING_SIZE]; // Immutable fleet identity
    char location_uuid[CAMERA_UUID_STRING_SIZE]; // Primary physical location
    char name[MAX_STREAM_NAME];
    char url[MAX_URL_LENGTH];
    bool enabled;
    int width;
    int height;
    int fps;
    char codec[16];
    int priority; // 1-10, higher number = higher priority
    bool record;
    int segment_duration; // in seconds
    bool detection_based_recording; // Only record when detection occurs
    char detection_model[MAX_PATH_LENGTH]; // Path to detection model file
    int detection_interval; // Seconds between detection checks
    float detection_threshold; // Confidence threshold for detection
    int pre_detection_buffer; // Seconds to keep before detection
    int post_detection_buffer; // Seconds to keep after detection
    char detection_api_url[MAX_URL_LENGTH]; // Per-stream detection API URL override (empty = use global)
    char detection_object_filter[16];  // Filter mode: "include", "exclude", or "none"
    char detection_object_filter_list[256];  // Comma-separated list of object classes (e.g., "person,car,bicycle")
    bool streaming_enabled; // Whether HLS streaming is enabled for this stream
    stream_protocol_t protocol; // Stream protocol (TCP, UDP, or ONVIF)
    bool record_audio; // Whether to record audio with video
    bool audio_voice_enhancement; // Apply voice-enhancement filter chain to recordings (discussion #395). Opt-in, defaults off.

    // ONVIF specific fields
    char onvif_username[64];
    char onvif_password[64];
    char onvif_profile[64];
    int onvif_port; // ONVIF service port (0 = auto-detect from stream URL)
    bool onvif_discovery_enabled; // Whether this camera should be included in discovery
    bool is_onvif; // Whether this stream is an ONVIF camera

    // Two-way audio (backchannel) support
    bool backchannel_enabled; // Whether two-way audio is enabled for this stream

    // Per-stream retention policy settings
    int retention_days;              // -1 = use global, 0 = unlimited, >0 = days
    int detection_retention_days;    // -1 = use global, 0 = unlimited, >0 = days
    int max_storage_mb;              // Storage quota in MB (0 = unlimited)

    // Tiered retention multipliers (applied to base retention_days)
    double tier_critical_multiplier;   // Critical tier multiplier (default: 3.0)
    double tier_important_multiplier;  // Important tier multiplier (default: 2.0)
    double tier_ephemeral_multiplier;  // Ephemeral tier multiplier (default: 0.25)
    int storage_priority;              // Storage priority 1-10 (default: 5, higher = kept longer)

    // PTZ (Pan-Tilt-Zoom) configuration
    bool ptz_enabled;                // Whether PTZ is enabled for this stream
    int ptz_max_x;                   // Maximum X (pan) position (0 = no limit)
    int ptz_max_y;                   // Maximum Y (tilt) position (0 = no limit)
    int ptz_max_z;                   // Maximum Z (zoom) position (0 = no limit)
    bool ptz_has_home;               // Whether the camera supports home position

    // Recording schedule configuration
    bool record_on_schedule;         // When true, only record during scheduled hours
    uint8_t recording_schedule[168]; // 7 days x 24 hours: [day*24+hour] = 1 to record, 0 to skip
    bool detection_record_on_schedule;         // Gate detection-triggered recordings independently
    uint8_t detection_recording_schedule[168]; // 7 days x 24 hours; defaults to all enabled

    // Camera tags (comma-separated, e.g. "outdoor,critical,entrance")
    // Replaces the former single group_name field — supports multi-label filtering and RBAC
    char tags[256];

    // Optional camera admin page URL (e.g. http://192.168.1.100/)
    char admin_url[MAX_URL_LENGTH];

    // Privacy mode: temporarily pauses the stream from the Live View page
    // without modifying the administrative 'enabled' flag.
    // When true the stream is stopped (equivalent to disabled) but remains
    // visible in the Live View with a privacy overlay.
    bool privacy_mode;

    // Cross-stream motion trigger: when set to another stream's name, this
    // stream's recording is triggered by motion events from that source stream.
    // Useful for dual-lens cameras where one lens provides ONVIF events and
    // the other (e.g. PTZ) does not expose its own motion events.
    char motion_trigger_source[MAX_STREAM_NAME];

    // go2rtc source override: when non-empty, written directly into go2rtc.yaml
    // streams section instead of auto-constructing the source URL.
    // Supports single URLs or multi-source YAML lists (e.g. "- rtsp://cam/main\n- ffmpeg:cam#video=h264").
    //
    // T11: raised from 2048 → 8192 so longer ffmpeg-style command lines fit.
    // The struct is no longer stack-allocated as a fixed-size array anywhere
    // in production code (T11b heap-converted the two mqtt_client.c arrays);
    // sizeof(stream_config_t) post-bump is still ~12 KB, well under the
    // 16 KB sentinel guarded by test_stream_config_t_size_under_16k.
    char go2rtc_source_override[8192];

    // Sub-stream URL: optional low-resolution stream for dashboard grid view.
    // When non-empty, registered with go2rtc as "{name}_sub" and used by the
    // frontend in grid view while the main URL is used for fullscreen/recording.
    char sub_stream_url[MAX_URL_LENGTH];

    // Detection stream URL: optional secondary stream used exclusively for
    // object detection (e.g. an MJPEG sub-stream).  When non-empty the UDT
    // opens this URL in a dedicated background thread and runs the configured
    // detection model against its frames; the main stream is used only for
    // buffering and recording.  MJPEG is ideal here because every frame is a
    // full keyframe, eliminating the large inter-frame gap that limits detection
    // accuracy on the main H.264/H.265 RTSP stream.
    char detection_url[MAX_URL_LENGTH];
    char publish_url[MAX_URL_LENGTH];        // RTMP/RTMPS restream (publish) destination, e.g. YouTube Live ingest URL
    char playback_transport[PLAYBACK_TRANSPORT_MAX]; // auto, *_only, or an ordered fallback pair
    // Versioned JSON for browser-side fisheye dewarping. Empty disables ePTZ.
    // The source stream and recordings always remain untouched.
    char eptz_config[EPTZ_CONFIG_MAX];

    // INT_01 per-camera observation evidence (migration 0095, contract
    // section 13). Off by default; an empty label list means every object
    // label. Values <= 0 for the budgets are saved as the defaults.
    bool observation_evidence_enabled;
    char observation_labels[OBSERVATION_LABELS_MAX];
    int observation_max_age_days;      // media max age (default 7)
    int64_t observation_max_bytes;     // media byte budget (default 2 GiB)

    // Per-camera sight-health (camera obstruction) opt-in (migration 0108).
    // Off by default; sight_health_config holds a validated JSON object of
    // threshold/timing overrides ("" = built-in defaults). See docs/SIGHT_HEALTH.md.
    bool sight_health_enabled;
    char sight_health_config[SIGHT_HEALTH_CONFIG_MAX];
} stream_config_t;

// Size of recording schedule text buffer: 168 values + 167 commas + null terminator
#define RECORDING_SCHEDULE_TEXT_SIZE 512

// In-process LiteRT (TFLite) detection engine — runtime knobs only.
// Per-model state (model_path, labels) is configured per-stream, not here.
typedef struct {
    bool enabled;       // Master toggle (default: false)
    int  num_threads;   // Interpreter::SetNumThreads, clamped 1..16 (default: 1)
    char delegate[16];  // "xnnpack" | "gpu" | "none" (default: "xnnpack")
} detection_engine_config_t;

// Main configuration structure
typedef struct {
    // General settings
    char pid_file[MAX_PATH_LENGTH];
    char log_file[MAX_PATH_LENGTH];
    int log_level; // 0=ERROR, 1=WARN, 2=INFO, 3=DEBUG

    // Syslog settings
    bool syslog_enabled;           // Whether to log to syslog
    char syslog_ident[64];         // Syslog identifier (default: "lightnvr")
    int syslog_facility;           // Syslog facility (default: LOG_USER)
    
    // Storage settings
    char storage_path[MAX_PATH_LENGTH];
    char storage_path_hls[MAX_PATH_LENGTH]; // Path for HLS segments, overrides storage_path/hls when specified
    uint64_t max_storage_size; // in bytes
    int retention_days;
    bool auto_delete_oldest;
    // MP4 "faststart": after a segment closes, rewrite it with the moov atom
    // moved to the front. That re-reads and re-writes the whole segment, which
    // roughly triples the I/O on network storage (NFS/SMB) or a slow HDD.
    // Players that use HTTP range requests play either layout, so a site
    // recording to a NAS may turn it off. Default true (historical behaviour).
    // Access through config_get/set_mp4_faststart(), including persistence.
    bool mp4_faststart;

    // Capacity-based retention (bounds usage by disk size, not just by time).
    // The cleanup thread keeps at least storage_min_free_pct of the volume free
    // by evicting the oldest eligible recordings, regardless of retention_days.
    // This makes the disk self-bounding: "keep as many days as physically fit."
    int storage_min_free_pct;          // Target free-space headroom to maintain (default 10). 0 disables.
    // Configurable disk-pressure thresholds (percent of free space remaining).
    // Defaults mirror the historical hardcoded 20/10/5 values.
    double storage_pressure_warning_pct;   // Enter WARNING below this % free (default 20)
    double storage_pressure_critical_pct;  // Enter CRITICAL below this % free (default 10)
    double storage_pressure_emergency_pct; // Enter EMERGENCY below this % free (default 5)

    // Thumbnail/grid view settings
    bool generate_thumbnails;        // Enable grid view with thumbnail previews on recordings page
    int thumbnails_per_recording;    // 1 = single mount-time thumb only (CPU-save, #364); 3 = start+middle+end with hover cycling

    // New recording format options
    bool record_mp4_directly;        // Record directly to MP4 alongside HLS
    char mp4_storage_path[MAX_PATH_LENGTH];      // Path for MP4 recordings storage
    char mp4_directory_format[32];   // flat, year_month, or year_month_day
    int mp4_segment_duration;        // Duration of each MP4 segment in seconds
    int mp4_retention_days;          // Number of days to keep MP4 recordings
    
    // Models settings
    char models_path[MAX_PATH_LENGTH]; // Path to detection models directory
    
    // API detection settings
    char api_detection_url[MAX_URL_LENGTH]; // URL for the detection API
    char api_detection_backend[32];        // Backend to use: onnx, tflite, opencv (default: onnx)
    char api_detection_format[API_DETECTION_FORMAT_MAX];   // Wire format: light-object-detect (default) or doods2
    char api_detection_detector_name[API_DETECTION_DETECTOR_NAME_MAX]; // DOODS2 detector_name (default: "default")

    // Global detection defaults (used when per-stream settings are not specified)
    int default_detection_threshold;       // Default confidence threshold for detection (0-100)
    int default_pre_detection_buffer;      // Default seconds to keep before detection (0-60)
    int default_post_detection_buffer;     // Default seconds to keep after detection (0-300)
    char default_playback_transport[PLAYBACK_TRANSPORT_MAX]; // Default for newly-created streams
    int detection_grace_period;            // Seconds after last detection before entering post-buffer (default: 2)

    // Database settings
    char db_path[MAX_PATH_LENGTH];
    int db_backup_interval_minutes;        // Periodic backup cadence in minutes (0 = disabled)
    int db_backup_retention_count;         // Number of timestamped backups to retain (0 = latest .bak only)
    char db_post_backup_script[MAX_PATH_LENGTH]; // Optional executable path run after a verified backup
    int db_startup_check;                  // Boot consistency check: see DB_STARTUP_CHECK_*
    int db_backup_verify;                  // Post-copy backup verification: see DB_BACKUP_VERIFY_*
    
    // Web server settings
    int web_thread_pool_size; // libuv UV_THREADPOOL_SIZE (default: 2x CPU cores, requires restart)
    int web_port;
    char web_bind_ip[32];
    char web_root[MAX_PATH_LENGTH];
    bool web_ssl_enabled;                    // Serve HTTPS directly (requires an ENABLE_SSL build)
    char web_ssl_cert_path[MAX_PATH_LENGTH]; // PEM certificate chain, leaf first
    char web_ssl_key_path[MAX_PATH_LENGTH];  // PEM private key (unencrypted)
    bool web_auth_enabled;
    char web_username[32];
    char web_password[32]; // Stored as hash in actual implementation
    bool audio_disabled;   // Instance policy: no audio playback, recording, or talk
    bool auto_disabled;    // Hide Auto view and select an explicit transport
    bool webrtc_disabled;  // Hide WebRTC view on the dashboard (#397)
    bool hls_disabled;     // Hide HLS view on the dashboard (#397)
    bool mse_disabled;     // Hide MSE view on the dashboard (#397)
    int auth_timeout_hours; // Session idle timeout in hours (default: 24)
    int auth_absolute_timeout_hours; // Absolute session lifetime in hours (default: 168)
    int trusted_device_days; // Remember-device lifetime in days (default: 30, 0 disables)
    char trusted_proxy_cidrs[WEB_TRUSTED_PROXY_CIDRS_MAX]; // Trusted reverse-proxy CIDRs for X-Forwarded-For handling
    bool demo_mode;         // Demo mode: allows unauthenticated viewer access while still allowing login

    // Security settings
    bool force_mfa_on_login;          // When true, TOTP code is required alongside password (single-step MFA)
    bool login_rate_limit_enabled;    // Whether login rate limiting is enabled
    int login_rate_limit_max_attempts; // Maximum login attempts before lockout (default: 5)
    int login_rate_limit_window_seconds; // Time window in seconds for rate limiting (default: 300)
    char secrets_key_file[MAX_PATH_LENGTH]; // Path to hex-encoded 32-byte key for AES-256-GCM secrets at rest (must be mode 0600; [security] secrets_key_file)
    bool secrets_decrypt_on_start; // One-shot downgrade: decrypt all enc:v1: values back to plaintext at startup ([security] secrets_decrypt_on_start)

    // Web optimization settings
    bool web_compression_enabled;    // Whether to enable gzip compression for text-based responses
    bool web_use_minified_assets;    // Whether to use minified assets (JS/CSS)
    int web_cache_max_age_html;      // Cache max-age for HTML files (in seconds)
    int web_cache_max_age_css;       // Cache max-age for CSS files (in seconds)
    int web_cache_max_age_js;        // Cache max-age for JS files (in seconds)
    int web_cache_max_age_images;    // Cache max-age for image files (in seconds)
    int web_cache_max_age_fonts;     // Cache max-age for font files (in seconds)
    int web_cache_max_age_default;   // Default cache max-age for other files (in seconds)
    
    // ONVIF settings
    bool onvif_discovery_enabled;    // Whether ONVIF discovery is enabled
    int onvif_discovery_interval;    // Interval in seconds between discovery attempts
    char onvif_discovery_network[64]; // Network to scan for ONVIF devices (e.g., "192.168.1.0/24")
    
    // Stream settings
    int max_streams;            // Runtime operational limit (default DEFAULT_MAX_STREAMS, max MAX_STREAMS, requires restart)
    stream_config_t *streams;   // Dynamically allocated array of max_streams entries
    
    // Memory optimization
    int buffer_size; // in KB
    bool use_swap;
    char swap_file[MAX_PATH_LENGTH];
    uint64_t swap_size; // in bytes
    bool memory_constrained; // Flag for memory-constrained devices
    
    // Hardware acceleration
    bool hw_accel_enabled;
    char hw_accel_device[32];
    
    // go2rtc settings
    bool go2rtc_enabled;                  // Master toggle to enable/disable go2rtc (default: true)
    char go2rtc_binary_path[MAX_PATH_LENGTH];
    char go2rtc_config_dir[MAX_PATH_LENGTH];
    int go2rtc_api_port;
    int go2rtc_rtsp_port;                 // RTSP listen port (default: 8554)
    bool go2rtc_force_native_hls;         // Force native HLS instead of go2rtc HLS (default: false)
    bool go2rtc_direct_playback;
    bool go2rtc_direct_playback_demo;
    int go2rtc_playback_http_port;
    int go2rtc_playback_rtsp_port;
    int go2rtc_proxy_max_inflight;        // Max concurrent proxy requests (default: 16)

    // go2rtc WebRTC settings for NAT traversal
    bool go2rtc_webrtc_enabled;           // Enable WebRTC (default: true)
    int go2rtc_webrtc_listen_port;        // WebRTC listen port (default: 8555)
    bool go2rtc_stun_enabled;             // Enable STUN servers (default: true)
    char go2rtc_stun_server[256];         // Primary STUN server (default: stun.l.google.com:19302)
    char go2rtc_external_ip[256];         // Optional: WebRTC candidate list (IPs/hosts, comma-separated; empty = auto-detect)
    char go2rtc_ice_servers[512];         // Optional: Custom ICE servers (comma-separated)

    // Browser-side WebRTC live-view timeouts (milliseconds). Exposed to the web
    // client via /api/settings so Docker users can tune them without rebuilding.
    int webrtc_connection_timeout_ms;     // Overall connect timeout before "Connection timeout" (default: 30000)
    int webrtc_ice_recovery_timeout_ms;   // Grace window after ICE disconnect before "connection lost" (default: 5000)

    // TURN server settings for WebRTC relay (exposed to browser)
    bool turn_enabled;                    // Enable TURN relay (default: false)
    char turn_server_url[256];            // TURN server URL (e.g., turn:turn.example.com:3478)
    char turn_username[64];               // TURN username
    char turn_password[64];               // TURN password/credential

    // MQTT settings for detection event streaming
    bool mqtt_enabled;                    // Enable MQTT event publishing (default: false)
    char mqtt_broker_host[256];           // MQTT broker hostname or IP
    int mqtt_broker_port;                 // MQTT broker port (default: 1883)
    char mqtt_username[64];               // MQTT username (optional)
    char mqtt_password[128];              // MQTT password (optional)
    char mqtt_client_id[64];              // MQTT client ID (default: lightnvr)
    char mqtt_topic_prefix[128];          // MQTT topic prefix (default: lightnvr)
    bool mqtt_tls_enabled;                // Enable TLS for MQTT connection (default: false)
    int mqtt_keepalive;                   // MQTT keepalive interval in seconds (default: 60)
    int mqtt_qos;                         // MQTT QoS level 0, 1, or 2 (default: 1)
    bool mqtt_retain;                     // Retain detection messages (default: false)

    // Home Assistant MQTT auto-discovery settings
    bool mqtt_ha_discovery;               // Enable HA MQTT auto-discovery (default: false)
    char mqtt_ha_discovery_prefix[128];   // HA discovery topic prefix (default: "homeassistant")
    int mqtt_ha_snapshot_interval;        // Snapshot publish interval in seconds (default: 30, 0=disabled)
    bool mqtt_ha_last_plate;              // Opt-in: publish sensor.lightnvr_<stream>_last_plate (default: false)

    // Host and hardware health. Structured condition overrides live in the
    // system_settings table; only these non-sensitive scalars are in the INI.
    system_health_policy_settings_t health;

    // In-process LiteRT (TFLite) detection engine.
    // Runtime knobs only; per-model state (path, labels) lives elsewhere.
    detection_engine_config_t detection_engine;
    int playback_detection_limit; // Rows per bounded time range (0 = unlimited)
} config_t;

/**
 * Load configuration from default locations
 * Searches in this order:
 * 1. ./lightnvr.ini
 * 2. /etc/lightnvr/lightnvr.ini
 * 3. If not found, uses defaults
 *
 * @param config Pointer to config structure to fill
 * @return 0 on success, non-zero on failure
 */
int load_config(config_t *config);

/**
 * Save configuration to specified file
 * 
 * @param config Pointer to config structure to save
 * @param path Path to save configuration file
 * @return 0 on success, non-zero on failure
 */
int save_config(const config_t *config, const char *path);

/**
 * Load default configuration values
 * 
 * @param config Pointer to config structure to fill with defaults
 */
void load_default_config(config_t *config);

/** Thread-safe access to the live MP4 faststart option. Muxers read it once
 *  when opening an output; an open output keeps its original muxer flags. */
bool config_get_mp4_faststart(const config_t *config);
void config_set_mp4_faststart(config_t *config, bool enabled);

/** Deep-copy configuration from source into an initialized (or zero-initialized)
 *  destination. The destination receives an independent streams allocation and
 *  owns it; the caller must free destination-owned resources when no longer
 *  needed. On allocation failure, the destination is left unchanged. Callers
 *  are responsible for external synchronization if source or destination may
 *  be accessed concurrently. */
bool config_copy(config_t *destination, const config_t *source);

/* Reset all allocated stream slots to the same defaults used at startup. */
int config_reset_stream_slots(config_t *config);

/**
 * Set the detection grace period, clamped to its valid range (0..60 s).
 * Shared by the config-file loader and the settings API so the range lives
 * in one place.
 */
void config_set_detection_grace_period(config_t *config, int seconds);

/** Set the LiteRT interpreter thread count, clamped to 1..16. */
void config_set_detection_engine_threads(config_t *config, int threads);

/** Set the LiteRT delegate if it is one of "xnnpack"/"gpu"/"none"; returns
 *  true if accepted, false (leaving the config unchanged) otherwise. */
bool config_set_detection_engine_delegate(config_t *config, const char *delegate);

/**
 * Validate and normalize configuration values
 * 
 * @param config Pointer to config structure to validate
 * @return 0 if valid, non-zero if invalid
 */
int validate_config(config_t *config);

/**
 * Print configuration to stdout (for debugging)
 * 
 * @param config Pointer to config structure to print
 */
void print_config(const config_t *config);

/**
 * Load stream configurations from database
 * 
 * @param config Pointer to config structure to fill with stream configurations
 * @return Number of stream configurations loaded, or -1 on error
 */
int load_stream_configs(config_t *config);

/**
 * Save stream configurations to database
 * 
 * @param config Pointer to config structure containing stream configurations to
 *               save. Database-owned fields may be hydrated in place.
 * @return Number of stream configurations saved, or -1 on error
 */
int save_stream_configs(config_t *config);

/**
 * Set a custom configuration file path
 * This path will be checked first when loading configuration
 * 
 * @param path Path to the custom configuration file
 */
void set_custom_config_path(const char *path);

/**
 * Get the current custom configuration file path
 * 
 * @return The custom configuration file path, or NULL if not set
 */
const char* get_custom_config_path(void);

/**
 * Get the actual loaded configuration file path
 * 
 * @return The loaded configuration file path, or NULL if not set
 */
const char* get_loaded_config_path(void);

// Global configuration variable
extern config_t g_config;

/**
 * @brief Number of per-stream slots this instance can actually use.
 *
 * The static per-stream arrays are sized at the MAX_STREAMS compile-time
 * ceiling, but only the first g_config.max_streams entries are ever indexed.
 * Use this to bound whole-array clears: touching a page of BSS makes it
 * resident even when the value written is zero, so clearing all MAX_STREAMS
 * entries would fault in the entire array on an instance configured for far
 * fewer streams.
 *
 * Falls back to the full ceiling when the configuration has not been loaded
 * yet or holds an out-of-range value, so callers keep the conservative
 * clear-everything behaviour rather than silently skipping a reset.
 */
static inline int configured_stream_slots(void) {
    int slots = g_config.max_streams;
    if (slots <= 0 || slots > MAX_STREAMS) return MAX_STREAMS;
    return slots;
}

/**
 * Canonical name for an API detection wire format.
 */
const char *api_detection_format_name(api_detection_format_t format);

/**
 * Parse a format name (case-insensitive; accepts "light-object-detect"/"lod"
 * and "doods2"/"doods"). Returns false for unknown names, leaving *out untouched.
 */
bool api_detection_format_parse(const char *name, api_detection_format_t *out);

/**
 * Store the canonical name of a parsed format in config->api_detection_format.
 * Returns false (and leaves the config untouched) for unknown names.
 */
bool config_set_api_detection_format(config_t *config, const char *name);

#endif /* LIGHTNVR_CONFIG_H */
