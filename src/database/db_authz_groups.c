/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#define _POSIX_C_SOURCE 200809L

#include "database/db_authz_groups.h"

#include <pthread.h>
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <cjson/cJSON.h>

#include "core/camera_selector.h"
#include "core/logger.h"
#include "core/schedule_match.h"
#include "database/db_core.h"
#include "utils/strings.h"
#include "utils/uuid.h"

/*
 * Group policy objects (groups, members, group grants) live in the same
 * authorization policy domain as role grants, so every mutation rewrites
 * policy_version the same way role/grant mutations do. This module
 * intentionally mirrors the transaction pattern in db_authorization.c:
 * BEGIN IMMEDIATE, verify, mutate, bump authz_policy_state, COMMIT.
 */

static bool begin_policy_change(sqlite3 *db) {
    return sqlite3_exec(db, "BEGIN IMMEDIATE;", NULL, NULL, NULL) == SQLITE_OK;
}

static bool policy_version_locked(sqlite3 *db, int64_t *version) {
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db, "SELECT version FROM authz_policy_state WHERE id = 1;",
                                -1, &stmt, NULL);
    if (rc != SQLITE_OK) return false;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        if (version) *version = sqlite3_column_int64(stmt, 0);
        sqlite3_finalize(stmt);
        return true;
    }
    sqlite3_finalize(stmt);
    return false;
}

static bool finish_policy_change(sqlite3 *db, bool success) {
    if (success &&
        sqlite3_exec(db,
                     "UPDATE authz_policy_state "
                     "SET version = version + 1, "
                     "updated_at = strftime('%s', 'now') WHERE id = 1;",
                     NULL, NULL, NULL) == SQLITE_OK &&
        sqlite3_exec(db, "COMMIT;", NULL, NULL, NULL) == SQLITE_OK) {
        return true;
    }
    sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
    return false;
}

static bool valid_selector(const char *selector_json) {
    if (!selector_json || selector_json[0] == '\0' ||
        strlen(selector_json) >= AUTHORIZATION_SELECTOR_MAX) {
        return false;
    }
    cJSON *json = cJSON_Parse(selector_json);
    if (!json) return false;
    char error[FLEET_SELECTOR_ERROR_MAX] = {0};
    fleet_selector_t *selector = fleet_selector_parse(json, error, sizeof(error));
    cJSON_Delete(json);
    if (!selector) return false;
    fleet_selector_free(selector);
    return true;
}

static bool valid_window(const char *not_before, const char *not_after) {
    int64_t before = 0, after = 0;
    bool has_before = not_before && not_before[0] != '\0';
    bool has_after = not_after && not_after[0] != '\0';
    if (has_before && schedule_parse_iso8601_utc(not_before, &before) != 0) {
        return false;
    }
    if (has_after && schedule_parse_iso8601_utc(not_after, &after) != 0) {
        return false;
    }
    if (has_before && has_after && before >= after) {
        return false;
    }
    return true;
}

static bool valid_schedule_document(const char *schedule_json) {
    if (!schedule_json || schedule_json[0] == '\0') return true;
    if (strlen(schedule_json) >= AUTHORIZATION_SCHEDULE_MAX) return false;
    schedule_match_t schedule;
    if (schedule_match_compile(schedule_json, &schedule, "authorization grant") != 0) {
        return false;
    }
    schedule_match_clear(&schedule);
    return true;
}

static int grant_input_error(const authz_expiry_grant_input_t *grant) {
    if (!grant) return -1;
    const authorization_grant_input_t *base = &grant->grant;
    if (base->role_uuid[0] == '\0') return -1;
    int all = strcmp(base->scope_type, "all") == 0;
    int selector = strcmp(base->scope_type, "selector") == 0;
    int collection = strcmp(base->scope_type, "collection") == 0;
    if (!all && !selector && !collection) return -1;
    if (all && (base->selector_json[0] != '\0' || base->collection_uuid[0] != '\0')) return -1;
    if (selector) {
        if (base->collection_uuid[0] != '\0') return -1;
        if (!valid_selector(base->selector_json)) return -1;
    }
    if (collection) {
        if (base->selector_json[0] != '\0' || base->collection_uuid[0] == '\0') {
            return -1;
        }
    }
    if (!valid_window(grant->not_before, grant->not_after)) return -1;
    if (!valid_schedule_document(grant->schedule_json)) return -1;
    return 0;
}

static bool grant_inputs_duplicate(const authz_expiry_grant_input_t *grants,
                                   int index) {
    const authorization_grant_input_t *current = &grants[index].grant;
    for (int i = 0; i < index; i++) {
        const authorization_grant_input_t *other = &grants[i].grant;
        if (strcmp(other->role_uuid, current->role_uuid) == 0 &&
            strcmp(other->scope_type, current->scope_type) == 0 &&
            strcmp(other->selector_json, current->selector_json) == 0 &&
            strcmp(other->collection_uuid, current->collection_uuid) == 0) {
            return true;
        }
    }
    return false;
}

