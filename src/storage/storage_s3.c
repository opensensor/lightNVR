/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#define _GNU_SOURCE

#include "storage/storage_s3.h"

#if LIGHTNVR_ENABLE_S3
#include <cjson/cJSON.h>
#include <ctype.h>
#include <curl/curl.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <mbedtls/sha256.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#include "utils/strings.h"
#include "utils/safe_path.h"
#include "ezxml.h"
#include "database/db_core.h"
#include "core/logger.h"
#include <strings.h>
#include "utils/uuid.h"

#define S3_REPLY_LIMIT (128U * 1024U)
#define S3_SECRET_LIMIT 8192
#define S3_ERROR_BODY_LIMIT (64U * 1024U)
#define S3_SINGLE_PUT_MAX_BYTES (5ULL * 1024ULL * 1024ULL * 1024ULL)

typedef struct {
    char access[256];
    char secret[256];
    char token[4096];
} s3_credentials_t;

typedef struct {
    char *body;
    size_t length;
    FILE *file;
    mbedtls_sha256_context *digest;
    uint64_t bytes;
    uint64_t limit;
    bool limit_exceeded;
    const storage_transfer_control_t *control;
    long status;
    char etag[192];
    char if_match[192];
    bool if_none_match;
    char range[64];
    char content_range[128];
    unsigned char *data;
    bool anonymous;
} s3_io_t;

static void error_set(char *error, const char *message) {
    safe_strcpy(error, message, STORAGE_TARGET_ERROR_MAX, 0);
}

static void wipe(void *pointer, size_t length) {
    volatile unsigned char *bytes = pointer;
    while (length--) *bytes++ = 0;
}

static bool valid_sha256_hex(const char *checksum) {
    if (!checksum || strlen(checksum) != 64) return false;
    for (size_t i = 0; i < 64; ++i)
        if (!isxdigit((unsigned char)checksum[i])) return false;
    return true;
}

static bool safe_identifier(const char *value, size_t maximum, bool dots) {
    size_t length = value ? strnlen(value, maximum) : 0;
    if (!length || length >= maximum) return false;
    for (size_t i = 0; i < length; i++) {
        unsigned char c = (unsigned char)value[i];
        if (!(isalnum(c) || c == '-' || c == '_' || (dots && c == '.'))) return false;
    }
    return true;
}

static bool safe_bucket_identifier(const char *value, size_t maximum) {
    size_t length = value ? strnlen(value, maximum) : 0;
    if ((length == 1 && value[0] == '.') ||
        (length == 2 && value[0] == '.' && value[1] == '.')) return false;
    return safe_identifier(value, maximum, true);
}

static bool safe_key(const char *key, bool empty) {
    if (!key || (!empty && !*key) || *key == '/' || strlen(key) >= MAX_PATH_LENGTH) return false;
    const char *segment = key;
    for (const char *p = key;; p++) {
        if (*p && ((unsigned char)*p < 32 || (unsigned char)*p == 127 || *p == '\\')) return false;
        if (*p == '/' || !*p) {
            size_t n = (size_t)(p - segment);
            if ((n == 1 && segment[0] == '.') || (n == 2 && !strncmp(segment, "..", 2))) return false;
            segment = p + 1;
        }
        if (!*p) break;
    }
    return true;
}

bool storage_s3_validate(const storage_target_t *target, char *error, size_t length) {
    const char *message = NULL;
    if (!target || !safe_bucket_identifier(target->bucket, sizeof(target->bucket)) ||
        !safe_identifier(target->region, sizeof(target->region), false) ||
        !safe_identifier(target->credential_ref, sizeof(target->credential_ref), false)) {
        message = "S3 bucket, region and credential reference are required identifiers";
    } else {
        CURLU *url = curl_url();
        char *scheme = NULL, *host = NULL, *user = NULL, *query = NULL, *fragment = NULL, *path = NULL;
        bool valid = url && curl_url_set(url, CURLUPART_URL, target->endpoint, 0) == CURLUE_OK;
        if (valid) {
            curl_url_get(url, CURLUPART_SCHEME, &scheme, 0);
            curl_url_get(url, CURLUPART_HOST, &host, 0);
            curl_url_get(url, CURLUPART_USER, &user, 0);
            curl_url_get(url, CURLUPART_QUERY, &query, 0);
            curl_url_get(url, CURLUPART_FRAGMENT, &fragment, 0);
            curl_url_get(url, CURLUPART_PATH, &path, 0);
            const char *allow_http = getenv("LIGHTNVR_ARCHIVE_ALLOW_HTTP");
            valid = scheme && host && *host && !user && !query && !fragment &&
                (!path || !strcmp(path, "/")) &&
                (!strcmp(scheme, "https") ||
                 (!strcmp(scheme, "http") && allow_http && !strcmp(allow_http, "1")));
        }
        curl_free(scheme); curl_free(host); curl_free(user);
        curl_free(query); curl_free(fragment); curl_free(path);
        if (url) curl_url_cleanup(url);
        if (!valid) message = "S3 endpoint must be an HTTPS origin without credentials, query or path";
        char prefix[160];
        snprintf(prefix, sizeof(prefix), "s3://%s/", target->bucket);
        if (!message && (strncmp(target->root_path, prefix, strlen(prefix)) ||
                        !safe_key(target->root_path + strlen(prefix), true))) {
            message = "S3 root_path must be s3://bucket/managed-prefix without traversal";
        }
        if (!message && (target->is_default || target->mount_required))
            message = "Object storage is an archive target and cannot be the capture default or a mount";
    }
    if (message && error && length) safe_strcpy(error, message, length, 0);
    return message == NULL;
}

/* The credentials directory must be an absolute path: no "." or
 * ".." components, no empty components, no control characters. */
static bool safe_credentials_directory(const char *directory) {
    size_t total = directory ? strlen(directory) : 0;
    if (total < 2 || total >= PATH_MAX || directory[0] != '/') return false;
    for (const unsigned char *cursor = (const unsigned char *)directory;
         *cursor; ++cursor) {
        if (*cursor < 0x20U || *cursor == 0x7fU) return false;
    }
    for (const char *component = directory + 1; ; ) {
        size_t length = strcspn(component, "/");
        if (length == 0 && component[0] == '/') return false;
        if ((length == 1 && component[0] == '.') ||
            (length == 2 && component[0] == '.' && component[1] == '.'))
            return false;
        if (!component[length]) break;
        component += length + 1;
    }
    return true;
}

