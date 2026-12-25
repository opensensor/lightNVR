# GA 01 — Recording reliability and recovery

**Revised proposal · 2026-12-25 · Owner** — Recorder maintainer

## Outcome

An operator can find and play expected footage. Recording status should reflect
what the recorder accomplished, and normal quiet periods should not look like
lost footage. Use the existing cloud deployment's retained history as field
evidence. No new burn-in period, minimum observation window or endurance job
is required.

## What already exists

- Both recording paths feed [per-stream metrics](../../src/telemetry/stream_metrics.c).
  They track segment completion, bytes, duration and gaps, and publish
  [recording gap events](../../src/core/event_producers.c).
  [Stream health](../../src/web/api_handlers_health.c) distinguishes recent
  segment completion, writer session, detector operation and video advancement.
  [HealthView](../../web/js/components/preact/HealthView.tsx) displays recording
  activity and gaps. Fleet also derives recording activity from segment age.
- [Detection recording tests](../../tests/unit/test_udt_recording.c) cover
  trigger cycles, writer handoff and failure paths. The [ONVIF fixture](../../tests/integration/synthetic-onvif-prebuffer.py)
  exercises real media and prebuffering.
- [SQLite retention tests](../../tests/unit/test_storage_retention_sqlite.c)
  cover protected recordings, expiry, detection retention and quota ordering.
  The [recovery harness](../../tests/reliability/README.md) and
  [November results](../validation/recovery-qualification-2026-11-07.md)
  cover reconnects, interruption, storage faults and upgrades within documented
  fixture limits. Reuse this work and GA 02's candidate recovery run.

## Phase 1 — Check retained footage

Use the available history of the existing cloud pod. Record the observed date
range, deployed versions where known, configured recording modes, retention
policies and any documented outages. Compare consecutive completed intervals
only where continuous coverage was expected. Separate scheduled stops, expired
media, intentional quiet periods and restarts. Check representative playback
near the retention boundary and recent footage. Compare triggered clips to
independently recorded events where available.

Use read-only access or a sanitized existing export. Keep tenant identifiers,
camera names, credentials and media private. No changes to retention, fault
injection or load testing on the pod. Report what the evidence covers and any
unknowns. Retained clips alone cannot enumerate missed triggers or establish
the behavior of a newer build. Use focused local checks for those questions.
If access is unavailable, record that limitation and proceed with local checks.

## Phase 2 — Verify specific uncertainties

| Question | Acceptance check |
| --- | --- |
| Can an intentional pause generate a recording gap? | Compare separated detection-only clips and a scheduled stop against an unexpected continuous interruption over five seconds. Intentional idle intervals produce no loss event. A real gap still increments the counter and emits one scoped event |
| Can a failed detection clip look successful? | Exercise successful close, failed output and failed catalog update. Compare segment counters, health, catalog and playable media. Distinguish a file that exists but failed indexing from an unsuccessful write. Preserve valid evidence for reconciliation |
| What happened in [#1825](https://github.com/opensensor/lightNVR/issues/1825)? | Replay the available settings with continuous recording disabled. Test motion and a known object separately, each with a quiet control. Trace trigger, recording, catalog, timeline and playable download. Compare ZimaOS or a documented equivalent. Run the existing ONVIF check for affected paths |

These are questions to test. The report and code inspection do not establish a
current recording loss. Fix only demonstrated defects and retain the smallest
regression that catches each one. Preserve existing API and event semantics,
camera permissions and the distinction between session activity and recent
completion. No new incident database, replacement telemetry system, broad UI
rewrite or mandatory stress-cycle count is proposed.

## Phase 3 — Decision

Link the field summary, focused results and existing recovery evidence in the
[GA 02 decision](GA_02_Stable_Release.md). Rerun affected tests for changes to
recording, storage or recovery. Hold for reproducible unexplained footage loss,
corruption, protected-file deletion or failed recovery on supported setups.
Document #1825 as fixed, configuration-specific or still unverified with tested
scope and maintainer disposition. Never close it solely because another
deployment works. Keep broader diagnostics and capacity benchmarking separate.
