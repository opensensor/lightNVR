# LightNVR PRDs

This folder collects Product Requirement Documents that scope larger pieces of work.  They are deliberately written as Markdown (rather than the historical `.docx` PRDs at the repo root) so they can be reviewed in PRs and linked from issues.

Each PRD is self-contained: problem, goals, requirements, phasing, acceptance, related issues.

**Status review**: Engineering, Storage 02, and Integration 01 were reconciled
against current `main` on 2026-12-23; other entries retain their separately dated
reviews (including the 2026-08-25 UXD baseline). “Implemented” below means the
planned implementation slices are present; manual, beta, performance, provider,
or hardware acceptance may still remain where the individual PRD says so.

## Active PRDs

### 1.0.0 release readiness

These two proposals define the 1.0 decision. Their thresholds are proposed
acceptance criteria. Qualification results remain open.

| PRD | Outcome |
| --- | --- |
| [GA 01 — Recording reliability and recovery](GA_01_Recording_Reliability.md) | Review retained footage, verify gap and completion reporting, and investigate #1825 |
| [GA 02 — Safe upgrades and the 1.0 release decision](GA_02_Stable_Release.md) | Define 1.x compatibility, verify upgrades, rollback and access control, then qualify and publish one candidate |

### Engineering

| PRD | Topic | Current state |
| --- | --- | --- |
| [Engineering 01 — Hardening & Permission-Aware API Contracts](ENG_01_Safety_Contracts_TypeScript.md) | Canonical OpenAPI JSON, discovery scoped to the current user/token, API validation, and operational regressions | #835–#838 merged, with the inventory reconciled to current main: 240 OpenAPI operations across 176 paths and ten explicit protocol/internal dispositions cover the 250-route inventory. Local recovery qualification merged in #858. Remaining F13/F14 deferred; F15 documentation reconciled, production acceptance open. C-authoritative curated Rust conversion is under discussion, not committed; encryption remains deferred |

Engineering 01 was restored from the superseded #693 PRD and rewritten against
current `main`. Its earlier engineering-foundation task tracker is retired.
The other roadmap entries below retain their separately dated status reviews.

### UX / Design