/* Credentials and operator attestations share the same protected file boundary. */
static cJSON *private_json_read(const storage_target_t *target, const char *suffix) {
    const char *directory = getenv("LIGHTNVR_ARCHIVE_CREDENTIALS_DIR");
    if (!directory) directory = "/etc/lightnvr/archive-credentials";
    if (!safe_credentials_directory(directory)) return NULL;
    if (!safe_identifier(target->credential_ref, sizeof(target->credential_ref), false)) return NULL;
    char filename[sizeof(target->credential_ref) + 32];
    snprintf(filename, sizeof(filename), "%s%s", target->credential_ref, suffix);
    /* Anchor at / and reject symlinks in every component, not just the last. */
    int filesystem_root = open("/", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (filesystem_root < 0) return NULL;
    int dir = safe_path_open_directory_at(filesystem_root, directory + 1);
    close(filesystem_root);
    if (dir < 0) return NULL;
    int descriptor = openat(dir, filename, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    close(dir);
    if (descriptor < 0) return NULL;
    struct stat status;
    char buffer[S3_SECRET_LIMIT + 1] = {0};
    bool valid = fstat(descriptor, &status) == 0 && S_ISREG(status.st_mode) &&
        !(status.st_mode & 0077) && (status.st_uid == 0 || status.st_uid == geteuid()) &&
        status.st_size > 0 && status.st_size <= S3_SECRET_LIMIT;
    ssize_t count = valid ? read(descriptor, buffer, sizeof(buffer) - 1) : -1;
    close(descriptor);
    cJSON *json = NULL;
    if (count > 0 && count == status.st_size) {
        buffer[count] = 0;
        json = cJSON_Parse(buffer);
    }
    wipe(buffer, sizeof(buffer));
    return json;
}

static int credentials_read(const storage_target_t *target, s3_credentials_t *credentials) {
    cJSON *json = private_json_read(target, "");
    const cJSON *access = cJSON_GetObjectItemCaseSensitive(json, "access_key_id");
    const cJSON *secret = cJSON_GetObjectItemCaseSensitive(json, "secret_access_key");
    const cJSON *token = cJSON_GetObjectItemCaseSensitive(json, "session_token");
    bool valid = cJSON_IsString(access) && cJSON_IsString(secret) &&
        access->valuestring[0] && secret->valuestring[0] &&
        strlen(access->valuestring) < sizeof(credentials->access) &&
        strlen(secret->valuestring) < sizeof(credentials->secret) &&
        (!token || (cJSON_IsString(token) && strlen(token->valuestring) < sizeof(credentials->token)));
    if (valid) {
        safe_strcpy(credentials->access, access->valuestring, sizeof(credentials->access), 0);
        safe_strcpy(credentials->secret, secret->valuestring, sizeof(credentials->secret), 0);
        if (token) safe_strcpy(credentials->token, token->valuestring, sizeof(credentials->token), 0);
        for (const char *p = credentials->token; *p; p++) if ((unsigned char)*p < 32 || *p == 127) valid = false;
    }
    if (cJSON_IsString(secret)) wipe(secret->valuestring, strlen(secret->valuestring));
    if (cJSON_IsString(token)) wipe(token->valuestring, strlen(token->valuestring));
    cJSON_Delete(json);
    return valid ? 0 : -1;
}

static size_t response_header(char *buffer, size_t size, size_t count, void *context) {
    s3_io_t *io = context;
    size_t length = size * count;
    if (length >= 5 && !memcmp(buffer, "HTTP/", 5)) {
        const char *space = memchr(buffer, ' ', length);
        if (space && space + 4 <= buffer + length &&
            isdigit((unsigned char)space[1]) &&
            isdigit((unsigned char)space[2]) &&
            isdigit((unsigned char)space[3]))
            io->status = (space[1] - '0') * 100 + (space[2] - '0') * 10 + space[3] - '0';
    }
    if (length > 5 && !strncasecmp(buffer, "ETag:", 5)) {
        size_t begin = 5, end = length;
        while (begin < end && isspace((unsigned char)buffer[begin])) begin++;
        while (end > begin && isspace((unsigned char)buffer[end-1])) end--;
        if (end - begin < sizeof(io->etag)) {
            memcpy(io->etag, buffer + begin, end - begin);
            io->etag[end - begin] = 0;
        }
    }
    if (length > 14 && !strncasecmp(buffer, "Content-Range:", 14)) {
        size_t begin = 14, end = length;
        while (begin < end && isspace((unsigned char)buffer[begin])) begin++;
        while (end > begin && isspace((unsigned char)buffer[end-1])) end--;
        if (end - begin < sizeof(io->content_range)) {
            memcpy(io->content_range, buffer + begin, end - begin);
            io->content_range[end - begin] = 0;
        }
    }
    return length;
}

static size_t receive_bytes(char *buffer, size_t size, size_t count, void *context) {
    s3_io_t *io = context;
    if (size && count > SIZE_MAX / size) return 0;
    size_t length = size * count;
    if (io->status < 200 || io->status >= 300) {
        if (io->bytes > S3_ERROR_BODY_LIMIT || length > S3_ERROR_BODY_LIMIT - io->bytes) {
            io->limit_exceeded = true;
            return 0;
        }
        io->bytes += length;
        return length; /* never persist error documents as video */
    }
    if (io->bytes > io->limit || length > io->limit - io->bytes) {
        io->limit_exceeded = true;
        return 0;
    }
    if (io->data) memcpy(io->data + io->bytes, buffer, length);
    if (io->file && fwrite(buffer, 1, length, io->file) != length) return 0;
    if (io->digest && mbedtls_sha256_update(io->digest, (unsigned char *)buffer, length) != 0) return 0;
    if (io->body) {
        if (io->length + length >= S3_REPLY_LIMIT) {
            io->limit_exceeded = true;
            return 0;
        }
        memcpy(io->body + io->length, buffer, length);
        io->length += length;
        io->body[io->length] = 0;
    }
    io->bytes += length;
    return length;
}

static int progress(void *context, curl_off_t dt, curl_off_t dn, curl_off_t ut, curl_off_t un) {
    (void)dt; (void)dn; (void)ut; (void)un;
    const storage_transfer_control_t *control = context;
    return control && control->cancelled && control->cancelled(control->context) ? 1 : 0;
}

static int request(const storage_target_t *target, const char *key, const char *query,
                   const char *method, FILE *upload, uint64_t upload_size,
                   const char *checksum, s3_io_t *io, uint64_t *object_size,
                   char error[STORAGE_TARGET_ERROR_MAX]) {
    if (!storage_s3_validate(target, error, STORAGE_TARGET_ERROR_MAX)) return STORAGE_S3_ERROR;
    if (key && !safe_key(key, false)) {
        error_set(error, "Invalid object key: key contains unsafe or unsupported path characters");
        return STORAGE_S3_ERROR;
    }
    s3_credentials_t credentials = {0};
    if (!io->anonymous && credentials_read(target, &credentials)) {
        error_set(error, "Archive credential file is missing, invalid or has unsafe permissions");
        wipe(&credentials, sizeof(credentials));
        return STORAGE_S3_ERROR;
    }
    CURL *curl = curl_easy_init();
    char raw_key[2 * MAX_PATH_LENGTH];
    char root_prefix[160];
    snprintf(root_prefix, sizeof(root_prefix), "s3://%s/", target->bucket);
    const char *prefix = target->root_path + strlen(root_prefix);
    snprintf(raw_key, sizeof(raw_key), "%s%s%s", key ? prefix : "",
             key && *prefix && prefix[strlen(prefix) - 1] != '/' ? "/" : "", key ? key : "");
    char *encoded = curl ? curl_easy_escape(curl, raw_key, 0) : NULL;
    /* S3 SigV4 preserves object-key path separators. Escaping a slash as %2F
     * signs a different canonical URI on providers such as Spaces. Literal
     * percent signs stay escaped, so a key containing "%2F" is not a slash. */
    if (encoded) {
        char *read = encoded, *write = encoded;
        while (*read) {
            if (!strncmp(read, "%2F", 3)) {
                *write++ = '/';
                read += 3;
            } else *write++ = *read++;
        }
        *write = 0;
    }
    char endpoint[MAX_PATH_LENGTH];
    safe_strcpy(endpoint, target->endpoint, sizeof(endpoint), 0);
    size_t endpoint_length = strlen(endpoint);
    while (endpoint_length && endpoint[endpoint_length - 1] == '/') endpoint[--endpoint_length] = 0;
    size_t encoded_length = encoded ? strlen(encoded) : 0;
    size_t query_length = query ? strlen(query) : 0;
    size_t url_needed = strlen(endpoint) + 1 + strlen(target->bucket) +
                       (key ? 1 : 0) + encoded_length +
                       (query ? 1 : 0) + query_length + 1;
    char *url = malloc(url_needed);
    int length = url ? snprintf(url, url_needed, "%s/%s%s%s%s%s", endpoint, target->bucket,
                                key ? "/" : "", encoded ? encoded : "", query ? "?" : "", query ? query : "") : -1;
    if (!curl || !encoded || !url || length < 0 || (size_t)length >= url_needed) {
        if (curl) curl_easy_cleanup(curl);
        curl_free(encoded);
        free(url);
        wipe(&credentials, sizeof(credentials));
        error_set(error, "Cannot construct archive request");
        return STORAGE_S3_ERROR;
    }
    char signature[128], hash_header[120], token_header[4200];
    snprintf(signature, sizeof(signature), "aws:amz:%s:s3", target->region);
    struct curl_slist *headers = NULL;
    struct curl_slist *next = curl_slist_append(headers, "Expect:");
    if (!next) {
        curl_easy_cleanup(curl);
        curl_free(encoded);
        free(url);
        wipe(&credentials, sizeof(credentials));
        error_set(error, "Cannot construct archive request");
        return STORAGE_S3_ERROR;
    }
    headers = next;
    if (*io->if_match) {
        char condition[sizeof(io->if_match) + sizeof("If-Match: ")];
        snprintf(condition, sizeof(condition), "If-Match: %s", io->if_match);
        next = curl_slist_append(headers, condition);
        if (!next) {
            curl_slist_free_all(headers);
            curl_easy_cleanup(curl);
            curl_free(encoded);
            free(url);
            wipe(&credentials, sizeof(credentials));
            error_set(error, "Cannot construct archive request");
            return STORAGE_S3_ERROR;
        }
        headers = next;
    }
    if (io->if_none_match) {
        next = curl_slist_append(headers, "If-None-Match: *");
        if (!next) {
            curl_slist_free_all(headers);
            curl_easy_cleanup(curl);
            curl_free(encoded);
            free(url);
            wipe(&credentials, sizeof(credentials));
            error_set(error, "Cannot construct archive request");
            return STORAGE_S3_ERROR;
        }
        headers = next;
    }
    if (checksum && *checksum) {
        if (!valid_sha256_hex(checksum)) {
            curl_slist_free_all(headers);
            curl_easy_cleanup(curl);
            curl_free(encoded);
            free(url);
            wipe(&credentials, sizeof(credentials));
            error_set(error, "Invalid checksum format");
            return STORAGE_S3_ERROR;
        }
        snprintf(hash_header, sizeof(hash_header), "x-amz-content-sha256: %s", checksum);
        next = curl_slist_append(headers, hash_header);
        if (!next) {
            curl_slist_free_all(headers);
            curl_easy_cleanup(curl);
            curl_free(encoded);
            free(url);
            wipe(&credentials, sizeof(credentials));
            error_set(error, "Cannot construct archive request");
            return STORAGE_S3_ERROR;
        }
        headers = next;
    }
    if (*credentials.token) {
        snprintf(token_header, sizeof(token_header), "x-amz-security-token: %s", credentials.token);
        next = curl_slist_append(headers, token_header);
        if (!next) {
            curl_slist_free_all(headers);
            curl_easy_cleanup(curl);
            curl_free(encoded);
            free(url);
            wipe(&credentials, sizeof(credentials));
            error_set(error, "Cannot construct archive request");
            return STORAGE_S3_ERROR;
        }
        headers = next;
    }
    curl_easy_setopt(curl, CURLOPT_URL, url);
    if (!io->anonymous) {
        curl_easy_setopt(curl, CURLOPT_AWS_SIGV4, signature);
        curl_easy_setopt(curl, CURLOPT_USERNAME, credentials.access);
        curl_easy_setopt(curl, CURLOPT_PASSWORD, credentials.secret);
    }
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);

    long timeout_s = (upload || io->digest || io->file) ? 3600L : 20L;
    long low_speed_limit = 1024L;
    long low_speed_time = 30L;

    if (io->control && io->control->bandwidth_bps) {
        uint64_t bw = io->control->bandwidth_bps;
        uint64_t expected_bytes = 0;
        if (upload) {
            expected_bytes = upload_size;
        } else if (io->limit) {
            expected_bytes = io->limit;
        }

        if (bw > 0 && bw <= (uint64_t)low_speed_limit) {
            /* Keep low-speed threshold below the configured bandwidth cap.
             * Using the cap itself can cause false low-speed timeouts on
             * healthy throttled transfers due to normal jitter/overhead.
             */
            uint64_t safe_threshold = (bw * 3U) / 4U; /* 75% of cap */
            if (safe_threshold < 1U) {
                low_speed_limit = 0L; /* disable low-speed check for tiny caps */
            } else {
                low_speed_limit = (long)safe_threshold;
            }
        }

        if (bw > 0 && expected_bytes > 0) {
            uint64_t seconds = expected_bytes / bw + (expected_bytes % bw != 0);
            long required = seconds > (uint64_t)LONG_MAX - 15
                ? LONG_MAX : (long)seconds + 15L;
            if (required > timeout_s) {
                timeout_s = required;
            }
        }
    }

    curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeout_s);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, low_speed_limit);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, low_speed_time);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, receive_bytes);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, io);
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, response_header);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, io);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, progress);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, io->control);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    if (io->control && io->control->bandwidth_bps) {
        curl_easy_setopt(curl, CURLOPT_MAX_SEND_SPEED_LARGE, (curl_off_t)io->control->bandwidth_bps);
        curl_easy_setopt(curl, CURLOPT_MAX_RECV_SPEED_LARGE, (curl_off_t)io->control->bandwidth_bps);
    }
    if (upload) {
        curl_easy_setopt(curl, CURLOPT_UPLOAD, 1L);
        curl_easy_setopt(curl, CURLOPT_READDATA, upload);
        curl_easy_setopt(curl, CURLOPT_INFILESIZE_LARGE, (curl_off_t)upload_size);
    }
    if (!strcmp(method, "HEAD")) curl_easy_setopt(curl, CURLOPT_NOBODY, 1L);
    if (*io->range) curl_easy_setopt(curl, CURLOPT_RANGE, io->range);
    curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, method);
    CURLcode code = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    if (object_size && code == CURLE_OK && status == 200) {
        curl_off_t bytes = -1;
        curl_easy_getinfo(curl, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &bytes);
        if (bytes < 0) code = CURLE_BAD_CONTENT_ENCODING;
        else *object_size = (uint64_t)bytes;
    }
    curl_easy_cleanup(curl);
    curl_slist_free_all(headers);
    curl_free(encoded);
    free(url);
    wipe(&credentials, sizeof(credentials));
    wipe(token_header, sizeof(token_header));
    if (code == CURLE_ABORTED_BY_CALLBACK) {
        error_set(error, "Archive operation cancelled");
        return STORAGE_S3_CANCELLED;
    }
    if (io->limit_exceeded) {
        error_set(error, "Archive response exceeded size limit");
        return STORAGE_S3_ERROR;
    }
    if (code != CURLE_OK) {
        snprintf(error, STORAGE_TARGET_ERROR_MAX, "Archive transport failed (%d: %s)",
                 (int)code, curl_easy_strerror(code));
        return STORAGE_S3_ERROR;
    }
    if (status == 404) return STORAGE_S3_MISSING;
    if (status < 200 || status >= 300) {
        snprintf(error, STORAGE_TARGET_ERROR_MAX, "Archive request failed (HTTP %ld)", status);
        return status == 409 || status == 412 ? STORAGE_S3_CONFLICT : STORAGE_S3_ERROR;
    }
    return STORAGE_S3_OK;
}

