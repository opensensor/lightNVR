# LPR Watchlists

Plate watchlists let you flag plates of interest — a stolen vehicle, a VIP, a
"do-not-let-in" list — without changing what a camera records or what an
operator may see. Watchlists are **alert-only** (see [Semantics](#semantics)).

Requires plate-capable cameras (ONVIF Profile M plate analytics) feeding
protected reads. See [ONVIF Detection](ONVIF_DETECTION.md) for camera setup and
[EVENT_CONTRACT.md](EVENT_CONTRACT.md) for the event envelope.

## Semantics

- **Alert-only, both kinds.** When a protected read matches an entry, LightNVR
  emits `io.lightnvr.recognition.plate_watchlist_match.v1`. Nothing is blocked,
  queued, diverted, or dropped — neither for `deny` nor for `allow` lists.
  Downstream automation (alerts, webhooks, Home Assistant, blocking at a
  barrier) is out of scope for the core.
- **`kind` is a routing label, not an enforcement directive.** `allow` and
  `deny` are stored as-is and carried on the match event so subscribers can
  route or triage. The kind is fixed at creation; there is no update endpoint.
- **One event per matching list per read.** A plate present on three lists
  produces three events for a single read — one each, never duplicated per
  entry. No match, no event.
- **Fingerprint-only payloads.** The event carries the list id/name, the
  kind, the plate's HMAC fingerprint, the read id and the camera UUID. It
  never carries the plate, a masked plate, or any image.
- **Encryption at rest.** Entries are stored exactly like protected reads:
  an HMAC-SHA256 blind index (`plate_exact_hmac`) for matching plus
  AES-256-GCM ciphertext (`plate_ciphertext` / `plate_nonce` / `plate_tag`)
  with the AAD `<list_uuid>|<created_at_ms>|lpr_watchlist_entry`. The master
  key is `LIGHTNVR_LPR_MASTER_KEY_HEX`. Plaintext plates never touch the
  database, the logs, the audit trail, or the event bus. Without the master
  key, entries are unmatchable and unreadable.
- **Authorization.** All watchlist endpoints require the `lpr.read` action —
  the same action as the protected search — and are fleet-global (no camera
  scope). There is no separate permission.
- **Audit.** Create, delete, entry-add and entry-remove write audit records
  (`lpr.watchlist.create`, `lpr.watchlist.delete`, `lpr.watchlist.entry_add`,
  `lpr.watchlist.entry_remove`) carrying the target ids and the plate
  **fingerprint**, never the plate.

## API

All endpoints live under `/api/lpr/watchlists` and require `lpr.read`.
Bodies are JSON; errors are `{"error": "..."}` with a 4xx/5xx status.

| Method | Path | Body | Success |
| --- | --- | --- | --- |
| `GET` | `/api/lpr/watchlists` | — | `200` `{watchlists: [{uuid, name, kind, created_by, created_at, entry_count}], count}` |
| `POST` | `/api/lpr/watchlists` | `{name, kind}` | `201` `{uuid, name, kind, created_at, entry_count}` |
| `DELETE` | `/api/lpr/watchlists/{uuid}` | — | `200` `{deleted: true}` |
| `POST` | `/api/lpr/watchlists/{uuid}/entries` | `{plate, label?}` | `201` `{uuid, list_uuid, fingerprint, label}` |
| `DELETE` | `/api/lpr/watchlists/{uuid}/entries/{entry_uuid}` | — | `200` `{deleted: true}` |

Details:

- `kind` must be `allow` or `deny`. `name` is 1–128 bytes. Entries' `label` is
  optional and at most 128 bytes.
- The plate is canonicalized server-side (ASCII, alphanumerics only,
  upper-cased, at least 2 characters) before storage; clients should apply the
  same rule client-side for early feedback. A canonical duplicate on the same
  list returns `409`.
- There is intentionally **no endpoint to list entries**. Entries hold
  fingerprints, not readable plates, so a listing would disclose nothing
  useful; `entry_count` on the list is the only introspection. Entry UUIDs are
  returned only at creation time — store them if you need to delete the
  entry later.
- `created_by` is the username that created the list; `created_at` is epoch
  milliseconds.
- Deleting a list cascades to its entries.
- Common failures: `400` invalid body, `401` unauthenticated, `403` missing
  `lpr.read`, `404` unknown list/entry, `409` duplicate plate, `503` when
  protected plate storage is unavailable.

### Example

```console
$ curl -s -X POST http://lightnvr.local/api/lpr/watchlists \
    -H 'Cookie: session=…' -H 'Content-Type: application/json' \
    -d '{"name": "Staff vehicles", "kind": "allow"}'
{"uuid":"6e2b…","name":"Staff vehicles","kind":"allow","created_at":1767000000000,"entry_count":0}

$ curl -s -X POST http://lightnvr.local/api/lpr/watchlists/6e2b…/entries \
    -H 'Cookie: session=…' -H 'Content-Type: application/json' \
    -d '{"plate": "ab-1234", "label": "gate remote"}'
{"uuid":"9c1d…","list_uuid":"6e2b…","fingerprint":"9f2c…64hex…","label":"gate remote"}
```

## The match event

`io.lightnvr.recognition.plate_watchlist_match.v1` — registry entry:
severity `warning`, sensitivity `restricted`, expected rate low, default
expiry 24 h, media policy `forbidden`, subject `camera/<uuid>`.

```json
{
  "specversion": "1.0",
  "id": "8a77e095-9079-44d9-8766-b733bc370631",
  "type": "io.lightnvr.recognition.plate_watchlist_match.v1",
  "source": "urn:lightnvr:<nvr-instance>",
  "subject": "camera/22222222-2222-4222-8222-222222222222",
  "time": "2026-12-30T14:00:00Z",
  "datacontenttype": "application/json",
  "severity": "warning",
  "sensitivity": "restricted",
  "data": {
    "list_uuid": "6e2b…",
    "list_name": "Staff vehicles",
    "kind": "allow",
    "fingerprint": "9f2c…64hex…",
    "read_id": "44444444-4444-4444-8444-444444444444",
    "camera_uuid": "22222222-2222-4222-8222-222222222222"
  }
}
```

`fingerprint` is the HMAC-SHA256 fingerprint of the canonical plate (64 hex
chars). Consumers cannot reverse it to a plate; correlate by `read_id` via the
LPR read API (requires the same `lpr.read` authorization) if a human needs to
see the plate. Delivery is at least once; deduplicate on `source` + `id`.

### MQTT route example

With no routes configured the event publishes to the default broker like any
other normalized event. To pin it to a dedicated topic, create an event route
(see [MQTT_INTEGRATION.md](MQTT_INTEGRATION.md) and
[Event Routes](API.md#event-routes)):

```json
{
  "name": "Watchlist matches",
  "enabled": true,
  "destination": "mqtt:default",
  "event_types": ["io.lightnvr.recognition.plate_watchlist_match.v1"],
  "camera_scope": { "type": "all" }
}
```

Published topic: `{topic_prefix}/v1/events/io.lightnvr.recognition.plate_watchlist_match.v1/{camera_uuid}`
(for example `lightnvr/v1/events/io.lightnvr.recognition.plate_watchlist_match.v1/22222222-2222-4222-8222-222222222222`).
Do not attach a `predicate`; predicates (`labels_any`, `zone_ids_any`,
`min_confidence`) only match `io.lightnvr.detection.object.v1`, so a predicate
here would silence the route (`relayed_no_route`). Omit `debounce_seconds`,
`cooldown_seconds` and `grouping` if every match must survive — they may drop
legitimate matches within the window.

## UI walkthrough

Plate search page (**Investigation → Plates**) has two tabs: **Search** and
**Watchlists**.

- **Watchlists tab**: lists every watchlist with its name, an `allow`/`deny`
  badge and the entry count.
- **Create**: enter a name, pick `Allow` or `Deny` (radio buttons, fixed at
  creation), press create. Kind cannot be changed afterwards.
- **Add entry**: per list, type a plate (letters/digits/spaces/dashes; the
  input validates like the search plate field — ASCII, at least 2
  alphanumerics, max 63 chars) and an optional label, then "Add entry".
  Duplicate plates on the same list are rejected (`409`).
- **Session entries**: because the API exposes no entry listing, entries you
  add in this session are shown under each list with their fingerprint and a
  remove button. Entries added before a reload are still active; they just
  aren't listed (only the count is visible).
- **Delete entry**: removes it by entry UUID (returns the fingerprint to the
  removal audit).
- **Delete list**: confirmation dialog; removes the list and all its entries.
- "On watchlist" is **not** shown on search results: the search response does
  not carry watchlist membership, and the API deliberately exposes no such
  endpoint. Match information exists only as the match event.
- The page never displays plate text beyond what you typed; stored entries
  render as fingerprints.

## Limitations

- **Alert-only.** No blocking, quarantine, or access control integration —
  build your door/barrier logic on the event, not in NVR core.
- **No entry listing.** You cannot enumerate stored entries (by design —
  fingerprints only). The only count is `entry_count`; entry UUIDs are shown
  only at creation/session time.
- **No rename/kind change.** To change a list's name or kind, delete and
  recreate it.
- **Kind carries no semantics.** `deny` does not block anything and `allow`
  does not whitelist anything; route on `kind` in your consumer if you care.
- **Duplicates per list are rejected**, but the same plate may exist on
  multiple lists — each matching list emits its own event.
- **Match scope**: matching happens on protected reads at insertion time.
  Reads from cameras without plate analytics never match; historical reads
  are not back-matched when a list changes.
- **Key custody**: losing `LIGHTNVR_LPR_MASTER_KEY_HEX` renders entries
  unmatchable and unreadable. Back it up with the other LPR secrets.
- **Rate expectations**: lists are evaluated per protected read; keep lists
  reasonably sized. Events are capped by the registry's expected rate
  (low) and default 24-hour expiry.

See also: [EVENT_CONTRACT.md](EVENT_CONTRACT.md),
[MQTT_INTEGRATION.md](MQTT_INTEGRATION.md), [ONVIF_DETECTION.md](ONVIF_DETECTION.md).
