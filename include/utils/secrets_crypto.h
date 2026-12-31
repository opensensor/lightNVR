/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#ifndef LIGHTNVR_SECRETS_CRYPTO_H
#define LIGHTNVR_SECRETS_CRYPTO_H

#include <stddef.h>
#include <stdint.h>

#define SECRETS_CRYPTO_KEY_SIZE 32
#define SECRETS_CRYPTO_NONCE_SIZE 12
#define SECRETS_CRYPTO_TAG_SIZE 16
#define SECRETS_CRYPTO_FINGERPRINT_SIZE 32

/* Ciphertext-at-rest sentinel prefix. Everything after it is
 * base64(nonce | ciphertext | tag). */
#define SECRETS_CRYPTO_SENTINEL "enc:v1:"
#define SECRETS_CRYPTO_SENTINEL_LEN 7

/* Default location of the hex-encoded 32-byte secrets key. */
#define SECRETS_CRYPTO_DEFAULT_KEY_FILE "/etc/lightnvr/secrets.key"

/*
 * AES-256-GCM encryption for secrets at rest (separate key from the LPR
 * master key). Key sources, in order:
 *   1. LIGHTNVR_SECRETS_KEY_HEX environment variable: exactly 64 hex
 *      characters (32 bytes). Anything else is rejected; a wrong length is a
 *      fatal configuration error at startup.
 *   2. secrets_key_file from [security] in the config (default
 *      /etc/lightnvr/secrets.key). The file must contain exactly 64 hex
 *      characters (optionally terminated by a single trailing newline) and
 *      MUST have mode 0600; anything else is refused with a clear error.
 *
 * There is deliberately no KDF and no key rotation: the key encrypts only
 * small secret columns and rotation is a deliberate, out-of-scope operation.
 *
 * AAD convention: "<table>.<column>" (e.g. "streams.onvif_password"). Callers
 * must pass the same string on encrypt and decrypt; a mismatch fails
 * authentication.
 *
 * No key material is ever logged or returned; key_fingerprint() returns a
 * one-way SHA-256 of the key for manifests/preflight checks.
 */

/** Return 1 when a usable key is loaded (valid env key, or a readable, regular, mode-0600 key file), else 0. */
int secrets_crypto_available(void);

/**
 * Return 1 when LIGHTNVR_SECRETS_KEY_HEX is unset or holds a valid 64-hex key,
 * 0 when it is set but malformed. Startup validation uses this to fail fast.
 */
int secrets_crypto_env_key_ok(void);

/**
 * SHA-256 of the raw 32-byte key. Writes SECRETS_CRYPTO_FINGERPRINT_SIZE
 * bytes to out. out_len must be >= SECRETS_CRYPTO_FINGERPRINT_SIZE.
 * Returns 0 on success, -1 when no usable key is available.
 */
int secrets_crypto_key_fingerprint(uint8_t *out, size_t out_len);

/**
 * Encrypt in[0..in_len) with AES-256-GCM under a random 12-byte nonce.
 * out receives the self-describing blob nonce || ciphertext || tag and
 * *out_len is set to in_len + SECRETS_CRYPTO_NONCE_SIZE + SECRETS_CRYPTO_TAG_SIZE.
 * *out_len carries the output capacity on entry.
 * Returns 0 on success, -1 on failure (key unavailable, bad arguments,
 * buffer too small).
 */
int secrets_encrypt(uint8_t *out, size_t *out_len,
                    const uint8_t *in, size_t in_len,
                    const void *aad, size_t aad_len);

/**
 * Decrypt in[0..in_len) laid out as nonce || ciphertext || tag (as produced
 * by secrets_encrypt). out must have room for
 * in_len - SECRETS_CRYPTO_NONCE_SIZE - SECRETS_CRYPTO_TAG_SIZE bytes; on
 * success *out_len is set to the plaintext length. *out_len carries the
 * output capacity on entry. Authentication failure returns -1 and zeroes out.
 */
int secrets_decrypt(uint8_t *out, size_t *out_len,
                    const uint8_t *in, size_t in_len,
                    const void *aad, size_t aad_len);

/** Return 1 when text starts with the "enc:v1:" sentinel, else 0. */
int secrets_is_encrypted(const char *text);

/** Bytes of dst storage required by secrets_encrypt_string, including the NUL. */
size_t secrets_encrypted_string_size(size_t plaintext_len);

/**
 * Encrypt src (NUL-terminated) into dst as
 * "enc:v1:<base64(nonce|ciphertext|tag)>". dst must be at least
 * secrets_encrypted_string_size(strlen(src)) bytes. Returns 0 on success.
 */
int secrets_encrypt_string(char *dst, size_t dst_size, const char *src, const char *aad);

/**
 * Decrypt an "enc:v1:<base64(...)>" string into dst (NUL-terminated).
 * Returns -1 when src is not in sentinel format, the key is unavailable,
 * the payload is malformed, or the AAD does not match. Plaintext passed to
 * dst is always NUL-terminated on success.
 */
int secrets_decrypt_string(char *dst, size_t dst_size, const char *src, const char *aad);

/**
 * Decrypt-on-use wrapper for columns that may hold either plaintext (rows
 * not yet covered by the backfill, or downgraded databases) or an
 * "enc:v1:" ciphertext. When src carries the sentinel it is decrypted with
 * aad; otherwise src is copied verbatim into dst.
 *
 * Returns 0 on success (dst holds usable plaintext) and -1 on failure. On
 * failure dst is set to an empty string and callers MUST fail closed: the
 * value is unusable and must never be passed onward, logged, or treated as
 * valid input. Failure happens when a sentinel value cannot be decrypted
 * (no key, wrong key, wrong AAD, corrupted payload), or when the value does
 * not fit dst_size. src == NULL also fails.
 *
 * dst is always NUL-terminated on return.
 */
int secrets_decrypt_if_encrypted(char *dst, size_t dst_len, const char *src, const char *aad);

#endif