static bool role_exists_locked(sqlite3 *db, const char *role_uuid) {
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db, "SELECT 1 FROM authz_roles WHERE uuid=?;",
                                -1, &stmt, NULL);
    if (rc == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, role_uuid, -1, SQLITE_TRANSIENT);
        rc = sqlite3_step(stmt);
    }
    if (stmt) sqlite3_finalize(stmt);
    return rc == SQLITE_ROW;
}

static bool shared_collection_exists_locked(sqlite3 *db,
                                            const char *collection_uuid) {
    if (!collection_uuid || collection_uuid[0] == '\0') return false;
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(
        db, "SELECT 1 FROM camera_collections WHERE uuid=? AND is_shared=1;",
        -1, &stmt, NULL);
    if (rc == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, collection_uuid, -1, SQLITE_TRANSIENT);
        rc = sqlite3_step(stmt);
    }
    if (stmt) sqlite3_finalize(stmt);
    return rc == SQLITE_ROW;
}

static void copy_text(char *destination, size_t size, sqlite3_stmt *stmt,
                      int column) {
    const char *value = (const char *)sqlite3_column_text(stmt, column);
    safe_strcpy(destination, value ? value : "", size, 0);
}


static void bind_optional_text(sqlite3_stmt *stmt, int index,
                               const char *value) {
    if (value && value[0] != '\0') {
        sqlite3_bind_text(stmt, index, value, -1, SQLITE_TRANSIENT);
    } else {
        sqlite3_bind_null(stmt, index);
    }
}

static bool group_row(sqlite3_stmt *stmt, authz_group_t *group) {
    memset(group, 0, sizeof(*group));
    copy_text(group->uuid, sizeof(group->uuid), stmt, 0);
    copy_text(group->name, sizeof(group->name), stmt, 1);
    copy_text(group->description, sizeof(group->description), stmt, 2);
    group->created_at = sqlite3_column_int64(stmt, 3);
    group->updated_at = sqlite3_column_int64(stmt, 4);
    group->member_count = sqlite3_column_int64(stmt, 5);
    group->grant_count = sqlite3_column_int64(stmt, 6);
    return group->uuid[0] != '\0';
}

static const char *const GROUP_SELECT =
    "SELECT g.uuid, g.name, g.description, g.created_at, g.updated_at, "
    "(SELECT COUNT(*) FROM authz_group_members m WHERE m.group_uuid = g.uuid), "
    "(SELECT COUNT(*) FROM authz_group_grants gg WHERE gg.group_uuid = g.uuid) "
    "FROM authz_groups g ";

db_authorization_result_t db_authz_groups_list(authz_group_t **groups,
                                               int *group_count) {
    if (!groups || !group_count) return DB_AUTHORIZATION_INVALID;
    *groups = NULL;
    *group_count = 0;
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    if (!db || !mutex) return DB_AUTHORIZATION_ERROR;
    pthread_mutex_lock(mutex);
    sqlite3_stmt *stmt = NULL;
    char sql[1024];
    snprintf(sql, sizeof(sql), "%s ORDER BY g.name COLLATE NOCASE;", GROUP_SELECT);
    int rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        pthread_mutex_unlock(mutex);
        return DB_AUTHORIZATION_ERROR;
    }
    int capacity = 8, count = 0;
    authz_group_t *loaded = calloc((size_t)capacity, sizeof(*loaded));
    if (!loaded) {
        sqlite3_finalize(stmt);
        pthread_mutex_unlock(mutex);
        return DB_AUTHORIZATION_ERROR;
    }
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        if (count == capacity) {
            capacity *= 2;
            authz_group_t *resized =
                realloc(loaded, (size_t)capacity * sizeof(*loaded));
            if (!resized) {
                free(loaded);
                sqlite3_finalize(stmt);
                pthread_mutex_unlock(mutex);
                return DB_AUTHORIZATION_ERROR;
            }
            memset(resized + count, 0, (size_t)(capacity - count) * sizeof(*loaded));
            loaded = resized;
        }
        if (!group_row(stmt, &loaded[count])) {
            free(loaded);
            sqlite3_finalize(stmt);
            pthread_mutex_unlock(mutex);
            return DB_AUTHORIZATION_ERROR;
        }
        count++;
    }
    sqlite3_finalize(stmt);
    pthread_mutex_unlock(mutex);
    if (rc != SQLITE_DONE) {
        free(loaded);
        return DB_AUTHORIZATION_ERROR;
    }
    *groups = loaded;
    *group_count = count;
    return DB_AUTHORIZATION_OK;
}

void db_authz_groups_free(authz_group_t *groups) {
    free(groups);
}

void db_authz_group_members_free(authz_group_member_t *members) {
    free(members);
}

void db_authz_group_grants_free(authz_group_grant_t *grants) {
    free(grants);
}

