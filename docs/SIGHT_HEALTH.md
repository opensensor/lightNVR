# Camera sight health (experimental)

Sight health is a per-camera, opt-in monitor that notices when a camera's view
is no longer usable — covered, defocused, moved, or frozen — and publishes
`io.lightnvr.camera.obstructed.v1` / `io.lightnvr.camera.view_restored.v1`
events. It is **off by default**.

## What it detects

Each sampled frame is downscaled to 160×90 grayscale and compared against a
learned reference of the scene:

| Condition  | How it is detected |
|------------|--------------------|
| Covered    | Frame variance drops below `variance_min`, or exposure-compensated MAD vs the reference exceeds `mad_covered_max` (lens cap, black frame, hand over the lens, or a scene unrecognizably far from the reference). |
| Frozen     | The last 5 consecutive sampled frames are byte-identical (stalled decoder / constant frame source). |
| Moved      | Compensated MAD vs the reference exceeds `moved_mad_min` **and** more than `moved_pixel_fraction` of pixels differ by more than `moved_pixel_delta` (camera moved/rotated/re-aimed). MAD/changed-fraction are computed after gain/offset matching the frame to the reference, so global exposure changes (day/night, auto-exposure, gamma) do not register. |
| Defocused  | Laplacian variance of the frame drops below `max(laplacian_ratio × reference_laplacian, laplacian_floor)` (focus lost, dirty/rain-streaked lens). |

First match wins, per frame. A condition must hold for **3 consecutive
samples** (built-in `confirm_count`) before an event is emitted, and a
**600 s cooldown** (`cooldown_sec`) separates successive `camera.obstructed`
events for the same slot. A good sample after an obstruction emits
`camera.view_restored`.

## Learning period

On first enable the monitor learns a reference from the first **30 sampled
frames** (per-pixel median plus the reference Laplacian variance). No events
are emitted during learning. The detector does not re-learn on its own; a
scene change (seasons, furniture, a re-aim outside a PTZ window) that is not
an obstruction will look like "moved" until a reset. Pure illumination
changes (day/night, exposure ramps) are rejected before classification
(see "Accuracy notes"), so they no longer register as movement.

## Reset / relearn the reference

The reference lives in process memory; there is no stored reference file. To
re-baseline:

