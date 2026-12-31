-- Sight-health (camera obstruction) sampling state for streams.
-- Disabled by default: sight health does no work (not even frame conversion)
-- unless streams.sight_health_enabled = 1. sight_health_config is an optional
-- JSON object overriding the built-in defaults; NULL means defaults.
-- Low-memory builds get no special-casing: the feature is off by default for
-- every build, so low-memory deployments simply never enable it.

-- migrate:up

ALTER TABLE streams ADD COLUMN sight_health_enabled INTEGER NOT NULL DEFAULT 0
    CHECK (sight_health_enabled IN (0, 1));
ALTER TABLE streams ADD COLUMN sight_health_config TEXT; -- nullable JSON, e.g. {"variance_min": 8.0, "mad_covered_max": 110.0}

-- migrate:down

ALTER TABLE streams DROP COLUMN sight_health_config;
ALTER TABLE streams DROP COLUMN sight_health_enabled;
