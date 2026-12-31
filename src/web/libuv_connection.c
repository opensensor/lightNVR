/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

/**
 * @file libuv_connection.c
 * @brief Connection handling and llhttp parsing for libuv HTTP server
 */

#ifdef HTTP_BACKEND_LIBUV

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <llhttp.h>
#include <uv.h>
#include <zlib.h>

#include "utils/memory.h"
#include "web/libuv_server.h"
#include "web/libuv_connection.h"
#include "web/recording_archive.h"
#include "web/go2rtc_proxy_thread.h"
#include "web/go2rtc_websocket.h"
#include "web/api_handlers_health.h"
#include "web/httpd_utils.h"
#include "web/audit_log.h"
#define LOG_COMPONENT "HTTP"
#include "core/logger.h"
#include "web/api_timing.h"
#include "utils/strings.h"
#include "core/config.h"

// Forward declaration for MIME type helper defined in libuv_file_serve.c
extern const char *libuv_get_mime_type(const char *path);

// Forward declarations for llhttp callbacks
static int on_url(llhttp_t *parser, const char *at, size_t length);
static int on_url_complete(llhttp_t *parser);
static int on_header_field(llhttp_t *parser, const char *at, size_t length);
static int on_header_value(llhttp_t *parser, const char *at, size_t length);
static int on_header_value_complete(llhttp_t *parser);
static int on_headers_complete(llhttp_t *parser);
static int on_body(llhttp_t *parser, const char *at, size_t length);
static int on_message_complete(llhttp_t *parser);

#define HTTP_COMPRESSION_MIN_BYTES 1024

static bool parse_http_qvalue(const char *value, double *out_quality) {
    if (!value || !*value) return false;

    const char *p = value;
    if (*p == '0') {
        p++;
        if (*p == '\0') {
            *out_quality = 0.0;
            return true;
        }
        if (*p != '.') return false;
        p++;
        int digits = 0;
        while (*p >= '0' && *p <= '9' && digits < 3) {
            p++;
            digits++;
        }
        if (*p != '\0') return false;
        unsigned int thousandths = 0;
        unsigned int place = 100;
        for (const char *digit = value + 2; digit < p; digit++, place /= 10) {
            thousandths += (unsigned int)(*digit - '0') * place;
        }
        *out_quality = (double)thousandths / 1000.0;
        return true;
    }

    if (*p == '1') {
        p++;
        if (*p == '\0') {
            *out_quality = 1.0;
            return true;
        }
        if (*p != '.') return false;
        p++;
        int digits = 0;
        while (*p >= '0' && *p <= '9' && digits < 3) {
            if (*p != '0') return false;
            p++;
            digits++;
        }
        if (*p != '\0') return false;
        *out_quality = 1.0;
        return true;
    }

    return false;
}

static bool request_accepts_gzip(const http_request_t *request) {
    const char *header = http_request_get_header(request, "Accept-Encoding");
    if (!header) return false;
    char copy[1024];
    safe_strcpy(copy, header, sizeof(copy), 0);
    char *saveptr = NULL;
    bool wildcard_allowed = false;
    for (char *token = strtok_r(copy, ",", &saveptr); token;
         token = strtok_r(NULL, ",", &saveptr)) {
        while (*token == ' ' || *token == '\t') token++;
        char *parameters = strchr(token, ';');
        if (parameters) *parameters++ = '\0';
        char *end = token + strlen(token);
        while (end > token && (end[-1] == ' ' || end[-1] == '\t')) *--end = '\0';
        if (strcasecmp(token, "gzip") != 0 && strcmp(token, "*") != 0) {
            continue;
        }
        double quality = 1.0;
        for (char *parameter = parameters; parameter;) {
            char *next = strchr(parameter, ';');
            if (next) *next++ = '\0';
            while (*parameter == ' ' || *parameter == '\t') parameter++;
            if (strncasecmp(parameter, "q=", 2) == 0) {
                char *quality_value = parameter + 2;
                char *quality_end = quality_value + strlen(quality_value);
                while (quality_end > quality_value &&
                       (quality_end[-1] == ' ' || quality_end[-1] == '\t')) {
                    *--quality_end = '\0';
                }
                if (!parse_http_qvalue(quality_value, &quality)) {
                    quality = 0.0;
                }
            }
            parameter = next;
        }
        if (strcasecmp(token, "gzip") == 0) return quality > 0.0;
        wildcard_allowed = quality > 0.0;
    }
    return wildcard_allowed;
}

static bool response_content_is_compressible(const char *content_type) {
    return content_type &&
        (strncasecmp(content_type, "text/", 5) == 0 ||
         strncasecmp(content_type, "application/json", 16) == 0 ||
         strncasecmp(content_type, "application/javascript", 22) == 0 ||
         strncasecmp(content_type, "application/xml", 15) == 0 ||
         strncasecmp(content_type, "image/svg+xml", 13) == 0);
}

static bool response_has_header(const http_response_t *response,
                                const char *name) {
    for (int i = 0; i < response->num_headers; i++) {
        if (strcasecmp(response->headers[i].name, name) == 0) return true;
    }
    return false;
}