int storage_s3_read_range(const storage_target_t *target, const char *key,
                          uint64_t offset, size_t length, uint64_t total_size,
                          const char *expected_etag, void *buffer,
                          const storage_transfer_control_t *control,
                          char error[STORAGE_TARGET_ERROR_MAX]) {
    if (!length) {
        error_set(error, "Requested range length must be greater than zero");
        return -1;
    }
    if (offset >= total_size) {
        error_set(error, "Requested range starts beyond end of object");
        return -1;
    }
    if (length > total_size - offset) {
        error_set(error, "Requested range exceeds object size");
        return -1;
    }
    if (length > 1024U * 1024U) {
        error_set(error, "Requested range exceeds 1 MiB limit");
        return -1;
    }
    s3_io_t io = {.data = buffer, .limit = length, .control = control};
    if (expected_etag && expected_etag[0]) {
        if (strchr(expected_etag, '\r') || strchr(expected_etag, '\n')) {
            error_set(error, "Expected ETag contains an unsafe character");
            return STORAGE_S3_ERROR;
        }
        int n = snprintf(io.if_match, sizeof(io.if_match), "%s", expected_etag);
        if (n < 0 || (size_t)n >= sizeof(io.if_match)) {
            error_set(error, "Expected ETag is too long");
            return -1;
        }
    }
    snprintf(io.range, sizeof(io.range), "%llu-%llu", (unsigned long long)offset,
             (unsigned long long)(offset + length - 1));
    int result = request(target, key, NULL, "GET", NULL, 0, NULL, &io, NULL, error);
    if (result == STORAGE_S3_CONFLICT && io.status == 412) {
        error_set(error, "Archive source changed while reading range");
        return STORAGE_S3_CONFLICT;
    }
    char expected[128];
    snprintf(expected, sizeof(expected), "bytes %llu-%llu/%llu", (unsigned long long)offset,
             (unsigned long long)(offset + length - 1), (unsigned long long)total_size);
    if (!result && (io.status != 206 || io.bytes != length || strcmp(io.content_range, expected))) {
        error_set(error, "Archive server returned an invalid byte range");
        result = -1;
    }
    return result;
}

