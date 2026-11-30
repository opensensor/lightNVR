-- Persist the source inode captured before a move so cleanup after restart
-- cannot remove a replacement recording with identical bytes.

-- migrate:up

ALTER TABLE storage_migration_jobs ADD COLUMN source_identity_known INTEGER NOT NULL DEFAULT 0;
ALTER TABLE storage_migration_jobs ADD COLUMN source_dev INTEGER NOT NULL DEFAULT 0;
ALTER TABLE storage_migration_jobs ADD COLUMN source_ino INTEGER NOT NULL DEFAULT 0;
ALTER TABLE storage_migration_jobs ADD COLUMN source_ctime_sec INTEGER NOT NULL DEFAULT 0;
ALTER TABLE storage_migration_jobs ADD COLUMN source_ctime_nsec INTEGER NOT NULL DEFAULT 0;

-- migrate:down

ALTER TABLE storage_migration_jobs DROP COLUMN source_ctime_nsec;
ALTER TABLE storage_migration_jobs DROP COLUMN source_ctime_sec;
ALTER TABLE storage_migration_jobs DROP COLUMN source_ino;
ALTER TABLE storage_migration_jobs DROP COLUMN source_dev;
ALTER TABLE storage_migration_jobs DROP COLUMN source_identity_known;
