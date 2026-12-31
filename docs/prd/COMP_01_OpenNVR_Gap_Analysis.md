# PRD — OpenNVR Comparison & Gap Closure

**Status**: In progress — gap closure is landing on branch `comp01-gap-closure`; nothing has shipped in a release yet
**Implementation status** (2026-12-30): G1 and G2 are complete, gating 1.0. G3 (webhook
transport) and G4 (sight health) are implemented. G12's discovery portion is delivered
(recording/detection switches, PTZ preset buttons, opt-in last-plate sensor, plus the
scoped-token command path and audit); the arm-state half of G12 is explicitly deferred.
G6 (line/dwell/occupancy rules), G9 (footage release approval) and G10 (evidence pack)
are deferred.
**Created**: 2026-12-30
**Owner**: TBD
**Scope**: Side-by-side feature analysis of lightNVR and
[OpenNVR](https://github.com/open-nvr/open-nvr), the gaps worth closing, and the
gaps we should deliberately leave open.
**Baseline**: lightNVR `84eeb78a9`; OpenNVR `076b7224` (43 commits after v0.1.14)

---

## 1. Summary

OpenNVR is a multi-container vision AI platform with an NVR inside it. lightNVR is
a recorder that runs in 256 MB. Most of OpenNVR's extra surface is AI
applications, and copying it would cost lightNVR its main advantage.

The gaps that matter are smaller and closer to the recorder:

1. **Secure defaults.** We ship `admin`/`admin` and store camera passwords and
   TOTP secrets unencrypted. OpenNVR does neither.
2. **Knowing a camera has gone blind.** A covered, re-aimed or frozen camera
   can look healthy to us.
3. **Getting events out.** Our routing engine is strong but only speaks MQTT.
4. **Rules beyond "object in zone".** No exclusion zones, line crossing, dwell or
   occupancy.
5. **Access governance.** No end dates on grants, groups, or two-person approval
   for footage export and deletion.

lightNVR is ahead on recording modes, storage lifecycle, event delivery,
languages and footprint (section 4). Those leads should be protected.

## 2. Method and limits

- Both codebases were read at the baselines above. OpenNVR claims were checked
  against its source where this document cites a path; README-only claims are
  marked **(claimed)**.
- Neither product was run for this comparison. Performance, detection accuracy
  and usability are not compared.
- "None found" means a source search found no implementation.
- OpenNVR changes quickly. Recheck a row before acting on it.

**Licensing.** OpenNVR's core is AGPL-3.0; lightNVR is GPL-3.0 with a
[commercial licensing option](../COMMERCIAL.md). Do not copy or translate its
code, schemas, UI text or tests. Implement from the requirements here and from
public standards.

## 3. Side by side

**Gap** = OpenNVR ahead. **Lead** = lightNVR ahead. **Par** = comparable.

### 3.1 Platform

| Area | lightNVR | OpenNVR | Verdict |
| --- | --- | --- | --- |
| Runtime | C, SQLite, go2rtc; 256 MB RAM minimum | Python, PostgreSQL, NATS, MediaMTX, separate detection and AI containers; Pi 4/5 with 4 GB is the smallest listed target | Lead |
| Architectures | amd64, arm64, arm/v7 images; MIPS from source | x86-64 and arm64 | Lead |
| UI languages | 19 | 2 (`app/src/locales`) | Lead |
| Update notice | None found | Opt-in release check (`update_check.py`) and in-app update | Gap |
| Database backup | Scheduled SQLite backup with verification; full restore is still draft (OPS 01) | Documented manual `pg_dump` | Lead |

### 3.2 Recording and storage

| Area | lightNVR | OpenNVR | Verdict |
| --- | --- | --- | --- |
| Recording modes | Continuous, scheduled, motion, detection, with pre-event buffer | Per-camera on/off, continuous one-minute segments; no schedule or event mode found | Lead |
| Storage tiers | Targets, pools, placement policies, migration, S3/NFS/SAN archive with unified playback | One recordings path plus S3 upload | Lead |
| Retention | Per stream, with protection | Age and free-space rotation, with protection | Lead |
| Recording gaps | `recording_gap`, `degraded` and `recovered` events | Watchdog raises `recording_stalled` | Par |
| Broken media | Reconciliation decode probe sets `playback_issue` | Flags segments with an impossible bitrate or duration (`segment_health.py`) | Verify (G4) |

### 3.3 Detection and rules

| Area | lightNVR | OpenNVR | Verdict |
| --- | --- | --- | --- |
| Object detection | External API, or embedded SOD | Built-in pipeline; Intel and Qualcomm acceleration **(claimed)** | Gap |
| Object tracking | Accepts `track_id` from the detector; no tracker of its own | Tracks every visit | Gap |
| Inclusion zones | Polygons with class and confidence | Polygons with label filter | Par |
| Exclusion zones | None; PRIVACY 01 P0 is draft | Motion and object masks (`masks.py`) | Gap |
| Line crossing, loitering, occupancy | None found | Installable apps | Gap |
| Camera-side analytics | ONVIF line and intrusion topics are accepted but treated as generic detection triggers | Mapped to typed alerts (`native_analytics.py`) | Gap |
| Tamper and frozen picture | None found | `camera-tamper` app and `frame_health.py` | Gap |
| Plate reads | From ONVIF cameras; encrypted at rest, search and export | Local OCR, watchlists, gate control | Gap |
| Search | Metadata, region and time, across 16 cameras | Adds text and embedding search | Gap |
| Face recognition, voice agent, PPE and others | None | Shipped as apps | Decline |

### 3.4 Events and integration

| Area | lightNVR | OpenNVR | Verdict |
| --- | --- | --- | --- |
| Event delivery | Durable outbox, retry, dead letter, schedules, debounce, cooldown, grouping, rate limit | Webhook docs state there is no retry | Lead |
| Destinations | MQTT only, enforced by a database `CHECK` | Signed webhook, Twilio call/SMS, and a notifier app with ten channels **(claimed)** | Gap |
| Home Assistant | Add-on; discovery for camera, sensor and binary sensor | Discovery adds switches, PTZ, plates, alarm panel and events; HACS integration | Gap |
| Arm/disarm | None found | Site mode gates alarm actions (`site_mode.py`) | Gap |
| Third-party extension | REST/OpenAPI, observation and classification contracts | App and adapter SDKs, app catalog | Decline |

### 3.5 Security and access

| Area | lightNVR | OpenNVR | Verdict |
| --- | --- | --- | --- |
| First login | `admin`/`admin`, forced change | One-time setup token; no default password | Gap |
| Camera passwords at rest | `streams.onvif_password` and stream URLs unencrypted | Password column encrypted | Gap |
| TOTP secret at rest | `users.totp_secret` unencrypted | Encrypted | Gap |
| Camera-scoped permissions | Roles, selectors, scoped tokens, policy simulator | Roles, camera groups, per-user overrides, scoped tokens | Par |
| Grant end dates | API tokens expire; user grants do not | Role, camera, group and override expiry (`access_expiry.py`) | Gap |
| Groups | Schema/product gap (FLEET 02) | Camera groups | Gap |
| Two-person approval | None | Export and delete (`footage_approval.py`) | Gap |
| SSO | Deferred until a customer commits | OIDC with PKCE (`oidc.py`) | Gap, deferred |
| Audit log | Search, export and settings | Audit log, per-inference trail | Par |
| Tamper-evident audit | None | On its v0.3 roadmap, not shipped | Opportunity |
| Compliance evidence | Storage compliance only | Evidence pack with SHA-256 manifest; §889 vendor check | Gap |
| Privacy masks burned into video | Draft (PRIVACY 01) | None found | Opportunity |

### 3.6 Operator experience

| Area | lightNVR | OpenNVR | Verdict |
| --- | --- | --- | --- |
| Live layouts | Saved layouts, slideshow, floor plans, fisheye ePTZ | Saved multi-page tours; no floor plans found | Lead |
| Investigation | 16 cameras on one clock, bookmarks, export | Synchronized playback | Lead |
| Adding many cameras | Discovery inventory; one-by-one add | CSV/Excel import with row checks, and export (`camera_io.py`) | Gap |
| Vendor drivers | ONVIF | ONVIF plus Hikvision, Dahua, CP Plus, Xiongmai, Secureye | Gap |

## 4. Leads to protect

No gap work may regress these:

- 256 MB minimum memory and a single-container deployment.
- Recording never waits on a network destination, detector or rule.
- Storage lifecycle and archive behaviour from STORAGE 01 and 02.
- `audio_disabled` as a hard control. Any new path that touches audio must be
  tested end to end with it on.

## 5. Goals and non-goals

**Goals**

- Remove the security defaults that lose an evaluation at first install.
- Report when a camera is up but not usefully seeing.
- Let a site act on events without operating an MQTT broker.
- Cover the common perimeter rules with small, deterministic logic.
- Give schools and similar sites reviewable control over who takes footage out.

**Non-goals**

- An app store, app SDK or model gateway.
- Face recognition, attendance, or a voice or chat assistant in core.
- Robotics, drone or underwater integrations.
- Bundled GPU/NPU inference. That belongs in
  [light-object-detect](https://github.com/opensensor/light-object-detect).
- Native email, SMS or push clients (see G3).

## 6. Gaps to close

Effort is relative: S, M, L.

| ID | Gap | Priority | Effort | Home |
| --- | --- | --- | --- | --- |
| G1 | No default credential | P0 | S | New |
| G2 | Encrypt stored secrets | P0 | M | New; reopens an ENG 01 deferral |
| G3 | Webhook destination | P0 | M | FLEET 03 |
| G4 | Camera sight health | P0 | M | FLEET 03, ONVIF 01, GA 01 |
| G5 | Exclusion zones | P1 | S | PRIVACY 01 P0 |
| G6 | Line, dwell and occupancy rules | P1 | L | New |
| G7 | Camera import and export | P1 | M | FLEET 04 |
| G8 | Grant expiry and groups | P1 | M | FLEET 02 |
| G9 | Footage release approval | P2 | M | OPS 02 |
| G10 | Evidence pack | P2 | M | OPS 02 |
| G11 | Plate watchlists | P2 | S | New |
| G12 | Home Assistant controls and arm state | P2 | M | FLEET 03 |

### G1 — No default credential

- A new install has no usable password until an operator sets one, using a
  one-time setup token printed to the log. A configured `[web] password` still
  works for unattended installs.
- The token is single-use, compared in constant time, and expires on restart.
- Existing installs keep their accounts. The Home Assistant add-on must have a
  way to show the token.
- **Accept:** on a fresh database `admin`/`admin` is rejected, and nothing but
  setup and health responds before setup completes.

### G2 — Encrypt stored secrets

- Covers ONVIF passwords, credentials inside stream URLs, TOTP secrets and event
  destination passwords. Reuse the AES-GCM approach in `src/utils/lpr_crypto.c`,
  with a separate key.
- The key comes from the environment or a `0600` file outside the database. A
  backup without its key must fail with a clear message, not lose cameras silently.
- Migration is resumable and has a documented downgrade path.
- **Accept:** a search of the database and a new backup finds no known plaintext
  secret; losing the key is reported and recoverable by re-entering credentials.
- **Limit:** go2rtc still needs plaintext source URLs at runtime. State this in
  the docs.

### G3 — Webhook destination

FLEET 03 says lightNVR routes facts and does not deliver human notifications.
This keeps that boundary: a webhook is a second transport, not a provider client.

- Add `webhook` to the destination types, reusing routes, suppression, outbox,
  retry and dead letters.
- Sign the timestamp and raw body with HMAC-SHA256, and send the event ID so
  receivers can deduplicate.
- HTTPS by default. Do not follow redirects. Refuse loopback, link-local and
  metadata addresses, and require an explicit setting for private ranges.
- **Accept:** the existing broker-outage test passes for a webhook receiver, with
  unchanged event IDs and no recording impact.

### G4 — Camera sight health

- Detect **covered**, **defocused**, **moved** and **frozen** from a small
  greyscale frame against a learned reference. Sample rarely, reuse frames already
  decoded, and keep it off by default on low-memory builds.
- Accept ONVIF tamper topics. `onvif_detection.c` does not currently list them.
- Emit `camera.obstructed` and `camera.view_restored` through FLEET 03, with
  confirmation time and cooldown.
- Check whether `playback_issue` catches a stream whose timestamps stop advancing.
  If not, add a duration-against-bytes check under GA 01.
- **Accept:** fixtures for each condition raise one event and one recovery;
  day/night switching, rain and PTZ moves raise none.

### G5 — Exclusion zones

Deliver PRIVACY 01 P0 as written: suppress a detection when its anchor point is
inside an excluded polygon. Keep it visibly separate from privacy masking.

- **Accept:** PRIVACY 01's exclusion criteria pass.

### G6 — Line, dwell and occupancy rules

- Three rules only: directional line crossing, dwell time in a zone, and occupancy
  over or under a count.
- Rules consume observations that carry `track_id`. Without tracking, the UI says
  the rule is unavailable instead of guessing.
- Map ONVIF line and intrusion topics to the same event types, so a camera that
  does this itself costs us no inference.
- **Accept:** recorded track fixtures produce exact expected events, including
  lost tracks, jitter on a line, and restart during a dwell.
- **Open:** whether light-object-detect supplies stable tracks at our normal
  sampling interval. Settle this before committing to G6.

### G7 — Camera import and export

- CSV with a downloadable template, a dry run with per-row errors, and safe
  re-import. An import never deletes a camera.
- Exports omit credentials unless explicitly requested by an authorized user, and
  are audited.
- **Accept:** a 1,000-row file validates without blocking the server, and
  importing the same file twice changes nothing.

### G8 — Grant expiry and groups

- Finish FLEET 02's groups and schedules, and add an optional end date to user
  grants. API tokens already expire.
- Expiry is checked at authorization time, so access ends on time and does not
  wait for a cleanup job. Open media leases end too.
- **Accept:** an expired grant fails on API, live, playback and download paths.

### G9 — Footage release approval

- Optional site policy, off by default: exporting or deleting footage needs
  approval from a second authorized person.
- An approval covers one exact request, once, for a limited time. Batch download,
  batch delete, clip export and API tokens cannot bypass it. Retention cleanup is
  exempt.
- **Accept:** a requester cannot approve their own request, and every step is
  audited.

### G10 — Evidence pack

- One read-only export: configuration posture, users and grants, recording
  coverage, storage compliance, audit events, and a SHA-256 manifest.
- Report unavailable data as unknown, never as a pass. No secrets included.
- Consider a hash-chained audit log here. OpenNVR has it on a roadmap but has not
  shipped it.
- **Accept:** changing any file in the pack fails manifest verification.

### G11 — Plate watchlists

- Allow and deny lists matched against existing reads, emitting a routed event.
- Lists get the same encryption and permissions as reads.
- **Accept:** a match emits one event per visit, and no plaintext plate appears in
  logs or in the database.

### G12 — Home Assistant controls and arm state

- Add discovery for recording and detection switches, PTZ presets, and last plate
  as an opt-in.
- Add a site arm state that routes can use as a condition. Disarming never stops
  recording, and an unreadable state counts as armed.
- **Accept:** every command runs as a scoped token and is audited.

## 7. Watch or decline

| Item | Decision | Reason or trigger |
| --- | --- | --- |
| OIDC/SSO | Hold | FLEET 02 trigger stands: a committed customer with a real IdP. OpenNVR having it weakens us in enterprise evaluations, so record each time it is requested |
| Semantic search | Watch | Prototype outside core on the observation contract. Trigger: repeated user requests |
| Local plate OCR | Watch | Belongs in light-object-detect, feeding existing LPR storage |
| Vendor drivers | Watch | Add one only for a named device ONVIF cannot serve |
| Update notice | Watch | Small, but must be opt-in because it makes an outbound call |
| §889 vendor check | Watch | Trigger: a public-sector buyer asks. Needs a maintained, sourced list |
| Privacy masks | Follow PRIVACY 01 | None found in OpenNVR; a real differentiator for schools |
| Face recognition, attendance | Decline | Biometric risk, and a poor fit for school deployments |
| Voice assistant, app catalog, robotics | Decline | Large surface away from the recorder |

## 8. Phasing

| Phase | Scope | Exit |
| --- | --- | --- |
| 1 | G1, G2 | A fresh install has no known password, and a stolen database has no plaintext secrets |
| 2 | G3, G4, G5 | A site without a broker learns that a camera is blind |
| 3 | G7, G8, then G6 if tracking is proven | Larger sites can onboard, delegate and alert on perimeter rules |
| 4 | G9–G12 | A reviewed site can show who released footage and why |

Phases do not displace [GA 01](GA_01_Recording_Reliability.md) or
[GA 02](GA_02_Stable_Release.md). G1 and G2 change first-run and storage
compatibility, so decide before 1.0 whether they belong in it.

## 9. Risks

| Risk | Mitigation |
| --- | --- |
| Chasing a fast-moving competitor | Close only the gaps in section 6; review quarterly |
| Lost encryption key locks out cameras | Clear startup error, separate key backup guidance, credential re-entry |
| Setup token breaks unattended installs | Keep the configured-password path and test Docker, add-on and `.deb` |
| Webhooks used to reach internal services | Address checks after DNS resolution, no redirects, admin-only configuration |
| Sight health false alarms | Confirmation time, day/night fixtures, off by default at first |
| Feature growth breaks the 256 MB target | Memory budget per feature, measured on the embedded profile |

## 10. Decisions needed

1. Do G1 and G2 go into 1.0, or the first release after it?
2. Is a webhook acceptable under FLEET 03's "facts, not notifications" position?
3. Can light-object-detect provide stable tracks for G6?
4. Is a school or public-sector buyer asking for G9 or G10 now? If so, they move
   ahead of phase 3.

## 11. Source references

| Topic | lightNVR | OpenNVR |
| --- | --- | --- |
| First login | `src/database/db_auth.c:529` | `server/services/first_time_setup_service.py` |
| Stored secrets | `src/database/db_streams.c:461`, `src/database/db_auth.c:2561` | `server/models.py`, `server/utils/encryption.py` |
| Destinations | `db/migrations/0060_add_event_destinations.sql` | `docs/WEBHOOKS.md`, `server/services/alarm_actions.py` |
| Route suppression | `db/migrations/0058_add_event_routes.sql` | `examples/alert-notifier/README.md` |
| Zones | `src/video/zone_filter.c` | `server/services/masks.py`, `server/services/zones.py` |
| ONVIF topics | `src/video/onvif_detection.c:1499` | `server/services/native_analytics.py` |
| Media checks | `src/video/recording_media_probe.c` | `server/services/segment_health.py` |
| Access | [FLEET 02](FLEET_02_Scoped_Authorization_Audit.md) | `server/services/access_expiry.py`, `footage_approval.py`, `oidc.py` |
| Evidence | [OPS 02](OPS_02_Evidence_Cases_Integrity.md) | `scripts/evidence_pack.py` |
