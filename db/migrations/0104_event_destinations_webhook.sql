-- Webhook event destinations.
--
-- Rebuilds event_destinations (12-step pattern: create new table, copy, drop
-- old table, rename, recreate indexes/triggers) so that:
--   * destination_type allows 'mqtt' and 'webhook'
--   * webhook_url / webhook_secret / webhook_timeout_ms / webhook_allow_private
--     / webhook_allow_insecure_http are added
--   * the broker unique index only covers MQTT rows (partial index)
-- No other table references event_destinations (routes/outbox store the
-- destination key as plain text), so no foreign keys need to be toggled.
-- broker_* / client_id / topic_template become nullable so webhook rows can
-- leave them NULL; MQTT rows still have them populated and the database
-- layer enforces their presence for type='mqtt'.
-- webhook_secret stores the secrets_crypto sentinel blob
-- ("enc:v1:<base64>") with AAD "event_destinations.webhook_secret",
-- encrypted by the application, never by this migration.

-- migrate:up

CREATE TABLE event_destinations_new (
    uuid TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    description TEXT NOT NULL DEFAULT '',
    enabled INTEGER NOT NULL DEFAULT 1 CHECK (enabled IN (0, 1)),
    destination_type TEXT NOT NULL DEFAULT 'mqtt'
        CHECK (destination_type IN ('mqtt', 'webhook')),
    broker_host TEXT,
    broker_port INTEGER CHECK (broker_port BETWEEN 1 AND 65535),
    client_id TEXT,
    topic_template TEXT,
    status_topic_template TEXT NOT NULL DEFAULT '',
    username TEXT NOT NULL DEFAULT '',
    password TEXT NOT NULL DEFAULT '',
    tls_mode TEXT NOT NULL DEFAULT 'system'
        CHECK (tls_mode IN ('disabled', 'system', 'custom_ca', 'mutual')),
    ca_file TEXT NOT NULL DEFAULT '',
    cert_file TEXT NOT NULL DEFAULT '',
    key_file TEXT NOT NULL DEFAULT '',
    keepalive_seconds INTEGER NOT NULL DEFAULT 60
        CHECK (keepalive_seconds BETWEEN 5 AND 3600),
    qos INTEGER NOT NULL DEFAULT 1 CHECK (qos BETWEEN 0 AND 2),
    revision INTEGER NOT NULL DEFAULT 1 CHECK (revision >= 1),
    created_at INTEGER NOT NULL DEFAULT (strftime('%s', 'now')),
    updated_at INTEGER NOT NULL DEFAULT (strftime('%s', 'now')),
    webhook_url TEXT,
    webhook_secret TEXT,
    webhook_timeout_ms INTEGER NOT NULL DEFAULT 10000
        CHECK (webhook_timeout_ms BETWEEN 1000 AND 60000),
    webhook_allow_private INTEGER NOT NULL DEFAULT 0
        CHECK (webhook_allow_private IN (0, 1)),
    webhook_allow_insecure_http INTEGER NOT NULL DEFAULT 0
        CHECK (webhook_allow_insecure_http IN (0, 1))
);

INSERT INTO event_destinations_new (
    uuid, name, description, enabled, destination_type,
    broker_host, broker_port, client_id, topic_template, status_topic_template,
    username, password, tls_mode, ca_file, cert_file, key_file,
    keepalive_seconds, qos, revision, created_at, updated_at
)
SELECT
    uuid, name, description, enabled, destination_type,
    broker_host, broker_port, client_id, topic_template, status_topic_template,
    username, password, tls_mode, ca_file, cert_file, key_file,
    keepalive_seconds, qos, revision, created_at, updated_at
FROM event_destinations;

DROP TABLE event_destinations;

ALTER TABLE event_destinations_new RENAME TO event_destinations;

CREATE UNIQUE INDEX idx_event_destinations_name
ON event_destinations(name COLLATE NOCASE);

CREATE UNIQUE INDEX idx_event_destinations_client
ON event_destinations(broker_host COLLATE NOCASE, broker_port, client_id)
WHERE destination_type = 'mqtt';

CREATE INDEX idx_event_destinations_enabled
ON event_destinations(enabled, destination_type, uuid);

-- migrate:down

-- NOTE: webhook rows are dropped by this downgrade; their webhook_* columns
-- (including the encrypted webhook_secret) cease to exist. MQTT rows are
-- restored unchanged.

CREATE TABLE event_destinations_old (
    uuid TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    description TEXT NOT NULL DEFAULT '',
    enabled INTEGER NOT NULL DEFAULT 1 CHECK (enabled IN (0, 1)),
    destination_type TEXT NOT NULL DEFAULT 'mqtt'
        CHECK (destination_type = 'mqtt'),
    broker_host TEXT NOT NULL,
    broker_port INTEGER NOT NULL CHECK (broker_port BETWEEN 1 AND 65535),
    client_id TEXT NOT NULL,
    topic_template TEXT NOT NULL,
    status_topic_template TEXT NOT NULL DEFAULT '',
    username TEXT NOT NULL DEFAULT '',
    password TEXT NOT NULL DEFAULT '',
    tls_mode TEXT NOT NULL DEFAULT 'system'
        CHECK (tls_mode IN ('disabled', 'system', 'custom_ca', 'mutual')),
    ca_file TEXT NOT NULL DEFAULT '',
    cert_file TEXT NOT NULL DEFAULT '',
    key_file TEXT NOT NULL DEFAULT '',
    keepalive_seconds INTEGER NOT NULL DEFAULT 60
        CHECK (keepalive_seconds BETWEEN 5 AND 3600),
    qos INTEGER NOT NULL DEFAULT 1 CHECK (qos BETWEEN 0 AND 2),
    revision INTEGER NOT NULL DEFAULT 1 CHECK (revision >= 1),
    created_at INTEGER NOT NULL DEFAULT (strftime('%s', 'now')),
    updated_at INTEGER NOT NULL DEFAULT (strftime('%s', 'now'))
);

INSERT INTO event_destinations_old (
    uuid, name, description, enabled, destination_type,
    broker_host, broker_port, client_id, topic_template, status_topic_template,
    username, password, tls_mode, ca_file, cert_file, key_file,
    keepalive_seconds, qos, revision, created_at, updated_at
)
SELECT
    uuid, name, description, enabled, destination_type,
    broker_host, broker_port, client_id, topic_template, status_topic_template,
    username, password, tls_mode, ca_file, cert_file, key_file,
    keepalive_seconds, qos, revision, created_at, updated_at
FROM event_destinations
WHERE destination_type = 'mqtt';

DROP TABLE event_destinations;

ALTER TABLE event_destinations_old RENAME TO event_destinations;

CREATE UNIQUE INDEX idx_event_destinations_name
ON event_destinations(name COLLATE NOCASE);

CREATE UNIQUE INDEX idx_event_destinations_client
ON event_destinations(broker_host COLLATE NOCASE, broker_port, client_id);

CREATE INDEX idx_event_destinations_enabled
ON event_destinations(enabled, destination_type, uuid);

SELECT 1;