| PRD | Topic | Driving issues |
| --- | --- | --- |
| [UXD 01 — Mobile-First UX Foundation](UXD_01_MobileFirstFoundation.md) | T1–T6 implemented; beta, Lighthouse, and final cross-device/manual outcome validation remains | [#399](https://github.com/opensensor/lightNVR/issues/399) |
| [UXD 02 — Live View Ergonomics](UXD_02_LiveViewErgonomics.md) | P0–P3 implementation present; manual coarse-pointer, iOS/Android fullscreen, and cross-device acceptance remains | [#326](https://github.com/opensensor/lightNVR/issues/326), [#397](https://github.com/opensensor/lightNVR/issues/397), [#399](https://github.com/opensensor/lightNVR/issues/399) |
| [UXD 03 — Recordings & Timeline UX](UXD_03_RecordingsAndTimeline.md) | P0–P3 implementation complete; populated/busy-day automated audit merged in #859. Manual/device and beta acceptance remains | [#331](https://github.com/opensensor/lightNVR/issues/331), [#399](https://github.com/opensensor/lightNVR/issues/399) |
| [Mobile viewing follow-up](UXD_Mobile_Viewing.md) | #840 layout, #855 thumbnail-free Grid/navigation, #859 Timeline/Investigation workflows and follow-up fixes merged. Complete real-camera handoff and physical-device qualification deferred; not gates for Rust exploration | Phone live-view review, 2026-11-07 |

### Features

| PRD | Topic |
| --- | --- |
| [Recording Retention Policies](PRD_Recording_Retention_Policies.md) | Per-stream retention and deletion policies (implemented — see [the summary](../internal/SUMMARY_Recording_Retention.md) and [the API quick reference](../QUICKREF_Retention_API.md)) |
| [Storage 02 — Hot Storage & External Recording Archive](STORAGE_02_Hot_Cold_Archive.md) | NVR implementation delivered (2026-09-13): bounded hot PVC storage, dedicated bucket or mounted archive, protected indefinite retention, unified playback and cleanup; extends Storage 01. Provider qualification and cloud control-plane rollout remain outstanding — see [Storage & Archive](../STORAGE_ARCHIVE.md) |
| [Integration 01 — Event Evidence & YA-WAMF](INT_01_Event_Enrichment_YAWAMF.md) | In progress: P0 contract and P1/P2 lightNVR observation/evidence/classification pieces are implemented on current `main` and unit/contract tested; [deployment recipe](../integrations/YA_WAMF.md) published. Cross-repo E2E (X1, X3), saturation gate (X2) and real-camera pilot (A14) remain |

### Fleet control plane

These PRDs turn the 2026 competitive audit into independently pursuable work. The
order is intentional: later PRDs reuse the camera identities, selectors, events,
and policy primitives established earlier.

| Order | PRD | Outcome | Implementation state |
| --- | --- | --- | --- |
| 1 | [Fleet 01 — Camera Identity & Organization](FLEET_01_Camera_Identity_Organization.md) | Stable camera identity, location hierarchy, tags, and smart collections | P0–P3 implemented; acceptance reconciliation remains |
| 2 | [Fleet 02 — Scoped Authorization & Audit](FLEET_02_Scoped_Authorization_Audit.md) | Action-level permissions over reusable fleet scopes | P0–P2 substantially implemented; groups and schedules remain; audio authority landed in #835 with compatible-fork/deployment limits; SSO deferred |
| 3 | [Fleet 03 — Event Bus & MQTT Routes](FLEET_03_Event_Bus_MQTT_Routes.md) | Durable provider-neutral events for cloud and automation consumers | P0–P2 complete; P3 in progress with health, recording-gap, storage-pressure, and storage-target transition producers wired |
| 4 | [Fleet 04 — Fleet Explorer & Bulk Operations](FLEET_04_Fleet_Explorer_Bulk_Operations.md) | Operate hundreds of cameras through search, queues, templates, and jobs | In progress — much of P0 plus personal/shared saved views and offline/degraded queues are present; scalability acceptance, remaining P1 queues, and P2–P4 remain |
| 5 | [Storage 01 — Multi-Target Storage Lifecycle](STORAGE_01_Multi_Target_Lifecycle.md) | Policy-driven placement, migration, retention, and capacity management | P0–P3 implementation complete; external adapters await a concrete integration, while field/scale and event-upgrade acceptance remain |
| 6 | [ONVIF 01 — Capability Onboarding & Events](ONVIF_01_Capability_Onboarding_Events.md) | Reliable discovery, profile pairing, capability inventory, and normalized events | In progress — P0 persistent discovery inventory and explicit claim workflow implemented; time/auth diagnostics, capability snapshots, generalized events, and batch staging remain |
| 7 | [ONVIF 02 — Metadata & Edge Recovery](ONVIF_02_Metadata_Edge_Recovery.md) | Profile M analytics and Profile G recording backfill | Later |
| 8a | [Operations 01 — Backup & Restore](OPS_01_Backup_Restore.md) | Complete, verified, operator-safe system recovery | Later |
| 8b | [Operations 02 — Evidence Cases & Integrity](OPS_02_Evidence_Cases_Integrity.md) | Case holds, chain of custody, and verifiable exports | Later |
| 8c | [Operations 03 — Host & Hardware Health](OPS_03_Host_Hardware_Health.md) | OS/container pressure, hardware precursors, incident events, and loss-of-contact signaling | Implemented; physical threshold calibration remains |
| 8d | [UXD 04 — Maps & Operator Views](UXD_04_Maps_Operator_Views.md) | Spatial navigation, shared layouts, and camera sequences | Later |
| 8e | [Privacy 01 — Masking & Exclusion Zones](PRIVACY_01_Masking_Exclusion_Zones.md) | Camera-side privacy masks with explicit software fallback | Later |

The numeric ordering expresses dependency order, not release promises; the
“Later” entries remain deliberately unscheduled. SSO is not a standalone
near-term project: it is the final, customer-triggered phase of Fleet 02. The
trigger is a committed organizational deployment with a real IdP and named
administrative counterpart, such as an SJC-scale adoption.

The three UXD PRDs share a primitive — an `<AsyncButton>` / `useAsyncAction`
hook — defined in PRD 01 and consumed by 02 and 03. PRD 01 P0 has landed, so the
remaining UXD work can build on that shared primitive.

## Implemented roadmap work missing a canonical PRD on `main`

The Investigation Workspace planning documents were created on the unmerged
`docs/investigation-workspace-prd` branch, while the implementation itself was
merged. Its P0–P3 slices are present on `main`: capture-time camera identity and
multi-camera review, paginated/faceted search, metadata region search, thumbnail
drill-down, durable bookmarks, and protect/download handoff. P4 archive and edge
source resolution remains dependent on Storage 01 and ONVIF 02. Restoring and
reconciling the canonical Investigation PRD is a documentation task, not a missing
implementation slice.
