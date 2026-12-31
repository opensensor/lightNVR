# Webhook event destinations

LightNVR can deliver events to an arbitrary HTTPS endpoint by registering a
**webhook destination** alongside the existing MQTT destination profiles.
A webhook destination receives the same versioned event envelope that the
MQTT destination receives; the transport is a signed HTTP POST instead of an
MQTT publish.

Webhook destinations are **facts, not notifications**. LightNVR emits facts
("camera offline", "recording gap", "detection object"). It does not send
emails, SMS messages, push notifications or render templates. Your endpoint
receives a signed, machine-readable envelope; what it does with it — page a
human, update a dashboard, open a ticket — is entirely up to you. There are
no per-recipient templates and no "notification rules" beyond event routing.

## Creating a webhook destination

Webhook destinations are managed through the same API as MQTT destinations.
Everything below also works from the **Events** page in the web UI
(Destinations → Add, then choose **Webhook**).

```http
POST /api/event-destinations
Content-Type: application/json

{
  "name": "Operations bridge",
  "description": "HTTPS sink for the automation stack",
  "enabled": true,
  "type": "webhook",
  "webhook": {
    "url": "https://hooks.example.org/lightnvr/events",
    "secret": "a-long-random-signing-secret",
    "timeout_ms": 10000,
    "allow_private": false,
    "allow_insecure_http": false
  }
}
```

Response (`201 Created`) — note what is and is not in it:

```json
{
  "uuid": "6f2a…",
  "key": "webhook:6f2a…",
  "name": "Operations bridge",
  "description": "HTTPS sink for the automation stack",
  "enabled": true,
  "type": "webhook",
  "managed": true,
  "webhook": {
    "url": "https://hooks.example.org/lightnvr/events",
    "timeout_ms": 10000,
    "allow_private": false,
    "allow_insecure_http": false,
    "secret_configured": true
  },
  "revision": 1,
  "created_at": 1767,
  "updated_at": 1767
}
```

Rules:

- `url` is required. The scheme must be `https`. Plain `http` requires
  `"allow_insecure_http": true`; the URL must not contain userinfo
  (`user:pass@host`) or a fragment, and the host must be a valid DNS name or
  IP literal with an optional port.
- `timeout_ms` is the connect and total-transfer timeout: `1000`–`60000`,
  default `10000`.
- `allow_private` (default `false`) permits delivery to private, loopback, and
  otherwise restricted address ranges. Leave it off unless the receiver lives
  on a trusted internal network.
- `secret` is **write-only**. It is accepted on create/update and never
  returned by any read endpoint. Responses expose only
  `webhook.secret_configured` (a boolean). Omit `secret` to keep the stored
  value; send `"secret": null` to clear it. Secrets are stored encrypted at
  rest (AES-256-GCM, keyed per installation), never in plaintext, and are not
  included in backups in usable form.
- `revision` is required for `PUT` and for `DELETE ?revision=`, exactly like
  MQTT destinations. Updates and deletes are optimistic-concurrency checked.
- Deleting a destination referenced by a route is refused (`409`), like MQTT.

Validation failures return `400` with a specific message, e.g.

```json
{ "error": "webhook URL must use https unless webhook_allow_insecure_http is set" }
```

Audit entries are written with operation `events.configure` and
`destination_type: "webhook"` in the details context.

## What the receiver gets

For every matched event, the destination receives one HTTP `POST`:

```text
POST /lightnvr/events HTTP/1.1
Host: hooks.example.org
Content-Type: application/json
User-Agent: lightnvr/<version>
X-LightNVR-Event-Id: 8a77e095-9079-44d9-8766-b733bc370631
X-LightNVR-Timestamp: 1767021600
X-LightNVR-Signature: t=1767021600,v1=9f2c1f…

{ "specversion": "1.0", "id": "8a77e095-…", "type": "io.lightnvr.camera.offline.v1", … }
```

- The body is the event envelope JSON, byte-for-byte as persisted in the
  durable outbox. `Content-Type` is `application/json`.
- The envelope is the same CloudEvents-inspired JSON documented in
  [EVENT_CONTRACT.md](EVENT_CONTRACT.md) (`specversion`, `id`, `type`,
  `source`, `subject`, `time`, `severity`, `sensitivity`, `data`).
- `X-LightNVR-Event-Id` mirrors the envelope `id`. It is stable across
  retries — receivers **must** deduplicate on it. Delivery is at-least-once.
- `X-LightNVR-Timestamp` is the Unix epoch (seconds) used in the signature.
- `X-LightNVR-Signature` carries `t=<timestamp>,v1=<hex HMAC-SHA256>`.
- Redirects are not followed (`3xx` responses are treated as permanent
  failures). Response bodies are capped (4 KiB) and never logged.

## Verifying the signature

The signature is `HMAC-SHA256(secret, "<t>.<body>")` where `<t>` is the
`X-LightNVR-Timestamp` value and `<body>` is the **exact raw request body
bytes** — not a re-serialized JSON object. Compare in constant time and
reject stale timestamps (a few minutes of skew is reasonable).

Python (stdlib only):

```python
import hashlib, hmac, time

SECRET = b"a-long-random-signing-secret"   # same as webhook.secret
MAX_SKEW_SECONDS = 300

def verify(headers, raw_body: bytes) -> bool:
    header = headers.get("X-LightNVR-Signature", "")
    ts_header = headers.get("X-LightNVR-Timestamp")
    if not ts_header or not header.startswith("t="):
        return False
    timestamp = int(header.split(",", 1)[0][2:])
    try:
        signature = dict(part.split("=", 1) for part in header.split(","))["v1"]
    except ValueError:
        return False
    if abs(time.time() - timestamp) > MAX_SKEW_SECONDS:
        return False
    expected = hmac.new(SECRET, f"{timestamp}.".encode() + raw_body,
                        hashlib.sha256).hexdigest()
    return hmac.compare_digest(expected, signature)
```

