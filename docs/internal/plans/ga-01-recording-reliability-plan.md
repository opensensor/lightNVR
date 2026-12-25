# Plan: GA 01 recording reliability and recovery

**Generated**: 2026-12-25
**Mode**: Swarm-ready dependency plan

## Overview

Verify the existing implementation before assigning repairs. Use retained cloud
history for operational context and short regressions for specific uncertainties.
No new endurance run, monitoring stack or release infrastructure.

## Assumptions

- Existing gap events, stream metrics, Health view, detection recording, retention and bounded recovery are the baseline. A suspected edge case is not a confirmed defect.
- Workers are not alone. Edit owned files directly in isolated workspaces, preserve unrelated edits, report paths and do not commit. Coordinator updates this tracker. If blocked, log the missing input and impact, continue independent tasks and leave unsupported conclusions open. Reproducible red tests are findings for T5.

## Prerequisites

- From repository root use a private test build per worker configured per the [reliability harness](../../../tests/reliability/README.md). Set GA_BUILD to its absolute build directory, GA_GO2RTC to the pinned executable and GA_CLIP to a disposable downloaded test clip. Rebuild after edits with `cmake --build "$GA_BUILD" -j2`.
- Use a separate detection-enabled build for real object tests, a known licensed model and clip, FFmpeg, disposable Docker volumes and isolated local sources. Existing cloud evidence is read-only. Keep tenant identifiers, credentials and media private.

## Dependency Graph

```text
T1 -> T2, T3, T4
T2, T3, T4 -> T5 -> T6
```

## Tasks

### T1: Inventory existing coverage
- **depends_on**: []
- **agent_type**: local
- **ownership**: Private validation worksheet only
- **description**: Map the [GA 01 questions](../../prd/GA_01_Recording_Reliability.md) to existing tests and historical receipts. Record HEAD, pins, build flags and candidate differences. Check test registration before dispatch.
- **acceptance_criteria**:
  - Every question has a named existing check or a specific missing assertion. Distinguish unrun, passing and failing cases.
- **validation**:
  - `cmake --build "$GA_BUILD" -j2 && ctest --test-dir "$GA_BUILD" -N -R "test_(stream_metrics|udt_recording|storage_.*(retention|pressure|reconcile))"` and compare names with tests/unit/CMakeLists.txt.
- **status**: Completed
- **log**: 98960b162, isolated Debug SSL build with pinned FAAC fdfc7da3 and go2rtc 1e64c538, MQTT/SOD/LiteRT off. Built six scoped targets and lightnvr. CTest listed eight matching registrations, including all six. November evidence covers bounded recovery. Missing checks are intentional intervals, failed finalization, real motion/object capture and field sampling. No GA candidate selected.
- **files edited/created**: None

### T2: Review existing cloud history
- **depends_on**: [T1]
- **agent_type**: explorer
- **ownership**: Read-only, private summary to coordinator
- **description**: Use available read-only pod history or an operator export. Record versions, retention policies, recording modes and actual observation span. Merge overlapping intervals per camera using a running maximum end time. Compare only expected continuous windows. Sample oldest retained and recent playback. Correlate detection clips with independent events where possible.
- **acceptance_criteria**:
  - Separate expired footage, schedule boundaries, quiet periods, known outages, unknowns and unexplained holes. Report sample counts and limitations. Access unavailable is an explicit evidence gap, never a reason to start a new burn-in.
- **validation**:
  - Manually compare a retained boundary and recent sample with timeline playback, policy and catalog timestamps. Record unknown if unavailable. No restarts, policy changes, bulk downloads or injected faults.
- **status**: Completed
- **log**: Read-only 0.51.3 Rust pod sample, 522 rows across three cameras. Only >5s gaps coincided with pod replacement. Three recent first frames decoded. Archived boundary playback and browser checks unverified.
- **files edited/created**: None

### T3: Check recording gap classification
- **depends_on**: [T1]
- **agent_type**: worker
- **ownership**: tests/unit/test_stream_metrics.c only
- **description**: Trace metrics_record_segment_complete in src/telemetry/stream_metrics.c and both callers in src/video/mp4_writer_thread.c and src/video/unified_detection_thread.c. Inspect stream resets and schedule transitions before interpreting the shared five-second comparison. Exercise the actual expectation signals where available.
- **acceptance_criteria**:
  - Compare exactly five seconds and over five seconds, quiet trigger intervals, scheduled pause, mode change and unexpected continuous interruption. Check counter and scoped event together. If context is missing specify the minimal caller-level regression for T5.
- **validation**:
  - `ctest --test-dir "$GA_BUILD" --no-tests=error --output-on-failure -R "^test_stream_metrics$"` after rebuilding. Confirm event count and scope using existing event fixtures or a test sink.
- **status**: Completed
- **log**: Both focused tests passed. Existing session resets handle intentional idle. Extended ownership to existing scoped event fixture to verify five versus six seconds.
- **files edited/created**: tests/unit/test_stream_metrics.c, tests/unit/test_event_detection_adapter.c

### T4: Trace detection completion and #1825
- **depends_on**: [T1]
- **agent_type**: worker
- **ownership**: tests/unit/test_udt_recording.c and narrowly scoped fixture under tests/integration/ if needed
- **description**: Check udt_stop_recording, which reports completion before mp4_writer_close and metadata update. The close API returns void. Trace actual failures and observable effects before proposing changes. Reuse existing fixture and replay available #1825 settings with motion, a pinned object model and quiet controls in isolated Docker. Compare ZimaOS or document differences.
- **acceptance_criteria**:
  - Record attempted versus successful write, close, catalog, health, timeline and decoded download. Include failure to index an otherwise valid file. Preserve minimal failing cases. Missing reporter access or model limits conclusions.