int storage_s3_stat(const storage_target_t *target, const char *key, uint64_t *size,
                    char error[STORAGE_TARGET_ERROR_MAX]) {
    s3_io_t io = {.limit = S3_REPLY_LIMIT};
    return request(target, key, NULL, "HEAD", NULL, 0, NULL, &io, size, error);
}

int storage_s3_stat_etag(const storage_target_t *target, const char *key,
                         uint64_t *size, char etag[192],
                         char error[STORAGE_TARGET_ERROR_MAX]) {
    s3_io_t io = {.limit = S3_REPLY_LIMIT};
    int result = request(target, key, NULL, "HEAD", NULL, 0, NULL, &io, size, error);
    if (result == STORAGE_S3_OK && !io.etag[0]) {
        error_set(error, "Archive source has no ETag validator");
        return STORAGE_S3_ERROR;
    }
    if (result == STORAGE_S3_OK) safe_strcpy(etag, io.etag, 192, 0);
    return result;
}

#define S3_PART_BYTES (8ULL * 1024ULL * 1024ULL)

static int upload_checkpoint(const char *uuid, char id[1024], cJSON **parts, bool save) {
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    if (!db || !mutex || !lightnvr_uuid_is_valid(uuid)) return -1;
    char *json = save ? cJSON_PrintUnformatted(*parts) : NULL;
    if (save && !json) return -1;
    pthread_mutex_lock(mutex);
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db, save ?
        "UPDATE storage_migration_jobs SET upload_id=?2,upload_parts=?3,"
        "bytes_copied=MIN(bytes_total,COALESCE(json_array_length(?3,'$.parts')*json_extract(?3,'$.part_size'),0)),"
        "updated_at=strftime('%s','now') WHERE uuid=?1;" :
        "SELECT upload_id,upload_parts FROM storage_migration_jobs WHERE uuid=?1;", -1, &stmt, NULL);
    if (rc == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, uuid, -1, SQLITE_TRANSIENT);
        if (save) {
            sqlite3_bind_text(stmt, 2, id, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(stmt, 3, json, -1, SQLITE_TRANSIENT);
        }
        rc = sqlite3_step(stmt);
        if (!save && rc == SQLITE_ROW) {
            safe_strcpy(id, (const char *)sqlite3_column_text(stmt, 0), 1024, 0);
            *parts = cJSON_Parse((const char *)sqlite3_column_text(stmt, 1));
        }
    }
    if (stmt) sqlite3_finalize(stmt);
    int result = save ? (rc == SQLITE_DONE && sqlite3_changes(db) == 1 ? 0 : -1) : (rc == SQLITE_ROW ? 0 : -1);
    pthread_mutex_unlock(mutex);
    free(json);
    return result;
}

static char *upload_query(const char *id, int part, bool max_parts_one) {
    char *escaped = curl_easy_escape(NULL, id, 0);
    if (!escaped) return NULL;
    size_t length = strlen(escaped) + 96;
    char *query = malloc(length);
    if (query) {
        if (part) snprintf(query, length, "partNumber=%d&uploadId=%s", part, escaped);
        else if (max_parts_one) snprintf(query, length, "uploadId=%s&max-parts=1", escaped);
        else snprintf(query, length, "uploadId=%s", escaped);
    }
    curl_free(escaped);
    return query;
}

int storage_s3_abort_upload(const storage_target_t *target, const char *key,
                            const char *id, char error[STORAGE_TARGET_ERROR_MAX]) {
    if (!id || !*id) return 0;
    char *query = upload_query(id, 0, false);
    if (!query) return -1;
    s3_io_t io = {.limit = S3_REPLY_LIMIT};
    int result = request(target, key, query, "DELETE", NULL, 0, NULL, &io, NULL, error);
    free(query);
    return result == STORAGE_S3_MISSING ? 0 : result;
}

int storage_s3_upload_status(const storage_target_t *target, const char *key,
                             const char *id, char error[STORAGE_TARGET_ERROR_MAX]) {
    if (!id || !*id) return STORAGE_S3_ERROR;
    char *query = upload_query(id, 0, true);
    if (!query) return STORAGE_S3_ERROR;
    s3_io_t io = {.limit = S3_REPLY_LIMIT};
    int result = request(target, key, query, "GET", NULL, 0, NULL, &io, NULL, error);
    free(query);
    return result;
}

static ezxml_t response_xml(char *body, const char *name) {
    if (!body || strstr(body, "<!")) return NULL;
    ezxml_t root = ezxml_parse_str(body, strlen(body));
    if (!root) return NULL;
    const char *local = root->name ? strrchr(root->name, ':') : NULL;
    local = local ? local + 1 : root->name;
    if (*ezxml_error(root) || !local || strcmp(local, name)) { ezxml_free(root); return NULL; }
    return root;
}

static int file_section_hash(FILE *file, uint64_t offset, uint64_t bytes,
                             const storage_transfer_control_t *control, char hash[65]) {
    if (fseeko(file, (off_t)offset, SEEK_SET)) return -1;
    mbedtls_sha256_context context;
    mbedtls_sha256_init(&context);
    int rc = mbedtls_sha256_starts(&context, 0);
    unsigned char buffer[32768], digest[32];
    while (!rc && bytes) {
        if (control && control->cancelled && control->cancelled(control->context)) {
            rc = STORAGE_S3_CANCELLED;
            break;
        }
        size_t count = bytes > sizeof(buffer) ? sizeof(buffer) : (size_t)bytes;
        if (fread(buffer, 1, count, file) != count) { rc = -1; break; }
        rc = mbedtls_sha256_update(&context, buffer, count);
        bytes -= count;
    }
    if (!rc) rc = mbedtls_sha256_finish(&context, digest);
    mbedtls_sha256_free(&context);
    if (!rc) for (int i = 0; i < 32; i++) snprintf(hash + i*2, 3, "%02x", digest[i]);
    if (fseeko(file, (off_t)offset, SEEK_SET)) return -1;
    return rc == STORAGE_S3_CANCELLED ? STORAGE_S3_CANCELLED : (rc ? -1 : 0);
}

static const char *xml_local_name(ezxml_t node);

static ezxml_t ezxml_child_local(ezxml_t node, const char *local) {
    if (!node || !local) return NULL;
    for (ezxml_t child = node->child; child; child = child->ordered) {
        const char *name = xml_local_name(child);
        if (name && !strcmp(name, local)) return child;
    }
    return NULL;
}