db_authorization_result_t db_authz_group_get(const char *uuid,
                                             authz_group_t *group) {
    if (!uuid || uuid[0] == '\0' || !group) return DB_AUTHORIZATION_INVALID;
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    if (!db || !mutex) return DB_AUTHORIZATION_ERROR;
    pthread_mutex_lock(mutex);
    char sql[1024];
    snprintf(sql, sizeof(sql), "%s WHERE g.uuid = ?;", GROUP_SELECT);
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, uuid, -1, SQLITE_TRANSIENT);
        rc = sqlite3_step(stmt);
    }
    if (rc == SQLITE_ROW) {
        bool ok = group_row(stmt, group);
        sqlite3_finalize(stmt);
        pthread_mutex_unlock(mutex);
        return ok ? DB_AUTHORIZATION_OK : DB_AUTHORIZATION_ERROR;
    }
    if (stmt) sqlite3_finalize(stmt);
    pthread_mutex_unlock(mutex);
    return rc == SQLITE_DONE ? DB_AUTHORIZATION_NOT_FOUND : DB_AUTHORIZATION_ERROR;
}

static bool group_exists_locked(sqlite3 *db, const char *uuid) {
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db, "SELECT 1 FROM authz_groups WHERE uuid = ?;",
                                -1, &stmt, NULL);
    if (rc == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, uuid, -1, SQLITE_TRANSIENT);
        rc = sqlite3_step(stmt);
    }
    if (stmt) sqlite3_finalize(stmt);
    return rc == SQLITE_ROW;
}

db_authorization_result_t db_authz_group_create(const char *name,
                                                const char *description,
                                                char uuid_out[CAMERA_UUID_STRING_SIZE]) {
    if (!name || name[0] == '\0' || !uuid_out) return DB_AUTHORIZATION_INVALID;
    if (strlen(name) >= AUTHZ_GROUP_NAME_MAX) return DB_AUTHORIZATION_INVALID;
    if (description && strlen(description) >= AUTHZ_GROUP_DESCRIPTION_MAX) {
        return DB_AUTHORIZATION_INVALID;
    }
    char uuid[CAMERA_UUID_STRING_SIZE];
    if (lightnvr_uuid_generate_v4(uuid) != 0) return DB_AUTHORIZATION_ERROR;

    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    if (!db || !mutex) return DB_AUTHORIZATION_ERROR;
    pthread_mutex_lock(mutex);
    if (!begin_policy_change(db)) {
        pthread_mutex_unlock(mutex);
        return DB_AUTHORIZATION_ERROR;
    }
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(
        db,
        "INSERT INTO authz_groups (uuid, name, description) VALUES (?,?,?);",
        -1, &stmt, NULL);
    if (rc == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, uuid, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, name, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 3, description ? description : "", -1,
                          SQLITE_TRANSIENT);
        rc = sqlite3_step(stmt);
    }
    if (stmt) sqlite3_finalize(stmt);
    bool committed = finish_policy_change(db, rc == SQLITE_DONE);
    pthread_mutex_unlock(mutex);
    if (!committed) {
        int constraint = (rc & 0xff) == SQLITE_CONSTRAINT;
        return constraint ? DB_AUTHORIZATION_CONFLICT : DB_AUTHORIZATION_ERROR;
    }
    safe_strcpy(uuid_out, uuid, CAMERA_UUID_STRING_SIZE, 0);
    return DB_AUTHORIZATION_OK;
}

db_authorization_result_t db_authz_group_update(const char *uuid,
                                                const char *name,
                                                const char *description) {
    if (!uuid || uuid[0] == '\0') return DB_AUTHORIZATION_INVALID;
    if (!name && !description) return DB_AUTHORIZATION_INVALID;
    if (name && (name[0] == '\0' || strlen(name) >= AUTHZ_GROUP_NAME_MAX)) {
        return DB_AUTHORIZATION_INVALID;
    }
    if (description && strlen(description) >= AUTHZ_GROUP_DESCRIPTION_MAX) {
        return DB_AUTHORIZATION_INVALID;
    }
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    if (!db || !mutex) return DB_AUTHORIZATION_ERROR;
    pthread_mutex_lock(mutex);
    if (!begin_policy_change(db)) {
        pthread_mutex_unlock(mutex);
        return DB_AUTHORIZATION_ERROR;
    }
    if (!group_exists_locked(db, uuid)) {
        sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
        pthread_mutex_unlock(mutex);
        return DB_AUTHORIZATION_NOT_FOUND;
    }
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(
        db,
        "UPDATE authz_groups SET name = COALESCE(?, name), "
        "description = COALESCE(?, description), "
        "updated_at = strftime('%s', 'now') WHERE uuid = ?;",
        -1, &stmt, NULL);
    if (rc == SQLITE_OK) {
        if (name) {
            sqlite3_bind_text(stmt, 1, name, -1, SQLITE_TRANSIENT);
        } else {
            sqlite3_bind_null(stmt, 1);
        }
        if (description) {
            sqlite3_bind_text(stmt, 2, description, -1, SQLITE_TRANSIENT);
        } else {
            sqlite3_bind_null(stmt, 2);
        }
        sqlite3_bind_text(stmt, 3, uuid, -1, SQLITE_TRANSIENT);
        rc = sqlite3_step(stmt);
    }
    if (stmt) sqlite3_finalize(stmt);
    bool committed = finish_policy_change(db, rc == SQLITE_DONE);
    pthread_mutex_unlock(mutex);
    if (!committed) {
        int constraint = (rc & 0xff) == SQLITE_CONSTRAINT;
        return constraint ? DB_AUTHORIZATION_CONFLICT : DB_AUTHORIZATION_ERROR;
    }
    return DB_AUTHORIZATION_OK;
}

