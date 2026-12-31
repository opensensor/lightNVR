# LightNVR on Home Assistant

*Reviewed for LightNVR 0.51.1 (2026-12-23); check the add-on repository for its current supported version.*

If you run Home Assistant OS or Supervised, LightNVR is available as an add-on. You get it
from the Add-on Store, it starts with the rest of your system, its config and database ride
along in your Home Assistant backups, and its detections can drive automations.

The add-on lives in its own repository:
**[opensensor/lightnvr-hassio-addons](https://github.com/opensensor/lightnvr-hassio-addons)**

[![Open your Home Assistant instance and add this repository.](https://my.home-assistant.io/badges/supervisor_add_addon_repository.svg)](https://my.home-assistant.io/redirect/supervisor_add_addon_repository/?repository_url=https%3A%2F%2Fgithub.com%2Fopensensor%2Flightnvr-hassio-addons)

---

## Is the add-on the right choice?

| | Add-on | Plain Docker |
|---|---|---|
| Home Assistant OS / Supervised | ✅ Use this | Not possible — no Docker access |
| Home Assistant Container / Core | Not available | ✅ [DOCKER.md](DOCKER.md) |
| Separate machine or NAS | — | ✅ [DOCKER.md](DOCKER.md) |

An NVR is I/O-heavy and runs continuously. If your Home Assistant box is a small Pi that is
already busy, running LightNVR somewhere else and integrating over
[MQTT](#feeding-detections-into-home-assistant) is the better setup — the add-on is a
convenience, not a requirement.

**Architecture note:** the add-on is built for `amd64` and `aarch64` only. Home Assistant
dropped 32-bit ARM in 2025.12, so a 32-bit Pi OS install cannot run it. The upstream image
still publishes `arm/v7` for plain Docker users.

## Install

1. **Settings → Add-ons → Add-on Store**
2. ⋮ menu (top right) → **Repositories**
3. Add `https://github.com/opensensor/lightnvr-hassio-addons`

   (or click the badge above, which does steps 1–3 for you)
4. Find **LightNVR** in the store → **Install** → **Start**
5. **Open Web UI**

The install pulls the published multi-arch image and layers a thin launcher on it. No
compilation — a minute or two depending on your connection.

> ⚠️ **There are no default credentials, and the add-on runs with host
> networking**, so the web UI is reachable from anywhere on your LAN the moment it starts.
> On a fresh install LightNVR prints a **one-time setup token** to the add-on log and
> creates no admin account until you complete setup. Open the web UI and paste the
> token when prompted (see [SETUP.md](SETUP.md)) — anyone who can read the add-on log
> before setup is completed can claim the admin account, so do it promptly.
>
> Note: the add-on (`lightnvr-hassio-addons`) is expected to surface this token in its
> own UI; that work happens in the add-on repository and is tracked there. Until it
> lands, read the token from the add-on log (Settings → Add-ons → LightNVR → **Log**, or
> `docker logs` on the host).

## What the add-on does differently

If you have read [DOCKER.md](DOCKER.md), these are the four places the add-on deviates.
Everything else about LightNVR behaves identically.

**Port 7800, not 8080.** 8080 is contended on a typical Home Assistant host, so the add-on
defaults its web UI to 7800. The **Open Web UI** button is pinned to that default — if you
change `web_port`, browse to `http://<host-ip>:<your-port>/` directly instead.

**Host networking.** Required, not cosmetic: ONVIF WS-Discovery and mDNS are multicast and
do not survive a bridge network, and go2rtc's WebRTC candidates need to be directly
reachable for live view to connect. The consequence is that LightNVR's ports appear on the
host itself — 7800, 8554 RTSP, and 8555 TCP+UDP WebRTC. The go2rtc API stays on loopback; MSE and WebRTC signaling use LightNVR’s authenticated web port.

**Recordings live outside backups.** This is the important one:

| Data | Location | In Home Assistant backups |
|---|---|---|
| Config, go2rtc config | add-on `/data/config` | ✅ Yes |
| SQLite database | add-on `/data/lib/database` | ✅ Yes |
| Detection models | add-on `/data/lib/models` | ✅ Yes |
| **Recordings** | **`/media/lightnvr/recordings`** | ❌ **No** |

Recordings go under Home Assistant's `media` folder deliberately — a week of continuous
video would otherwise land in every backup you take. Your settings and database *are*
backed up. Recordings survive updates and even an uninstall; delete `/media/lightnvr`
by hand if you want the space back.

**Camera discovery needs your subnet.** If ONVIF discovery comes up empty, set the
`onvif_network` option to your camera network in CIDR form (`192.168.1.0/24`) and restart.

## Configuration

Add-on options are documented in
**[the add-on's DOCS.md](https://github.com/opensensor/lightnvr-hassio-addons/blob/main/lightnvr/DOCS.md)**
— `web_port`, `max_streams`, `go2rtc_config_persist`, `onvif_network`, and `timezone`. That
page is the authoritative reference and tracks the add-on's own releases.

Everything else — streams, detection, zones, retention — is configured inside LightNVR's
web UI, exactly as documented in [CONFIGURATION.md](CONFIGURATION.md) and
[ZONE_CONFIGURATION.md](ZONE_CONFIGURATION.md). The add-on options only cover what has to
be decided before the process starts.

## What LightNVR publishes over MQTT discovery

With MQTT and `ha_discovery = true` in `[mqtt]`, LightNVR publishes Home Assistant
discovery configs (retained) under `{ha_discovery_prefix}/<component>/lightnvr/...` —
`homeassistant` by default. Every entity shares the `{topic_prefix}/availability`
topic (`online`/`offline`) and belongs to one `LightNVR` device.

Per stream, LightNVR publishes:

| Entity | Unique ID | State / command topic |
|---|---|---|
| Camera `<stream>` | `lightnvr_<stream>_camera` | Snapshot JPEG on `{topic_prefix}/cameras/<stream>/snapshot` |
| Binary sensor `<stream> Motion` | `lightnvr_<stream>_motion` | `{topic_prefix}/cameras/<stream>/motion` (`ON`/`OFF`) |
| Sensor `<stream> Detections` | `lightnvr_<stream>_detection_count` | `{topic_prefix}/cameras/<stream>/detection_count` |
| Switch `<stream> Recording` | `lightnvr_<slug>_recording` | state `{topic_prefix}/lightnvr/<slug>/state`, command `{topic_prefix}/lightnvr/<slug>/recording/set` |
| Switch `<stream> Detection` | `lightnvr_<slug>_detection` | state `{topic_prefix}/lightnvr/<slug>/state`, command `{topic_prefix}/lightnvr/<slug>/detection/set` |
| Button `<stream> <preset>` (PTZ streams only) | `lightnvr_<slug>_preset_<preset>` | command `{topic_prefix}/lightnvr/<slug>/preset/<preset>/press` (one per preset, up to 8) |
| Sensor `<stream> Last Plate` (opt-in) | `lightnvr_<slug>_last_plate` | `{topic_prefix}/lightnvr/<slug>/last_plate` (plain text) |

Installation-wide, under the `LightNVR` device:

| Entity | Unique ID | State topic |
|---|---|---|
| Sensor `System Health` | `lightnvr_<installation-uuid>_system_health` | Presence topic, `{{ value_json.overall_state }}` |
| Sensor `Active Health Incidents` | `lightnvr_<installation-uuid>_active_health_incidents` | Presence topic, `{{ value_json.active_incidents }}` |

The camera, motion and detection-count entities only carry `unique_id`; Home Assistant
derives their entity IDs from their names (e.g. `binary_sensor.front_door_motion`). The
switch, button and last-plate entities pin `default_entity_id` to
`switch.lightnvr_<slug>_recording` etc., so their entity IDs are stable.

See [mqtt/system-health.md](mqtt/system-health.md) for the presence document format.

`<slug>` is the lowercase HA-safe stream slug: lowercase ASCII alphanumerics and `_`,
everything else mapped to `_`, runs collapsed, no leading/trailing underscore
(`Front Door` → `front_door`). The pre-existing camera/motion/count entities use a
case-preserving sanitizer instead; the command-capable entities use the slug.

The **last-plate** sensor is opt-in because plates are sensitive: set
`mqtt_ha_last_plate = true` (alias `ha_last_plate = true`) in `[mqtt]`. With it unset
(default), the entity is not created at all and no plate text is published. When enabled, each newly stored read publishes its normalized plate text without the MQTT retain flag.

Discovery configs are retained, so deleting a stream in LightNVR leaves its entities
in Home Assistant until you remove them there.

## Enabling Home Assistant commands

By default the switch and button entities created by discovery are display-only:
LightNVR does not act on the command topics until you opt in.

In the web UI go to **Settings → MQTT → Home Assistant Auto-Discovery** and tick
**Enable Home Assistant commands** (the `ha_commands_enabled` setting; it can also be
set via `POST /api/settings`).

Enabling creates a dedicated scoped API token named `home-assistant`:

- Actions: `camera.configure` + `ptz.control` only (recording/detection toggles and
  PTZ preset moves; nothing else).
- Scope: all cameras (`all`).
- Lifetime: the maximum supported token lifetime (366 days).
- The token secret is **never displayed**; only the token's UUID is stored in
  `system_settings.ha_command_token_uuid`. The hash lives in the token table.

Disabling revokes the token, clears the stored UUID and flips the flag off. Enabling
again after disabling mints a fresh token (any previous one is revoked first).

## Command topics and the state contract

All command topics live under `{topic_prefix}/lightnvr/<slug>/` (with the default
`topic_prefix = lightnvr`, note the doubled `lightnvr/lightnvr/` segment):

| Command | Topic | Payload |
|---|---|---|
| Recording on/off | `{topic_prefix}/lightnvr/<slug>/recording/set` | `ON` / `OFF` (case-insensitive) |
| Detection on/off | `{topic_prefix}/lightnvr/<slug>/detection/set` | `ON` / `OFF` (case-insensitive) |
| Go to PTZ preset | `{topic_prefix}/lightnvr/<slug>/preset/<preset_slug>/press` | `PRESS` (empty and `{}` also accepted) |

During discovery and after every successful command, LightNVR republishes (retained) the per-stream state
document:

```
{topic_prefix}/lightnvr/<slug>/state
{"recording":"ON"|"OFF","detection":"ON"|"OFF"}
```

The switches' `value_template` is `{{ value_json.recording }}` /
`{{ value_json.detection }}` against this document. Until the first command succeeds,
the switches read as unknown — HA has no other way to learn the current value. Preset
slugs are derived from the ONVIF preset name with the same slug rules as streams.

Recording/detection commands flip the stream's `record` /
`detection_based_recording` fields; PTZ preset presses call the same ONVIF
`GotoPreset` path as the web UI. Unknown streams, invalid payloads and PTZ failures
are audited and do not change state.

## Security notes

- Commands are authorized with the same pipeline as the REST API. The HA token is a
  real scoped API token; the principal is `authenticated_via_scoped_token` with
  `authentication_method = scoped_token`.
- Fail-closed: if `ha_commands_enabled` is off, the token is missing, revoked, or its
  owner is inactive, every command is rejected and audited — never executed.
- Every command writes an `ha.command` audit row (`success` / `denied` / `error`,
  with the topic, a bounded payload excerpt and the reason on failure).
- The token can only `camera.configure` and `ptz.control`. It cannot read footage,
  change settings, create users, or touch other parts of the API.
- Disabling commands in Settings revokes the token. There is nothing to leak: the
  secret is never shown in the UI or the API response; only the UUID is stored.
- The audit log is the source of truth for "who toggled what from HA and when" —
  filter `action = 'ha.command'`.
- Last-plate publishing is off by default. Enable it only if you accept plates being
  visible to anything that can read your broker.

## Example Home Assistant configuration

Discovery needs no YAML — the entities appear by themselves once `ha_discovery = true`
and the broker is connected. What you write yourself is the automation:

```yaml
automation:
  - alias: "Stop recording when everyone is away"
    triggers:
      - trigger: state
        entity_id: input_boolean.everyone_away
        to: "on"
    actions:
      - action: switch.turn_off
        target:
          entity_id: switch.lightnvr_front_door_recording

  - alias: "Home overview: go to doorstep preset"
    triggers:
      - trigger: state
        entity_id: binary_sensor.lightnvr_front_door_motion
        to: "on"
    actions:
      - action: button.press
        target:
          entity_id: button.lightnvr_front_door_preset_doorstep
```

To see the raw state document for a switch:

```yaml
trigger:
  - trigger: mqtt
    topic: lightnvr/lightnvr/front_door/state
```

For sensors via YAML instead of discovery (not recommended — discovery is preferred),
see [MQTT Integration](MQTT_INTEGRATION.md#home-assistant). The
**[opensensor/lightnvr-hassio-addons](https://github.com/opensensor/lightnvr-hassio-addons)**
repository is the Home Assistant add-on distribution of LightNVR; it packages the same
binary documented here, not a fork or a separate product.

## Feeding detections into Home Assistant

Installing the add-on gets you a recorder next to Home Assistant; it does not by itself
make Home Assistant *aware* of anything. For that, point LightNVR's MQTT integration at
your broker (the Mosquitto add-on works) and detections become events you can automate on —
turn on lights when a person is detected, send a notification with the snapshot, and so on.

See the discovery sections above for the entity list and command contract, and
**[MQTT Integration → Home Assistant](MQTT_INTEGRATION.md#home-assistant)** for the
broker setup, topic layout, and ready-made automation and MQTT-camera examples.

## Updating

Add-on updates appear in the Add-on Store like any other. Config, database, and recordings
all live on Home Assistant-managed storage, so they carry across updates untouched.

## Getting help

- **Something wrong with the NVR** — streams, recording, detection, the web UI:
  [opensensor/lightnvr/issues](https://github.com/opensensor/lightnvr/issues)
- **Something wrong with the packaging** — install fails, add-on will not start, options
  not applying: [opensensor/lightnvr-hassio-addons](https://github.com/opensensor/lightnvr-hassio-addons)

The add-on **Log** tab is the first place to look either way; the launcher prints the
resolved storage paths on start. [TROUBLESHOOTING.md](TROUBLESHOOTING.md) applies to
everything above the packaging layer.
