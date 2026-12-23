# Quick Reference: Recording Retention API

This is a condensed guide to retention, protection, and batch deletion. The
canonical request/response contract is
[docs/api/openapi.json](api/openapi.json); [`API.md`](API.md) is the narrative
guide.

## Database and Retention Functions

```c
// Per-stream retention configuration (src/database/db_streams.c)
typedef struct {
    int retention_days;              // -1 global, 0 disables age expiry, >0 days
    int detection_retention_days;    // -1 global, 0 disables age expiry, >0 days
    uint64_t max_storage_mb;         // Storage quota in MB (0 = unlimited)
} stream_retention_config_t;

int get_stream_retention_config(const char *stream_name,
                                stream_retention_config_t *config);
int set_stream_retention_config(const char *stream_name,
                                const stream_retention_config_t *config);
uint64_t get_stream_storage_usage_db(const char *stream_name);

// Recording protection and overrides (src/database/db_recordings.c)
int set_recording_protected(uint64_t id, bool protected);
int set_recording_retention_override(uint64_t id, int days);
int get_protected_recordings_count(const char *stream_name);
int get_protected_recordings_count_for_cameras(const char *const *camera_uuids,
                                               int camera_count);

// Policy execution (src/storage/storage_manager.c)
int apply_retention_policy(void);
```

## REST API Endpoints

Retention and protection writes require camera configuration or evidence
protection authority as documented in the OpenAPI permissions metadata.

### Stream Retention Configuration

#### Read Stream Retention Settings

```http
GET /api/streams/{name}/retention
```

Response `200 OK`:

```json
{
  "stream_name": "camera1",
  "retention_days": 30,
  "detection_retention_days": 90,
  "max_storage_mb": 10240
}
```

#### Update Stream Retention Settings

```http
PUT /api/streams/{name}/retention
Content-Type: application/json

{
  "retention_days": 30,
  "detection_retention_days": 90,
  "max_storage_mb": 10240
}
```

Fields are optional and omitted fields keep their current value. Response
`200 OK`:

```json
{
  "stream_name": "camera1",
  "retention_days": 30,
  "detection_retention_days": 90,
  "max_storage_mb": 10240,
  "message": "Retention config updated successfully"
}
```

`-1` inherits the live global setting, `0` disables age-based expiry, and a
positive number up to `365` sets a per-stream day limit. `max_storage_mb` must
be a nonnegative integer.

### Recording Protection and Retention

#### Protect or Unprotect a Recording

```http
PUT /api/recordings/{recording_id}/protect
Content-Type: application/json

{
  "protected": true
}
```

Response `200 OK`:

```json
{
  "id": 123,
  "protected": true,
  "message": "Recording protected"
}
```

Protected recordings are exempt from ordinary retention deletion.

#### Set or Clear a Recording Retention Override

```http
PUT /api/recordings/{recording_id}/retention
Content-Type: application/json

{
  "retention_days": 365
}
```

Response `200 OK`:

```json
{
  "id": 123,
  "retention_days": 365,
  "message": "Custom retention set"
}
```

A negative `retention_days` clears the override. Set it to `0` to disable
age-based expiry for this recording, or use a positive number of days.

**Quota cleanup can still delete an unprotected recording**, even with a zero
or unexpired override. To keep a recording through quota cleanup, set
`protected` to `true` using the protection endpoint above.

#### Count Protected Recordings

```http
GET /api/recordings/protected?stream=camera1
```

`stream` is optional; without it the count covers every camera visible to the
caller's replay scope. Response `200 OK`:

```json
{
  "protected_count": 5,
  "stream_name": "camera1"
}
```

To list protected recording rows rather than count them:

```http
GET /api/recordings?protected=1&stream=camera1&page=1&limit=20
```

Response `200 OK` has a `recordings` array and a `pagination` object
(`page`, `pages`, `total`, `limit`).

### Batch Delete

#### Create a Recording Deletion Job

```http
POST /api/recordings/batch-delete
Content-Type: application/json
```

Either a fixed ID list or a filter is accepted:

```json
{"ids": [123, 456]}
```

```json
{
  "filter": {
    "stream": "camera1",
    "start": "2026-01-01T00:00:00Z",
    "end": "2026-01-02T00:00:00Z",
    "detection": 0,
    "protected": 0,
    "capture_method": "scheduled"
  }
}
```

