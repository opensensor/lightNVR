-- Group grants were created without a stable identifier (the composite
-- primary key was the only identity). The groups API needs to address a
-- single grant for deletion, so add a uuid and backfill existing rows.

-- migrate:up

ALTER TABLE authz_group_grants ADD COLUMN uuid TEXT;
UPDATE authz_group_grants
SET uuid = lower(hex(randomblob(4)) || '-' || hex(randomblob(2)) || '-4' ||
                 substr(hex(randomblob(2)), 2) || '-' ||
                 substr('89ab', (abs(random()) % 4) + 1, 1) ||
                 substr(hex(randomblob(2)), 2) || '-' ||
                 hex(randomblob(6)))
WHERE uuid IS NULL;
CREATE UNIQUE INDEX idx_authz_group_grants_uuid ON authz_group_grants(uuid);

-- migrate:down

DROP INDEX IF EXISTS idx_authz_group_grants_uuid;
ALTER TABLE authz_group_grants DROP COLUMN uuid;
SELECT 1;
