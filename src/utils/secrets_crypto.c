/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#define _GNU_SOURCE

#include "utils/secrets_crypto.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <unistd.h>

#include <mbedtls/gcm.h>
#include <mbedtls/md.h>

#include "core/config.h"
#include "core/logger.h"
#include "utils/base64.h"
#include "utils/memory.h"

static int hex_nibble(char value) {
    if (value >= '0' && value <= '9') return value - '0';
    if (value >= 'a' && value <= 'f') return value - 'a' + 10;
    if (value >= 'A' && value <= 'F') return value - 'A' + 10;
    return -1;
}

static int parse_hex_key(const char *hex, size_t hex_len, uint8_t key[SECRETS_CRYPTO_KEY_SIZE]) {
    if (!hex || hex_len != SECRETS_CRYPTO_KEY_SIZE * 2) return -1;
    for (size_t i = 0; i < SECRETS_CRYPTO_KEY_SIZE; ++i) {
        int high = hex_nibble(hex[i * 2]);
        int low = hex_nibble(hex[i * 2 + 1]);
        if (high < 0 || low < 0) {
            secure_zero_memory(key, SECRETS_CRYPTO_KEY_SIZE);
            return -1;
        }
        key[i] = (uint8_t)((high << 4) | low);
    }
    return 0;
}

/* Same rule as parse_hex_key, exposed so startup validation can fail fast on a
 * malformed LIGHTNVR_SECRETS_KEY_HEX before any crypto is attempted. */
int secrets_crypto_env_key_ok(void) {
    const char *hex = getenv("LIGHTNVR_SECRETS_KEY_HEX");
    if (!hex) return 1; /* unset is fine; the key-file path may still apply */
    uint8_t key[SECRETS_CRYPTO_KEY_SIZE];
    int rc = parse_hex_key(hex, strlen(hex), key);
    secure_zero_memory(key, sizeof(key));
    return rc == 0;
}

static const char *secrets_key_file_path(void) {
    if (g_config.secrets_key_file[0] != '\0') return g_config.secrets_key_file;
    return SECRETS_CRYPTO_DEFAULT_KEY_FILE;
}

/* Reads the key file, enforcing a regular file with mode 0600. The file must
 * hold exactly 64 hex characters, optionally terminated by trailing CR/LF. */
static int load_key_from_file(const char *path, uint8_t key[SECRETS_CRYPTO_KEY_SIZE]) {
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) {
        if (errno != ENOENT) {
            log_error("secrets crypto: cannot open key file %s: %s", path, strerror(errno));
        }
        return -1;
    }

    struct stat st;
    if (fstat(fd, &st) != 0) {
        log_error("secrets crypto: cannot stat key file %s: %s", path, strerror(errno));
        close(fd);
        return -1;
    }
    if (!S_ISREG(st.st_mode)) {
        log_error("secrets crypto: key file %s is not a regular file; refusing to use it", path);
        close(fd);
        return -1;
    }
    if ((st.st_mode & 0777) != 0600) {
        log_error("secrets crypto: key file %s has mode %04o, must be 0600; refusing to use it",
                  path, (unsigned)(st.st_mode & 0777));
        close(fd);
        return -1;
    }

    char buf[128];
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n < 0) {
        log_error("secrets crypto: cannot read key file %s: %s", path, strerror(errno));
        secure_zero_memory(buf, sizeof(buf));
        return -1;
    }
    buf[n] = '\0';
    size_t len = (size_t)n;
    while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r')) len--;

    int rc = parse_hex_key(buf, len, key);
    secure_zero_memory(buf, sizeof(buf));
    if (rc != 0) {
        log_error("secrets crypto: key file %s must contain exactly 64 hex characters (32 bytes)", path);
        return -1;
    }
    return 0;
}