- **validation**:
  - `ctest --test-dir "$GA_BUILD" --no-tests=error --output-on-failure -R "^test_udt_recording$"` after rebuilding. Play each positive in the timeline and verify its downloaded file with `ffmpeg -v error -xerror -i "$GA_CLIP" -f null -`. Check controls create no clips.
- **status**: Completed
- **log**: All 19 originals passed. Three initial red cases plus one ignored UPDATE reproduced with matching FFmpeg 62 headers and libraries. Coordinator verified both motion and real SOD bird capture in isolated Docker. ZimaOS remains unverified.
- **files edited/created**: tests/unit/test_udt_recording.c

### T5: Resolve demonstrated differences
- **depends_on**: [T2, T3, T4]
- **agent_type**: local
- **ownership**: Only failing paths identified above, corresponding tests and existing CI registration if needed
- **description**: For each reproduced failure, record exact file ownership before editing and handle one cause at a time. Reuse stream_metrics, existing writer callbacks, recovery logic and scoped events. Preserve recorder_session_active versus recorder_writing and compare api_handlers_health.c with db_fleet_query.c. If a repair spans unrelated subsystems, split out a bounded follow-up and hold affected acceptance.
- **acceptance_criteria**:
  - Each repair has a red then green test. Normal idle remains quiet, unexpected gaps remain visible, and valid unindexed media survives reconciliation. If no defect is reproduced, record a no-change disposition. Do not add an incident store or a parallel test runner.
- **validation**:
  - Rebuild and repeat T3 and T4. Compare HealthView, scoped stream health and fleet for the same camera, including a restricted viewer. Run `python3 tests/integration/synthetic-onvif-prebuffer.py --lightnvr "$GA_BUILD/bin/lightnvr" --go2rtc "$GA_GO2RTC"` for affected paths.
- **status**: Completed
- **log**: Four detection finalization regressions and one Fleet mismatch failed before repair and passed after. Stream gap behavior already correct. Verified scope and playback in local Chrome and 31.3s ONVIF prebuffer fixture.
- **files edited/created**: include/telemetry/stream_metrics.h, include/video/mp4_writer.h, src/database/db_fleet_query.c, src/database/db_recordings.c, src/video/mp4_writer_core.c, src/video/unified_detection_thread.c, src/web/api_handlers_health.c, tests/unit/test_api_handlers_fleet.c, tests/unit/test_udt_recording.c

### T6: Integrate and hand off to GA 02
- **depends_on**: [T5]
- **agent_type**: local
- **ownership**: Sanitized GA 01 evidence summary in docs/validation/ or external release record if frozen
- **description**: Reconcile T2–T5 evidence with [existing recovery results](../../validation/recovery-qualification-2026-11-07.md). Use GA 02’s manual recovery run once for the candidate. Record #1825 disposition, open limitations, tested versions and whether any blocker remains. No publication or issue closure.
- **acceptance_criteria**:
  - Review actual test names and counts. Require passing affected checks and no unresolved reproduced loss, corruption, protected deletion or recovery failure. Separate historical observations from candidate results. Mark pending candidate checks pending.
- **validation**:
  - Run `ctest --test-dir "$GA_BUILD" --no-tests=error --output-on-failure -R "^test_(stream_metrics|udt_recording|storage_retention_sqlite|storage_manager_retention|storage_pressure|storage_reconcile_incomplete)$"` and verify all six ran. Review the exact candidate SHA in GA 02 and check documentation links in a clean tree.
- **status**: Completed
- **log**: [Verification report](../../validation/ga-01-recording-2026-12-25.md). All 13 CTest targets passed, 182 cases. Docker motion and SOD downloads decoded, both timeline checks passed for admin and scoped viewer. ZimaOS unverified. Candidate SHA and manual workflow pending GA 02.
- **files edited/created**: docs/validation/ga-01-recording-2026-12-25.md

## Parallel Execution Groups

| Wave | Tasks | Can Start When |
| --- | --- | --- |
| 1 | T1 | Immediately |
| 2 | T2, T3, T4 | T1 complete |
| 3 | T5 | T2 evidence or limitation recorded and T3–T4 findings available |
| 4 | T6 | T5 disposition recorded |

## Integration Strategy

Keep T3 and T4 test-only. Coordinator reproduces findings on the combined tree before changing runtime behavior. Route unrelated failures to separate owners. Use [GA 02](../../prd/GA_02_Stable_Release.md) for candidate selection and release decisions.

## Testing Strategy

Start with existing native tests, targeted failure controls and sampled playback. Use the [existing recovery workflow](../../../.github/workflows/reliability-qualification.yml) for bounded recovery. Do not infer detection performance from a build with detection engines disabled.

## Risks and Mitigations

- **Retention bias**. Compare policy-eligible windows only. Missing independent trigger evidence stays unknown.
- **Different builds**. Attribute field observations to deployed versions and repeat only affected checks on a changed candidate.
- **False positives**. Check actual writer mode, clock rounding and catalog state before classifying any apparent gap.

## Reviewer Notes

- The original plan received independent review. This narrower revision was reviewed locally against both writer call sites, health and fleet consumers, retention tests and existing recovery evidence. It replaces the earlier twenty-task proposal.