db_authorization_result_t db_authz_group_delete(const char *uuid,
                                                int64_t *members_deleted,
                                                int64_t *grants_deleted) {
    if (members_deleted) *members_deleted = 0;
    if (grants_deleted) *grants_deleted = 0;
    if (!uuid || uuid[0] == '\0') return DB_AUTHORIZATION_INVALID;
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    if (!db || !mutex) return DB_AUTHORIZATION_ERROR;
    pthread_mutex_lock(mutex);
    if (!begin_policy_change(db)) {
        pthread_mutex_unlock(mutex);
        return DB_AUTHORIZATION_ERROR;
    }
    if (!group_exists_locked(db, uuid)) {
        sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
        pthread_mutex_unlock(mutex);
        return DB_AUTHORIZATION_NOT_FOUND;
    }
    int64_t members = 0, grants = 0;
    const char *statements[3] = {
        "DELETE FROM authz_group_grants WHERE group_uuid = ?1;",
        "DELETE FROM authz_group_members WHERE group_uuid = ?1;",
        "DELETE FROM authz_groups WHERE uuid = ?1;",
    };
    int rc = SQLITE_DONE;
    for (int i = 0; i < 3 && rc == SQLITE_DONE; i++) {
        sqlite3_stmt *stmt = NULL;
        int prepare_rc = sqlite3_prepare_v2(db, statements[i], -1, &stmt, NULL);
        if (prepare_rc != SQLITE_OK) {
            rc = prepare_rc;
            break;
        }
        sqlite3_bind_text(stmt, 1, uuid, -1, SQLITE_TRANSIENT);
        rc = sqlite3_step(stmt);
        if (i == 0) grants = sqlite3_changes(db);
        if (i == 1) members = sqlite3_changes(db);
        sqlite3_finalize(stmt);
    }
    bool committed = finish_policy_change(db, rc == SQLITE_DONE);
    pthread_mutex_unlock(mutex);
    if (!committed) return DB_AUTHORIZATION_ERROR;
    if (members_deleted) *members_deleted = members;
    if (grants_deleted) *grants_deleted = grants;
    return DB_AUTHORIZATION_OK;
}

db_authorization_result_t db_authz_group_members_list(
    const char *group_uuid, authz_group_member_t **members, int *count) {
    if (!group_uuid || group_uuid[0] == '\0' || !members || !count) {
        return DB_AUTHORIZATION_INVALID;
    }
    *members = NULL;
    *count = 0;
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    if (!db || !mutex) return DB_AUTHORIZATION_ERROR;
    pthread_mutex_lock(mutex);
    if (!group_exists_locked(db, group_uuid)) {
        pthread_mutex_unlock(mutex);
        return DB_AUTHORIZATION_NOT_FOUND;
    }
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(
        db,
        "SELECT m.user_id, u.username, m.created_at "
        "FROM authz_group_members m JOIN users u ON u.id = m.user_id "
        "WHERE m.group_uuid = ? ORDER BY u.username COLLATE NOCASE;",
        -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        pthread_mutex_unlock(mutex);
        return DB_AUTHORIZATION_ERROR;
    }
    sqlite3_bind_text(stmt, 1, group_uuid, -1, SQLITE_TRANSIENT);
    int capacity = 8, count_local = 0;
    authz_group_member_t *loaded = calloc((size_t)capacity, sizeof(*loaded));
    if (!loaded) {
        sqlite3_finalize(stmt);
        pthread_mutex_unlock(mutex);
        return DB_AUTHORIZATION_ERROR;
    }
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        if (count_local == capacity) {
            capacity *= 2;
            authz_group_member_t *resized =
                realloc(loaded, (size_t)capacity * sizeof(*loaded));
            if (!resized) {
                free(loaded);
                sqlite3_finalize(stmt);
                pthread_mutex_unlock(mutex);
                return DB_AUTHORIZATION_ERROR;
            }
            memset(resized + count_local, 0,
                   (size_t)(capacity - count_local) * sizeof(*loaded));
            loaded = resized;
        }
        authz_group_member_t *member = &loaded[count_local++];
        member->user_id = sqlite3_column_int64(stmt, 0);
        copy_text(member->username, sizeof(member->username), stmt, 1);
        member->added_at = sqlite3_column_int64(stmt, 2);
    }
    sqlite3_finalize(stmt);
    pthread_mutex_unlock(mutex);
    if (rc != SQLITE_DONE) {
        free(loaded);
        return DB_AUTHORIZATION_ERROR;
    }
    *members = loaded;
    *count = count_local;
    return DB_AUTHORIZATION_OK;
}

