-- Index each expiration class without including open external-motion events.

-- migrate:up

CREATE INDEX IF NOT EXISTS idx_detections_retention_end
ON detections(event_end_time)
WHERE event_end_time IS NOT NULL;

CREATE INDEX IF NOT EXISTS idx_detections_retention_point
ON detections(timestamp)
WHERE event_end_time IS NULL
  AND (source IS NULL OR source != 'external_motion');

-- migrate:down

DROP INDEX IF EXISTS idx_detections_retention_point;
DROP INDEX IF EXISTS idx_detections_retention_end;
