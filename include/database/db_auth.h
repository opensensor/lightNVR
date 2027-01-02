/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2025-2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

/**
 * @file db_auth.h
 * @brief Database authentication functions
 */

#ifndef LIGHTNVR_DB_AUTH_H
#define LIGHTNVR_DB_AUTH_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#define USER_ALLOWED_LOGIN_CIDRS_MAX 1024
#define USER_AUTHORIZATION_MODE_MAX 16
#define USER_API_TOKEN_UUID_MAX 37
#define USER_AUTH_METHOD_MAX 24

/**
 * @brief User roles
 */
typedef enum {
    USER_ROLE_ADMIN = 0,  /**< Administrator role with full access */
    USER_ROLE_USER = 1,   /**< Regular user with limited access */
    USER_ROLE_VIEWER = 2, /**< Viewer with read-only access */
    USER_ROLE_API = 3     /**< API user for programmatic access */
} user_role_t;

/**
 * @brief User structure
 */
typedef struct {
    int64_t id;              /**< User ID */
    char username[64];       /**< Username */
    char email[128];         /**< Email address (optional) */
    user_role_t role;        /**< User role */
    char api_key[64];        /**< API key for programmatic access */
    int64_t created_at;      /**< Creation timestamp */
    int64_t updated_at;      /**< Last update timestamp */
    int64_t last_login;      /**< Last login timestamp */
    bool is_active;          /**< Whether the user is active */
    bool password_change_locked; /**< Whether password changes are locked (for demo accounts) */
    bool must_change_password; /**< Whether password auth is restricted pending a password change */
    bool totp_enabled;       /**< Whether TOTP MFA is enabled */
    char allowed_login_cidrs[USER_ALLOWED_LOGIN_CIDRS_MAX]; /**< Newline-separated CIDR whitelist for login/auth IPs */
    bool has_login_cidr_restriction; /**< Whether allowed_login_cidrs is set (true) or NULL/unrestricted (false) */
    char authorization_mode[USER_AUTHORIZATION_MODE_MAX]; /**< legacy compatibility or default-deny policy evaluation */
    bool authenticated_via_scoped_token; /**< Request used a scoped, hashed API token */
    char api_token_uuid[USER_API_TOKEN_UUID_MAX]; /**< Scoped token constraint for this request */
    char authentication_method[USER_AUTH_METHOD_MAX]; /**< session/basic/legacy_api_key/scoped_token */
} user_t;

/**
 * @brief Session structure
 */
typedef struct {
    int64_t id;              /**< Session ID */
    int64_t user_id;         /**< User ID */
    char token[128];         /**< Session token */
    int64_t created_at;      /**< Creation timestamp */
    int64_t last_activity_at;/**< Last authenticated activity timestamp */
    int64_t idle_expires_at; /**< Idle timeout expiry timestamp */
    int64_t expires_at;      /**< Expiration timestamp */
    char ip_address[46];     /**< IP address of the client */
    char user_agent[256];    /**< User agent of the client */
} session_t;

/**
 * @brief Trusted device structure
 */
typedef struct {
    int64_t id;              /**< Trusted device ID */
    int64_t user_id;         /**< User ID */
    char token[128];         /**< Trusted-device token */
    int64_t created_at;      /**< Creation timestamp */
    int64_t last_used_at;    /**< Last successful use */
    int64_t expires_at;      /**< Expiration timestamp */
    char ip_address[46];     /**< Last known IP address */
    char user_agent[256];    /**< Last known user agent */
} trusted_device_t;

/**
 * @brief Initialize the authentication system
 * 
 * This function initializes the authentication system and creates the default admin user
 * if it doesn't exist.
 * 
 * @return 0 on success, non-zero on failure
 */
int db_auth_init(void);

/**
 * @brief Atomically create the administrator with a pending setup token.
 *
 * Serves both a fresh install and recovery of an install whose administrator
 * was removed. Refused once an administrator exists.
 *
 * @return 0 on success, 1 for an invalid or no longer applicable token,
 *         -1 on database error
 */
int db_auth_complete_setup(const char *token, const char *password, int64_t *admin_id);

/**
 * @brief Check whether any user exists in the users table.
 *
 * @return 1 if at least one user exists, 0 if the table is empty, -1 on error
 */
int db_auth_users_exist(void);