- **Restart LightNVR** (or the camera's worker) — slots are recreated and the
  next 30 samples rebuild the reference. This is the only full reset.
- Toggling sight health off → on in the UI/API **does not** reset the
  reference; the in-memory slot persists for the process lifetime. If the
  camera was re-aimed out-of-band (not via a PTZ command), restart the server
  instead of toggling. PTZ moves issued through LightNVR (web API, Home
  Assistant commands) re-baseline the reference automatically when the quiet
  window expires.

## Enabling

UI: Streams → edit camera → **Camera sight health (experimental)** → toggle.
Advanced thresholds live behind the collapsed "Advanced: detection thresholds"
section. Nothing else changes; the camera is monitored only when the toggle
is on.

API (per camera, both fields optional):

```
PUT /api/streams/{name}
{
  "sight_health_enabled": true,
  "sight_health_config": { "variance_min": 8.0, "confirm_count": 3 }
}
```

`sight_health_config` is an object or `null`. Omitted keys keep their stored
values (partial update = merge); `null` clears all stored overrides (built-in
defaults). Unknown keys are rejected with HTTP 400. The allowed keys:

| Key                   | Type    | Range      | Status              |
|-----------------------|---------|------------|---------------------|
| `variance_min`        | number  | ≥ 0        | consumed by the core |
| `mad_covered_max`     | number  | ≥ 0        | consumed by the core |
| `moved_mad_min`       | number  | ≥ 0        | consumed by the core |
| `moved_pixel_fraction`| number  | ≥ 0        | consumed by the core |
| `moved_pixel_delta`   | number  | ≥ 0        | consumed by the core |
| `laplacian_ratio`     | number  | ≥ 0        | consumed by the core |
| `laplacian_floor`     | number  | ≥ 0        | consumed by the core |
| `ptz_suppress_sec`    | integer | 5..120 (default 15) | consumed by the core; quiet window after a PTZ move |
| `sample_interval_sec` | integer | 1..60      | minimum seconds between samples from the detection thread |
| `cooldown_sec`        | integer | 0..86400 (0 = none) | seconds between alerts (default 600) |
| `confirm_count`       | integer | 1..10      | consecutive bad samples required (default 3) |

Changes take effect on the next sampled frame — no restart is required for
the toggle or threshold edits.

Built-in defaults (used when no override is stored): `variance_min 8.0`,
`mad_covered_max 110.0`, `moved_mad_min 25.0`, `moved_pixel_fraction 0.5`,
`moved_pixel_delta 40.0`, `laplacian_ratio 0.35`, `laplacian_floor 25.0`.

## Cost and cadence

Sampling happens only on detection-sampled frames (i.e. at the camera's
detection cadence, typically every few seconds), so the added load is one
downscale to 160×90 gray plus a few arithmetic passes per sampled frame.
That is why it is opt-in per camera and why low-memory devices simply never
enable it. A disabled camera costs one indexed `SELECT sight_health_enabled,
sight_health_config FROM streams WHERE name = ?` per sampled frame and zero
conversion work.

## Events

- `io.lightnvr.camera.obstructed.v1`
  - `stream_name`, `reason` (`covered` | `defocused` | `moved` | `frozen`),
    `consecutive_bad_samples`
- `io.lightnvr.camera.view_restored.v1`
  - `stream_name`, `previous_reason` (same set), `previous_state` = `obstructed`

Events are enqueued through the standard durable event outbox; delivery
follows your configured event destinations.

## Metrics

`GET /api/metrics` exposes
`lightnvr_sight_health_enabled{stream="<name>"} 0|1`, scraped from the
`streams` table at collection time (like the outbox stats gauges). A
per-reason `lightnvr_sight_health_obstructed_total{stream,reason}` counter
and an obstructed/clear `lightnvr_sight_health_state` gauge are **not**
emitted: obstructed state lives in the detection core's in-memory slot table
and is not persisted anywhere the metrics handler can read without changing
the core (out of scope for the config-surface task). Operators who need
obstruction history should consume the events above or query them in their
event pipeline.

## Accuracy notes

- **Exposure invariance.** MAD and changed-fraction are computed after
  gain/offset (mean/std) matching of the sampled frame to the learned
  reference, so day/night switches and auto-exposure ramps do not read as
  scene changes. Measured on the block-scene fixture (160×90, default
  thresholds): gamma 1.5 → MAD ≈ 3.1, changed 0.00; gamma 1.7 → MAD ≈ 4.2,
  changed 0.00; gamma 2.0 → MAD ≈ 6.0, changed 0.00. A genuine re-aim
  (16 px shift) gives MAD ≈ 51, changed ≈ 0.52 and is still caught as
  `moved`. Rain (2 % speckle) stays at MAD ≈ 4, changed ≈ 0.02.
- **PTZ moves.** Any PTZ command issued through LightNVR (web PTZ endpoints:
  move/absolute/relative/home/goto-preset, and Home Assistant preset
  commands) calls `sight_health_note_ptz_activity()`, which opens a
  per-stream quiet window (default 15 s, `ptz_suppress_sec`, clamped to
  5..120 s). Inside the window no `obstructed` / `view_restored` events are
  emitted (internal metrics keep running, nothing is confirmed). When the
  window expires, the reference is re-based to the then-current frame if it
  differs beyond the moved threshold — the re-framed view never produces an
  event — and pending confirmation counters are cleared. A subsequent real
  scene change is detected against the new reference as usual.
- **Residual limitations.** A pan applied outside LightNVR (physical move,
  ONVIF command from another controller) is indistinguishable from a scene
  change until the window expires or the server restarts; an out-of-band
  re-aim without a PTZ command re-triggers `moved` until reload. Very
  low-contrast re-aims can undershoot `moved_pixel_fraction`.

## Privacy

All analysis is local to the LightNVR process, on the host that already
handles the camera stream. No frame, thumbnail, or embedding ever leaves the
process for sight-health purposes; nothing is sent to any external service.
The feature is off until an operator enables it per camera.

## Failure modes

- Stream never reaches the learning phase (too few sampled frames): no events;
  check that the detection pipeline is running for that camera.
- Invalid `sight_health_config` JSON already in the database: the core logs a
  warning and falls back to built-in defaults; the camera keeps working.
- All 64 sight-health slots in use (64 cameras with sight health enabled):
  further cameras are dropped with a warning and emit nothing.
