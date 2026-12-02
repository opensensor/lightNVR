-- Retain the verified filesystem destination identity across cleanup retries.

-- migrate:up

ALTER TABLE storage_migration_jobs ADD COLUMN destination_identity_known INTEGER NOT NULL DEFAULT 0;
ALTER TABLE storage_migration_jobs ADD COLUMN destination_dev INTEGER NOT NULL DEFAULT 0;
ALTER TABLE storage_migration_jobs ADD COLUMN destination_ino INTEGER NOT NULL DEFAULT 0;
ALTER TABLE storage_migration_jobs ADD COLUMN destination_ctime_sec INTEGER NOT NULL DEFAULT 0;
ALTER TABLE storage_migration_jobs ADD COLUMN destination_ctime_nsec INTEGER NOT NULL DEFAULT 0;

-- migrate:down

ALTER TABLE storage_migration_jobs DROP COLUMN destination_ctime_nsec;
ALTER TABLE storage_migration_jobs DROP COLUMN destination_ctime_sec;
ALTER TABLE storage_migration_jobs DROP COLUMN destination_ino;
ALTER TABLE storage_migration_jobs DROP COLUMN destination_dev;
ALTER TABLE storage_migration_jobs DROP COLUMN destination_identity_known;