static void maybe_compress_response(const http_request_t *request,
                                    http_response_t *response) {
    if (!g_config.web_compression_enabled || !response || !response->body ||
        response->body_length < HTTP_COMPRESSION_MIN_BYTES ||
        !response_content_is_compressible(response->content_type) ||
        response_has_header(response, "Content-Encoding") ||
        response->status_code == 204 || response->status_code == 206 ||
        response->status_code == 304) {
        return;
    }

    // A separate Vary field is valid even when another field already names
    // Origin or another request header; caches combine the field values.
    http_response_add_header(response, "Vary", "Accept-Encoding");

    if (!request_accepts_gzip(request)) {
        return;
    }

    z_stream stream = {0};
    if (deflateInit2(&stream, Z_DEFAULT_COMPRESSION, Z_DEFLATED,
                     15 + 16, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
        return;
    }
    uLong bound = deflateBound(&stream, (uLong)response->body_length);
    unsigned char *compressed = safe_malloc((size_t)bound);
    if (!compressed) {
        deflateEnd(&stream);
        return;
    }
    stream.next_in = (Bytef *)response->body;
    stream.avail_in = (uInt)response->body_length;
    stream.next_out = compressed;
    stream.avail_out = (uInt)bound;
    int rc = deflate(&stream, Z_FINISH);
    size_t compressed_length = (size_t)stream.total_out;
    deflateEnd(&stream);
    if (rc != Z_STREAM_END || compressed_length >= response->body_length) {
        safe_free(compressed);
        return;
    }

    if (response->body_allocated) safe_free(response->body);
    response->body = compressed;
    response->body_length = compressed_length;
    response->body_allocated = true;
    http_response_add_header(response, "Content-Encoding", "gzip");
}

/**
 * @brief Create a new connection
 */
libuv_connection_t *libuv_connection_create(libuv_server_t *server) {
    libuv_connection_t *conn = safe_calloc(1, sizeof(libuv_connection_t));
    if (!conn) {
        log_error("libuv_connection_create: Failed to allocate connection");
        return NULL;
    }
    
    // Initialize TCP handle
    if (uv_tcp_init(server->loop, &conn->handle) != 0) {
        log_error("libuv_connection_create: Failed to init TCP handle");
        safe_free(conn);
        return NULL;
    }

    // Store connection pointer in handle data
    conn->handle.data = conn;
    conn->server = server;

    // Allocate receive buffer
    conn->recv_buffer = safe_malloc(LIBUV_RECV_BUFFER_INITIAL);
    if (!conn->recv_buffer) {
        log_error("libuv_connection_create: Failed to allocate receive buffer");
        // Must use proper close callback to free connection
        uv_close((uv_handle_t *)&conn->handle, libuv_close_cb);
        return NULL;
    }
    conn->recv_buffer_size = LIBUV_RECV_BUFFER_INITIAL;
    conn->recv_buffer_used = 0;
    
    // Initialize llhttp parser
    llhttp_settings_init(&conn->settings);
    conn->settings.on_url = on_url;
    conn->settings.on_url_complete = on_url_complete;
    conn->settings.on_header_field = on_header_field;
    conn->settings.on_header_value = on_header_value;
    conn->settings.on_header_value_complete = on_header_value_complete;
    conn->settings.on_headers_complete = on_headers_complete;
    conn->settings.on_body = on_body;
    conn->settings.on_message_complete = on_message_complete;
    
    llhttp_init(&conn->parser, HTTP_REQUEST, &conn->settings);
    conn->parser.data = conn;
    
    // Initialize request/response
    http_request_init(&conn->request);
    http_response_init(&conn->response);
    
    conn->keep_alive = true;  // HTTP/1.1 default
    conn->server_next = server->connections;
    if (server->connections) server->connections->server_prev = conn;
    server->connections = conn;
    
    return conn;
}

/**
 * @brief Reset connection for keep-alive reuse
 */
void libuv_connection_reset(libuv_connection_t *conn) {
    if (!conn) return;

    char client_ip[sizeof(conn->request.client_ip)];
    safe_strcpy(client_ip, conn->request.client_ip, sizeof(client_ip), 0);

    // Free any allocated response body
    go2rtc_websocket_disconnected(conn);
    recording_archive_disconnected(conn);
    http_response_free(&conn->response);

    // The body is assembled separately from the receive buffer because
    // chunk framing may separate successive on_body callbacks.
    safe_free(conn->request.body);
    conn->body_capacity = 0;
    // Reset request/response
    http_request_init(&conn->request);
    http_response_init(&conn->response);
    safe_strcpy(conn->request.client_ip, client_ip, sizeof(conn->request.client_ip), 0);

    // Reset parser state
    llhttp_reset(&conn->parser);
    conn->headers_complete = false;
    conn->message_complete = false;
    conn->current_header_field[0] = '\0';
    conn->current_header_field_len = 0;

    size_t unread = conn->unread_bytes;
    if (unread > 0 && unread <= conn->recv_buffer_used) {
        memmove(conn->recv_buffer,
                conn->recv_buffer + conn->recv_buffer_used - unread, unread);
    } else {
        unread = 0;
    }
    conn->recv_buffer_used = 0;
    conn->unread_bytes = 0;

    // Reset thread pool offloading state
    conn->handler_on_worker = false;
    conn->deferred_file_serve = false;

    // Reset async response state — stale true values here silently drop the
    // response for the next request in handler_after_work_cb.
    conn->async_response_pending = false;
    conn->deferred_action = WRITE_ACTION_NONE;

    conn->requests_handled++;

    // Resume reading — reading was stopped before offloading the handler
    // to the thread pool. We must restart it for the next request.
    if (!uv_is_closing((uv_handle_t *)&conn->handle)) {
        libuv_connection_read_start(conn, libuv_alloc_cb, libuv_read_cb);
        if (unread > 0) {
            uv_buf_t pending = uv_buf_init(conn->recv_buffer, (unsigned int)unread);
            libuv_read_cb((uv_stream_t *)&conn->handle, (ssize_t)unread, &pending);
        }
    }
}

/**
 * @brief Close a connection gracefully
 */
void libuv_connection_close(libuv_connection_t *conn) {
    if (!conn) return;

    go2rtc_websocket_disconnected(conn);
    if (!uv_is_closing((uv_handle_t *)&conn->handle)) {
        // Stop reading to prevent callbacks after close starts
        libuv_connection_read_stop(conn);
        uv_close((uv_handle_t *)&conn->handle, libuv_close_cb);
    }
}

/**
 * @brief Destroy a connection (called after close completes)
 */
void libuv_connection_destroy(libuv_connection_t *conn) {
    if (!conn) return;

    if (conn->server_prev) conn->server_prev->server_next = conn->server_next;
    else if (conn->server && conn->server->connections == conn)
        conn->server->connections = conn->server_next;
    if (conn->server_next) conn->server_next->server_prev = conn->server_prev;
    
    go2rtc_websocket_disconnected(conn);
    recording_archive_disconnected(conn);
    http_response_free(&conn->response);
    safe_free(conn->request.body);
    libuv_tls_session_free(conn);
    
    if (conn->recv_buffer) {
        safe_free(conn->recv_buffer);
    }
    
    safe_free(conn);
}

/**
 * @brief Handle close callback
 */
void libuv_close_cb(uv_handle_t *handle) {
    libuv_connection_t *conn = (libuv_connection_t *)handle->data;
    if (conn) {
        log_debug("libuv_close_cb: Connection closed after %d requests",
                  conn->requests_handled);
        conn->close_completed = true;
        /* A queued handler or asynchronous response may still reference the
         * connection after its TCP handle closes. Its completion callback
         * releases the connection once those references have drained. */
        if (!conn->handler_on_worker && !conn->async_response_pending &&
            conn->file_serve_refs == 0)
            libuv_connection_destroy(conn);
    }
}

/**
 * @brief Allocate buffer for reading
 */
void libuv_alloc_cb(uv_handle_t *handle, size_t suggested_size, uv_buf_t *buf) {
    libuv_connection_t *conn = (libuv_connection_t *)handle->data;

    // Safety check - connection might be closing
    if (!conn || !conn->recv_buffer) {
        buf->base = NULL;
        buf->len = 0;
        return;
    }

    // Ensure we have space in the receive buffer
    size_t available = conn->recv_buffer_size - conn->recv_buffer_used;
    if (available < 1024) {
        // Need to expand buffer
        size_t new_size = conn->recv_buffer_size * 2;
        if (new_size > LIBUV_RECV_BUFFER_MAX) {
            new_size = LIBUV_RECV_BUFFER_MAX;
        }
        if (new_size > conn->recv_buffer_size) {
            char *new_buf = safe_realloc(conn->recv_buffer, new_size);
            if (new_buf) {
                conn->recv_buffer = new_buf;
                conn->recv_buffer_size = new_size;
                available = new_size - conn->recv_buffer_used;
            }
        }
    }
    
    buf->base = conn->recv_buffer + conn->recv_buffer_used;
    buf->len = available;
}

/**
 * @brief Read callback - parse incoming HTTP data
 */
void libuv_read_cb(uv_stream_t *stream, ssize_t nread, const uv_buf_t *buf) {
    libuv_connection_t *conn = (libuv_connection_t *)stream->data;

    // Safety check - connection might be closing
    if (!conn) {
        return;
    }

    if (nread < 0) {
        if (nread != UV_EOF) {
            log_debug("libuv_read_cb: Read error: %s", uv_strerror((int)nread));
        }
        libuv_connection_close(conn);
        return;
    }

    if (nread == 0) {
        return;  // EAGAIN, try again later
    }

    conn->recv_buffer_used += nread;

    // Parse the received data
    enum llhttp_errno err = llhttp_execute(&conn->parser, buf->base, nread);

    if (err != HPE_OK) {
        // HPE_PAUSED is expected when we offload a handler to the thread pool.
        // on_message_complete returns HPE_PAUSED to prevent llhttp from parsing
        // pipelined data while the handler runs concurrently on a worker thread.
        // The parser will be resumed when the connection is reset for keep-alive.
        if (err == HPE_PAUSED) {
            const char *next = llhttp_get_error_pos(&conn->parser);
            conn->unread_bytes = 0;
            if (next && next >= buf->base && next <= buf->base + nread) {
                conn->unread_bytes = (size_t)(buf->base + nread - next);
            }
            // Move the unread tail before shrinking the used length; reset
            // and the next parser pass both read from recv_buffer's start.
            if (conn->unread_bytes > 0) {
                memmove(conn->recv_buffer, next, conn->unread_bytes);
            }
            conn->recv_buffer_used = conn->unread_bytes;
            return;
        }

        // HPE_CLOSED_CONNECTION is expected when client sends data after Connection: close
        // Just close the connection without sending an error response
        if (err == HPE_CLOSED_CONNECTION) {
            log_debug("libuv_read_cb: Connection closed by parser (expected after Connection: close)");
            libuv_connection_close(conn);
            return;
        }

        log_error("libuv_read_cb: Parse error: %s %s",
                  llhttp_errno_name(err), llhttp_get_error_reason(&conn->parser));

        // Send 400 Bad Request for actual parse errors, then close
        conn->response.status_code = 400;
        http_response_set_json_error(&conn->response, 400, "Bad Request");
        libuv_send_response_ex(conn, &conn->response, WRITE_ACTION_CLOSE);
        return;
    }

    // All bytes from this read were consumed by llhttp.
    conn->unread_bytes = 0;
    conn->recv_buffer_used = 0;

    // If message is complete, it's handled in on_message_complete callback
}

// ============================================================================
// llhttp Parser Callbacks
// ============================================================================

/**
 * @brief Reject request paths that carry dot segments.
 *
 * A "." or ".." segment gives one request path two different meanings
 * depending on who interprets it: the router and authorizer compare the
 * literal string, while libcurl normalizes the path before it forwards it,
 * and the static-file resolver concatenates the path with web_root for the
 * filesystem. That disagreement is the root shape of the go2rtc proxy
 * authorization bypass — the exact-match allow-list closes one instance of
 * it, but a path that still reaches any of those consumers unreconciled can
 * drift again.
 *
 * Resolving the ambiguity here, before the path is dispatched anywhere,
 * makes it impossible for two components to disagree. We percent-decode
 * first so encoded separators (%2e, %2E, %2f, ...) cannot smuggle a dot
 * segment past a literal scan, then reject any "." or ".." segment.
 *
 * @param path The request path (query string already stripped).
 * @return true when the path contains a dot segment and must be rejected.
 */
static bool request_path_has_dot_segment(const char *path) {
    if (!path) return true;

    char decoded[MAX_PATH_LENGTH];
    if (url_decode(path, decoded, sizeof(decoded)) != 0) {
        return true;
    }

    const char *segment = decoded;
    while (*segment) {
        const char *slash = strchr(segment, '/');
        size_t length = slash ? (size_t)(slash - segment) : strlen(segment);
        if ((length == 1 && segment[0] == '.') ||
            (length == 2 && segment[0] == '.' && segment[1] == '.')) {
            return true;
        }
        if (!slash) break;
        segment = slash + 1;
    }
    return false;
}

/**
 * @brief URL callback - extract path and query string
 */
static int on_url(llhttp_t *parser, const char *at, size_t length) {
    libuv_connection_t *conn = (libuv_connection_t *)parser->data;

    // llhttp may split the request target across multiple TCP reads.
    size_t used = strlen(conn->request.uri);
    if (length >= sizeof(conn->request.uri) - used) return HPE_USER;
    memcpy(conn->request.uri + used, at, length);
    conn->request.uri[used + length] = '\0';
    return 0;
}

static int on_url_complete(llhttp_t *parser) {
    libuv_connection_t *conn = (libuv_connection_t *)parser->data;
    // Split path and query string
    const char *query = strchr(conn->request.uri, '?');
    if (query) {
        size_t path_len = query - conn->request.uri;
        if (path_len >= sizeof(conn->request.path) ||
            strlen(query + 1) >= sizeof(conn->request.query_string)) return HPE_USER;
        memcpy(conn->request.path, conn->request.uri, path_len);
        conn->request.path[path_len] = '\0';
        safe_strcpy(conn->request.query_string, query + 1,
                sizeof(conn->request.query_string), 0);
    } else {
        if (strlen(conn->request.uri) >= sizeof(conn->request.path)) return HPE_USER;
        safe_strcpy(conn->request.path, conn->request.uri,
                sizeof(conn->request.path), 0);
        conn->request.query_string[0] = '\0';
    }

    // Normalize the one thing that can make the authorizer and libcurl
    // disagree about what a path means: reject dot segments before the path
    // reaches routing, authorization, the proxy, or static-file resolution.
    if (request_path_has_dot_segment(conn->request.path)) {
        log_debug("on_url: rejecting request path with dot segment: %s",
                  conn->request.path);
        return HPE_USER;
    }

    // Get method from parser
    const char *method = llhttp_method_name(llhttp_get_method(parser));
    safe_strcpy(conn->request.method_str, method, sizeof(conn->request.method_str), 0);

    // Map to enum (using HTTP_METHOD_ prefix to avoid llhttp conflicts)
    if (strcmp(method, "GET") == 0) conn->request.method = HTTP_METHOD_GET;
    else if (strcmp(method, "POST") == 0) conn->request.method = HTTP_METHOD_POST;
    else if (strcmp(method, "PUT") == 0) conn->request.method = HTTP_METHOD_PUT;
    else if (strcmp(method, "DELETE") == 0) conn->request.method = HTTP_METHOD_DELETE;
    else if (strcmp(method, "OPTIONS") == 0) conn->request.method = HTTP_METHOD_OPTIONS;
    else if (strcmp(method, "HEAD") == 0) conn->request.method = HTTP_METHOD_HEAD;
    else if (strcmp(method, "PATCH") == 0) conn->request.method = HTTP_METHOD_PATCH;
    else conn->request.method = HTTP_METHOD_UNKNOWN;

    return 0;
}

/**
 * @brief Header field callback - store current header name
 */
static int on_header_field(llhttp_t *parser, const char *at, size_t length) {
    libuv_connection_t *conn = (libuv_connection_t *)parser->data;

    size_t used = conn->current_header_field_len;
    if (length >= sizeof(conn->current_header_field) - used) return HPE_USER;
    memcpy(conn->current_header_field + used, at, length);
    conn->current_header_field_len += length;
    conn->current_header_field[conn->current_header_field_len] = '\0';

    return 0;
}

/**
 * @brief Header value callback - store header in request
 */
static int on_header_value(llhttp_t *parser, const char *at, size_t length) {
    libuv_connection_t *conn = (libuv_connection_t *)parser->data;

    if (conn->request.num_headers >= MAX_HEADERS) return HPE_USER;
    char *value = conn->request.headers[conn->request.num_headers].value;
    size_t used = strlen(value);
    if (length >= sizeof(conn->request.headers[0].value) - used) return HPE_USER;
    memcpy(value + used, at, length);
    value[used + length] = '\0';
    return 0;
}

static int on_header_value_complete(llhttp_t *parser) {
    libuv_connection_t *conn = (libuv_connection_t *)parser->data;
    if (conn->request.num_headers >= MAX_HEADERS) return HPE_USER;
    int idx = conn->request.num_headers++;
    safe_strcpy(conn->request.headers[idx].name, conn->current_header_field,
                sizeof(conn->request.headers[idx].name), 0);

    // Handle special headers
    if (strcasecmp(conn->current_header_field, "Content-Type") == 0) {
        safe_strcpy(conn->request.content_type, conn->request.headers[idx].value,
                sizeof(conn->request.content_type), 0);
    } else if (strcasecmp(conn->current_header_field, "Content-Length") == 0) {
        conn->request.content_length = strtoull(conn->request.headers[idx].value, NULL, 10);
    } else if (strcasecmp(conn->current_header_field, "User-Agent") == 0) {
        safe_strcpy(conn->request.user_agent, conn->request.headers[idx].value,
                sizeof(conn->request.user_agent), 0);
    } else if (strcasecmp(conn->current_header_field, "Connection") == 0) {
        conn->keep_alive = (strcasecmp(conn->request.headers[idx].value, "close") != 0);
    } else if (strcasecmp(conn->current_header_field, "X-Request-ID") == 0) {
        /* The audit trail correlates on this value, so only adopt a caller's
         * ID when it reached us through a declared trusted proxy. Anything
         * else keeps the server-generated ID and cannot forge or collide with
         * another principal's requests. */
        if (httpd_peer_is_trusted_proxy(&conn->request)) {
            (void)http_request_set_request_id(
                &conn->request, conn->request.headers[idx].value);
        }
    }

    conn->current_header_field_len = 0;
    conn->current_header_field[0] = '\0';

    return 0;
}

/**
 * @brief Headers complete callback
 */
static int on_headers_complete(llhttp_t *parser) {
    libuv_connection_t *conn = (libuv_connection_t *)parser->data;
    conn->headers_complete = true;
    return 0;
}

/** Assemble decoded body chunks, excluding chunked-transfer framing. */
static int on_body(llhttp_t *parser, const char *at, size_t length) {
    libuv_connection_t *conn = (libuv_connection_t *)parser->data;

    if (length == 0) {
        return 0;
    }

    size_t old_len = conn->request.body_len;
    if (length > LIBUV_RECV_BUFFER_MAX - old_len) return HPE_USER;

    size_t required = old_len + length + 1; /* +1 for NUL terminator */
    if (required > conn->body_capacity) {
        const size_t max_capacity = LIBUV_RECV_BUFFER_MAX + 1;
        size_t new_capacity = conn->body_capacity ? conn->body_capacity : 1024;
        while (new_capacity < required) {
            if (new_capacity > max_capacity / 2) {
                new_capacity = max_capacity;
                break;
            }
            new_capacity *= 2;
        }
        if (new_capacity < required) return HPE_USER;

        char *new_body = safe_realloc(conn->request.body, new_capacity);
        if (!new_body) return HPE_USER;
        conn->request.body = new_body;
        conn->body_capacity = new_capacity;
    }

    char *body = conn->request.body;
    memcpy(body + old_len, at, length);
    body[old_len + length] = '\0';
    conn->request.body_len = old_len + length;

    return 0;
}

/**
 * @brief Message complete callback - dispatch to handler
 */
/**
 * @brief Match a path against a pattern with wildcard support
 *
 * Supports '#' as a single-segment wildcard (matches anything except '/')
 * Examples:
 *   - "/api/streams" matches "/api/streams" exactly
 *   - "/api/streams/#" matches "/api/streams/foo" but not "/api/streams/foo/bar"
 *   - "/api/streams/#/zones" matches "/api/streams/foo/zones"
 *   - "/go2rtc/*" matches "/go2rtc/api/streams", "/go2rtc/api/hls/segment.m4s", etc.
 *
 * @param path The request path to match
 * @param pattern The pattern to match against
 * @return true if path matches pattern, false otherwise
 */
static bool path_matches_pattern(const char *path, const char *pattern) {
    const char *p = path;
    const char *pat = pattern;

    while (*pat) {
        if (*pat == '*') {
            // Glob wildcard - match everything remaining (including slashes)
            return true;
        } else if (*pat == '#') {
            // Wildcard - match any characters except '/'
            pat++; // Move past '#'

            // Skip characters in path until we hit '/' or end
            while (*p && *p != '/') {
                p++;
            }

            // If pattern expects more after wildcard, continue matching
            // Otherwise, we're done
            if (!*pat) {
                // Pattern ends with '#', path should also end here
                return *p == '\0';
            }

            // Pattern continues, path must also continue
            if (!*p) {
                return false;
            }
        } else if (*pat == *p) {
            // Exact character match
            pat++;
            p++;
        } else {
            // Mismatch
            return false;
        }
    }

    // Both should be at end for exact match
    return *p == '\0' && *pat == '\0';
}

// ============================================================================
// Thread pool handler offloading (uv_queue_work)
// ============================================================================

/**
 * @brief Work context for offloading handler execution to libuv's thread pool
 */
typedef struct {
    uv_work_t work;                     // libuv work request (must be first)
    libuv_connection_t *conn;           // Connection being handled
    request_handler_t handler;          // Handler function to call
    write_complete_action_t action;     // Post-response action (keep-alive/close)
    audit_sensitive_operation_context_t audit_context;
    api_phase_timer_t queued_timer;
    api_phase_timer_t completion_timer;
} handler_work_t;

/**
 * @brief Worker callback - runs on libuv thread pool
 *
 * Executes the HTTP handler function. All blocking I/O (database queries,
 * network calls, filesystem scans) happens here instead of on the event loop.
 */
static void handler_work_cb(uv_work_t *req) {
    handler_work_t *hw = (handler_work_t *)req->data;
    api_phase_end(&hw->queued_timer);
    api_phase_timer_t execution = api_phase_begin(&hw->conn->request,
                                                 "handler execution");
    audit_log_sensitive_operation_begin(&hw->conn->request,
                                        &hw->audit_context);
    hw->handler(&hw->conn->request, &hw->conn->response);
    audit_log_sensitive_operation_end(&hw->conn->request,
                                      &hw->conn->response,
                                      &hw->audit_context);
    maybe_compress_response(&hw->conn->request, &hw->conn->response);
    api_phase_end(&execution);
    hw->completion_timer = api_phase_begin(&hw->conn->request,
                                           "event loop completion wait");
}

/**
 * @brief After-work callback - runs on the event loop thread
 *
 * Sends the response back to the client. If the handler requested deferred
 * file serving (because libuv_serve_file must be called from the loop thread),
 * it initiates async file serving here.
 */
static void handler_after_work_cb(uv_work_t *req, int status) {
    handler_work_t *hw = (handler_work_t *)req->data;
    if (status != UV_ECANCELED) api_phase_end(&hw->completion_timer);
    libuv_connection_t *conn = hw->conn;
    write_complete_action_t action = hw->action;
    safe_free(hw);

    conn->handler_on_worker = false;

    if (conn->close_completed) {
        if (conn->file_serve_refs == 0 && !conn->async_response_pending)
            libuv_connection_destroy(conn);
        return;
    }
    if (conn->server->shutting_down || uv_is_closing((uv_handle_t *)&conn->handle)) {
        libuv_connection_close(conn);
        return;
    }

    if (conn->request.request_id[0] != '\0') {
        http_response_add_header(&conn->response, "X-Request-ID",
                                 conn->request.request_id);
    }

    // If cancelled (e.g., server shutting down), close connection
    if (status == UV_ECANCELED) {
        log_debug("handler_after_work_cb: Work cancelled, closing connection");
        libuv_connection_close(conn);
        return;
    }

    if (conn->archive_stream) {
        if (recording_archive_start(conn) == 0) return;
        libuv_send_response_ex(conn, &conn->response, action);
        return;
    }

    // Check if handler requested deferred file serving
    // (http_serve_file was called from worker thread and deferred the actual
    //  libuv_serve_file call to here, since it must run on the loop thread)
    if (conn->deferred_file_serve) {
        conn->deferred_file_serve = false;
        const char *ct = conn->deferred_content_type[0] ? conn->deferred_content_type : NULL;
        const char *eh = conn->deferred_extra_headers[0] ? conn->deferred_extra_headers : NULL;

        if (libuv_serve_file(conn, conn->deferred_file_path, ct, eh) == 0) {
            // File serving started — it manages its own response and connection lifecycle
            update_health_metrics(true);
            return;
        }
        // File serving failed — fall through to send error response
        log_error("handler_after_work_cb: Deferred file serve failed for %s",
                  conn->deferred_file_path);
        http_response_set_json_error(&conn->response, 500, "Failed to serve file");
    }

    // Check if handler initiated async response directly (shouldn't happen
    // from worker thread, but handle it defensively)
    if (conn->async_response_pending) {
        log_debug("handler_after_work_cb: Async response pending, skipping response send");
        return;
    }

    // Send the response — write callback handles keep-alive/close
    update_health_metrics(conn->response.status_code < 500);
    libuv_send_response_ex(conn, &conn->response, action);
}

/**
 * @brief Static file resolution handler — runs on the libuv thread pool.
 *
 * Performs blocking stat() calls to resolve the requested static file.
 * Sets conn->deferred_file_serve so handler_after_work_cb can call
 * libuv_serve_file() from the event-loop thread (required by libuv async I/O).
 */
static void static_file_resolve_handler(const http_request_t *req, http_response_t *res) {
    libuv_connection_t *conn = (libuv_connection_t *)req->user_data;
    const libuv_server_t *server = conn->server;

    /* Reject ambiguous path spellings that can bypass path-based checks. */
    if (strstr(req->path, "//") != NULL) {
        http_response_set_json_error(res, 400, "Bad Request");
        return;
    }

    /* Backups contain system configuration and must not inherit the public
     * static asset policy merely because they live below web_root. */
    if (strcmp(req->path, "/backups") == 0 ||
        strncmp(req->path, "/backups/", 9) == 0) {
        if (!httpd_authorize_global_action(req, res, AUTHZ_SYSTEM_ADMIN)) return;
    }

    char file_path[MAX_PATH_LENGTH];
    int file_path_written = snprintf(file_path, sizeof(file_path), "%s%s",
                                     server->config.web_root, req->path);
    if (file_path_written < 0 || (size_t)file_path_written >= sizeof(file_path)) {
        http_response_set_json_error(res, 400, "Bad Request");
        return;
    }

    struct stat st;
    bool original_exists = stat(file_path, &st) == 0;
    if (original_exists && S_ISDIR(st.st_mode)) {
        file_path_written = snprintf(file_path, sizeof(file_path), "%s%s/index.html",
                                     server->config.web_root, req->path);
        if (file_path_written < 0 || (size_t)file_path_written >= sizeof(file_path)) {
            http_response_set_json_error(res, 400, "Bad Request");
            return;
        }
        original_exists = stat(file_path, &st) == 0 && S_ISREG(st.st_mode);
    }

    bool may_serve_gzip = g_config.web_compression_enabled &&
        request_accepts_gzip(req) &&
        http_request_get_header(req, "Range") == NULL;
    char gz_path[MAX_PATH_LENGTH];
    int gz_written = snprintf(gz_path, sizeof(gz_path), "%s.gz", file_path);
    struct stat gz_stat;
    bool gzip_exists = may_serve_gzip && gz_written > 0 &&
        (size_t)gz_written < sizeof(gz_path) &&
        stat(gz_path, &gz_stat) == 0 && S_ISREG(gz_stat.st_mode);

    if (gzip_exists) {
        log_debug("Serving gzip static file: %s", gz_path);
        safe_strcpy(conn->deferred_file_path, gz_path,
                    sizeof(conn->deferred_file_path), 0);
        safe_strcpy(conn->deferred_content_type, libuv_get_mime_type(file_path),
                    sizeof(conn->deferred_content_type), 0);
        safe_strcpy(conn->deferred_extra_headers,
                    "Content-Encoding: gzip\r\nVary: Accept-Encoding\r\n",
                    sizeof(conn->deferred_extra_headers), 0);
        conn->deferred_file_serve = true;
    } else if (original_exists) {
        log_debug("Serving static file: %s", file_path);
        safe_strcpy(conn->deferred_file_path, file_path,
                    sizeof(conn->deferred_file_path), 0);
        conn->deferred_content_type[0] = '\0';
        safe_strcpy(conn->deferred_extra_headers,
                    "Vary: Accept-Encoding\r\n",
                    sizeof(conn->deferred_extra_headers), 0);
        conn->deferred_file_serve = true;
    } else {
        log_debug("Static file not found: %s", file_path);
        http_response_set_json_error(res, 404, "Not Found");
    }
}

static int on_message_complete(llhttp_t *parser) {
    libuv_connection_t *conn = (libuv_connection_t *)parser->data;
    conn->message_complete = true;

    // Fresh-install gate: until setup completes, only /api/setup/*,
    // /api/health*, and static UI assets are reachable. Everything else is
    // refused before routing so un-provisioned instances serve nothing else.
    if (httpd_setup_gate_blocks(&conn->request)) {
        write_complete_action_t gate_action =
            (conn->keep_alive && llhttp_should_keep_alive(parser))
                ? WRITE_ACTION_KEEP_ALIVE
                : WRITE_ACTION_CLOSE;
        http_response_set_json_error(&conn->response, 403, "Setup required");
        libuv_send_response_ex(conn, &conn->response, gate_action);
        return HPE_PAUSED;
    }

    // Find matching handler
    libuv_server_t *server = conn->server;
    request_handler_t handler = NULL;

    for (int i = 0; i < server->handler_count; i++) {
        // Check method match (empty = any)
        if (server->handlers[i].method[0] != '\0') {
            if (strcmp(server->handlers[i].method, conn->request.method_str) != 0 &&
                !(conn->request.method == HTTP_METHOD_HEAD &&
                  strcmp(server->handlers[i].method, "GET") == 0)) {
                continue;
            }
        }

        // Check path match with wildcard support
        if (path_matches_pattern(conn->request.path, server->handlers[i].path)) {
            handler = server->handlers[i].handler;
            break;
        }
    }

    // Determine post-response action: keep-alive reset or close.
    // This decision is deferred to the write completion callback to avoid
    // closing/resetting the connection before the async write finishes.
    write_complete_action_t action =
        (conn->keep_alive && llhttp_should_keep_alive(parser))
            ? WRITE_ACTION_KEEP_ALIVE
            : WRITE_ACTION_CLOSE;

    // Set user_data to point to connection (needed for file serving and proxy)
    conn->request.user_data = conn;

    // Go2rtc proxy paths use dedicated detached threads so both authorization
    // (which may access SQLite) and the blocking curl call stay off the event
    // loop and the shared libuv worker pool.
    // Reserve the entire go2rtc namespace independently of method matching.
    // Invalid paths and unsupported methods must reach the proxy authorizer,
    // which rejects them before curl, instead of falling back to static files.
    if (handler == handle_go2rtc_proxy ||
        strcmp(conn->request.path, "/go2rtc") == 0 ||
        strncmp(conn->request.path, "/go2rtc/", 8) == 0) {
        libuv_connection_read_stop(conn);
        if (go2rtc_proxy_thread_submit(conn, action) == 0) {
            return HPE_PAUSED;
        }
        // Submit failed — fall back to a 503 error response
        log_error("on_message_complete: go2rtc proxy thread submit failed for %s",
                  conn->request.path);
        http_response_set_json_error(&conn->response, 503, "Service temporarily unavailable");
        libuv_send_response_ex(conn, &conn->response, action);
        return HPE_PAUSED;
    }

    if (handler) {
        // Stop reading to prevent new data from arriving while the
        // handler runs on the thread pool
        libuv_connection_read_stop(conn);

        // Offload handler execution to libuv's thread pool
        handler_work_t *hw = safe_malloc(sizeof(handler_work_t));
        if (!hw) {
            log_error("on_message_complete: Failed to allocate handler work context");
            http_response_set_json_error(&conn->response, 500, "Internal Server Error");
            libuv_send_response_ex(conn, &conn->response, action);
            return HPE_PAUSED;
        }

        hw->work.data = hw;
        hw->conn = conn;
        hw->handler = handler;
        hw->action = action;
        hw->queued_timer = api_phase_begin(&conn->request, "HTTP worker queue wait");
        conn->handler_on_worker = true;
        conn->deferred_action = action;  // Store action for async responses

        int r = uv_queue_work(server->loop, &hw->work,
                              handler_work_cb, handler_after_work_cb);
        if (r != 0) {
            log_error("on_message_complete: uv_queue_work failed: %s", uv_strerror(r));
            conn->handler_on_worker = false;
            safe_free(hw);
            http_response_set_json_error(&conn->response, 500, "Internal Server Error");
            libuv_send_response_ex(conn, &conn->response, action);
            return HPE_PAUSED;
        }

        // Pause the parser to prevent llhttp from continuing to parse
        // any pipelined data in the receive buffer. This is critical:
        // on_message_complete is called *during* llhttp_execute(), and
        // without pausing, llhttp would continue parsing the next request
        // and overwrite conn->request while the worker thread reads it.
        // The parser will be resumed in handler_after_work_cb via
        // libuv_connection_reset (which calls llhttp_reset).
        return HPE_PAUSED;
    } else {
        // No handler matched — offload static file resolution to the thread pool
        // to avoid blocking stat() calls on the event-loop thread.
        libuv_connection_read_stop(conn);

        handler_work_t *hw = safe_malloc(sizeof(handler_work_t));
        if (!hw) {
            log_error("on_message_complete: Failed to allocate static file work context");
            http_response_set_json_error(&conn->response, 500, "Internal Server Error");
            libuv_send_response_ex(conn, &conn->response, action);
            return HPE_PAUSED;
        }

        hw->work.data = hw;
        hw->conn = conn;
        hw->handler = static_file_resolve_handler;
        hw->action = action;
        hw->queued_timer = api_phase_begin(&conn->request, "HTTP worker queue wait");
        conn->handler_on_worker = true;
        conn->deferred_action = action;

        int r = uv_queue_work(server->loop, &hw->work,
                              handler_work_cb, handler_after_work_cb);
        if (r != 0) {
            log_error("on_message_complete: uv_queue_work failed for static file: %s",
                      uv_strerror(r));
            conn->handler_on_worker = false;
            safe_free(hw);
            http_response_set_json_error(&conn->response, 500, "Internal Server Error");
            libuv_send_response_ex(conn, &conn->response, action);
            return HPE_PAUSED;
        }

        return HPE_PAUSED;
    }
}

#endif /* HTTP_BACKEND_LIBUV */