Node (no dependencies):

```js
const crypto = require('crypto');

const SECRET = 'a-long-random-signing-secret';
const MAX_SKEW_SECONDS = 300;

function verify(headers, rawBody /* Buffer */) {
  const timestamp = Number(headers['x-lightnvr-timestamp']);
  const sigHeader = headers['x-lightnvr-signature'] || '';
  const match = sigHeader.match(/^t=(\d+),v1=([0-9a-f]{64})$/);
  if (!Number.isFinite(timestamp) || !match) return false;
  if (Math.abs(Date.now() / 1000 - timestamp) > MAX_SKEW_SECONDS) return false;
  const payload = `${timestamp}.`;
  const expected = crypto.createHmac('sha256', SECRET)
    .update(Buffer.from(payload))
    .update(rawBody)          // exact bytes received, not JSON.stringify(parsed)
    .digest('hex');
  const actual = match[2];
  return crypto.timingSafeEqual(Buffer.from(expected, 'hex'),
                                Buffer.from(actual, 'hex'));
}
```

Notes:

- Parse the body as raw bytes first; verifying a re-serialized object will
  fail whenever key order or whitespace differs.
- The signature proves the request came from a holder of the shared secret
  and that the body was not tampered with. It does **not** hide the content —
  use HTTPS. Verifying the signature without TLS still authenticates the
  sender, but the payload is visible to any observer.
- If no secret was configured, `v1` is computed with an empty key. Treat an
  unsigned-looking (but technically signed) request as "authenticity unknown".
  Prefer always setting a secret.

## Delivery semantics, retries and dead letters

Webhook deliveries use the same durable outbox as MQTT delivery:

- **2xx** → the row is marked delivered.
- **3xx** → permanent failure (redirects are not followed); the row is moved
  to dead letter.
- **4xx** → permanent failure (your endpoint rejected the event); dead-lettered.
- **5xx, connection errors, timeouts, DNS failures** → retryable. The event is
  retried with exponential backoff with jitter, capped at 5 minutes between
  attempts.
- An event whose expiry is reached before a retry can succeed is moved to
  dead letter and never claimed again.
- A disabled or deleted (yet still referenced) webhook destination keeps the
  rows pending and retried until they expire; it does not drop events.
- Delivery identity is `source + id + destination`. The same event can be
  delivered to multiple destinations; each delivery is independent.
- Retries can reorder events relative to each other; do not assume ordering.
  Use the envelope `time` for ordering decisions, or serialize per camera with
  `subject` upstream logic if you need it.

The outbox is the same store used for MQTT: capacity, expiry sweep, and
dead-letter behavior apply unchanged (see "Durable delivery outbox" in
[EVENT_CONTRACT.md](EVENT_CONTRACT.md)). Dead rows visible via the outbox
statistics and the application logs; the event id is stable, so a dead-lettered
row can be redelivered by replaying the row.

## SSRF protection

Because the server makes outbound requests on your behalf, webhook URLs are
subject to strict outbound rules, enforced **before** any connection attempt:

- `https` is required by default. `http` requires `allow_insecure_http: true`.
- The hostname is resolved and every resolved address is checked. Loopback
  (127.0.0.0/8, ::1), link-local (169.254.0.0/16, fe80::/10), CGNAT
  (100.64.0.0/10), `0.0.0.0/8`, RFC 1918 ranges (10/8, 172.16/12, 192.168/16),
  documentation ranges, multicast, and IPv6 ULA are rejected unless
  `allow_private: true`.
- `169.254.169.254` (cloud metadata) and any IPv4-embedded form of it are
  **always rejected**, even with `allow_private: true`.
- If any resolved address is forbidden, the destination is refused
  (fail-closed).
- The resolution used for the check is pinned for the connection
  (`CURLOPT_RESOLVE`) to close the DNS-rebinding window between check and
  connect.

TLS certificate verification uses the system trust store; there is no "ignore
cert errors" mode for webhooks.

## Facts, not notifications

Webhook delivery is deliberately minimal: it delivers facts about what
happened. There is no template engine, no per-user routing, no escalation
policy, no "notify me on my phone at night" configuration, and there never
will be in this path — those belong in your own automation stack where you can
already condition, deduplicate and escalate without this server growing a
notification system.

Design your receiver to:

1. verify the signature,
2. dedupe on `X-LightNVR-Event-Id` (or the envelope `id`) with a durable
   store,
3. acknowledge quickly (return `202` or `200`) and process asynchronously,
4. alert on dead-letter growth rather than on individual failures.

## Operational notes

- Changing `webhook.url`, `secret`, `timeout_ms` or the `allow_*` flags takes
  effect on the next delivery attempt; in-flight retries use the updated row
  (the secret is re-read per attempt).
- `destination_type` appears in audit entries (`events.configure`) as
  `webhook`; the audit log never contains the secret.
- The type of a destination is fixed at creation for audit purposes in the
  sense that converting MQTT ↔ webhook replaces the credential wholesale:
  converting MQTT → webhook discards the MQTT password, and converting
  webhook → MQTT discards the webhook secret. Prefer separate destinations.