static int load_secrets_key(uint8_t key[SECRETS_CRYPTO_KEY_SIZE]) {
    const char *hex = getenv("LIGHTNVR_SECRETS_KEY_HEX");
    if (hex) {
        if (parse_hex_key(hex, strlen(hex), key) != 0) {
            log_error("secrets crypto: LIGHTNVR_SECRETS_KEY_HEX must be exactly 64 hexadecimal characters (32 bytes)");
            return -1;
        }
        return 0;
    }
    return load_key_from_file(secrets_key_file_path(), key);
}

static int random_bytes(uint8_t *output, size_t length) {
    size_t offset = 0;
    while (offset < length) {
        ssize_t count = getrandom(output + offset, length - offset, 0);
        if (count > 0) {
            offset += (size_t)count;
        } else if (count < 0 && errno == EINTR) {
            continue;
        } else {
            return -1;
        }
    }
    return 0;
}

int secrets_crypto_available(void) {
    uint8_t key[SECRETS_CRYPTO_KEY_SIZE];
    int available = load_secrets_key(key) == 0;
    secure_zero_memory(key, sizeof(key));
    return available;
}

int secrets_crypto_key_fingerprint(uint8_t *out, size_t out_len) {
    if (!out || out_len < SECRETS_CRYPTO_FINGERPRINT_SIZE) return -1;
    uint8_t key[SECRETS_CRYPTO_KEY_SIZE];
    if (load_secrets_key(key) != 0) return -1;

    const mbedtls_md_info_t *info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    if (!info) {
        secure_zero_memory(key, sizeof(key));
        return -1;
    }
    int rc = mbedtls_md(info, key, sizeof(key), out);
    secure_zero_memory(key, sizeof(key));
    return rc == 0 ? 0 : -1;
}

/* Blob layout for both the binary API and the sentinel format:
 * nonce (12) | ciphertext (in_len) | tag (16). */
int secrets_encrypt(uint8_t *out, size_t *out_len,
                    const uint8_t *in, size_t in_len,
                    const void *aad, size_t aad_len) {
    if (!out || !out_len || (!in && in_len > 0)) return -1;
    size_t blob_len = in_len + SECRETS_CRYPTO_NONCE_SIZE + SECRETS_CRYPTO_TAG_SIZE;
    if (*out_len < blob_len) return -1;

    uint8_t key[SECRETS_CRYPTO_KEY_SIZE];
    if (load_secrets_key(key) != 0) {
        log_error("secrets crypto: key unavailable");
        return -1;
    }
    uint8_t nonce[SECRETS_CRYPTO_NONCE_SIZE];
    if (random_bytes(nonce, sizeof(nonce)) != 0) {
        secure_zero_memory(key, sizeof(key));
        log_error("secrets crypto: failed to obtain random nonce");
        return -1;
    }
    memcpy(out, nonce, sizeof(nonce));

    mbedtls_gcm_context context;
    mbedtls_gcm_init(&context);
    int result = mbedtls_gcm_setkey(&context, MBEDTLS_CIPHER_ID_AES,
                                    key, SECRETS_CRYPTO_KEY_SIZE * 8);
    uint8_t tag[SECRETS_CRYPTO_TAG_SIZE];
    if (result == 0) {
        result = mbedtls_gcm_crypt_and_tag(
            &context, MBEDTLS_GCM_ENCRYPT, in_len,
            nonce, sizeof(nonce),
            (const unsigned char *)aad, aad_len,
            in, out + SECRETS_CRYPTO_NONCE_SIZE,
            SECRETS_CRYPTO_TAG_SIZE, tag);
    }
    mbedtls_gcm_free(&context);
    secure_zero_memory(key, sizeof(key));
    secure_zero_memory(nonce, sizeof(nonce));
    if (result != 0) return -1;

    memcpy(out + SECRETS_CRYPTO_NONCE_SIZE + in_len, tag, SECRETS_CRYPTO_TAG_SIZE);
    *out_len = blob_len;
    return 0;
}

