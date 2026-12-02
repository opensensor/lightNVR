-- Continue bounded legacy staging recovery across attempts.

-- migrate:up

ALTER TABLE storage_migration_jobs
    ADD COLUMN legacy_staging_scan_cursor TEXT NOT NULL DEFAULT '';

-- migrate:down

ALTER TABLE storage_migration_jobs DROP COLUMN legacy_staging_scan_cursor;
