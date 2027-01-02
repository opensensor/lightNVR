/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#define _POSIX_C_SOURCE 200809L

#include "utils/setup_token.h"

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>

#include <mbedtls/sha256.h>

#define LOG_COMPONENT "SetupToken"
#include "core/logger.h"

static pthread_mutex_t g_setup_token_mutex = PTHREAD_MUTEX_INITIALIZER;
static unsigned char g_setup_token_hash[32];
static bool g_setup_token_active = false;

static int random_bytes(unsigned char *buffer, size_t length) {
    size_t offset = 0;
    while (offset < length) {
        ssize_t count = getrandom(buffer + offset, length - offset, 0);
        if (count > 0) {
            offset += (size_t)count;
            continue;
        }
        if (count < 0 && errno == EINTR) continue;
        break;
    }
    if (offset == length) return 0;

    FILE *random = fopen("/dev/urandom", "rb");
    if (!random) return -1;
    size_t count = fread(buffer, 1, length, random);
    fclose(random);
    return count == length ? 0 : -1;
}

static void sha256_bytes(const unsigned char *input, size_t length,
                         unsigned char output[32]) {
    mbedtls_sha256(input, length, output, 0);
}

static bool constant_time_equal(const unsigned char *a, const unsigned char *b,
                                size_t length) {
    unsigned char diff = 0;
    for (size_t i = 0; i < length; i++) {
        diff |= (unsigned char)(a[i] ^ b[i]);
    }
    return diff == 0;
}

int setup_token_generate(char out[SETUP_TOKEN_STRING_SIZE]) {
    if (!out) return -1;

    unsigned char raw[SETUP_TOKEN_BYTES];
    if (random_bytes(raw, sizeof(raw)) != 0) {
        memset(raw, 0, sizeof(raw));
        return -1;
    }

    static const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < sizeof(raw); i++) {
        out[i * 2] = hex[raw[i] >> 4];
        out[i * 2 + 1] = hex[raw[i] & 0x0f];
    }
    out[SETUP_TOKEN_HEX_LEN] = '\0';
    memset(raw, 0, sizeof(raw));

    /* Hash the hex representation; setup_token_check() hashes what the
     * caller presents. */
    unsigned char hash[32];
    sha256_bytes((const unsigned char *)out, SETUP_TOKEN_HEX_LEN, hash);

    pthread_mutex_lock(&g_setup_token_mutex);
    memcpy(g_setup_token_hash, hash, sizeof(hash));
    g_setup_token_active = true;
    pthread_mutex_unlock(&g_setup_token_mutex);

    memset(hash, 0, sizeof(hash));
    return 0;
}

bool setup_token_active(void) {
    pthread_mutex_lock(&g_setup_token_mutex);
    bool active = g_setup_token_active;
    pthread_mutex_unlock(&g_setup_token_mutex);
    return active;
}

bool setup_token_check(const char *token) {
    if (!token || strlen(token) != SETUP_TOKEN_HEX_LEN) return false;

    unsigned char presented_hash[32];
    sha256_bytes((const unsigned char *)token, SETUP_TOKEN_HEX_LEN, presented_hash);

    pthread_mutex_lock(&g_setup_token_mutex);
    bool active = g_setup_token_active;
    unsigned char stored[sizeof(g_setup_token_hash)];
    memcpy(stored, g_setup_token_hash, sizeof(stored));
    pthread_mutex_unlock(&g_setup_token_mutex);

    bool match = active && constant_time_equal(presented_hash, stored, sizeof(stored));
    memset(presented_hash, 0, sizeof(presented_hash));
    memset(stored, 0, sizeof(stored));
    return match;
}

void setup_token_clear(void) {
    pthread_mutex_lock(&g_setup_token_mutex);
    memset(g_setup_token_hash, 0, sizeof(g_setup_token_hash));
    g_setup_token_active = false;
    pthread_mutex_unlock(&g_setup_token_mutex);
}
