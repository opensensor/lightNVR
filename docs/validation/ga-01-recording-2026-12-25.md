# GA 01 recording verification — 2026-12-25

**Decision** — The targeted native checks passed. Keep
[#1825](https://github.com/opensensor/lightNVR/issues/1825) unverified on
ZimaOS. No evidence links the defects below to that installation. The
[GA 02](../prd/GA_02_Stable_Release.md) candidate SHA, generated Rust build and
manual recovery workflow are pending. No release or cloud changes were made.

## Retained footage

The read-only field sample covered three continuously recording cameras with
detection enabled, 30-second segments, no scheduled pauses and 20-day
retention. The observed pod ran lightnvr-rs 0.51.3. Its version does not
establish which versions produced older clips. For each camera compare
successive starts to the maximum preceding end, excluding protected older rows.

| UTC window in December 2026 | Completed continuous rows | Observed internal gaps |
| --- | ---: | --- |
| 5th 09:20–09:50 | 178 | None |
| 25th 04:50–05:20 | 166 | 139, 143 and 146 seconds, coincident with pod replacement |
| 25th 08:30–09:00 | 178 | One second on one camera |

Three recent files decoded a first frame and differed from catalog duration
by at most 0.08 seconds. Three older boundary samples had archive metadata
but no local file. Archive playback and the cloud timeline were unverified.
The 3,278 sampled recent detection rows on two cameras linked to same-camera
recordings spanning their timestamps. This cannot count absent events or
establish detection-only behavior. These windows sample 522 rows, not the
entire retention period. The replacement interruption is real downtime.

## Native changes and regression evidence

Tested the working changes against 98960b162 with go2rtc 1e64c538 and FAAC
fdfc7da3 in a private source copy. Used Linux amd64, FFmpeg libavcodec 62,
SSL and SOD enabled, MQTT and LiteRT disabled. An initial mixed-header
build crashed in two tests. All six baseline targets passed after matching
the FFmpeg headers and libraries, before runtime edits.

- The existing session reset excluded intentional pauses. Five seconds
  between continuous segments emitted nothing. Six seconds emitted one
  camera-scoped gap. No runtime gap change was necessary.
- A detection fixture reported 920 bytes before finalization versus 1,876
  bytes on disk. Simulated ENOSPC falsely completed the row. Aborted and
  ignored SQLite updates incorrectly advanced completion metrics. Four tests
  failed before the fix and passed after it. The new sequence closes, measures,
  persists and then publishes completion. A valid file survived catalog failure.
- With live streaming disabled on an enabled camera, Fleet skipped recording
  activity while Health correctly showed recent output. The failing Fleet
  regression now passes without changing disabled live availability.

The Debug ASan/UBSan run passed 13 CTest targets, 182 cases, zero ignored.
Run after building the named targets in a matching test build.

```sh
ctest --test-dir "$GA_BUILD" --no-tests=error --output-on-failure \
  -R '^test_(authorization_snapshot|event_detection_adapter|db_recordings_extended|recording_file|recording_camera_scope|api_handlers_fleet|mp4_segment_boundaries|stream_metrics|udt_recording|storage_retention_sqlite|storage_manager_retention|storage_pressure|storage_reconcile_incomplete)$'
python3 tests/integration/synthetic-onvif-prebuffer.py \
  --lightnvr "$GA_BUILD/bin/lightnvr" --go2rtc "$GA_GO2RTC"
```

## Trigger and playback checks

The existing ONVIF fixture produced a 31.3-second clip with the expected
pre-trigger and post-trigger colors after the finalization fix. For the
following manual checks, temporary variants of that fixture used one
loopback H.264 source at 10 fps, one-second GOP, no continuous recording or
live streaming, one-second detection interval and 8s/3s buffers. Run each
detector separately with a quiet red source for 15 seconds, introduce the
stimulus at 16 seconds, then switch to blue at 23 seconds.

| Detector | Stimulus | First Docker download |
| --- | --- | --- |
| Motion, threshold 10 | Flashing white rectangle at 320×240 | 20.5s, 18,159 bytes |
| SOD VOC, threshold 50 | Centered 320px-high cardinal on 640×480 using the [pinned X1 inputs](../../tests/integration/yawamf_e2e/README.md) | 21.5s, 308,479 bytes |

Both non-root, network-isolated Debian containers used the locally built
Release binary and dependencies with disposable bind-mounted storage.
Neither produced a clip during the initial quiet control. Both first
downloads decoded with FFmpeg and matched catalog sizes. A second motion
trigger after the first close produced another playable clip. The test
includes a full-frame color change and does not establish a duplicate.
An earlier instrumented Debug object replay timed out with roughly seven
seconds per inference. The Release replay detected the bird at about 96%.

Local Chrome checks used existing web assets with the modified native server.
Health and Fleet agreed on recent completion for admin and a viewer scoped
to the test camera. Both motion and bird clips advanced in the timeline
for both roles.
These were controlled local inputs, not the reporter's camera, storage,
packaged ZimaOS environment or exact configuration.

Use the [historical recovery receipt](recovery-qualification-2026-11-07.md)
only within its stated bounds. Recheck the final candidate via GA 02 and
retain the field observations separately.