db_authorization_result_t db_authz_group_member_add(const char *group_uuid,
                                                    int64_t user_id) {
    if (!group_uuid || group_uuid[0] == '\0' || user_id <= 0) {
        return DB_AUTHORIZATION_INVALID;
    }
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    if (!db || !mutex) return DB_AUTHORIZATION_ERROR;
    pthread_mutex_lock(mutex);
    if (!begin_policy_change(db)) {
        pthread_mutex_unlock(mutex);
        return DB_AUTHORIZATION_ERROR;
    }
    if (!group_exists_locked(db, group_uuid)) {
        sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
        pthread_mutex_unlock(mutex);
        return DB_AUTHORIZATION_NOT_FOUND;
    }
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db, "SELECT 1 FROM users WHERE id = ?;",
                                -1, &stmt, NULL);
    if (rc == SQLITE_OK) {
        sqlite3_bind_int64(stmt, 1, user_id);
        rc = sqlite3_step(stmt);
    }
    if (stmt) sqlite3_finalize(stmt);
    if (rc != SQLITE_ROW) {
        sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
        pthread_mutex_unlock(mutex);
        return DB_AUTHORIZATION_NOT_FOUND;
    }
    stmt = NULL;
    rc = sqlite3_prepare_v2(
        db,
        "INSERT INTO authz_group_members (group_uuid, user_id) VALUES (?, ?);",
        -1, &stmt, NULL);
    if (rc == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, group_uuid, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int64(stmt, 2, user_id);
        rc = sqlite3_step(stmt);
    }
    if (stmt) sqlite3_finalize(stmt);
    bool constraint = (rc & 0xff) == SQLITE_CONSTRAINT;
    if (constraint) {
        sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
        pthread_mutex_unlock(mutex);
        return DB_AUTHORIZATION_CONFLICT;
    }
    bool committed = finish_policy_change(db, rc == SQLITE_DONE);
    pthread_mutex_unlock(mutex);
    if (!committed) {
        int constraint = (rc & 0xff) == SQLITE_CONSTRAINT;
        return constraint ? DB_AUTHORIZATION_CONFLICT : DB_AUTHORIZATION_ERROR;
    }
    return DB_AUTHORIZATION_OK;
}

db_authorization_result_t db_authz_group_member_remove(
    const char *group_uuid, int64_t user_id) {
    if (!group_uuid || group_uuid[0] == '\0' || user_id <= 0) {
        return DB_AUTHORIZATION_INVALID;
    }
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    if (!db || !mutex) return DB_AUTHORIZATION_ERROR;
    pthread_mutex_lock(mutex);
    if (!begin_policy_change(db)) {
        pthread_mutex_unlock(mutex);
        return DB_AUTHORIZATION_ERROR;
    }
    if (!group_exists_locked(db, group_uuid)) {
        sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
        pthread_mutex_unlock(mutex);
        return DB_AUTHORIZATION_NOT_FOUND;
    }
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(
        db, "DELETE FROM authz_group_members WHERE group_uuid = ? AND user_id = ?;",
        -1, &stmt, NULL);
    if (rc == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, group_uuid, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int64(stmt, 2, user_id);
        rc = sqlite3_step(stmt);
    }
    int deleted = (rc == SQLITE_DONE) ? sqlite3_changes(db) : 0;
    if (stmt) sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE || deleted == 0) {
        sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
        pthread_mutex_unlock(mutex);
        return rc == SQLITE_DONE ? DB_AUTHORIZATION_NOT_FOUND
                                 : DB_AUTHORIZATION_ERROR;
    }
    bool committed = finish_policy_change(db, true);
    pthread_mutex_unlock(mutex);
    return committed ? DB_AUTHORIZATION_OK : DB_AUTHORIZATION_ERROR;
}

static const char *const GRANT_SELECT =
    "SELECT gg.uuid, gg.group_uuid, gg.role_uuid, "
    "COALESCE(r.name, ''), gg.scope_type, "
    "CASE WHEN gg.scope_type = 'selector' THEN gg.selector_json ELSE '' END, "
    "COALESCE(gg.collection_uuid, ''), "
    "COALESCE(gg.not_before, ''), COALESCE(gg.not_after, ''), "
    "COALESCE(gg.schedule_json, ''), "
    "gg.enabled, gg.created_at, gg.updated_at "
    "FROM authz_group_grants gg LEFT JOIN authz_roles r ON r.uuid = gg.role_uuid ";

