-- Persist the source object validator before committing a move. Cleanup only
-- deletes that object when the server still reports the same ETag.
-- migrate:up
ALTER TABLE storage_migration_jobs ADD COLUMN source_etag TEXT NOT NULL DEFAULT '';
ALTER TABLE storage_migration_jobs ADD COLUMN staging_path TEXT NOT NULL DEFAULT '';
ALTER TABLE storage_migration_jobs ADD COLUMN staging_dev INTEGER NOT NULL DEFAULT 0;
ALTER TABLE storage_migration_jobs ADD COLUMN staging_ino INTEGER NOT NULL DEFAULT 0;
ALTER TABLE storage_deletion_objects ADD COLUMN source_etag TEXT NOT NULL DEFAULT '';

-- migrate:down
ALTER TABLE storage_deletion_objects DROP COLUMN source_etag;
ALTER TABLE storage_migration_jobs DROP COLUMN staging_ino;
ALTER TABLE storage_migration_jobs DROP COLUMN staging_dev;
ALTER TABLE storage_migration_jobs DROP COLUMN staging_path;
ALTER TABLE storage_migration_jobs DROP COLUMN source_etag;