/**
 * @brief Whether any user exists, without touching the database on hot paths.
 *
 * Reads a flag refreshed after bootstrap, setup, user creation and user
 * deletion, so it is safe on the web server's event-loop thread. While the flag
 * is unknown it reads through a private read-only connection, which never waits
 * for the shared writer.
 *
 * @return 1 if at least one user exists, 0 if none, -1 on error
 */
int db_auth_users_exist_cached(void);

/**
 * @brief Reject administrator passwords that are among the first to be guessed.
 *
 * @return true if the password is a well-known default or trivial pattern
 */
bool db_auth_password_is_common(const char *password);

/**
 * @brief Create a new user
 * 
 * @param username Username
 * @param password Password (will be hashed)
 * @param email Email address (optional, can be NULL)
 * @param role User role
 * @param is_active Whether the user is active
 * @param user_id Pointer to store the user ID (optional, can be NULL)
 * @return 0 on success, non-zero on failure
 */
int db_auth_create_user(const char *username, const char *password, const char *email, 
                        user_role_t role, bool is_active, int64_t *user_id);

/**
 * @brief Update a user
 * 
 * @param user_id User ID
 * @param username New username (optional, can be NULL to leave unchanged)
 * @param email New email address (optional, can be NULL to leave unchanged)
 * @param role New user role (optional, can be -1 to leave unchanged)
 * @param is_active New active status (optional, can be -1 to leave unchanged)
 * @return 0 on success, non-zero on failure
 */
int db_auth_update_user(int64_t user_id, const char *username, const char *email, int role, int is_active);

/** Update account fields, optional password/CIDRs, and session revocation atomically.
 * NULL password leaves credentials unchanged. Return 0 on success, -2 for a
 * duplicate username, -3 for a locked password, or -1 on any other failure.
 */
int db_auth_update_user_account(int64_t user_id, const char *username,
                                const char *email, int role, int is_active,
                                const char *password, bool set_login_cidrs,
                                const char *allowed_login_cidrs);


/**
 * @brief Change a user's password
 * 
 * @param user_id User ID
 * @param new_password New password (will be hashed)
 * @return 0 on success, non-zero on failure
 */
int db_auth_change_password(int64_t user_id, const char *new_password);
/* Atomic old-password verification, update, session/challenge/device revocation.
 * NULL old_password is for an independently authorized administrator reset.
 * -4 means the supplied old password is no longer valid. */
int db_auth_change_password_verified(int64_t user_id, const char *new_password,
                                     const char *old_password);

/**
 * @brief Delete a user
 * 
 * @param user_id User ID
 * @return 0 on success, non-zero on failure
 */
int db_auth_delete_user(int64_t user_id);

/**
 * @brief Get a user by ID
 *
 * Reads a private read-only connection (see db_auth_validate_session_with_context).
 *
 * @param user_id User ID
 * @param user Pointer to store the user information
 * @return 0 on success, non-zero on failure
 */
int db_auth_get_user_by_id(int64_t user_id, user_t *user);

/**
 * @brief Get a user by username
 * 
 * @param username Username
 * @param user Pointer to store the user information
 * @return 0 on success, non-zero on failure
 */
int db_auth_get_user_by_username(const char *username, user_t *user);

/**
 * @brief Get a user by API key
 *
 * Reads a private read-only connection (see db_auth_validate_session_with_context).
 *
 * @param api_key API key
 * @param user Pointer to store the user information
 * @return 0 on success, non-zero on failure
 */
int db_auth_get_user_by_api_key(const char *api_key, user_t *user);

/**
 * @brief Generate a new API key for a user
 * 
 * @param user_id User ID
 * @param api_key Buffer to store the generated API key
 * @param api_key_size Size of the API key buffer
 * @return 0 on success, non-zero on failure
 */
int db_auth_generate_api_key(int64_t user_id, char *api_key, size_t api_key_size);

/**
 * @brief Authenticate a user with username and password
 *
 * @param username Username
 * @param password Password
 * @param user_id Pointer to store the user ID (optional, can be NULL)
 * @return 0 on success, non-zero on failure
 */
int db_auth_authenticate(const char *username, const char *password, int64_t *user_id);

/**
 * @brief Verify a password for a specific user ID
 *
 * @param user_id User ID
 * @param password Password to verify
 * @return 0 on success, non-zero on failure
 */