static bool grant_row(sqlite3_stmt *stmt, authz_group_grant_t *grant) {
    memset(grant, 0, sizeof(*grant));
    copy_text(grant->uuid, sizeof(grant->uuid), stmt, 0);
    copy_text(grant->group_uuid, sizeof(grant->group_uuid), stmt, 1);
    copy_text(grant->role_uuid, sizeof(grant->role_uuid), stmt, 2);
    copy_text(grant->role_name, sizeof(grant->role_name), stmt, 3);
    copy_text(grant->scope_type, sizeof(grant->scope_type), stmt, 4);
    copy_text(grant->selector_json, sizeof(grant->selector_json), stmt, 5);
    copy_text(grant->collection_uuid, sizeof(grant->collection_uuid), stmt, 6);
    copy_text(grant->not_before, sizeof(grant->not_before), stmt, 7);
    copy_text(grant->not_after, sizeof(grant->not_after), stmt, 8);
    copy_text(grant->schedule_json, sizeof(grant->schedule_json), stmt, 9);
    grant->enabled = sqlite3_column_int(stmt, 10) != 0;
    grant->created_at = sqlite3_column_int64(stmt, 11);
    grant->updated_at = sqlite3_column_int64(stmt, 12);
    return grant->uuid[0] != '\0';
}

db_authorization_result_t db_authz_group_grants_list(
    const char *group_uuid, authz_group_grant_t **grants, int *grant_count) {
    if (!group_uuid || group_uuid[0] == '\0' || !grants || !grant_count) {
        return DB_AUTHORIZATION_INVALID;
    }
    *grants = NULL;
    *grant_count = 0;
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    if (!db || !mutex) return DB_AUTHORIZATION_ERROR;
    pthread_mutex_lock(mutex);
    if (!group_exists_locked(db, group_uuid)) {
        pthread_mutex_unlock(mutex);
        return DB_AUTHORIZATION_NOT_FOUND;
    }
    char sql[1024];
    snprintf(sql, sizeof(sql), "%s WHERE gg.group_uuid = ? ORDER BY gg.created_at, gg.uuid;",
             GRANT_SELECT);
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        pthread_mutex_unlock(mutex);
        return DB_AUTHORIZATION_ERROR;
    }
    sqlite3_bind_text(stmt, 1, group_uuid, -1, SQLITE_TRANSIENT);
    int capacity = 8, count = 0;
    authz_group_grant_t *loaded = calloc((size_t)capacity, sizeof(*loaded));
    if (!loaded) {
        sqlite3_finalize(stmt);
        pthread_mutex_unlock(mutex);
        return DB_AUTHORIZATION_ERROR;
    }
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        if (count == capacity) {
            capacity *= 2;
            authz_group_grant_t *resized =
                realloc(loaded, (size_t)capacity * sizeof(*loaded));
            if (!resized) {
                free(loaded);
                sqlite3_finalize(stmt);
                pthread_mutex_unlock(mutex);
                return DB_AUTHORIZATION_ERROR;
            }
            memset(resized + count, 0,
                   (size_t)(capacity - count) * sizeof(*loaded));
            loaded = resized;
        }
        if (!grant_row(stmt, &loaded[count])) {
            free(loaded);
            sqlite3_finalize(stmt);
            pthread_mutex_unlock(mutex);
            return DB_AUTHORIZATION_ERROR;
        }
        count++;
    }
    sqlite3_finalize(stmt);
    pthread_mutex_unlock(mutex);
    if (rc != SQLITE_DONE) {
        free(loaded);
        return DB_AUTHORIZATION_ERROR;
    }
    *grants = loaded;
    *grant_count = count;
    return DB_AUTHORIZATION_OK;
}

