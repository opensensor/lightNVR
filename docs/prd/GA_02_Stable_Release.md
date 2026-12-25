# GA 02 — Safe upgrades and the 1.0 release decision

**Proposed for 1.0.0 · 2026-12-25 · Owner** — Release maintainer, with named reviewers for migration, security and recording evidence.

## Problem and outcome

An existing operator can upgrade without losing access, footage or settings.
A new operator can deploy safely using the published instructions. Integrators
know what will remain compatible in 1.x. Maintainers can decide whether to
tag a specific commit using reproducible evidence.

The [release checklist](../../RELEASE_CHECKLIST.md) covers publication.
[ENG 01](ENG_01_Safety_Contracts_TypeScript.md) supplies API and authorization
tests. [GA 01](GA_01_Recording_Reliability.md) owns recording, retention under
pressure and field evidence. This document defines the remaining acceptance work and
the decision that joins them. Start phases 1–3 alongside GA 01's short tests.

## Phase 1 — Publish the support boundary

Before freezing a candidate, add a versioned support table to the release docs.
List build, architecture, install method, storage assumptions, managed or
external go2rtc, optional features, tested browsers and known exclusions.
Propose native Linux amd64 Docker and Debian as the reference installations.
Test each additional combination advertised as stable or explicitly narrow the
claim before qualification. Record separate smoke and API results for published
Rust artifacts. Keep the existing generated Rust freshness gate. A safe Rust
rewrite and new platform ports are outside this release.

Publish the following 1.x compatibility policy with examples and owners.

| Surface | Promise and acceptance check |
| --- | --- |
| [REST API](../api/openapi.json) and media routes | Freeze public paths, methods, required fields, types, error semantics and documented playback behavior. Diff the baseline and replay old clients against the candidate |
| [Events](../EVENT_CONTRACT.md) and [MQTT](../MQTT_INTEGRATION.md) | Preserve documented topics, identifiers, envelope and field meanings. Replay captured synthetic events through a subscriber |
| [Configuration](../CONFIGURATION.md) and [Docker](../DOCKER.md) | Load existing keys, environment overrides and volume mounts. Compare effective settings and verify the original media paths remain readable |
| Database and recordings | Support forward migration from listed releases and retrieval by existing recording ID. Internal SQL layout stays private. Document any path migration and recovery procedure |
| Authentication and permissions | Preserve documented login and token flows without expanding effective access. Document intentional security restrictions and remediation |

Compare the last supported 0.x release with the candidate and explain every
incompatibility in migration notes. Save the approved 1.0 baseline for future
CI comparisons. Allow additive changes in 1.x when existing clients still
work. Announce deprecations with replacements before removal in a later major
version. Document urgent security restrictions in the affected release.
Exclude explicitly experimental and internal interfaces by name.

**Exit** — Reviewers can identify supported installations, run compatibility
checks and locate a migration example for each intentional change.

## Phase 2 — Rehearse upgrade, restore and rollback

Extend the [historical upgrade fixture](../../tests/reliability/README.md).
Keep its pinned 0.45.3 provenance checks intact. Add independent manifests for
v0.51.3 and the last published 0.x release if different. Use actual previous
binaries and their dependencies. Run each supported direct path on copies.
If an intermediate version is necessary, document and test the entire sequence.

1. Seed continuous and triggered recordings, protected and expired clips,
   detections, zones, schedules, users, scoped tokens, roles and storage paths.
   Capture IDs, timestamps, file hashes, effective permissions and settings.
   Keep raw secrets and database copies outside published artifacts.
2. Stop writers and create a consistent offline snapshot of database, config,
   required secrets and media volumes. Verify a restore to an isolated machine
   with the prior version before attempting migration. Record space, downtime
   and ownership requirements. A database backup alone cannot recover video.
3. Upgrade using the operator instructions. Start twice. Compare the inventory,
   check SQLite integrity and foreign keys, authenticate as admin and restricted
   user, play old clips, search old detections and record new footage. Keep
   retention controlled while comparing inventories.
4. Interrupt a migration on a disposable copy and simulate insufficient space.
   Require a clean retry or an actionable stop with the prior snapshot intact.
   Rehearse rollback by restoring matching binaries and snapshot to clean
   volumes. Preserve post-upgrade footage separately and document the recovery
   point and any manual import limits. Never assume an older binary can read a
   migrated database.