int db_auth_verify_password(int64_t user_id, const char *password);

/**
 * @brief Set the password change lock status for a user
 *
 * @param user_id User ID
 * @param locked Whether password changes should be locked
 * @return 0 on success, non-zero on failure
 */
int db_auth_set_password_lock(int64_t user_id, bool locked);

/**
 * @brief Create a new session for a user
 * 
 * @param user_id User ID
 * @param ip_address IP address of the client (optional, can be NULL)
 * @param user_agent User agent of the client (optional, can be NULL)
 * @param expiry_seconds Session expiry time in seconds
 * @param token Buffer to store the generated session token
 * @param token_size Size of the token buffer
 * @return 0 on success, non-zero on failure
 */
int db_auth_create_session(int64_t user_id, const char *ip_address, const char *user_agent,
                          int expiry_seconds, char *token, size_t token_size);

/* Credential-transition results distinguish denial, throttling and DB failure. */
enum {
    DB_AUTH_IDENTITY_ERROR = -1,
    DB_AUTH_IDENTITY_INVALID = -2,
    DB_AUTH_IDENTITY_LIMITED = -3,
    DB_AUTH_IDENTITY_CONFLICT = -4
};
int db_auth_verify_totp_enrollment(int64_t user_id, const char *code, const char *keep_session);
int db_auth_disable_totp(int64_t user_id, const char *keep_session);
/* Exactly one of challenge/password identifies the password proof. Credential
 * buffers are 33 bytes and are empty unless the entire transaction commits. */
int db_auth_complete_totp_login(int64_t user_id, const char *code,
        const char *challenge, const char *password, const char *ip, const char *agent,
        int trusted_seconds, char session[33], char trusted[33]);
int db_auth_create_password_session(int64_t user_id, const char *password,
        const char *trusted_token, const char *ip, const char *agent, char session[33]);

/* Password-verified challenges cannot authenticate requests. Each is bound to
 * its original client context, expires after five minutes, allows five checks,
 * and must be consumed exactly once before issuing an authenticated session. */
int db_auth_create_mfa_challenge(int64_t user_id, const char *ip_address,
                                const char *user_agent, char *token, size_t token_size);
int db_auth_create_mfa_challenge_verified(int64_t user_id, const char *password,
        const char *ip_address, const char *user_agent, char *token, size_t token_size);
int db_auth_validate_mfa_challenge(const char *token, int64_t *user_id,
                                  const char *ip_address, const char *user_agent);
int db_auth_consume_mfa_challenge(const char *token, int64_t user_id);

/**
 * @brief Validate a session token
 *
 * The session/user lookup runs on a private read-only connection
 * (db_open_readonly_connection) and therefore never waits for the shared
 * writer mutex or a long-running statement on the shared handle; it only sees
 * committed rows. The only write is the session-tracking UPDATE on the shared
 * handle, which is throttled: last_activity_at / idle_expires_at are rewritten
 * at most once per 60 s per session (or when the idle deadline is within 60 s),
 * and ip_address / user_agent only when they differ from the stored values.
 *
 * @param token Session token
 * @param user_id Pointer to store the user ID (optional, can be NULL)
 * @param ip_address Current client IP address for session tracking (optional, can be NULL)
 * @param user_agent Current client user agent for session tracking (optional, can be NULL)
 * @return 0 on success, non-zero on failure
 */
int db_auth_validate_session_with_context(const char *token, int64_t *user_id,
                                          const char *ip_address, const char *user_agent);

/**
 * @brief Validate a session token without request context
 * 
 * @param token Session token
 * @param user_id Pointer to store the user ID (optional, can be NULL)
 * @return 0 on success, non-zero on failure
 */
int db_auth_validate_session(const char *token, int64_t *user_id);

/**
 * @brief Delete a session
 * 
 * @param token Session token
 * @return 0 on success, non-zero on failure
 */
int db_auth_delete_session(const char *token);

/**
 * @brief Delete all sessions for a user
 * 
 * @param user_id User ID
 * @return 0 on success, non-zero on failure
 */
int db_auth_delete_user_sessions(int64_t user_id);

/**
 * @brief Clean up expired sessions
 * 
 * @return Number of sessions deleted, or negative on failure
 */
int db_auth_cleanup_sessions(void);

/**
 * @brief List sessions for a user, newest activity first.
 */
