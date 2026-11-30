-- Keep migration cleanup identity and multipart abort intent in the durable
-- deletion ledger after the recording and migration job are removed.

-- migrate:up

ALTER TABLE storage_deletion_objects ADD COLUMN deletion_kind TEXT NOT NULL DEFAULT 'ordinary'
    CHECK (deletion_kind IN ('ordinary','verified_source','abort_upload'));
ALTER TABLE storage_deletion_objects ADD COLUMN migration_job_uuid TEXT NOT NULL DEFAULT '';
ALTER TABLE storage_deletion_objects ADD COLUMN source_checksum TEXT NOT NULL DEFAULT '';
ALTER TABLE storage_deletion_objects ADD COLUMN source_identity_known INTEGER NOT NULL DEFAULT 0;
ALTER TABLE storage_deletion_objects ADD COLUMN source_dev INTEGER NOT NULL DEFAULT 0;
ALTER TABLE storage_deletion_objects ADD COLUMN source_ino INTEGER NOT NULL DEFAULT 0;
ALTER TABLE storage_deletion_objects ADD COLUMN source_ctime_sec INTEGER NOT NULL DEFAULT 0;
ALTER TABLE storage_deletion_objects ADD COLUMN source_ctime_nsec INTEGER NOT NULL DEFAULT 0;

-- migrate:down

ALTER TABLE storage_deletion_objects DROP COLUMN source_ctime_nsec;
ALTER TABLE storage_deletion_objects DROP COLUMN source_ctime_sec;
ALTER TABLE storage_deletion_objects DROP COLUMN source_ino;
ALTER TABLE storage_deletion_objects DROP COLUMN source_dev;
ALTER TABLE storage_deletion_objects DROP COLUMN source_identity_known;
ALTER TABLE storage_deletion_objects DROP COLUMN source_checksum;
ALTER TABLE storage_deletion_objects DROP COLUMN migration_job_uuid;
ALTER TABLE storage_deletion_objects DROP COLUMN deletion_kind;