**Exit** — Every declared path passes twice-started upgrade and verified restore
with zero unexplained missing or duplicated records, changed protected hashes,
invalid references or expanded privileges. Publish the tested rollback guide.
The broader [OPS 01 backup product](OPS_01_Backup_Restore.md) is optional.

## Phase 3 — Verify deployment and access control

Run from clean persistent volumes and again after migration. Reuse the
[contract suites](../../tests/contracts/) and [browser tests](../../tests/integration/specs/).
Exercise packaged services under their documented runtime identities.

- **First run.** Make the recommended network deployment require a unique
  bootstrap secret or local-only enrollment before remote access. Test that a
  remote client cannot claim a fresh installation with a shared default.
  Cover preconfigured credentials, forced replacement, session invalidation,
  MFA and restart. Address the exposure described in the current
  [Docker first-run guide](../DOCKER.md) before signing off.
- **Access.** Compare anonymous, restricted, administrator, scoped token and
  revoked-session requests for live media, recordings, exports, deletion,
  configuration and credentials. Include direct media URLs and mixed-camera
  batches. Assert denied operations disclose no protected data and cause no
  unauthorized writes. Repeat after permission changes.
- **Deployment.** Verify documented ports, proxy/TLS assumptions, volume
  ownership, persistence after container replacement and behavior on unwritable
  mounts. Confirm logs, diagnostics and support bundles omit credentials.
  Complete live view, search, playback and export on desktop and a physical
  mobile browser. Record versions and limitations.
- **Review.** Triage sanitizer, static analysis, CodeQL, dependency and image
  findings against shipped artifacts. Record severity, reachability, owner and
  fix or rationale. Block on unresolved applicable high or critical findings,
  unauthorized access, credential exposure or reproducible memory corruption.
  Keep sensitive details in the private review record.

**Exit** — Attach a sanitized case matrix with expected and actual outcomes,
regression tests for fixes and a reviewer decision for each remaining finding.
A skipped check is open until run or shown inapplicable to the declared scope.

## Phase 4 — Decide on one candidate

Use the existing [release process](../RELEASE_PROCESS.md). Treat a candidate
as an immutable commit and build manifest. No prerelease tag format or extra
0.x release is required.

1. Freeze feature merges. From a clean checkout with pinned submodules use
   `scripts/release.sh 1.0.0 --prepare-only` when ready. Wait for generated Rust
   updates and identify the final main SHA. Build candidate packages from that
   SHA with release flags. Retain checksums, dependency pins and build logs.
2. Run required CI and Rust freshness on that SHA. Run the
   [manual recovery workflow](../../.github/workflows/reliability-qualification.yml)
   and verify its actual SHA. Supplement its limited build with GA 01's
   focused detection checks and retained-history review. Collect field feedback on the
   candidate and classify every reported regression before deciding.
3. Create a dated decision record under [validation](../validation/). Include
   SHA, artifact hashes, environment, test commands, expected and observed
   results, failures, limitations, issue links, owners and reviewer dates.
   Require an explicit pass for every row below. Missing evidence means hold.

| Required evidence | Reviewer |
| --- | --- |
| GA 01 focused checks, #1825 disposition, recovery and retention evidence | Recorder maintainer |
| Support table, compatibility diff, client replay and migration notes | API maintainer |
| Upgrade inventory, restore comparison and rollback rehearsal | Storage maintainer |
| First run, permissions, deployment and findings review | Security reviewer |
| Candidate CI, Rust freshness, package smoke tests and documentation | Release maintainer |

4. If main moves, stop publication and recheck the final SHA. Repeat CI and
   affected tests. For changes affecting recording, rerun the relevant capture
   and recovery checks. Keep field observations tied to their deployed versions. Carry
   forward other results only with documented input equivalence and reviewer
   approval. Keep the decision record outside the frozen branch until after
   tagging to avoid changing the commit under review.
5. With all rows passed and main still at the reviewed SHA, use
   `scripts/release.sh 1.0.0 --publish-only`. Verify the tag target, publishers,
   image digests and downloadable packages. Compare shipped build inputs with
   the manifest. Install the published artifacts and repeat first login,
   capture, playback and upgrade smoke tests before announcing availability.

**Stop conditions** — Hold for unexplained footage loss, corruption, failed
restore, security blockers, unsupported breaking changes in a promised surface
or a failed required check. Record lower-impact defects with an owner and
public limitation. If publication fails, withhold the announcement, document
affected artifacts and follow the release recovery procedure. Never move a
published tag.