db_authorization_result_t db_authz_group_grant_create(
    const char *group_uuid, const authz_expiry_grant_input_t *input,
    char uuid_out[CAMERA_UUID_STRING_SIZE]) {
    if (!group_uuid || group_uuid[0] == '\0' || !input ||
        grant_input_error(input) != 0 || !uuid_out) {
        return DB_AUTHORIZATION_INVALID;
    }
    const authorization_grant_input_t *base = &input->grant;
    char uuid[CAMERA_UUID_STRING_SIZE];
    if (lightnvr_uuid_generate_v4(uuid) != 0) return DB_AUTHORIZATION_ERROR;

    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    if (!db || !mutex) return DB_AUTHORIZATION_ERROR;
    pthread_mutex_lock(mutex);
    if (!begin_policy_change(db)) {
        pthread_mutex_unlock(mutex);
        return DB_AUTHORIZATION_ERROR;
    }
    if (!group_exists_locked(db, group_uuid)) {
        sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
        pthread_mutex_unlock(mutex);
        return DB_AUTHORIZATION_NOT_FOUND;
    }
    if (!role_exists_locked(db, base->role_uuid)) {
        sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
        pthread_mutex_unlock(mutex);
        return DB_AUTHORIZATION_INVALID;
    }
    if (strcmp(base->scope_type, "collection") == 0 &&
        !shared_collection_exists_locked(db, base->collection_uuid)) {
        sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
        pthread_mutex_unlock(mutex);
        return DB_AUTHORIZATION_INVALID;
    }
    /* The group table stores a '{}' sentinel where user grants store NULL. */
    const char *selector = strcmp(base->scope_type, "selector") == 0
        ? base->selector_json : "{}";
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(
        db,
        "INSERT INTO authz_group_grants "
        "(uuid, group_uuid, role_uuid, scope_type, selector_json, "
        " collection_uuid, not_before, not_after, schedule_json) "
        "VALUES (?,?,?,?,?,?,?,?,?);",
        -1, &stmt, NULL);
    if (rc == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, uuid, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, group_uuid, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 3, base->role_uuid, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 4, base->scope_type, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 5, selector, -1, SQLITE_TRANSIENT);
        if (strcmp(base->scope_type, "collection") == 0) {
            sqlite3_bind_text(stmt, 6, base->collection_uuid, -1,
                              SQLITE_TRANSIENT);
        } else {
            sqlite3_bind_null(stmt, 6);
        }
        bind_optional_text(stmt, 7, input->not_before);
        bind_optional_text(stmt, 8, input->not_after);
        bind_optional_text(stmt, 9, input->schedule_json);
        rc = sqlite3_step(stmt);
    }
    if (stmt) sqlite3_finalize(stmt);
    bool committed = finish_policy_change(db, rc == SQLITE_DONE);
    pthread_mutex_unlock(mutex);
    if (!committed) {
        int constraint = (rc & 0xff) == SQLITE_CONSTRAINT;
        return constraint ? DB_AUTHORIZATION_CONFLICT : DB_AUTHORIZATION_ERROR;
    }
    safe_strcpy(uuid_out, uuid, CAMERA_UUID_STRING_SIZE, 0);
    return DB_AUTHORIZATION_OK;
}

db_authorization_result_t db_authz_group_grant_delete(
    const char *group_uuid, const char *grant_uuid) {
    if (!group_uuid || group_uuid[0] == '\0' || !grant_uuid ||
        grant_uuid[0] == '\0') {
        return DB_AUTHORIZATION_INVALID;
    }
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    if (!db || !mutex) return DB_AUTHORIZATION_ERROR;
    pthread_mutex_lock(mutex);
    if (!begin_policy_change(db)) {
        pthread_mutex_unlock(mutex);
        return DB_AUTHORIZATION_ERROR;
    }
    if (!group_exists_locked(db, group_uuid)) {
        sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
        pthread_mutex_unlock(mutex);
        return DB_AUTHORIZATION_NOT_FOUND;
    }
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(
        db,
        "DELETE FROM authz_group_grants WHERE group_uuid = ? AND uuid = ?;",
        -1, &stmt, NULL);
    if (rc == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, group_uuid, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, grant_uuid, -1, SQLITE_TRANSIENT);
        rc = sqlite3_step(stmt);
    }
    int deleted = (rc == SQLITE_DONE) ? sqlite3_changes(db) : 0;
    if (stmt) sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE || deleted == 0) {
        sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
        pthread_mutex_unlock(mutex);
        return rc == SQLITE_DONE ? DB_AUTHORIZATION_NOT_FOUND
                                 : DB_AUTHORIZATION_ERROR;
    }
    bool committed = finish_policy_change(db, true);
    pthread_mutex_unlock(mutex);
    return committed ? DB_AUTHORIZATION_OK : DB_AUTHORIZATION_ERROR;
}

/*
 * Replicates db_authorization_replace_user_policy with the expiry columns
 * persisted. The original function lives in db_authorization.c (shared,
 * off-limits) and binds a fixed column list; keeping this path here keeps
 * the expiry window inside the same transaction that replaces the grants.
 */
