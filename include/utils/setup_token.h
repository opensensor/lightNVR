/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

/**
 * @file setup_token.h
 * @brief One-time setup token for fresh-install bootstrap
 *
 * The setup token is a 256-bit random secret generated at bootstrap when the
 * database has no administrator and no administrator password is configured.
 * Only the SHA-256 hash of the token is kept in memory; the raw token is
 * printed once to the configured log outputs (console, log file, syslog) and
 * is never stored in the database or configuration. The token is valid
 * until the setup wizard completes or the process restarts (restart
 * invalidates it and a new token is issued on the next boot).
 *
 * The token is consumed (cleared) when setup completes. Comparisons are done
 * in constant time against the stored hash.
 */

#ifndef SETUP_TOKEN_H
#define SETUP_TOKEN_H

#include <stdbool.h>
#include <stddef.h>

#define SETUP_TOKEN_BYTES 32
#define SETUP_TOKEN_HEX_LEN (SETUP_TOKEN_BYTES * 2)
#define SETUP_TOKEN_STRING_SIZE (SETUP_TOKEN_HEX_LEN + 1)

/**
 * @brief Generate a new setup token, store its SHA-256 hash in memory, and
 *        write the hex-encoded raw token into `out` (SETUP_TOKEN_STRING_SIZE bytes).
 * @return 0 on success, -1 on failure (system RNG unavailable).
 */
int setup_token_generate(char out[SETUP_TOKEN_STRING_SIZE]);

/**
 * @brief Check whether an unconsumed setup token is currently held.
 * @return true if a token was generated and has not been consumed/cleared.
 */
bool setup_token_active(void);

/**
 * @brief Constant-time check of a presented token against the stored hash.
 *        Does NOT consume the token.
 * @return true iff the token matches the stored hash.
 */
bool setup_token_check(const char *token);

/**
 * @brief Clear the stored hash, invalidating the token.
 *        Called after successful setup completion.
 */
void setup_token_clear(void);

#endif /* SETUP_TOKEN_H */