int db_auth_list_user_sessions(int64_t user_id, session_t *sessions, int max_count);

/* Owner-scoped, atomic revocation: 0 deleted, 1 absent/other owner, -1 DB error.
 * deleted_current is set only after success; pending MFA rows are not sessions. */
int db_auth_revoke_session(int64_t user_id, int64_t session_id,
                           const char *current_token, bool *deleted_current);
int db_auth_revoke_trusted_device(int64_t user_id, int64_t device_id,
                                  const char *current_token, bool *deleted_current);

/** Delete a single session by ID for a user (internal cleanup helper). */
int db_auth_delete_session_by_id(int64_t user_id, int64_t session_id);

/**
 * @brief Create a trusted device token for a user.
 */
int db_auth_create_trusted_device(int64_t user_id, const char *ip_address, const char *user_agent,
                                  int expiry_seconds, char *token, size_t token_size);

/**
 * @brief Validate a trusted device token for a user.
 */
int db_auth_validate_trusted_device(int64_t user_id, const char *token);

/**
 * @brief Resolve the trusted-device ID for a presented token if still valid.
 */
int db_auth_get_trusted_device_id(int64_t user_id, const char *token, int64_t *trusted_device_id);

/**
 * @brief List trusted devices for a user.
 */
int db_auth_list_trusted_devices(int64_t user_id, trusted_device_t *devices, int max_count);

/**
 * @brief Delete a single trusted device by ID for a user.
 */
int db_auth_delete_trusted_device_by_id(int64_t user_id, int64_t trusted_device_id);

/**
 * @brief Get the role name for a role ID
 * 
 * @param role Role ID
 * @return Role name string
 */
const char *db_auth_get_role_name(user_role_t role);

/**
 * @brief Get the role ID for a role name
 * 
 * @param role_name Role name
 * @return Role ID, or -1 if not found
 */
int db_auth_get_role_id(const char *role_name);

/**
 * @brief Get TOTP info for a user
 *
 * @param user_id User ID
 * @param secret Buffer to store the base32-encoded TOTP secret
 * @param secret_size Size of the secret buffer
 * @param enabled Pointer to store whether TOTP is enabled
 * @return 0 on successful read (secret may be empty), -1 on missing user or error
 */
int db_auth_get_totp_info(int64_t user_id, char *secret, size_t secret_size, bool *enabled);

/**
 * @brief Set or clear the TOTP secret for a user
 *
 * @param user_id User ID
 * @param secret Base32-encoded TOTP secret (NULL to clear)
 * @return 0 on success, non-zero on failure
 */
int db_auth_set_totp_secret(int64_t user_id, const char *secret);

/**
 * @brief Enable or disable TOTP for a user
 *
 * @param user_id User ID
 * @param enabled Whether to enable or disable TOTP
 * @return 0 on success, non-zero on failure
 */
int db_auth_enable_totp(int64_t user_id, bool enabled);

/**
 * @brief Validate a per-user allowed_login_cidrs list.
 *
 * Accepts IPv4/IPv6 CIDR entries or single IP literals separated by commas and/or
 * newlines. Bare IPv4 addresses are normalized to /32, and bare IPv6 addresses to
 * /128. NULL or blank input is treated as unrestricted and therefore valid.
 *
 * @param allowed_login_cidrs CIDR list to validate
 * @return 0 when valid, non-zero when invalid
 */
int db_auth_validate_allowed_login_cidrs(const char *allowed_login_cidrs);

/**
 * @brief Set the allowed_login_cidrs restriction for a user.
 *
 * @param user_id User ID
 * @param allowed_login_cidrs CIDR list, or NULL to remove restriction
 * @return 0 on success, non-zero on failure
 */
int db_auth_set_allowed_login_cidrs(int64_t user_id, const char *allowed_login_cidrs);

/**
 * @brief Check whether a client's IP is allowed for a user.
 *
 * Returns true when the user has no login CIDR restriction, or when the
 * supplied client_ip matches at least one configured CIDR.
 *
 * @param user Pointer to the authenticated user
 * @param client_ip Client IP address string
 * @return true if authentication is permitted from client_ip
 */
bool db_auth_ip_allowed_for_user(const user_t *user, const char *client_ip);

#endif /* LIGHTNVR_DB_AUTH_H */
