# MQTT Integration for Detection Event Streaming

LightNVR can publish normalized operational events and detection-compatible
messages to an MQTT broker in real-time, enabling integration with home
automation systems, custom alerting, and external processing pipelines.

## What is MQTT?

MQTT (Message Queuing Telemetry Transport) is a lightweight publish/subscribe messaging protocol commonly used in IoT and home automation. When LightNVR detects an object (person, car, etc.), it publishes a message to an MQTT broker, and any subscribed clients receive that message instantly.

**Common use cases:**
- Home Assistant automations (turn on lights when person detected)
- Custom alerting systems (send notifications via Telegram, email, etc.)
- Data logging and analytics
- Integration with Node-RED for complex workflows

## Quick Start

### 1. Set Up an MQTT Broker

The easiest way to get started is with the Mosquitto broker.

**On Ubuntu/Debian:**
```bash
# Install Mosquitto broker and client tools
sudo apt-get update
sudo apt-get install mosquitto mosquitto-clients

# Start the broker
sudo systemctl start mosquitto
sudo systemctl enable mosquitto

# Verify it's running
sudo systemctl status mosquitto
```

**Using Docker:**
```bash
docker run -d --name mosquitto -p 1883:1883 eclipse-mosquitto:2
```

**On macOS:**
```bash
brew install mosquitto
brew services start mosquitto
```

### 2. Configure LightNVR

Edit your `lightnvr.ini` configuration file and add/modify the `[mqtt]` section:

```ini
[mqtt]
; Enable MQTT publishing
enabled = true

; Broker address (use your broker's IP or hostname)
broker_host = localhost

; Broker port (1883 for plain, 8883 for TLS)
broker_port = 1883

; Optional authentication
; username = lightnvr
; password = your_password

; Client ID (must be unique per client)
client_id = lightnvr

; Topic prefix - normalized events: {topic_prefix}/v1/events/...
; Legacy detection compatibility: {topic_prefix}/detections/{stream_name}
topic_prefix = lightnvr

; TLS encryption (requires broker TLS support)
tls_enabled = false

; Connection settings
keepalive = 60
qos = 1
retain = false
```

### 3. Restart LightNVR

After changing the configuration, restart LightNVR:

```bash
# If running as a service
sudo systemctl restart lightnvr

# If running in Docker
docker restart lightnvr

# If running directly
pkill lightnvr && ./lightnvr -c /path/to/lightnvr.ini
```

### 4. Test the Connection

Open a terminal and subscribe to all LightNVR detection events:

```bash
# Subscribe to all normalized events (recommended)
mosquitto_sub -h localhost -t "lightnvr/v1/events/#" -v

# Subscribe to legacy detection compatibility events
mosquitto_sub -h localhost -t "lightnvr/detections/#" -v
```

The `-v` flag shows the topic name along with the message. You should see output when detections occur on any stream.

To subscribe to a specific stream:
```bash
mosquitto_sub -h localhost -t "lightnvr/detections/front_door" -v
```

## Normalized Event Format (Recommended)

New integrations should subscribe to:

`{topic_prefix}/v1/events/{type}/{camera_uuid}`

For example:

`lightnvr/v1/events/io.lightnvr.detection.object.v1/22222222-2222-4222-8222-222222222222`

The payload is the versioned [lightNVR event envelope](EVENT_CONTRACT.md). Camera
identity comes from the immutable UUID in `subject`, while `data.stream_name` is
display and legacy-routing metadata. Transient event messages are not retained.
Detection and capture threads only enqueue these events. Normalized envelopes
are persisted in SQLite and published by a dedicated delivery worker; snapshot
capture, the legacy payload, and Home Assistant state updates remain on the
asynchronous compatibility worker.

The normalized path survives broker outages and process restarts. It waits for
libmosquitto's QoS-specific completion signal (PUBACK for QoS 1, PUBCOMP for QoS
2), retries unacknowledged work with jittered exponential backoff capped at five
minutes, and preserves the same envelope `id` on every attempt. Consumers must
still deduplicate by `source + id`: a timeout can make the delivery outcome
ambiguous even when MQTT QoS is greater than zero. Events expire according to
their registry policy rather than being delivered indefinitely after they are
stale.

### Event route configuration

The event route API can persist and validate event type, camera selector,
schedule, predicate, suppression, and destination configuration for the
normalized stream. `mqtt:default` refers to the broker configured in `[mqtt]`;
managed profiles use stable `mqtt:<destination_uuid>` keys. Route preview is
safe to use while designing a rule: it resolves matching cameras but never
publishes.