int secrets_decrypt(uint8_t *out, size_t *out_len,
                    const uint8_t *in, size_t in_len,
                    const void *aad, size_t aad_len) {
    if (!out || !out_len || !in) return -1;
    if (in_len < SECRETS_CRYPTO_NONCE_SIZE + SECRETS_CRYPTO_TAG_SIZE) return -1;
    size_t ciphertext_len = in_len - SECRETS_CRYPTO_NONCE_SIZE - SECRETS_CRYPTO_TAG_SIZE;
    if (*out_len < ciphertext_len) return -1;

    uint8_t key[SECRETS_CRYPTO_KEY_SIZE];
    if (load_secrets_key(key) != 0) {
        log_error("secrets crypto: key unavailable");
        secure_zero_memory(out, *out_len);
        return -1;
    }

    const uint8_t *nonce = in;
    const uint8_t *ciphertext = in + SECRETS_CRYPTO_NONCE_SIZE;
    const uint8_t *tag = in + in_len - SECRETS_CRYPTO_TAG_SIZE;

    mbedtls_gcm_context context;
    mbedtls_gcm_init(&context);
    int result = mbedtls_gcm_setkey(&context, MBEDTLS_CIPHER_ID_AES,
                                    key, SECRETS_CRYPTO_KEY_SIZE * 8);
    if (result == 0) {
        result = mbedtls_gcm_auth_decrypt(
            &context, ciphertext_len,
            nonce, SECRETS_CRYPTO_NONCE_SIZE,
            (const unsigned char *)aad, aad_len,
            tag, SECRETS_CRYPTO_TAG_SIZE,
            ciphertext, out);
    }
    mbedtls_gcm_free(&context);
    secure_zero_memory(key, sizeof(key));
    if (result != 0) {
        secure_zero_memory(out, *out_len);
        return -1;
    }
    *out_len = ciphertext_len;
    return 0;
}

int secrets_is_encrypted(const char *text) {
    if (!text) return 0;
    return strncmp(text, SECRETS_CRYPTO_SENTINEL, SECRETS_CRYPTO_SENTINEL_LEN) == 0 ? 1 : 0;
}

size_t secrets_encrypted_string_size(size_t plaintext_len) {
    size_t blob = plaintext_len + SECRETS_CRYPTO_NONCE_SIZE + SECRETS_CRYPTO_TAG_SIZE;
    size_t b64 = base64_encoded_size(blob); /* includes NUL */
    if (b64 == 0) return 0;
    return SECRETS_CRYPTO_SENTINEL_LEN + b64; /* sentinel + b64 chars + NUL */
}

/* Strict standard base64 (RFC 4648, with padding) decode. */
static int base64_decode_strict(const char *src, size_t src_len,
                                uint8_t *dst, size_t dst_size, size_t *out_len) {
    if (src_len % 4 != 0) return -1;
    size_t out = 0;
    for (size_t i = 0; i < src_len; i += 4) {
        int v[4];
        int pads = 0;
        for (int j = 0; j < 4; ++j) {
            char c = src[i + j];
            if (c == '=') { v[j] = 0; pads++; }
            else if (c >= 'A' && c <= 'Z') v[j] = c - 'A';
            else if (c >= 'a' && c <= 'z') v[j] = c - 'a' + 26;
            else if (c >= '0' && c <= '9') v[j] = c - '0' + 52;
            else if (c == '+') v[j] = 62;
            else if (c == '/') v[j] = 63;
            else return -1;
        }
        if (pads > 2) return -1;
        if (pads > 0 && i + 4 != src_len) return -1;
        /* '=' may only appear as a contiguous trailing run in the final quad */
        for (int j = 4 - pads; j < 4; ++j) {
            if (src[i + j] != '=') return -1;
        }
        uint32_t triple = ((uint32_t)v[0] << 18) | ((uint32_t)v[1] << 12) |
                          ((uint32_t)v[2] << 6) | (uint32_t)v[3];
        if (out >= dst_size) return -1;
        dst[out++] = (uint8_t)((triple >> 16) & 0xFF);
        if (pads < 2) {
            if (out >= dst_size) return -1;
            dst[out++] = (uint8_t)((triple >> 8) & 0xFF);
        }
        if (pads < 1) {
            if (out >= dst_size) return -1;
            dst[out++] = (uint8_t)(triple & 0xFF);
        }
    }
    if (out_len) *out_len = out;
    return 0;
}

