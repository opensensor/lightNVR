-- Exclusion zones: per-stream polygons whose interior suppresses detection
-- events. Pixels remain visible; only analytic detections are filtered.
-- Polygon is a JSON array of normalized points, e.g.
--   [{"x":0.1,"y":0.1},{"x":0.9,"y":0.1},{"x":0.5,"y":0.9}]
-- (same format as detection_zones.polygon).

-- migrate:up

CREATE TABLE IF NOT EXISTS exclusion_zones (
    id TEXT PRIMARY KEY,
    stream_name TEXT NOT NULL,
    name TEXT NOT NULL,
    polygon TEXT NOT NULL,
    created_at INTEGER NOT NULL DEFAULT (strftime('%s', 'now')),
    updated_at INTEGER NOT NULL DEFAULT (strftime('%s', 'now')),
    UNIQUE(stream_name, name)
);

CREATE INDEX IF NOT EXISTS idx_exclusion_zones_stream ON exclusion_zones(stream_name);

-- migrate:down

DROP INDEX IF EXISTS idx_exclusion_zones_stream;
DROP TABLE IF EXISTS exclusion_zones;
