/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#ifndef LIGHTNVR_DB_AUTHZ_GROUPS_H
#define LIGHTNVR_DB_AUTHZ_GROUPS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "database/db_authorization.h"

#define AUTHZ_GROUP_NAME_MAX 128
#define AUTHZ_GROUP_DESCRIPTION_MAX 256

typedef struct {
    char uuid[CAMERA_UUID_STRING_SIZE];
    char name[AUTHZ_GROUP_NAME_MAX];
    char description[AUTHZ_GROUP_DESCRIPTION_MAX];
    int64_t member_count;
    int64_t grant_count;
    int64_t created_at;
    int64_t updated_at;
} authz_group_t;

typedef struct {
    char uuid[CAMERA_UUID_STRING_SIZE];
    char group_uuid[CAMERA_UUID_STRING_SIZE];
    char role_uuid[CAMERA_UUID_STRING_SIZE];
    char role_name[AUTHORIZATION_ROLE_NAME_MAX];
    char scope_type[AUTHORIZATION_SCOPE_TYPE_MAX];
    char selector_json[AUTHORIZATION_SELECTOR_MAX];
    char collection_uuid[CAMERA_UUID_STRING_SIZE];
    char not_before[AUTHORIZATION_TIMESTAMP_MAX];
    char not_after[AUTHORIZATION_TIMESTAMP_MAX];
    char schedule_json[AUTHORIZATION_SCHEDULE_MAX];
    bool enabled;
    int64_t created_at;
    int64_t updated_at;
} authz_group_grant_t;

typedef struct {
    int64_t user_id;
    char username[64];
    int64_t added_at;
} authz_group_member_t;

/*
 * A grant input extended with the optional validity window. not_before /
 * not_after are ISO-8601 UTC (strict format checked by the caller); empty
 * strings mean unbounded. schedule_json uses the shared route-schedule
 * document shape; empty means always active.
 */
typedef struct {
    authorization_grant_input_t grant;
    char not_before[AUTHORIZATION_TIMESTAMP_MAX];
    char not_after[AUTHORIZATION_TIMESTAMP_MAX];
    char schedule_json[AUTHORIZATION_SCHEDULE_MAX];
} authz_expiry_grant_input_t;

/* List all groups with member/grant counts. Caller frees *groups. */
db_authorization_result_t db_authz_groups_list(authz_group_t **groups,
                                               int *group_count);

db_authorization_result_t db_authz_group_get(const char *uuid,
                                             authz_group_t *group);

/* Create a group. Returns DB_AUTHORIZATION_CONFLICT when the name is taken. */
db_authorization_result_t db_authz_group_create(const char *name,
                                                const char *description,
                                                char uuid_out[CAMERA_UUID_STRING_SIZE]);

/* Rename and/or re-describe a group. name may be NULL to keep the old one. */
db_authorization_result_t db_authz_group_update(const char *uuid,
                                                const char *name,
                                                const char *description);

/*
 * Delete a group, its members and its grants. member/grant delete counts are
 * written to the out params when non-NULL.
 */
db_authorization_result_t db_authz_group_delete(const char *uuid,
                                                int64_t *members_deleted,
                                                int64_t *grants_deleted);

db_authorization_result_t db_authz_group_members_list(
    const char *group_uuid, authz_group_member_t **members, int *count);

/* Add a member. DB_AUTHORIZATION_CONFLICT when already a member,
 * DB_AUTHORIZATION_NOT_FOUND when the group or user does not exist. */
db_authorization_result_t db_authz_group_member_add(const char *group_uuid,
                                                    int64_t user_id);

/* Remove a member. Returns DB_AUTHORIZATION_NOT_FOUND when not a member or
 * the group does not exist. */
db_authorization_result_t db_authz_group_member_remove(
    const char *group_uuid, int64_t user_id);

db_authorization_result_t db_authz_group_grants_list(
    const char *group_uuid, authz_group_grant_t **grants, int *grant_count);

/*
 * Create a group grant. The grant row carries a generated uuid returned in
 * uuid_out. DB_AUTHORIZATION_CONFLICT when the same
 * (group, role, scope, selector) grant already exists.
 */
db_authorization_result_t db_authz_group_grant_create(
    const char *group_uuid, const authz_expiry_grant_input_t *input,
    char uuid_out[CAMERA_UUID_STRING_SIZE]);

db_authorization_result_t db_authz_group_grant_delete(
    const char *group_uuid, const char *grant_uuid);

/*
 * Replace a user's policy grants atomically, persisting the expiry window
 * alongside each grant. Mirrors db_authorization_replace_user_policy,
 * including the policy-version bump, but writes not_before/not_after/
 * schedule_json.
 */
db_authorization_result_t db_authz_replace_user_policy_with_expiry(
    int64_t user_id, const char *mode,
    const authz_expiry_grant_input_t *grants, int grant_count,
    int64_t expected_version, int64_t *new_version);

/* Free a grant list loaded by this module. */
void db_authz_group_grants_free(authz_group_grant_t *grants);
void db_authz_group_members_free(authz_group_member_t *members);
void db_authz_groups_free(authz_group_t *groups);

#endif /* LIGHTNVR_DB_AUTHZ_GROUPS_H */