static int multipart_upload(const storage_target_t *target, const char *key, FILE *file,
                            uint64_t bytes, const char *checksum,
                            const storage_transfer_control_t *control, bool if_absent,
                            char error[256]) {
    char id[1024] = {0};
    cJSON *checkpoint = NULL;
    if (!checksum || !*checksum) {
        snprintf(error, 256, "multipart upload requires checksum");
        return -1;
    }
    if (!valid_sha256_hex(checksum)) {
        snprintf(error, 256, "invalid checksum format");
        return -1;
    }
    if (upload_checkpoint(control->job_uuid, id, &checkpoint, false)) return -1;
    cJSON *parts = cJSON_GetObjectItemCaseSensitive(checkpoint, "parts");
    const cJSON *hash = cJSON_GetObjectItemCaseSensitive(checkpoint, "checksum");
    const cJSON *part_size = cJSON_GetObjectItemCaseSensitive(checkpoint, "part_size");
    // Keep parts within S3's 10,000-part limit with a stable, journaled size.
    uint64_t chunk = ((bytes + 9999) / 10000 + S3_PART_BYTES - 1) / S3_PART_BYTES * S3_PART_BYTES;
    if (chunk < S3_PART_BYTES) chunk = S3_PART_BYTES;
    bool valid = cJSON_IsArray(parts) && cJSON_IsString(hash) && !strcmp(hash->valuestring, checksum) &&
                 cJSON_IsNumber(part_size) && part_size->valuedouble == (double)chunk &&
                 cJSON_GetArraySize(parts) <= (int)((bytes + chunk - 1) / chunk);
    int result = 0;
    if (!valid) {
        if (*id && storage_s3_abort_upload(target, key, id, error)) { cJSON_Delete(checkpoint); return -1; }
        id[0] = 0;
        cJSON_Delete(checkpoint);
        checkpoint = cJSON_CreateObject();
        if (!checkpoint) return -1;
        cJSON_AddStringToObject(checkpoint, "checksum", checksum);
        cJSON_AddNumberToObject(checkpoint, "part_size", (double)chunk);
        parts = cJSON_AddArrayToObject(checkpoint, "parts");
        if (!parts || upload_checkpoint(control->job_uuid, id, &checkpoint, true)) { cJSON_Delete(checkpoint); return -1; }
    }
    char *body = calloc(1, S3_REPLY_LIMIT);
    if (!body) { cJSON_Delete(checkpoint); return -1; }
    if (!*id) {
        cJSON_DeleteItemFromObjectCaseSensitive(checkpoint, "parts");
        parts = cJSON_AddArrayToObject(checkpoint, "parts");
        if (!parts) { free(body); cJSON_Delete(checkpoint); return -1; }
        s3_io_t io = {.body = body, .limit = S3_REPLY_LIMIT-1, .control = control};
        result = request(target, key, "uploads", "POST", NULL, 0, NULL, &io, NULL, error);
        if (!result) {
            ezxml_t root = response_xml(body, "InitiateMultipartUploadResult");
            ezxml_t upload_id = root ? ezxml_child_local(root, "UploadId") : NULL;
            const char *value = upload_id ? ezxml_txt(upload_id) : NULL;
            if (!value || !*value || strlen(value) >= sizeof(id)) result = -1;
            else safe_strcpy(id, value, sizeof(id), 0);
            if (root) ezxml_free(root);
        }
        if (!result && upload_checkpoint(control->job_uuid, id, &checkpoint, true)) {
            // A journal failure cannot leave an upload running without ownership.
            storage_s3_abort_upload(target, key, id, error);
            result = -1;
        }
    }
    int completed = cJSON_GetArraySize(parts);
    for (uint64_t offset = (uint64_t)completed * chunk; !result && offset < bytes; offset += chunk) {
        uint64_t length = bytes - offset < chunk ? bytes - offset : chunk;
        char hash_hex[65];
        char *query = upload_query(id, completed + 1, false);
        int hash_result = query ? file_section_hash(file, offset, length, control, hash_hex) : -1;
        if (hash_result) {
            free(query);
            result = hash_result;
            if (result == STORAGE_S3_CANCELLED) error_set(error, "Archive operation cancelled");
            break;
        }
        s3_io_t io = {.limit = S3_REPLY_LIMIT, .control = control};
        result = request(target, key, query, "PUT", file, length, hash_hex, &io, NULL, error);
        free(query);
        if (result == STORAGE_S3_MISSING) {
            id[0] = 0;
            cJSON_DeleteItemFromObjectCaseSensitive(checkpoint, "parts");
            cJSON_AddArrayToObject(checkpoint, "parts");
            upload_checkpoint(control->job_uuid, id, &checkpoint, true);
            result = STORAGE_S3_ERROR; // Expiry is retryable after clearing the stale upload.
            break;
        }
        if (result) break;
        if (!io.etag[0]) { result = -1; break; }
        // ETags are opaque. Only accept text safe to embed in the completion XML.
        for (const char *p = io.etag; *p; p++)
            if ((unsigned char)*p < 32 || strchr("<>&", *p)) result = -1;
        if (result) break;
        if (!cJSON_AddItemToArray(parts, cJSON_CreateString(io.etag))) { result = -1; break; }
        completed++;
        result = upload_checkpoint(control->job_uuid, id, &checkpoint, true);
    }
    if (!result) {
        FILE *manifest = tmpfile();
        if (!manifest) result = -1;
        else {
            fputs("<CompleteMultipartUpload>", manifest);
            int part_number = 1;
            cJSON *etag = NULL;
            cJSON_ArrayForEach(etag, parts) {
                if (!cJSON_IsString(etag)) { result = -1; break; }
                fprintf(manifest, "<Part><PartNumber>%d</PartNumber><ETag>%s</ETag></Part>", part_number++, etag->valuestring);
            }
            fputs("</CompleteMultipartUpload>", manifest);
            off_t length = ftello(manifest);
            char hash_hex[65];
            char *query = upload_query(id, 0, false);
            memset(body, 0, S3_REPLY_LIMIT);
            s3_io_t io = {.body = body, .limit = S3_REPLY_LIMIT-1, .control = control,
                          .if_none_match = if_absent};
            int hash_result = (!result && query && length > 0) ?
                file_section_hash(manifest, 0, (uint64_t)length, control, hash_hex) : -1;
            if (!result && hash_result == 0)
                result = request(target, key, query, "POST", manifest, (uint64_t)length,
                                 hash_hex, &io, NULL, error);
            else if (!result) {
                result = hash_result;
                if (result == STORAGE_S3_CANCELLED) error_set(error, "Archive operation cancelled");
            }
            // Completion may lose the upload, including an Error inside HTTP 200.
            bool missing_upload = result == STORAGE_S3_MISSING;
            bool conditional_conflict = io.status == 409;
            char *failure_body = strdup(body);
            ezxml_t failure = failure_body ? response_xml(failure_body, "Error") : NULL;
            if (failure) {
                const char *code = ezxml_txt(ezxml_child_local(failure, "Code"));
                if (!strcmp(code, "NoSuchUpload")) missing_upload = true;
                if (!strcmp(code, "ConditionalRequestConflict")) conditional_conflict = true;
                ezxml_free(failure);
            }
            free(failure_body);
            ezxml_t root = result == 0 ? response_xml(body, "CompleteMultipartUploadResult") : NULL;
            if (result == 0 && !root) result = -1;
            if (conditional_conflict && !missing_upload &&
                storage_s3_abort_upload(target, key, id, error) != STORAGE_S3_OK) {
                result = STORAGE_S3_ERROR; // Keep the checkpoint for a later abort retry.
            } else if (missing_upload || conditional_conflict) {
                id[0] = 0;
                cJSON_DeleteItemFromObjectCaseSensitive(checkpoint, "parts");
                cJSON_AddArrayToObject(checkpoint, "parts");
                upload_checkpoint(control->job_uuid, id, &checkpoint, true);
                result = -1; // Retry starts a new upload from the retained source.
            }
            if (root) ezxml_free(root);
            free(query);
            fclose(manifest);
        }
    }
    if (!result) {
        id[0] = 0;
        result = upload_checkpoint(control->job_uuid, id, &checkpoint, true);
    }
    free(body);
    cJSON_Delete(checkpoint);
    if (result && !*error) error_set(error, "Multipart archive upload could not complete; checkpoint retained for retry");
    return result;
}