db_authorization_result_t db_authz_replace_user_policy_with_expiry(
    int64_t user_id, const char *mode,
    const authz_expiry_grant_input_t *grants, int grant_count,
    int64_t expected_version, int64_t *new_version) {
    if (!mode || !new_version || user_id <= 0 || expected_version < 1 ||
        grant_count < 0 || grant_count > AUTHORIZATION_MAX_USER_GRANTS ||
        (grant_count > 0 && !grants) ||
        (strcmp(mode, "legacy") != 0 && strcmp(mode, "policy") != 0)) {
        return DB_AUTHORIZATION_INVALID;
    }
    *new_version = 0;
    for (int i = 0; i < grant_count; i++) {
        if (grant_input_error(&grants[i]) != 0 ||
            grant_inputs_duplicate(grants, i)) {
            return DB_AUTHORIZATION_INVALID;
        }
    }
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    if (!db || !mutex) return DB_AUTHORIZATION_ERROR;
    pthread_mutex_lock(mutex);
    if (!begin_policy_change(db)) {
        pthread_mutex_unlock(mutex);
        return DB_AUTHORIZATION_ERROR;
    }
    int64_t current_version = 0;
    if (!policy_version_locked(db, &current_version)) {
        sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
        pthread_mutex_unlock(mutex);
        return DB_AUTHORIZATION_ERROR;
    }
    if (current_version != expected_version) {
        sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
        pthread_mutex_unlock(mutex);
        return current_version < 0 ? DB_AUTHORIZATION_ERROR
                                   : DB_AUTHORIZATION_STALE;
    }
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db, "SELECT 1 FROM users WHERE id=?;", -1,
                                &stmt, NULL);
    if (rc == SQLITE_OK) {
        sqlite3_bind_int64(stmt, 1, user_id);
        rc = sqlite3_step(stmt);
    }
    if (stmt) sqlite3_finalize(stmt);
    stmt = NULL;
    if (rc == SQLITE_DONE) {
        sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
        pthread_mutex_unlock(mutex);
        return DB_AUTHORIZATION_NOT_FOUND;
    }
    if (rc != SQLITE_ROW) {
        sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
        pthread_mutex_unlock(mutex);
        return DB_AUTHORIZATION_ERROR;
    }
    for (int i = 0; i < grant_count; i++) {
        if (!role_exists_locked(db, grants[i].grant.role_uuid)) {
            sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
            pthread_mutex_unlock(mutex);
            return DB_AUTHORIZATION_INVALID;
        }
        if (strcmp(grants[i].grant.scope_type, "collection") == 0 &&
            !shared_collection_exists_locked(db, grants[i].grant.collection_uuid)) {
            sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
            pthread_mutex_unlock(mutex);
            return DB_AUTHORIZATION_INVALID;
        }
    }
    rc = sqlite3_prepare_v2(db, "DELETE FROM authz_grants WHERE user_id=?;",
                            -1, &stmt, NULL);
    if (rc == SQLITE_OK) {
        sqlite3_bind_int64(stmt, 1, user_id);
        rc = sqlite3_step(stmt);
    }
    if (stmt) sqlite3_finalize(stmt);
    stmt = NULL;
    const char *insert_sql =
        "INSERT INTO authz_grants "
        "(uuid,user_id,role_uuid,scope_type,selector_json,collection_uuid,"
        " not_before,not_after,schedule_json) "
        "VALUES ("
        "lower(hex(randomblob(4)) || '-' || hex(randomblob(2)) || '-4' || "
        "substr(hex(randomblob(2)),2) || '-' || "
        "substr('89ab',(abs(random()) % 4) + 1,1) || "
        "substr(hex(randomblob(2)),2) || '-' || hex(randomblob(6))),"
        "?,?,?,?,?,?,?,?);";
    for (int i = 0; i < grant_count && rc == SQLITE_DONE; i++) {
        const authorization_grant_input_t *grant = &grants[i].grant;
        rc = sqlite3_prepare_v2(db, insert_sql, -1, &stmt, NULL);
        if (rc == SQLITE_OK) {
            sqlite3_bind_int64(stmt, 1, user_id);
            sqlite3_bind_text(stmt, 2, grant->role_uuid, -1,
                              SQLITE_TRANSIENT);
            sqlite3_bind_text(stmt, 3, grant->scope_type, -1,
                              SQLITE_TRANSIENT);
            if (grant->selector_json[0]) {
                sqlite3_bind_text(stmt, 4, grant->selector_json, -1,
                                  SQLITE_TRANSIENT);
            } else {
                sqlite3_bind_null(stmt, 4);
            }
            if (grant->collection_uuid[0]) {
                sqlite3_bind_text(stmt, 5, grant->collection_uuid, -1,
                                  SQLITE_TRANSIENT);
            } else {
                sqlite3_bind_null(stmt, 5);
            }
            bind_optional_text(stmt, 6, grants[i].not_before);
            bind_optional_text(stmt, 7, grants[i].not_after);
            bind_optional_text(stmt, 8, grants[i].schedule_json);
            rc = sqlite3_step(stmt);
        }
        if (stmt) sqlite3_finalize(stmt);
        stmt = NULL;
    }
    if (rc == SQLITE_DONE) {
        rc = sqlite3_prepare_v2(
            db, "UPDATE users SET authorization_mode=?,updated_at="
                "strftime('%s','now') WHERE id=?;",
            -1, &stmt, NULL);
        if (rc == SQLITE_OK) {
            sqlite3_bind_text(stmt, 1, mode, -1, SQLITE_TRANSIENT);
            sqlite3_bind_int64(stmt, 2, user_id);
            rc = sqlite3_step(stmt);
        }
        if (stmt) sqlite3_finalize(stmt);
    }
    bool committed = finish_policy_change(db, rc == SQLITE_DONE);
    if (committed) *new_version = current_version + 1;
    pthread_mutex_unlock(mutex);
    return committed ? DB_AUTHORIZATION_OK : DB_AUTHORIZATION_ERROR;
}