With no route definitions, normalized events retain the compatibility
publish-all behavior through the enabled default broker. Once a route exists,
an event is durably enqueued once per unique destination matched by at least one
enabled route's type, current Fleet scope, detection predicate, and
occurrence-time schedule. Multiple matching routes to one destination do not
duplicate a publish. Disabling all configured routes pauses normalized enqueue;
deleting the final route restores the default. Legacy detection and Home
Assistant compatibility topics are unchanged.

Schedules use installed IANA timezone data and account for DST and overnight
windows. Debounce, cooldown, grouping, and fixed-window rate limits are enforced
per route, event type, and subject. The first event is preserved, and an allowed
event advances durable suppression state for that destination only after its
outbox write returns `ENQUEUED` or `DUPLICATE`; a full or failed destination
write therefore does not consume a cooldown or rate slot or block successful
fan-out elsewhere.

The destination profile API manages named MQTT brokers with write-only
credentials, secure system-trust defaults, optional custom CA or mutual TLS
(with explicit CA, client certificate, and client key paths),
and per-profile topics, QoS, and keepalive settings. Each enabled profile has an
independent reconnecting client and durable queue. A disabled profile pauses
its queue without discarding unexpired events; profile edits reconnect using the
new revision. Topic templates are expanded and frozen at enqueue time, so an
edit affects new events without rewriting pending work. Managed profiles remain
active even when the existing `[mqtt]` default destination is disabled. See
[Event Routes](API.md#event-routes) for the API contract.

```json
{
  "specversion": "1.0",
  "id": "8a77e095-9079-44d9-8766-b733bc370631",
  "type": "io.lightnvr.detection.object.v1",
  "source": "urn:lightnvr:11111111-1111-4111-8111-111111111111",
  "subject": "camera/22222222-2222-4222-8222-222222222222",
  "time": "2026-08-23T06:30:00Z",
  "datacontenttype": "application/json",
  "severity": "info",
  "sensitivity": "operational",
  "data": {
    "stream_name": "front_door",
    "count": 1,
    "detections": [
      {
        "label": "person",
        "confidence": 0.92,
        "x": 0.25,
        "y": 0.30,
        "width": 0.15,
        "height": 0.45
      }
    ]
  }
}
```

### Observation change events (INT_01)

Cameras with observation evidence turned on (off by default; see
[Detection engines](DETECTION_ENGINES.md#observation-evidence-int_01)) also
publish `io.lightnvr.detection.observation_changed.v1` on:

`{topic_prefix}/v1/events/io.lightnvr.detection.observation_changed.v1/{camera_uuid}`

Each message announces a new revision of one durable observation: it was
created, its evidence image became ready, unavailable or expired, or a
classification annotation changed. The data is a small trigger (`observation_id`,
`revision`, `change_cause`, `evidence_state` and `snapshot_url` when the image
is ready); consumers read the full observation from
`GET /api/observations/{id}`. The payload rules are in the
[observations contract](integrations/OBSERVATIONS_CONTRACT.md#6-change-event-iolightnvrdetectionobservation_changedv1).

- The envelope `id` is a deterministic UUIDv5 of the source, observation and
  revision, so a redelivery repeats the same `id`. Delivery is at least once;
  deduplicate on `source + id`.
- Changes are staged in SQLite with the observation itself and relayed to the
  durable outbox in order. A broker outage delays them; it does not lose them
  until the one-hour delivery expiry. Missed changes stay available through
  the cursor API, `GET /api/observations`.
- **Routes.** With no event routes stored, these events are published like
  every other normalized event. Once routes exist, add one that lists
  `io.lightnvr.detection.observation_changed.v1` **without** a detection
  predicate. `labels_any`, `zone_ids_any` and `min_confidence` only match
  `io.lightnvr.detection.object.v1`, so a route with a predicate never matches
  observation events; those changes are recorded as `relayed_no_route` and are
  not published. Avoid debounce, cooldown and grouping on this route: they are
  keyed per camera and would drop revisions.
- The observation type may hold at most 2,000 undelivered outbox rows, so a
  long outage cannot crowd out other events.
- The legacy `{topic_prefix}/detections/{stream_name}`, snapshot and Home
  Assistant topics are unchanged and carry no observation data.

For a complete consumer setup (scoped token, routes, detector, retention and
diagnostics), see the [YA-WAMF deployment recipe](integrations/YA_WAMF.md).

## Legacy Detection Format

The existing topic and payload remain available during migration for Home
Assistant, Node-RED, and other installed automations. New consumers should use
the normalized format above.

Legacy detection events are published as JSON with the following structure:

**Topic:** `{topic_prefix}/detections/{stream_name}`

**Payload Example:**
```json
{
  "stream": "front_door",
  "timestamp": 1706745600,
  "count": 2,
  "snapshot_path": "/var/lib/lightnvr/data/recordings/snapshots/front_door/20240201_120000.jpg",
  "snapshot_url": "/api/snapshots/front_door/20240201_120000.jpg",
  "snapshot_topic": "lightnvr/detections/front_door/snapshot",
  "detections": [
    {
      "label": "person",
      "confidence": 0.92,
      "x": 0.25,
      "y": 0.30,
      "width": 0.15,
      "height": 0.45,
      "track_id": "abc123",
      "zone_id": "entrance"
    },
    {
      "label": "car",
      "confidence": 0.87,
      "x": 0.60,
      "y": 0.50,
      "width": 0.30,
      "height": 0.25,
      "track_id": "",
      "zone_id": ""
    }
  ]
}
```

**Field descriptions:**
| Field | Description |
|-------|-------------|
| `stream` | Name of the camera/stream |
| `timestamp` | Unix timestamp (seconds since epoch) |
| `count` | Number of detections in this event |
| `snapshot_path` | Local filesystem path of the event snapshot (omitted if capture failed) |
| `snapshot_url` | Relative URL to fetch the snapshot from the LightNVR web server (uses normal authentication) |
| `snapshot_topic` | MQTT topic the raw JPEG was published to, just before this event |
| `detections` | Array of detection objects |
| `label` | Object class (person, car, dog, etc.) |
| `confidence` | Detection confidence (0.0 to 1.0) |
| `x`, `y` | Normalized top-left corner (0.0 to 1.0) |
| `width`, `height` | Normalized dimensions (0.0 to 1.0) |
| `track_id` | Object tracking ID (if tracking enabled) |
| `zone_id` | Detection zone name (if zones configured) |

### Detection labels

For built-in detection (motion, SOD, TFLite, API models) the `label` is the
detected object class from that model (`person`, `car`, `dog`, …).

For **ONVIF event-based detection**, the label reflects the camera's own event:

- Plain motion events publish `"label": "motion"`.
- Cameras that emit *smart* / object-classified events — e.g. Dahua SMD Plus,
  ONVIF Profile M, Hikvision smart events, and IVS rules — are mapped to a
  normalized class so the payload carries the real object type instead of a
  generic `motion`:

  | Camera event / ObjectType | Published `label` |
  |---------------------------|-------------------|
  | Human / People / Person / Pedestrian | `person` |
  | Vehicle / Car | `vehicle` |
  | NonMotor / Bicycle / Bike | `bicycle` |
  | Face | `face` |
  | Animal / Dog / Cat / Pet | `animal` |

  The class is taken from the event's `ObjectType` property when present, or
  otherwise inferred from the ONVIF topic (e.g. `.../HumanDetect`). Events whose
  class LightNVR doesn't recognize fall back to `"label": "motion"`.

  Home Assistant automations can therefore filter camera-side smart detections
  exactly like model detections, e.g.
  `selectattr('label', 'eq', 'person')`.

## Event Snapshots

When a detection event is published, LightNVR also captures a JPEG snapshot of
the stream (via go2rtc) and makes it available three ways:

1. **MQTT binary topic** — the raw JPEG is published to
   `{topic_prefix}/detections/{stream_name}/snapshot` immediately *before* the
   JSON event, so the image is already available when your automation receives
   the event. Ideal for Home Assistant MQTT cameras or Node-RED flows —
   no HTTP calls or filesystem access needed.
2. **Local file** — saved to `{storage_path}/snapshots/{stream_name}/` with a
   timestamped filename; the absolute path is in the `snapshot_path` field.
   Useful when your automation runs on the same host (e.g. a Telegram bot
   script). The most recent 100 snapshots per stream are kept; older ones are
   pruned automatically.
3. **HTTP URL** — the `snapshot_url` field is a relative URL served by the
   LightNVR web server (subject to the usual authentication). Combine it with
   your server address, e.g. `http://nvr.local:8080/api/snapshots/front_door/20240201_120000.jpg`.

If the snapshot cannot be captured (e.g. go2rtc is disabled or the stream is
down), the JSON event is still published — the snapshot fields are simply
omitted, so check for their presence before using them.

**Home Assistant MQTT camera showing the latest event image:**

```yaml
mqtt:
  camera:
    - name: "Front Door Last Detection"
      topic: "lightnvr/detections/front_door/snapshot"
```

**Telegram notification with image (Home Assistant automation):**

```yaml
automation:
  - alias: "Person alert with photo"
    trigger:
      platform: mqtt
      topic: "lightnvr/detections/front_door"
    condition:
      condition: template
      value_template: >
        {{ trigger.payload_json.detections | selectattr('label', 'eq', 'person') | list | count > 0 }}
    action:
      - service: notify.telegram
        data:
          message: "Person detected at the front door"
          data:
            photo:
              - url: "http://nvr.local:8080{{ trigger.payload_json.snapshot_url }}"
                username: "your_lightnvr_user"
                password: "your_lightnvr_password"
```

## Home Assistant Auto-Discovery

With discovery on, Home Assistant creates LightNVR's entities itself; no YAML needed.

```ini
[mqtt]
enabled = true
broker_host = 192.168.1.10
ha_discovery = true
ha_discovery_prefix = homeassistant   ; must match Home Assistant's discovery prefix
ha_snapshot_interval = 30             ; seconds between camera images, 0 = off
```

For each stream, LightNVR publishes retained discovery configs under
`{ha_discovery_prefix}/.../lightnvr/...` for:

| Entity | State topic | Behaviour |
|---|---|---|
| Camera `<stream>` | `{topic_prefix}/cameras/<stream>/snapshot` | A JPEG snapshot every `ha_snapshot_interval` seconds |
| Binary sensor `<stream> Motion` (`device_class: motion`) | `{topic_prefix}/cameras/<stream>/motion` | `ON` when a detection arrives, `OFF` 30 seconds after the last one |
| Sensor `<stream> Detections` | `{topic_prefix}/cameras/<stream>/detection_count` | Objects in the latest detection |

Per-class counts are also published to `{topic_prefix}/cameras/<stream>/<label>` (for
example `.../cameras/driveway/person`). Two installation-wide sensors, **System Health**
and **Active Health Incidents**, come from the [health presence](mqtt/system-health.md)
messages. Every entity uses `{topic_prefix}/availability` (`online`/`offline`) for
availability, so it goes unavailable when LightNVR disconnects.

Stream names are sanitized for topics. Discovery configs are retained, so deleting a stream
in LightNVR leaves its entities in Home Assistant until you remove them there.

LightNVR also publishes recording/detection switches, PTZ preset buttons and an optional
last-plate sensor, and can accept commands back from Home Assistant. The full entity
list, the command topics and payloads, and the `{"recording":"ON|OFF","detection":"ON|OFF"}`
state contract are in [HOME_ASSISTANT.md](HOME_ASSISTANT.md).

### Home Assistant commands and the discovery entity list

Recording/detection switches, PTZ preset buttons, the opt-in last-plate sensor, the
command and state-topic contract, and the scoped token behind the **Enable Home
Assistant commands** setting are documented in
[HOME_ASSISTANT.md](HOME_ASSISTANT.md). This page covers the MQTT transport itself.

## Integration Examples

### Home Assistant

> Running Home Assistant OS or Supervised? LightNVR is also available as an add-on —
> see [LightNVR on Home Assistant](HOME_ASSISTANT.md). The MQTT setup below is the same
> either way.

Prefer [auto-discovery](#home-assistant-auto-discovery) above. To define entities by
hand instead, add the following to your `configuration.yaml`:

```yaml
mqtt:
  sensor:
    - name: "Front Door Detections"
      state_topic: "lightnvr/detections/front_door"
      value_template: "{{ value_json.count }}"
      json_attributes_topic: "lightnvr/detections/front_door"
      json_attributes_template: "{{ value_json | tojson }}"

# Create a binary sensor for person detection
binary_sensor:
  - platform: mqtt
    name: "Person at Front Door"
    state_topic: "lightnvr/detections/front_door"
    value_template: >
      {% if value_json.detections | selectattr('label', 'eq', 'person') | list | count > 0 %}
        ON
      {% else %}
        OFF
      {% endif %}
    off_delay: 30  # Turn off after 30 seconds of no detection
```

**Example automation:**
```yaml
automation:
  - alias: "Notify on Person Detection"
    trigger:
      platform: mqtt
      topic: "lightnvr/detections/front_door"
    condition:
      - condition: template
        value_template: >
          {{ trigger.payload_json.detections | selectattr('label', 'eq', 'person') | list | count > 0 }}
    action:
      - service: notify.mobile_app
        data:
          title: "Person Detected"
          message: "Someone is at the front door"
```

### Python Script

Simple Python script to receive and process detection events:

```python
#!/usr/bin/env python3
import json
import paho.mqtt.client as mqtt

BROKER_HOST = "localhost"
BROKER_PORT = 1883
TOPIC = "lightnvr/detections/#"

def on_connect(client, userdata, flags, rc):
    print(f"Connected to MQTT broker (rc={rc})")
    client.subscribe(TOPIC)

def on_message(client, userdata, msg):
    data = json.loads(msg.payload)
    stream = data['stream']
    timestamp = data['timestamp']

    for det in data['detections']:
        print(f"[{timestamp}] {stream}: {det['label']} ({det['confidence']:.0%})")

client = mqtt.Client()
client.on_connect = on_connect
client.on_message = on_message

client.connect(BROKER_HOST, BROKER_PORT, 60)
client.loop_forever()
```

Install dependencies: `pip install paho-mqtt`

### Shell Script (Simple Alerting)

```bash
#!/bin/bash
# Simple alert script - sends desktop notification on person detection

mosquitto_sub -h localhost -t "lightnvr/detections/#" | while read -r line; do
    # Extract stream name and check for person
    if echo "$line" | grep -q '"label":"person"'; then
        stream=$(echo "$line" | grep -oP '"stream":"\K[^"]+')
        notify-send "Person Detected" "Motion on $stream"
    fi
done
```

## Troubleshooting

### Connection Issues

**Check if broker is running:**
```bash
# Verify Mosquitto is listening
sudo netstat -tlnp | grep 1883

# Check broker logs
sudo journalctl -u mosquitto -f
```

**Test broker connectivity:**
```bash
# Try to connect and publish a test message
mosquitto_pub -h localhost -t "test" -m "hello"

# In another terminal, subscribe to test
mosquitto_sub -h localhost -t "test"
```

**Check LightNVR logs:**
```bash
# Look for MQTT-related messages
tail -f /var/log/lightnvr/lightnvr.log | grep -i mqtt
```

### Authentication Issues

If your broker requires authentication:

1. **Configure broker credentials** (in `/etc/mosquitto/mosquitto.conf`):
   ```
   allow_anonymous false
   password_file /etc/mosquitto/passwd
   ```

2. **Create password file:**
   ```bash
   sudo mosquitto_passwd -c /etc/mosquitto/passwd lightnvr
   ```

3. **Configure LightNVR:**
   ```ini
   [mqtt]
   username = lightnvr
   password = your_password
   ```

### No Messages Appearing

1. **Verify MQTT is enabled** in your config: `enabled = true`
2. **Check topic subscription** matches your config's `topic_prefix`
3. **Ensure detections are occurring** - check recordings for detection badges
4. **Verify detection is configured** - API detection must be enabled and working

### QoS Levels Explained

| QoS | Name | Description |
|-----|------|-------------|
| 0 | At most once | Fire and forget. Fastest, but messages may be lost |
| 1 | At least once | Message delivered at least once. May receive duplicates |
| 2 | Exactly once link handshake | Strongest client-to-broker handshake; slowest, highest overhead |

**Recommendation:** Use QoS 1 for most cases. QoS 0 if you have many detections
and can tolerate loss between the client and broker. Regardless of QoS, event
consumers should deduplicate normalized envelopes by `source + id` because a
publish timeout can cause a later retry.

## Advanced Configuration

### TLS/SSL Encryption

For secure connections over the internet:

1. **Configure broker with TLS** (in `/etc/mosquitto/mosquitto.conf`):
   ```
   listener 8883
   cafile /etc/mosquitto/certs/ca.crt
   certfile /etc/mosquitto/certs/server.crt
   keyfile /etc/mosquitto/certs/server.key
   ```

2. **Configure LightNVR:**
   ```ini
   [mqtt]
   broker_port = 8883
   tls_enabled = true
   ```

### Retained Messages

When `retain = true`, the broker stores the last message on each topic. New subscribers immediately receive the most recent detection. This is useful if you want to know the last detection state when a client connects.

```ini
[mqtt]
retain = true
```

### Multiple LightNVR Instances

If running multiple LightNVR instances, ensure each has a unique `client_id`:

```ini
# Instance 1
[mqtt]
client_id = lightnvr-garage

# Instance 2
[mqtt]
client_id = lightnvr-frontyard
```