static int upload_object(const storage_target_t *target, const char *key, const char *path,
                         const char *checksum, const storage_transfer_control_t *control,
                         bool if_absent, char error[STORAGE_TARGET_ERROR_MAX]) {
    int descriptor = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    struct stat status;
    if (descriptor < 0 || fstat(descriptor, &status) || !S_ISREG(status.st_mode) || status.st_size < 0) {
        if (descriptor >= 0) close(descriptor);
        error_set(error, "Archive source is not a readable regular file");
        return STORAGE_S3_ERROR;
    }
    FILE *file = fdopen(descriptor, "rb");
    if (!file) { close(descriptor); return STORAGE_S3_ERROR; }
    const bool can_multipart = control && control->job_uuid;
    if (!can_multipart && (uint64_t)status.st_size > S3_SINGLE_PUT_MAX_BYTES) {
        fclose(file);
        error_set(error, "Archive is larger than 5 GiB; a job UUID is required for multipart upload");
        return STORAGE_S3_ERROR;
    }
    s3_io_t io = {.limit = S3_REPLY_LIMIT, .control = control,
                  .if_none_match = if_absent};
    int result = can_multipart && (uint64_t)status.st_size >= S3_PART_BYTES
        ? multipart_upload(target, key, file, (uint64_t)status.st_size, checksum,
                           control, if_absent, error)
        : request(target, key, NULL, "PUT", file, (uint64_t)status.st_size, checksum, &io, NULL, error);
    fclose(file);
    return result;
}

int storage_s3_upload(const storage_target_t *target, const char *key, const char *path,
                      const char *checksum, const storage_transfer_control_t *control,
                      char error[STORAGE_TARGET_ERROR_MAX]) {
    return upload_object(target, key, path, checksum, control, false, error);
}

int storage_s3_upload_if_absent(const storage_target_t *target, const char *key,
                                const char *path, const char *checksum,
                                const storage_transfer_control_t *control,
                                char error[STORAGE_TARGET_ERROR_MAX]) {
    return upload_object(target, key, path, checksum, control, true, error);
}

static int receive_object(const storage_target_t *target, const char *key, FILE *file,
                          uint64_t expected_size, const char *checksum,
                          const storage_transfer_control_t *control,
                          char error[STORAGE_TARGET_ERROR_MAX]) {
    mbedtls_sha256_context digest;
    mbedtls_sha256_init(&digest);
    if (mbedtls_sha256_starts(&digest, 0)) { mbedtls_sha256_free(&digest); return STORAGE_S3_ERROR; }
    s3_io_t io = {.file = file, .digest = &digest, .limit = expected_size, .control = control};
    int result = request(target, key, NULL, "GET", NULL, 0, NULL, &io, NULL, error);
    unsigned char hash[32];
    char hex[65];
    if (result == 0 && mbedtls_sha256_finish(&digest, hash)) result = STORAGE_S3_ERROR;
    mbedtls_sha256_free(&digest);
    if (result == 0) {
        for (int i = 0; i < 32; i++) snprintf(hex + i * 2, 3, "%02x", hash[i]);
        if (io.bytes != expected_size || (checksum && *checksum && strcasecmp(hex, checksum))) {
            error_set(error, "Archive content length or SHA-256 verification failed");
            result = STORAGE_S3_CONFLICT;
        }
    }
    return result;
}

int storage_s3_verify(const storage_target_t *target, const char *key, uint64_t size,
                      const char *checksum, const storage_transfer_control_t *control,
                      char error[STORAGE_TARGET_ERROR_MAX]) {
    return receive_object(target, key, NULL, size, checksum, control, error);
}

/* Move a failed download into a private directory before removing it. A
 * replacement at the public pathname is restored or retained, never unlinked. */