int secrets_encrypt_string(char *dst, size_t dst_size, const char *src, const char *aad) {
    if (!dst || !src) return -1;
    size_t src_len = strlen(src);
    size_t needed = secrets_encrypted_string_size(src_len);
    if (needed == 0 || dst_size < needed) return -1;

    size_t blob_len = src_len + SECRETS_CRYPTO_NONCE_SIZE + SECRETS_CRYPTO_TAG_SIZE;
    uint8_t *blob = malloc(blob_len);
    if (!blob) return -1;

    size_t out_len = blob_len;
    if (secrets_encrypt(blob, &out_len, (const uint8_t *)src, src_len,
                        aad, aad ? strlen(aad) : 0) != 0) {
        secure_zero_memory(blob, blob_len);
        free(blob);
        return -1;
    }

    memcpy(dst, SECRETS_CRYPTO_SENTINEL, SECRETS_CRYPTO_SENTINEL_LEN);
    if (base64_encode(blob, blob_len, dst + SECRETS_CRYPTO_SENTINEL_LEN,
                      dst_size - SECRETS_CRYPTO_SENTINEL_LEN, NULL) != 0) {
        secure_zero_memory(blob, blob_len);
        free(blob);
        return -1;
    }
    secure_zero_memory(blob, blob_len);
    free(blob);
    return 0;
}

int secrets_decrypt_string(char *dst, size_t dst_size, const char *src, const char *aad) {
    if (!dst || dst_size == 0 || !src) return -1;
    dst[0] = '\0';
    if (!secrets_is_encrypted(src)) return -1;

    const char *b64 = src + SECRETS_CRYPTO_SENTINEL_LEN;
    size_t b64_len = strlen(b64);
    if (b64_len == 0) return -1;

    size_t blob_cap = (b64_len / 4 + 1) * 3;
    uint8_t *blob = malloc(blob_cap);
    if (!blob) return -1;

    size_t blob_len = 0;
    if (base64_decode_strict(b64, b64_len, blob, blob_cap, &blob_len) != 0 ||
        blob_len < SECRETS_CRYPTO_NONCE_SIZE + SECRETS_CRYPTO_TAG_SIZE) {
        secure_zero_memory(blob, blob_cap);
        free(blob);
        return -1;
    }

    size_t plaintext_len = blob_len - SECRETS_CRYPTO_NONCE_SIZE - SECRETS_CRYPTO_TAG_SIZE;
    if (dst_size < plaintext_len + 1) {
        secure_zero_memory(blob, blob_len);
        free(blob);
        return -1;
    }

    size_t out_len = dst_size - 1;
    if (secrets_decrypt((uint8_t *)dst, &out_len, blob, blob_len,
                        aad, aad ? strlen(aad) : 0) != 0) {
        secure_zero_memory(blob, blob_len);
        free(blob);
        secure_zero_memory(dst, dst_size);
        dst[0] = '\0';
        return -1;
    }
    secure_zero_memory(blob, blob_len);
    free(blob);
    dst[out_len] = '\0';
    return 0;
}

int secrets_decrypt_if_encrypted(char *dst, size_t dst_len, const char *src,
                                 const char *aad) {
    if (!dst || dst_len == 0) return -1;
    dst[0] = '\0';
    if (!src) return -1;
    if (!secrets_is_encrypted(src)) {
        size_t src_len = strlen(src);
        if (src_len >= dst_len) return -1;
        memmove(dst, src, src_len + 1); /* tolerate in-place dst == src */
        return 0;
    }
    if (secrets_decrypt_string(dst, dst_len, src, aad) != 0) {
        dst[0] = '\0';
        return -1;
    }
    return 0;
}