Filter fields include `stream_name` or `stream`, `collection_uuid`, UTC `start`
and `end`, `detection` (`-1`, `0`, `1`), `detection_label`, `tag`,
`capture_method`, and `protected` (`-1`, `0`, `1`). Invalid types, duplicate
fields, or invalid date bounds return `400` before job creation. Filter jobs
capture the caller's authorized camera scope before dispatch; fixed-ID batches
reject forbidden members before creating a job.

Response `202 Accepted`:

```json
{
  "job_id": "…",
  "status": "started"
}
```

#### Read Deletion Progress

```http
GET /api/recordings/batch-delete/progress/{job_id}
```

Response `200 OK`:

```json
{
  "job_id": "…",
  "status": "running",
  "total": 45,
  "current": 12,
  "succeeded": 9,
  "pending_deletions": 3,
  "failed": 0,
  "status_message": "Deleting recordings…",
  "complete": false
}
```

`status` is `pending`, `running`, `complete`, `error`, or `unknown`. `complete`
is true for both terminal `complete` and `error` states; a complete job can have
failed members or queued deletions. An optional `error_message` is included on
error. Job lookup requires the exact creator and, for scoped-token jobs, the
exact token; unrelated callers receive `404`. There is no cancel endpoint.

## SQL Queries

The implementation keeps `deletion_pending` and storage policy constraints in
its candidate queries. Representative age-retention selection:

```sql
SELECT id, stream_name, file_path, start_time, end_time, size_bytes
FROM recordings
WHERE stream_name = ?
  AND protected = 0
  AND deletion_pending = 0
  AND is_complete = 1
  AND NOT EXISTS (
    SELECT 1 FROM storage_recording_policies p
    WHERE p.recording_id = recordings.id
      AND p.minimum_retention_days > 0
      AND start_time >= strftime('%s','now') - p.minimum_retention_days * 86400
  )
  AND ((trigger_type != 'detection' AND ? > 0 AND start_time < ?)
    OR (trigger_type = 'detection' AND ? > 0 AND start_time < ?))
  AND (retention_override_days IS NULL
    OR retention_override_days < 0
    OR (retention_override_days > 0
        AND start_time < strftime('%s','now') - retention_override_days * 86400))
ORDER BY CASE WHEN trigger_type = 'detection' THEN 1 ELSE 0 END ASC,
         start_time ASC
LIMIT ?;
```

This age-based query excludes protected recordings and zero-day overrides.
For a positive override, both the stream cutoff and the override cutoff must
have passed. Per-stream quota enforcement uses a separate query that sorts
overrides later within a retention tier but still considers them for deletion.

### Stream Storage Usage

```sql
SELECT COALESCE(SUM(size_bytes), 0) AS total_bytes
FROM recordings
WHERE stream_name = ?
  AND is_complete = 1;
```

### Protected Recordings Count

```sql
SELECT COUNT(*) AS protected_count
FROM recordings
WHERE stream_name = ?
  AND protected = 1;
```

## Configuration Examples

### Example 1: High-Security Camera

```json
{
  "retention_days": 90,
  "detection_retention_days": 365,
  "max_storage_mb": 102400
}
```

### Example 2: Low-Priority Camera

```json
{
  "retention_days": 7,
  "detection_retention_days": 30,
  "max_storage_mb": 10240
}
```

### Example 3: Archive Camera (Unlimited)

```json
{
  "retention_days": 0,
  "detection_retention_days": 0,
  "max_storage_mb": 0
}
```

`-1` inherits the live global setting, `0` disables age-based expiry, and a
positive number sets a per-stream day limit. New streams default to `-1`.

## Error Codes

| Code | Meaning |
|------|---------|
| 200 | Success |
| 202 | Batch deletion accepted; poll the returned job |
| 400 | Invalid request parameters or body |
| 401 | Unauthenticated |
| 403 | Permission denied or authorization scope failure |
| 404 | Recording, stream, or job not found (or job not owned by caller) |
| 409 | Recording protected, deletion pending, active transfer, or conflicting state |
| 500 | Internal, database, or configuration failure |
| 502 | Upstream storage/detection service failure where applicable |
| 503 | Temporary capacity/queue or service unavailability where applicable |