static int remove_failed_download(const char *path, int identity_fd,
                                  const struct stat *created) {
#if defined(__linux__) && defined(SYS_renameat2)
    const char *slash = strrchr(path, '/');
    const char *leaf = slash ? slash + 1 : path;
    char parent_path[MAX_PATH_LENGTH];
    size_t parent_len = slash ? (size_t)(slash - path) : 0;
    if (!*leaf || parent_len >= sizeof(parent_path)) return -1;
    if (!slash) strcpy(parent_path, ".");
    else if (!parent_len) strcpy(parent_path, "/");
    else { memcpy(parent_path, path, parent_len); parent_path[parent_len] = '\0'; }
    int parent = open(parent_path, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (parent < 0) return -1;
    struct stat current, held;
    if (fstatat(parent, leaf, &current, AT_SYMLINK_NOFOLLOW) != 0) {
        int missing = errno == ENOENT;
        close(parent);
        return missing ? 0 : -1;
    }
    char nonce[LIGHTNVR_UUID_STRING_SIZE], private_name[80];
    if (lightnvr_uuid_generate_v4(nonce) != 0 ||
        snprintf(private_name, sizeof(private_name), ".s3-download-cleanup-%s", nonce) >= (int)sizeof(private_name) ||
        mkdirat(parent, private_name, 0700) != 0) { close(parent); return -1; }
    struct stat private_identity;
    int private_fd = openat(parent, private_name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (private_fd < 0 || fstat(private_fd, &private_identity) != 0 ||
        !S_ISDIR(private_identity.st_mode) || private_identity.st_uid != geteuid() ||
        (private_identity.st_mode & 0777) != 0700 ||
        fstatat(parent, private_name, &current, AT_SYMLINK_NOFOLLOW) != 0 ||
        current.st_dev != private_identity.st_dev || current.st_ino != private_identity.st_ino) {
        if (private_fd >= 0) close(private_fd);
        close(parent);
        return -1;
    }
    int result = -1;
    bool moved = false;
    if (syscall(SYS_renameat2, parent, leaf, private_fd, "owned", 1U) == 0) {
        moved = true;
        if (fstat(identity_fd, &held) == 0 &&
            fstatat(private_fd, "owned", &current, AT_SYMLINK_NOFOLLOW) == 0 &&
            S_ISREG(current.st_mode) &&
            held.st_dev == created->st_dev && held.st_ino == created->st_ino &&
            current.st_dev == created->st_dev && current.st_ino == created->st_ino &&
            unlinkat(private_fd, "owned", 0) == 0) {
            moved = false;
            result = fsync(private_fd) == 0 && fsync(parent) == 0 ? 0 : -1;
        }
    } else if (errno == ENOENT) result = 0;
    if (moved && syscall(SYS_renameat2, private_fd, "owned", parent, leaf, 1U) == 0)
        moved = false;
    if (!moved && fstatat(parent, private_name, &current, AT_SYMLINK_NOFOLLOW) == 0 &&
        current.st_dev == private_identity.st_dev && current.st_ino == private_identity.st_ino)
        unlinkat(parent, private_name, AT_REMOVEDIR);
    if (moved) log_warn("Archive staging entry retained in private cleanup directory: %s/%s",
                        parent_path, private_name);
    close(private_fd);
    close(parent);
    return result;
#else
    (void)path; (void)identity_fd; (void)created;
    return -1;
#endif
}

int storage_s3_download_with_fd(const storage_target_t *target, const char *key, const char *path,
                                uint64_t expected_size, const char *expected_checksum,
                                const storage_transfer_control_t *control,
                                storage_s3_staging_created_fn on_created, void *created_context,
                                int *owned_fd,
                                char error[STORAGE_TARGET_ERROR_MAX]) {
    if (owned_fd) *owned_fd = -1;
    int descriptor = open(path, O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (descriptor < 0) { error_set(error, "Cannot create archive staging file"); return STORAGE_S3_ERROR; }
    struct stat created_st;
    if (fstat(descriptor, &created_st) != 0) {
        int saved_errno = errno;
        close(descriptor);
        /* Without descriptor identity, pathname cleanup could delete a
         * replacement placed by another writer. Retain the staging entry. */
        snprintf(error, STORAGE_TARGET_ERROR_MAX,
                 "Cannot stat archive staging file (retained for inspection): %s",
                 strerror(saved_errno));
        return STORAGE_S3_ERROR;
    }
    int identity_fd = fcntl(descriptor, F_DUPFD_CLOEXEC, 0);
    if (identity_fd < 0) {
        int saved_errno = errno;
        int cleanup_result = remove_failed_download(path, descriptor, &created_st);
        close(descriptor);
        if (cleanup_result != 0) {
            snprintf(error, STORAGE_TARGET_ERROR_MAX,
                     "Cannot duplicate archive staging descriptor: %s; staging file retained",
                     strerror(saved_errno));
        } else {
            snprintf(error, STORAGE_TARGET_ERROR_MAX,
                     "Cannot duplicate archive staging descriptor: %s",
                     strerror(saved_errno));
        }
        return STORAGE_S3_ERROR;
    }
    if (on_created && on_created(identity_fd, created_context) != 0) {
        int cleanup_result = remove_failed_download(path, identity_fd, &created_st);
        close(descriptor);
        close(identity_fd);
        if (cleanup_result != 0)
            error_set(error, "Cannot safely remove archive staging after ownership binding failed");
        else if (!error[0])
            error_set(error, "Cannot bind archive staging ownership");
        return STORAGE_S3_ERROR;
    }
    FILE *file = fdopen(descriptor, "wb");
    if (!file) {
        int saved_errno = errno;
        close(descriptor);
        int cleanup_result = remove_failed_download(path, identity_fd, &created_st);
        close(identity_fd);
        if (cleanup_result != 0) {
            snprintf(error, STORAGE_TARGET_ERROR_MAX,
                     "Cannot open archive staging stream: %s; staging file retained",
                     strerror(saved_errno));
        } else {
            snprintf(error, STORAGE_TARGET_ERROR_MAX,
                     "Cannot open archive staging stream: %s",
                     strerror(saved_errno));
        }
        return STORAGE_S3_ERROR;
    }
    int result = receive_object(target, key, file, expected_size, expected_checksum, control, error);
    if (result == 0 && fflush(file) != 0) {
        int saved_errno = errno;
        result = STORAGE_S3_ERROR;
        snprintf(error, STORAGE_TARGET_ERROR_MAX,
                 "Failed to flush archive staging file: %s", strerror(saved_errno));
    }
    if (result == 0 && fsync(fileno(file)) != 0) {
        int saved_errno = errno;
        result = STORAGE_S3_ERROR;
        snprintf(error, STORAGE_TARGET_ERROR_MAX,
                 "Failed to synchronize archive staging file: %s", strerror(saved_errno));
    }
    if (fclose(file) != 0 && result == 0) {
        int saved_errno = errno;
        result = STORAGE_S3_ERROR;
        snprintf(error, STORAGE_TARGET_ERROR_MAX,
                 "Failed to close archive staging file: %s", strerror(saved_errno));
    }
    if (result == 0) {
        struct stat downloaded_st, path_st;
        if (fstat(identity_fd, &downloaded_st) != 0 ||
            lstat(path, &path_st) != 0 ||
            downloaded_st.st_dev != created_st.st_dev ||
            downloaded_st.st_ino != created_st.st_ino ||
            path_st.st_dev != created_st.st_dev ||
            path_st.st_ino != created_st.st_ino ||
            !S_ISREG(path_st.st_mode)) {
            result = STORAGE_S3_ERROR;
            error_set(error, "Archive staging file was replaced during transfer");
        }
    } else if (remove_failed_download(path, identity_fd, &created_st) != 0) {
        if (error[0] != '\0') {
            char combined_error[STORAGE_TARGET_ERROR_MAX];
            snprintf(combined_error, sizeof(combined_error), "%s; additionally, archive staging file could not be safely removed", error);
            error_set(error, combined_error);
        } else {
            error_set(error, "Archive staging file could not be safely removed");
        }
    }
    if (result == 0 && owned_fd) *owned_fd = identity_fd;
    else close(identity_fd);
    return result;
}

int storage_s3_download(const storage_target_t *target, const char *key, const char *path,
                        uint64_t expected_size, const char *expected_checksum,
                        const storage_transfer_control_t *control,
                        char error[STORAGE_TARGET_ERROR_MAX]) {
    return storage_s3_download_with_fd(target, key, path, expected_size,
                                       expected_checksum, control, NULL, NULL, NULL, error);
}

int storage_s3_delete(const storage_target_t *target, const char *key,
                      char error[STORAGE_TARGET_ERROR_MAX]) {
    s3_io_t io = {.limit = S3_REPLY_LIMIT};
    int result = request(target, key, NULL, "DELETE", NULL, 0, NULL, &io, NULL, error);
    if (result != 0 && result != STORAGE_S3_MISSING) return result;
    uint64_t size;
    result = storage_s3_stat(target, key, &size, error);
    if (result == STORAGE_S3_MISSING) return STORAGE_S3_OK;
    if (result == STORAGE_S3_OK) error_set(error, "Archive object still exists after deletion");
    return STORAGE_S3_ERROR;
}

int storage_s3_delete_if_match(const storage_target_t *target, const char *key,
                               const char *etag, char error[STORAGE_TARGET_ERROR_MAX]) {
    if (!etag || !*etag || strlen(etag) >= 192 || strchr(etag, '\r') || strchr(etag, '\n')) {
        error_set(error, "Missing or unsafe archive source validator");
        return STORAGE_S3_ERROR;
    }
    s3_io_t io = {.limit = S3_REPLY_LIMIT};
    safe_strcpy(io.if_match, etag, sizeof(io.if_match), 0);
    /* A missing key is already clean. A failed condition retains its replacement. */
    int result = request(target, key, NULL, "DELETE", NULL, 0, NULL, &io, NULL, error);
    return result == STORAGE_S3_MISSING ? STORAGE_S3_OK : result;
}

/* Configuration checks fail closed, including unknown fields and namespaces.
 * Reject DTDs before parsing; object storage never needs entity expansion. */
static bool empty_configuration(char *body, size_t length, const char *expected) {
    if (strstr(body, "<!")) return false;
    ezxml_t root = ezxml_parse_str(body, length);
    bool valid = root && !*ezxml_error(root);
    if (valid) {
        const char *name = strrchr(root->name, ':');
        name = name ? name + 1 : root->name;
        valid = !strcmp(name, expected) && root->child == NULL;
        for (const char *p = root->txt; valid && p && *p; p++)
            if (!isspace((unsigned char)*p)) valid = false;
    }
    if (root) ezxml_free(root);
    return valid;
}

static const char *xml_local_name(ezxml_t node) {
    const char *colon = node && node->name ? strrchr(node->name, ':') : NULL;
    return colon ? colon + 1 : (node && node->name ? node->name : "");
}

static bool safe_lifecycle(char *body) {
    ezxml_t root = response_xml(body, "LifecycleConfiguration");
    if (!root) return false;
    bool safe = true;
    for (const char *p = root->txt; safe && p && *p; p++)
        if (!isspace((unsigned char)*p)) safe = false;
    for (ezxml_t rule = root->child; rule && safe; rule = rule->ordered) {
        if (strcmp(xml_local_name(rule), "Rule")) { safe = false; break; }
        bool abort_rule = false;
        for (ezxml_t field = rule->child; field && safe; field = field->ordered) {
            const char *name = xml_local_name(field);
            if (!strcmp(name, "AbortIncompleteMultipartUpload")) {
                ezxml_t days = field->child;
                char *end = NULL;
                long value = days ? strtol(days->txt, &end, 10) : 0;
                abort_rule = days && !strcmp(xml_local_name(days), "DaysAfterInitiation") &&
                    !days->ordered && value >= 1 && value <= 7 && end && !*end;
                if (!abort_rule) safe = false;
            } else if (strcmp(name, "ID") && strcmp(name, "Filter") && strcmp(name, "Prefix") && strcmp(name, "Status")) safe = false;
        }
        if (!abort_rule) safe = false;
    }
    ezxml_free(root);
    return safe;
}

/* Some providers deny lifecycle GET to bucket-scoped object credentials.
 * A trusted operator may supply a fresh, bucket-bound inspection beside the
 * credentials. Never infer safety from a 403 or bypass a readable unsafe rule.
 * Refresh at least every 30 minutes; attestations are accepted for <1 hour,
 * and stale/malformed files fail closed. */
static bool lifecycle_attested(const storage_target_t *target) {
    cJSON *json = private_json_read(target, ".lifecycle.json");
    const cJSON *endpoint = cJSON_GetObjectItemCaseSensitive(json, "endpoint");
    const cJSON *region = cJSON_GetObjectItemCaseSensitive(json, "region");
    const cJSON *bucket = cJSON_GetObjectItemCaseSensitive(json, "bucket");
    const cJSON *checked = cJSON_GetObjectItemCaseSensitive(json, "checked_at");
    const cJSON *xml = cJSON_GetObjectItemCaseSensitive(json, "lifecycle_configuration_xml");
    double now = (double)time(NULL);
    bool valid = cJSON_IsString(endpoint) && !strcmp(endpoint->valuestring, target->endpoint) &&
        cJSON_IsString(region) && !strcmp(region->valuestring, target->region) &&
        cJSON_IsString(bucket) && !strcmp(bucket->valuestring, target->bucket) &&
        cJSON_IsNumber(checked) && checked->valuedouble > 0 &&
        checked->valuedouble <= now && now - checked->valuedouble < 3600 &&
        cJSON_IsString(xml) && safe_lifecycle(xml->valuestring);
    cJSON_Delete(json);
    return valid;
}

int storage_s3_probe(storage_target_t *target, bool write_test) {
    char error[STORAGE_TARGET_ERROR_MAX] = {0};
    char *body = calloc(1, S3_REPLY_LIMIT);
    if (!body) return STORAGE_S3_ERROR;
    s3_io_t io = {.body = body, .limit = S3_REPLY_LIMIT - 1};
    int result = request(target, NULL, "versioning", "GET", NULL, 0, NULL, &io, NULL, error);
    if (result == 0 && !empty_configuration(body, io.length, "VersioningConfiguration")) {
        error_set(error, "Versioned buckets require a version-aware adapter; use an unversioned dedicated bucket");
        result = STORAGE_S3_CONFLICT;
    }
    if (result == 0) {
        memset(body, 0, S3_REPLY_LIMIT);
        io.length = 0; io.bytes = 0;
        result = request(target, NULL, "lifecycle", "GET", NULL, 0, NULL, &io, NULL, error);
        if (result == STORAGE_S3_MISSING) result = 0;
        else if (result != 0 && io.status == 403) {
            if (lifecycle_attested(target)) result = 0;
            else error_set(error, "Lifecycle inspection denied; a fresh operator-verified .lifecycle.json file is required with bucket-scoped credentials");
        } else if (result == 0 && !safe_lifecycle(body)) {
            error_set(error, "Bucket lifecycle may only abort incomplete uploads after 1-7 days; expiry and transitions are unsupported");
            result = STORAGE_S3_CONFLICT;
        }
    }
    free(body);
    if (result == 0 && write_test) {
        char uuid[LIGHTNVR_UUID_STRING_SIZE], key[96];
        FILE *payload = tmpfile();
        if (!payload || lightnvr_uuid_generate_v4(uuid)) result = STORAGE_S3_ERROR;
        else {
            snprintf(key, sizeof(key), ".lightnvr-probes/%s", uuid);
            fputs("1", payload); rewind(payload);
            s3_io_t response = {.limit = S3_REPLY_LIMIT};
            const char *checksum = "6b86b273ff34fce19d6b804eff5a3f5747ada4eaa22f1d49c01e52ddb7875b4b";
            result = request(target, key, NULL, "PUT", payload, 1, checksum, &response, NULL, error);
            if (result == 0) result = storage_s3_verify(target, key, 1, checksum, NULL, error);
            if (result == 0) {
                s3_io_t anonymous = {.limit = S3_REPLY_LIMIT, .anonymous = true};
                /* request() reports these expected HTTP denials as errors; inspect the status. */
                (void)request(target, key, NULL, "GET", NULL, 0, NULL, &anonymous, NULL, error);
                if (anonymous.status != 401 && anonymous.status != 403 && anonymous.status != 404) {
                    error_set(error, "Archive probe is publicly readable or private access could not be verified");
                    result = STORAGE_S3_CONFLICT;
                }
            }
            int cleanup = storage_s3_delete(target, key, error);
            if (cleanup != 0) result = cleanup;
        }
        if (payload) fclose(payload);
    }
    target->capacity_bytes = 0;
    target->available_bytes = 0;
    target->filesystem_device = 0;
    target->last_probe_at = time(NULL);
    if (result == 0) target->last_success_at = target->last_probe_at;
    safe_strcpy(target->health_status, result == 0 ? "healthy" : "unavailable", sizeof(target->health_status), 0);
    safe_strcpy(target->last_error, result == 0 ? "" : (*error ? error : "Archive probe failed"), sizeof(target->last_error), 0);
    return result;
}

#else
#include <string.h>
#include <stdio.h>
static int unsupported(char *error) {
    if (error) snprintf(error, STORAGE_TARGET_ERROR_MAX, "S3 archive support is disabled in this build");
    return STORAGE_S3_ERROR;
}
bool storage_s3_validate(const storage_target_t *t, char *e, size_t n) {
    (void)t; if (e && n) snprintf(e, n, "S3 archive support is disabled in this build"); return false;
}
int storage_s3_probe(storage_target_t *t, bool write_test) {
    (void)write_test; strcpy(t->health_status, "unavailable"); return unsupported(t->last_error);
}
int storage_s3_stat(const storage_target_t *t,const char *k,uint64_t *n,char e[256]) {
    (void)t;(void)k;(void)n;return unsupported(e);
}
int storage_s3_stat_etag(const storage_target_t *t,const char *k,uint64_t *n,char h[192],char e[256]) {
    (void)t;(void)k;(void)n;(void)h;return unsupported(e);
}
int storage_s3_upload(const storage_target_t *t,const char *k,const char *p,const char *h,const storage_transfer_control_t *c,char e[256]) {
    (void)t;(void)k;(void)p;(void)h;(void)c;return unsupported(e);
}
int storage_s3_upload_if_absent(const storage_target_t *t,const char *k,const char *p,const char *h,const storage_transfer_control_t *c,char e[256]) {
    (void)t;(void)k;(void)p;(void)h;(void)c;return unsupported(e);
}
int storage_s3_download(const storage_target_t *t,const char *k,const char *p,uint64_t n,const char *h,const storage_transfer_control_t *c,char e[256]) {
    (void)t;(void)k;(void)p;(void)n;(void)h;(void)c;return unsupported(e);
}
int storage_s3_download_with_fd(const storage_target_t *t,const char *k,const char *p,uint64_t n,const char *h,const storage_transfer_control_t *c,storage_s3_staging_created_fn cb,void *ctx,int *fd,char e[256]) {
    (void)cb;(void)ctx;
    if (fd) *fd = -1;
    return storage_s3_download(t,k,p,n,h,c,e);
}
int storage_s3_verify(const storage_target_t *t,const char *k,uint64_t n,const char *h,const storage_transfer_control_t *c,char e[256]) {
    (void)t;(void)k;(void)n;(void)h;(void)c;return unsupported(e);
}
int storage_s3_delete(const storage_target_t *t,const char *k,char e[256]) {
    (void)t;(void)k;return unsupported(e);
}
int storage_s3_delete_if_match(const storage_target_t *t,const char *k,const char *h,char e[256]) {
    (void)t;(void)k;(void)h;return unsupported(e);
}
int storage_s3_abort_upload(const storage_target_t *t,const char *k,const char *id,char e[256]) {
    (void)t;(void)k;(void)id;return unsupported(e);
}
int storage_s3_upload_status(const storage_target_t *t,const char *k,const char *id,char e[256]) {
    (void)t;(void)k;(void)id;return unsupported(e);
}
int storage_s3_read_range(const storage_target_t *t,const char *k,uint64_t o,size_t n,uint64_t total,const char *etag,void *b,const storage_transfer_control_t *c,char e[256]) {
    (void)t;(void)k;(void)o;(void)n;(void)total;(void)etag;(void)b;(void)c;return unsupported(e);
}
#endif
