-- Grant expiry, recurring schedules, and group-based grants for the
-- action-based authorization policy.
--
-- Timestamps on this file mix two styles, matching what the authz tables
-- already use: created_at/updated_at are Unix seconds (INTEGER), while the
-- new not_before/not_after columns are ISO-8601 UTC strings (TEXT) so they
-- can be compared lexicographically. schedule_json carries the same shape as
-- event-route schedules: {"version":1,"timezone":"<IANA name>","windows":[{"days":[0-6],"start":"HH:MM","end":"HH:MM"}]}.
-- NULL not_before/not_after/schedule_json means unbounded / always active.

-- migrate:up

ALTER TABLE authz_grants ADD COLUMN not_before TEXT;
ALTER TABLE authz_grants ADD COLUMN not_after TEXT;
ALTER TABLE authz_grants ADD COLUMN schedule_json TEXT;

CREATE TABLE authz_groups (
    uuid TEXT PRIMARY KEY,
    name TEXT NOT NULL UNIQUE,
    description TEXT NOT NULL DEFAULT '',
    created_at INTEGER NOT NULL DEFAULT (strftime('%s', 'now')),
    updated_at INTEGER NOT NULL DEFAULT (strftime('%s', 'now'))
);

CREATE TABLE authz_group_members (
    group_uuid TEXT NOT NULL REFERENCES authz_groups(uuid) ON DELETE CASCADE,
    user_id INTEGER NOT NULL REFERENCES users(id) ON DELETE CASCADE,
    created_at INTEGER NOT NULL DEFAULT (strftime('%s', 'now')),
    UNIQUE (group_uuid, user_id)
);

CREATE INDEX idx_authz_group_members_user
ON authz_group_members(user_id);

-- Mirrors authz_grants (post-0053) minus user_id, with a group instead of a
-- user, plus the expiry/schedule columns. selector_json is NOT NULL so the
-- composite primary key is well-defined, '{}' is the sentinel for grants that
-- carry no selector document ('all' and 'collection' scopes). The PK forbids
-- two identical selector documents for the same group/role/scope triple.
CREATE TABLE authz_group_grants (
    group_uuid TEXT NOT NULL REFERENCES authz_groups(uuid) ON DELETE CASCADE,
    role_uuid TEXT NOT NULL REFERENCES authz_roles(uuid) ON DELETE RESTRICT,
    scope_type TEXT NOT NULL DEFAULT 'all'
        CHECK (scope_type IN ('all', 'selector', 'collection')),
    selector_json TEXT NOT NULL DEFAULT '{}',
    collection_uuid TEXT
        REFERENCES camera_collections(uuid) ON DELETE RESTRICT,
    enabled INTEGER NOT NULL DEFAULT 1,
    not_before TEXT,
    not_after TEXT,
    schedule_json TEXT,
    created_at INTEGER NOT NULL DEFAULT (strftime('%s', 'now')),
    updated_at INTEGER NOT NULL DEFAULT (strftime('%s', 'now')),
    CHECK (
        (scope_type = 'all' AND selector_json = '{}' AND collection_uuid IS NULL) OR
        (scope_type = 'selector' AND selector_json <> '{}' AND collection_uuid IS NULL) OR
        (scope_type = 'collection' AND selector_json = '{}' AND collection_uuid IS NOT NULL)
    ),
    PRIMARY KEY (group_uuid, role_uuid, scope_type, selector_json)
);

CREATE INDEX idx_authz_group_grants_role
ON authz_group_grants(role_uuid);

-- migrate:down

DROP TABLE IF EXISTS authz_group_grants;
DROP TABLE IF EXISTS authz_group_members;
DROP TABLE IF EXISTS authz_groups;
ALTER TABLE authz_grants DROP COLUMN schedule_json;
ALTER TABLE authz_grants DROP COLUMN not_after;
ALTER TABLE authz_grants DROP COLUMN not_before;
SELECT 1;
