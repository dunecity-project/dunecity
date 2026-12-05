# Release and hosting operations

Operating contract updated 2026-11-14. This is the entry point for Codex, Claude,
Hermes and human maintainers. Check current branches, workflows and release state
before acting; historical version numbers/run IDs below are examples, not defaults.

Read [Release execution contract](#release-execution-contract) before starting
qualification. It governs readiness, parallel execution, evidence reuse and stalls.

## Repositories and destinations

| Purpose | Repository / local staging checkout | Destination |
| --- | --- | --- |
| Game and release automation | `dunecity-project/dunecity`; `~/Documents/projects/dunecity-feature-batch` (`integrate/feature-batch`, `build-int`) | GitHub Releases; SourceForge Files and dedicated source refs |
| Main website | `VR48/dunelegacy.com`; `~/Documents/projects/dunelegacy.com` | https://dunelegacy.com via **Deploy to Droplet** |
| Historical SourceForge repository | `ssh://svan058@git.code.sf.net/p/dunelegacy/code`; `~/Documents/projects/dunelegacy-code` | `master` holds Legacy history/old website; `dunecity` holds latest released game source |

The legacy website files are `sourceforge_website/` in both game checkouts.
Main website files are `website/` in the separate website repository. Do not
confuse pushing website source with publishing it to SourceForge web hosting.

## Organization transfer (2026-09-30)

The game repository now belongs to `dunecity-project`. The website repository
remains `VR48/dunelegacy.com`. GitHub Pages now uses
`https://dunecity-project.github.io/dunecity/`.

Keep the old repository locations vacant: recreating `ggtothemax/dunecity` or
`VR48/dunecity` can destroy redirects used by installed clients and release links.
The old update-feed and Dune2R catalog URLs were checked after transfer and still
returned the same content. Preserve the update-signing key for existing clients.

The in-game feedback service needs a token scoped to the new organization-owned
repository. Its successful responses must retain the old
`https://github.com/ggtothemax/dunecity/issues/N` prefix for installed clients.
See the website repository's `docs/game-feedback.md` for that compatibility rule.

## Signed desktop updates from 1.0.731

See [desktop updates](desktop-updates.md) for platform behavior, the local signing
key/profile prerequisites and validation. Stable Mac packages now require
Developer ID signing and Apple acceptance. The Windows EXE enables the updater;
the portable ZIP remains available. Stable feeds and binaries are uploaded to a
draft before publication. Do not replace assets in an already published release;
use a new version. No update feed is emitted for `latest-dev`.

## Development identity and official release opt-in

Normal staging, local agent builds and non-release CI builds use
`DUNECITY_RELEASE_BUILD=OFF` (the CMake default). Their runtime label is
`<last release version>dev`; do not bump the numeric version just to identify
development work. `CMAKE_BUILD_TYPE=Release` selects optimized
code, not official release identity.

Only an explicitly requested official build configures with
`-DDUNECITY_RELEASE_BUILD=ON`, giving the plain numeric runtime label.
Apply that opt-in at each release channel's configure step:

| Channel | Official release identity |
|---|---|
| macOS, Windows, Linux | Stable-tag release jobs and deliberate local official builds pass `-DDUNECITY_RELEASE_BUILD=ON` to CMake. `scripts/build.sh --release-build` is the explicit helper opt-in. Ordinary staging/PR/main builds remain OFF. |
| Browser | The published stable-tag build and an authorized browser hotfix pass `-DDUNECITY_RELEASE_BUILD=ON` through `emcmake cmake` (or `scripts/package-web.ps1 -ReleaseBuild`). Ordinary web development/CI remains OFF. |
| iOS device, IPA, TestFlight | Use `scripts/build-ios.sh --device --release-build` for a deliberate official device build. `--ipa` and `--testflight` are explicit distribution requests and select ON automatically. Normal simulator/device builds default to dev. |
| Android | Official release APK builds pass `-DDUNECITY_RELEASE_BUILD=ON` to CMake (`scripts/package-android-apk.ps1 -BuildNative -BuildApk -ReleaseBuild`). Workflow package probes/candidates remain dev unless explicitly requested as official with both `android_package_probe=true` and `android_release_build=true`; a stable tag alone does not opt Android in. |

CMake caches this option: when returning an official build tree to staging or
agent work, explicitly reconfigure with `-DDUNECITY_RELEASE_BUILD=OFF`; do not make
dev builds official merely because they use Release optimizations or reuse a tree.
Keep `PROJECT_VERSION` and the `VERSION` macro numeric. Packaging/updater versions,
protocol/save/mod compatibility metadata, `CFBundleShortVersionString` and iOS
`CFBundleVersion` stay unchanged; the `dev` suffix belongs only to runtime display
identity (and macOS Finder's long version/Get Info description).

## Release execution contract

Use the existing workspace coordinator, queue and CI; do not build another release
orchestrator. These rules change execution order, not the required channel gates.

### Establish readiness before long runs

1. Name one release coordinator and pin the full 40-hex committed source SHA.
   Record required gates and their owners in the release evidence directory under
   `~/Documents/projects/outputs/release-X.Y.Z/`. Each gate records its command,
   source SHA, configuration, machine, state, timestamps and evidence path.
2. Read `~/.local/state/compute-watch/latest.md`,
   `~/.local/state/agent-workspace/reports/compute-watch-alerts.md`,
   `agent-workspace status` and `dunecity-queue status -v`. Check actual host
   reachability, admission holds and platform capability. AWS game capacity is
   not CTest capacity. Air work must be positively classified headless.
3. Budget physical free bytes for the next phase: the unchanged 25 GB hard reserve
   plus its measured or conservatively bounded peak scratch/package footprint.
   Research admission on Mini requires 60 GB free; release phases use their own
   explicit budget rather than overriding the hard floor. Recheck before each
   phase. Clean registered disposable assets or offload verified copies, never
   active artifacts, pinned snapshots or sole-copy failure evidence.
4. Inspect the harness at the pinned SHA, its required assets and packaged-runtime
   inputs. Prove admission and one representative required test/game before
   submitting a large dependent matrix. Count that canary toward its required
   scope where valid; do not invent an extra suite. AI observer-off canaries must
   prove the strict verifier receives required per-house research evidence.
   An earlier source-cache prewarm is not proof the archive still exists: verify
   its identity immediately before consumption using existing canonical checks.

### Execute independent work concurrently

Start PR CI and independent native-platform checks together with readiness work.
Before starting a real production reservation, pause new Mini research admission
through the queue's supported controls, notify its owners and cancel all accepted
Mini research through acknowledged queue cancellation. This includes study/probe
batches admitted as verification or Mac work. Retain their evidence and wait for
their owned processes to be reaped before admitting the production lane; never
kill arbitrary process groups or override another owner's reservation. Ordinary
staging checks and gate proofs preserve accepted research unless separately
authorized. Retain artifact pins and use the exact reservation token for release work. Keep
Mini-only GUI, signing/packaging and simulator phases on one ordered lane.
Fan suitable pinned AI games out to reachable Linux/AWS hosts after the canary.
No Pro/PC availability assumption; unavailable platform coverage is held, not passed.
The research controller stays paused until release evidence is recorded and the
reservation is explicitly released. The one-heavy-build rule still applies.

Capture `dunecity-queue reservation pause --cwd "$CHECKOUT" --rev "$FULL_SHA"
--owner "$OWNER" --reason production --budget-gb "$PHASE_BUDGET_GB"` as private
JSON outside uploaded evidence. Its `id` is a bearer token: never print it.
Use `reservation phase TOKEN Mini-reserved --owner OWNER`, followed by
`building`, `publishing`, `verifying` and `completed`, attaching measured budgets,
artifact paths and run IDs. Only the owner explicitly calls `reservation resume`;
a completed upload does not implicitly resume research.

Use one pinned queue submission per positively classified headless scope:

```sh
agent-workspace run --project dunecity --owner OWNER --tests --wait -- \
  dunecity-queue ctest --cwd /Users/stefan/Documents/projects/dunecity-feature-batch \
  --rev FULL_SHA --priority 5 --tag release-X.Y.Z --owner OWNER -R CLASSIFIED_REGEX
# Capture the returned JOB_ID; follow outside the workspace wrapper:
dunecity-queue report JOB_ID --follow
```

Replace placeholders with the actual identity, full SHA and headless test
allowlist. Partition GUI/headless scopes without omissions or overlap.
`dunecity-queue ctest` has no host-selection flag: a graphical regex alone does
not keep work off the Air. Run graphical scopes through the existing coordinated
native lane on a verified non-Air host, for example on the Mini:

```sh
agent-workspace run --project dunecity --owner OWNER --tests --wait -- \
  ctest --test-dir /Users/stefan/Documents/projects/dunecity-feature-batch/build-int \
  -R GUI_REGEX --output-on-failure --no-tests=error -j1
```

Confirm that tree's source/configuration matches the recorded gate inputs;
native execution requires committed staging and the normal source freeze.
Queue wrapper exit 0 and a job ID mean **accepted**, not completed or passed.

### Bound stalls and preserve completed work

- Agents report `preparing`, `submitted`, `running`, `passed`, `failed` or
  `blocked`. Running requires a live operation/job identity and start time.
  After five minutes preparing without launch, report the exact missing input
  or guard; do not silently expand a wrapper or wait for redundant approval.
- After an admission timeout, first check for an accepted job to avoid duplicates.
  Preserve the failure and measure archive creation, extraction, unit discovery,
  cleanup and publication separately with existing diagnostics before retrying.
  Do not increase deadlines, weaken assertions or repeat an unchanged failure.
- After ten minutes with no new phase evidence, the coordinator investigates and
  names the owner and next action. This is an escalation interval, not permission
  to terminate a legitimate long test or cluster job. Distinguish a product
  failure from a harness failure, unavailable host and work never launched.
- Reuse completed passes when the required gate's inputs are unchanged: source
  dependency closure, harness, assets, configuration, toolchain and platform.
  Keep the actual tested SHA and record explicit equivalence evidence for reuse
  across commits. Docs-only changes do not restart game qualification. Harness
  fixes rerun affected gates; runtime changes invalidate affected consumers.
  Never relabel old results as tested at the new pin.
- Progress updates state published production version, completed gates, currently
  running operations and the single critical-path blocker. Preparation is not
  execution; CI success is not publication. No ETA without measured throughput.

### Qualification versus balance research (2026-11-29)

Main approved separating the 720-case infantry balance study from release
qualification. Those unchanged arm/terrain/pair/seed cases use the explicit
`research` tier, which never inherits `nightly`, `integration` or `release-smoke`;
configuration rejects mixed research/qualification labels. Other tiers retain
their complete nightly coverage. Do not alter or cancel an already admitted plan
to apply this scope change: its original source and every selected case remain
authoritative until terminal.

Default-OFF behaviour and compact selector/current-and-legacy-save checks remain
mandatory through `infantry_balance_fixture` and `infantry_balance_activation`.
They and `front_line_garrison_probe` are nightly-only general native probes, not
duplicated Mac integration work. Their commands, assertions and budgets stay.
This does not select an experimental variant for the Air or public builds.
Two compact nightly paid-squad sentinels also preserve the real 14-case
compatibility selection: variant 7, open Soldier-versus-Trike and city
Trooper-versus-Tank, seed offset 0/count 2, both starting sides and the unchanged
1800-credit budget. Their commands/assertions/resource limits match the study
shards, but their names and output directories are qualification-specific.
All 720 study shards remain available under `research`; only those two compact
sentinels join the release plan (the first cut is 946 to 228 AWS cases).

Both the registration helper and final global CTest audit enforce the disjoint
tiers, including raw `add_test` calls. Metadata regressions consume both actual
enforcers. Every CMake/test-metadata change must also pass a full real project
`cmake` configure of `build-int` before handoff; a small metadata fixture alone
does not establish that the project configures.


Run the study explicitly at research priority 10, never as release qualification:

```sh
agent-workspace run --project dunecity --owner OWNER --tests --wait -- \
  dunecity-queue ctest --rev FULL_SHA --purpose research --priority 10 \
  --machines aws aws-mel2 aws-mel4 -L research -R '^infantry_balance_matrix_'
```

### Deployment latency lessons (2026-11-14)

The objective is shorter approval-to-live time, not fewer correctness checks.
Record both the original request/approval and candidate-ready time, so preparation
is visible rather than moved outside the reported duration. Separate queue,
dependencies/configure/compile, tests, signing/notarization, downloads/uploads,
publication and live-channel verification. Measure the critical path; do not sum
concurrent jobs or extrapolate a subset test speedup to the whole release.

| Observed delay | Durable mechanism | Verification / limit |
| --- | --- | --- |
| Broad Mac tests on the tag path; serial isolated probes | Prequalify exact frozen SHA; consume receipt; 71 isolated probes use processor weights | Native 62-probe passes and nine-probe 4:15 pass; full-suite new-path timing still requires first use |
| Version bumps discarded usable caches | Dependency fingerprint and same-backend fallback; default-branch cache warm | PR125 hosted Mac 38/38 in 3:52; this is integration, not the broad suite |
| Feed downloads looked like dirty source | Run/attempt-scoped `RUNNER_TEMP` inputs/outputs | Real fixture signing plus clean Git status; tracked-source gate unchanged |
| Serial feed artifact transfers | One filtered multi-artifact download into separate named directories | All three required archives remain mandatory; missing inputs fail signing |
| Website links changed but visible labels stayed old | `update-website-release.py` updates current desktop copy and URLs together | Mobile/history preserved; old feature prose replaced by current notes link, not relabelled |
| Merged fixes assumed to be deployed | Explicit host-gate/hash activation and first-use evidence | Coordinator records installed/enabled/proven separately; no synthetic stable release |
| Repeated optimistic ETAs | Per-phase measurements and named remaining operations | Report channel state and uncertainty; never call an upload live verification |

Feed signing downloads exactly the Windows installer, Linux packages and Mac
package artifacts concurrently under
`$RUNNER_TEMP/dunecity-update-input-$GITHUB_RUN_ID-$GITHUB_RUN_ATTEMPT` and writes
feeds under the corresponding `dunecity-update-feeds-...` directory. The 867
`.git/info/exclude` entries were a recovery workaround only; new workflows must
work on a fresh runner clone without them. Preserve artifact digest validation,
exact source admission and required-input failures. Existing successful 867
packages are immutable and do not need rebuilding for this repair.

Prepare release notes with the candidate. The website helper preserves a current
handwritten feature paragraph; if it belongs to an older version, it replaces it
with a current release-notes link instead of claiming old features are new.
Detailed release history continues through the existing changelog generator.

For every process rollout retain one matrix of lesson, implementation, installed
state and acceptance evidence. Hindsight holds dated findings, the runbook holds
implementation commands, policy holds cross-agent rules and the shared release
skill holds portable procedure. A pending real qualification/production consumer
must remain explicit; do not invent a new tag merely to prove automation.

### Test tiers and frequent staging

- Pre-push gate for public staging pushes (Main, 2026-11-29, after the bounded
  `integration` set missed nightly reds twice, on 414779718 and 723c6c02c): run
  the full AWS qualification selection (the same nightly/headless selection the
  qualifier uses) on the exact candidate SHA through the queue, plus Mini
  `perf_regression` and the Mini quick (non-game) part of that selection. Push
  only when all of it is green. A bounded `integration` pass alone is not enough
  for a public staging branch push.
- Combined early readiness (Main, 2026-12-05): use `scripts/release-ready.py` on
  the frozen combined committed HEAD, not after each individual repair. Submit
  Mini quick, Mini `perf_regression`, the unsigned static-SDL Mac package/pointer
  export reproduction and the full AWS selection together; collect every failure
  before reporting one table to the introducing owners and Main. Exercise the
  real agent-seat tests from a cold private probe cache. Retain the real configure
  and exact-candidate credential CLEAR receipts; queue acceptance is not a pass.
  Local unsigned reproduction cannot stand in for hosted or official qualification.
  Enable the supervised changed-HEAD service only after its first 883 proof and
  integrator review. Coalesce to the newest eligible committed HEAD at most once
  an hour, priority 110 below targeted 120 and above research 10. Limit AWS to six
  runs per UTC day (about US$2.40/day at the measured three-worker price); AwsSeat
  owns each bounded hold lift and restoration. Mini/Mac checks still run for every
  eligible HEAD when AWS quota is exhausted; AWS is then **HELD**, never green.
  The first proof uses priority 10 and preserves already accepted MCV work.
- Native result reuse is separately opt-in and OFF by default. After review and
  Main's activation, the trusted Mini qualifier may set
  `DUNECITY_QUALIFICATION_GATE_ROOT` to the retained per-SHA gate root. It imports
  the identical SHA's complete Mini quick/performance and AWS native results
  through the canonical queue, never rerunning those cases. Every attempt needs
  immutable native CTest build/toolchain provenance and the operator-approved
  SDK/host profile frozen at queue admission. Worker node/unit/config bytes,
  CMake recipe and compiler selection must match that profile. This retains
  installed-toolchain trust and records actual compiler hashes; it does not
  create an independent compiler-hash allowlist. Old jobs cannot be backfilled
  from current preparation records. Evidence expires 24 hours after
  canonical queue admission. Stale source, duplicate/missing cases, incomplete
  plans and locally labelled unsigned reproductions are rejected, with no
  automatic test fallback. Official signing, package and live checks remain
  separate. No workflow binding or service is enabled by this code change.
- Model-free per-HEAD preparation is a local queue payload under
  `agent-workspace run --project dunecity --owner OWNER --tests --wait --`:
  `python3 scripts/release-ready-prepare.py --cwd CHECKOUT
  --sha FULL_SHA --owner OWNER --directory OUT --gitleaks PINNED_BINARY
  --baseline-receipt CLEAR_PREFIX --baseline-sha256 PREFIX_DIGEST`. It performs a
  real configure of that checkout's existing `build-int` and the pinned offline
  history/full-blob credential scan together. `OUT/configure.json` and
  `OUT/credential-clear.json` are the entry point's prerequisite inputs; any red
  remains red. The trusted prefix must be an ancestor with the exact supplied
  digest; it is never guessed from another branch. Evidence and scanner controls
  stay outside source, with no raw secret logs/blob exports or provider calls.
  This explicit command does not enable a watcher, AWS admission or publication.
- When the `pc` cluster host is available, the same gate builds the exact candidate
  there with MSVC (`--machines pc`, one cheap test so the queue prepares the full
  tree) and needs it green (Main, 2026-11-30, after Windows-only compilation errors).
  If `pc` is unavailable, record **MSVC pre-push build not covered**; it is not a
  prerequisite and a Mac/Linux receipt is not substitute coverage (Main, 2026-12-05).
  The actual Windows CI build must still be green before qualified publication or release.
- Source-only benchmark tags can be published separately with Main's explicit approval
  only after reviewing their actual workflow `on:` filters and confirming that the tag
  names trigger no build, qualification, package or publication lane (Main, 2026-12-05).
  Use new immutable tags, never move existing ones. This does not waive the public
  staging branch gate or any package/release qualification.
- `integration` is the bounded ordinary change gate; `nightly` retains broad
  regression coverage and collects every result without stop-on-first-failure;
  `release-smoke` checks the actual packaged candidate. Capability labels
  (`headless`, `gui`, platform and `packaged`) are independent of tier.
- Only tests with a real official-runtime input qualify as packaged smoke.
  A source-linked menu/gallery probe is not packaged evidence. The pointer
  regression remains required; a passing build or hidden-window launch is not
  a substitute. Keep GUI automation off Air.
- Reuse one sealed fixture per source/toolchain/runtime identity, not per test
  case. Cancellation/timeout terminates and reaps the complete owned process
  group. Preserve the failed case's concise evidence, not endless raw traces.
  The seal binds exact source and runtime/toolchain content, not incidental file
  timestamps. Timestamp-only drift gets one fresh full hash plus a stable final
  membership/stat snapshot; the digest must equal the original. Changed members,
  canonical targets, file identity/mode/size or bytes still fail closed with path
  diagnostics. There is no retry loop or resealing of a changed input.
- Green integration batches immediately produce immutable staging packages, with
  a daily safety-net and full-SHA manual dispatch. There is no fixed cooldown
  between different source SHAs; unchanged inputs and existing drafts are reused,
  never rebuilt. Development stays `DUNECITY_RELEASE_BUILD=OFF`, prerelease and
  never Latest. Routine Mac packages use hosted ARM64, not Mini.
  Integration CI retains the exact Mac app ZIP plus a source/version/digest
  deferral marker; the public staging reuse job creates and verifies its normal
  DMG from that ZIP, without compiling, signing or recreating the ZIP. Thus DMG
  generation does not block CI-ready. A missing DMG without a valid deferral
  marker is an error, never permission to rebuild.
  Windows integration CI likewise retains its normal Release/OFF EXE and ZIP.
  Staging downloads only the independently green exact-SHA producer's artifact,
  verifies the original run/attempt, Release/OFF/PCH-off configuration and both
  package digests, and keeps its original build metadata. It does not initialize
  MSVC, restore SDKs, recompile or rebuild the installer a second time. Publication
  still requires every CI job and the exact-source green AWS receipt.
  The standalone CPack recipe must provide its full package description, not
  only the summary inherited by a configured CMake build. Its regression runs
  real CPack on a tiny payload (ZIP everywhere, DragNDrop on macOS); mocked tool
  ordering alone cannot establish that CPack accepts the recipe.
- Browser staging commits only tiny `deploy/staging-browser.json` metadata to
  the website repository; verified immutable archives download into temporary
  storage. Never commit WASM/data snapshots into its Git history. `/play-staging`
  isolates dev/SHA identity, caches, saves and signaling from stable `/play`.
- Headless-nightly qualification runs **before production selection**, alongside
  integration CI from the staging build's `requested` event in `qualify-release.yml`,
  preferring the Mini with hosted fallback. It runs once per frozen source,
  independently of packaging. Automatic requests coalesce to the newest pending
  integration commit; an explicit green-CI candidate is never cancelled by pushes.
  Daily Mac nightly owns GUI-only coverage; Linux nightly remains separate platform
  coverage. Production consumes qualification evidence and does not rerun that suite.
  Mini retains bounded native integration, calibrated GUI/performance/skin and
  packaged-pointer verification. Qualification metadata, plan and JUnit digests
  must agree before Latest.
  Public staging also requires a genuinely green frozen headless-nightly plan:
  authenticated exact-SHA AWS game results plus its legitimate Mini quick checks.
  Accepted failures, incomplete execution and Mac-only receipts cannot publish it.
  `staging-nightly`
  restores/authenticates that receipt in parallel with package assets, without the
  staging-lifecycle or Mini build mutex. Only publication takes the lifecycle lock.
  Its original qualifier run/attempt and all three evidence digests are frozen in
  the publication manifest and reauthenticated by consumers. Previously published
  snapshots remain immutable; they are not restamped as qualified under this rule.
  Report platform CI-ready and qualified-publication times separately. Air dev
  delivery is independent of public package qualification.
  The always-on service selects LAN first through mDNS, keeping the same
  `HostKeyAlias` and strict key verification, and falls back to the configured
  Tailscale route only during read-only readiness. The selected route stays
  fixed through copy/swap and is exported to the copy child; a failed mutating
  stream never retries on another route. Manual installer transport is unchanged.
  Hosted Linux sanitizer checks keep a separate 2 GB compiled-object cache with
  workspace-relative paths and content-checked compilers. Both source CI and
  package jobs still build Debug/ASAN/UBSAN and execute the complete existing test
  set; no cached test result substitutes for execution. Each compile logs cache
  hits/misses so its actual cold/warm cost is measurable without another run.
  Initialize these paths in a runner shell step, never a job-level `runner`
  context. Workflow handoffs require semantic `actionlint`, not just YAML parsing.
  The compact skirmish selector runs as four declaration-order Catch shards on
  the public Linux runner's four cores. CTest logs/detects actual CPU concurrency;
  compilation stays at two memory-bounded slots. The configured-registry/Catch
  enumeration contract requires disjoint, complete coverage of the original
  case names; no seeds, assertions, exclusions or sanitizer flags change.
- Freeze one candidate artifact set and required gates before production.
  Record scoped accepted known failures separately from genuinely blocking
  defects. Do not silently waive a gate or rebuild a successful artifact because
  another publication channel failed.
- Report GitHub, SourceForge, browser, website, TestFlight and Android separately.
  A channel is complete only after verifying its live destination/source/digest;
  resume from those facts rather than restarting the entire release. A missing
  Android upgrade signer holds Android alone, not every other channel.

### Select a qualified candidate, then release it

Freeze the numeric version, combined defaults and full commit **before** qualification.
The version-bump commit must pass integration CI; a `[skip ci]` commit cannot
qualify. Changes unrelated to a blocked release join the next batch. Source changes create a
new candidate; never move a published tag or relabel old test evidence. This first
implementation reuses exact source SHAs only. Documentation can ship separately
without changing the frozen game candidate; cross-SHA equivalence is not automated.

A release may start only from a HEAD whose combined early gate, required platform
CI and authenticated exact-source qualification are green. The release reruns
nothing already covered on that exact SHA with the same harness, assets,
configuration, toolchain and platform; retain the original receipts. Official
identity, signing/notarization, actual packaged-runtime and live-channel checks
remain distinct mandatory inputs.

The local gate does not yet replace the trusted `qualify-release.yml` producer.
For 883, keep the current pre-push and post-push qualification/publication path
unless a separate reviewed trust-path change has landed and been activated.
The approved target is one trusted staging event starting hosted CI and the queue
wave together, with the qualifier authenticating existing complete exact-SHA
plan/JUnit evidence rather than resubmitting tests. That separate change must
reject stale-source, incomplete, duplicate and locally labelled evidence before
it can remove either current qualification edge.


The staging build's **requested** event starts **Qualify release candidate** once,
in parallel with platform CI, after this workflow is deployed on default `main`.
Its source must be the latest trusted integration push with the identical control
recipe. Publication still requires every green platform/test CI job **and** the
complete exact-SHA AWS/native qualification receipt; neither substitutes for the
other. A completed notification does not launch another broad run.
The `dunelegacy_tests` build target also builds `display_version_release_tests`.
Both registered version cases must exist before bounded CTest runs; explicit
CI target lists must not leave the official-version test executable unbuilt.

General gameplay already in the AWS plan is nightly-only, not repeated in bounded
Mac integration. Commands and assertions remain mandatory in that exact-source
qualification, submitted once to `aws`, `aws-mel2` and `aws-mel4`. Mac-specific
native, GUI and calibrated performance checks remain local, as do positively
labelled `infrastructure` admission/lifecycle contracts. The Mac
`qualification_registry_contract` checks the actual configured CTest registry
using the qualifier's gameplay predicate and rejects new duplicated gameplay
in the integration tier. Other bounded checks run in parallel.

For an explicit older green integration candidate, first check whether its
qualification is already running, then:

```sh
gh workflow run qualify-release.yml --repo dunecity-project/dunecity --ref main -f sha="$FULL_SHA"
# After completion, this is the concrete readiness check, before creating a tag:
python3 scripts/release-automation.py reuse-qualification --sha "$FULL_SHA" --directory "$EVIDENCE_DIR/qualification"
```

Dispatch from `main` (`--ref main`): the host gate refuses a qualification workflow run from
any other ref with "platform job ID is not approved", and the refused run then queues a
hosted fallback.

The Mini is optional capacity. The host gate admits only the separately hash-approved
qualification workflow on `main`, with a successful candidate
selection and no production reservation. The workspace and queue atomically admit
one verification lane. With the workflow from PR #128 on `main`, while another agent holds
the workspace gate the qualifier retries every 30 seconds for up to 30 minutes (19 November 2026: both automatic Mini
attempts that day met a held gate, and their hosted fallbacks took about two hours); a
refusal that outlasts that window triggers a hosted run. A lane that started is never
retried. An offline
or occupied runner gets a two-minute queue window, then a hosted dispatch and
cancellation of the queued attempt. A runner assignment racing cancellation may
briefly start the old lane; its queue wrapper terminates only that owned child.
API/dispatch/cancellation errors remain visible. This is not a guaranteed total ETA:
GitHub scheduling and execution time are outside that queue window.

Diagnose elapsed time by phase, not the job name. The Mac lane writes durations
and original exit codes for dependencies, configuration, compilation and headless
tests to the Actions summary and `build/Testing/Temporary/macos-lane-timings.tsv`
(included in qualification diagnostics). In the completed 1.0.866 run, preparation
and compilation took about two minutes and the broad headless suite took 49.5
minutes. Increasing compiler workers alone would not remove that test bottleneck.
The Mini uses four build workers; the smaller hosted Mac retains two to bound
compiler memory. Test scheduling has its own separate resource budget below.

Once the Mini enters the lane, compilation or test failure is retained and **does
not** trigger fallback. `backend=hosted` is an explicit operator override and the
terminal fallback route; it cannot recursively dispatch more runs. Only the hosted
routing helpers get `actions: write`; compilation/tests retain read permissions.
Runner identity is checked against the producing job and recorded with macOS/Xcode
identity. Existing release signing roles remain separately approved.

Mini qualification has separate compiler/dependency cache keys and a separate
vcpkg archive directory from signing; routine staging qualification does not feed
the signing lane's caches. Mac cache keys use `vcpkg-dependency-key.py`, as Windows
does: a game version bump preserves dependency caches, while dependency, registry
baseline and feature changes change the primary key. A fallback within the same
backend/architecture namespace can seed a new key from older caches; vcpkg checks
package ABI compatibility, and compiler caches validate each compiler invocation
and its source inputs. Mini qualification never falls back to signing caches.
A new key initially needs warming in
the default-branch scope; a cache written only by integration/PR CI is not a
default-branch cache for a later tag. Its job limit is 90 minutes (up to 30 waiting for the
gate, the rest for the Mini lane and the AWS games), versus 120 on hosted Mac.

**Test games run on AWS** once `main`'s `qualify-release.yml` sets
`DUNECITY_QUALIFY_GAMES_ON_AWS: '1'` on the qualify step (PR #128); staging keeps a
byte-identical copy of `main`'s workflow, and without the flag the Mini plays every game as
before. Install the new workflow hash in the Mini gate (`~/.config/agent-workspace/github-runner.json`,
`qualification.allowed_workflow_sha256`) before the merge. On the Mini, `scripts/qualification-aws.py`
splits the frozen plan right after configuration: every test that plays a game (`PROCESSORS`
2 or more, `RUN_SERIAL`, or a probe fixture; 164 of 236 tests, about 3,000 of 3,100 test
seconds) goes to the AWS workers as one `dunecity-queue` job pinned to the candidate SHA, at
priority 10, ahead of research. The Mini compiles and runs the 72 quick tests that start no
game, then releases its gate; the workflow follows the AWS job outside it (at most 40
minutes, then the job is cancelled and qualification fails), writes it as JUnit with
`dunecity-queue report JOB --junit`, merges it into `macos-headless-results.xml` and runs the
same receipt check. A pass that needed the queue's retry on another worker counts as a
failure, because the Mac run has no retries. The receipt's `qualification.linux` names the
queue job, its source commit (which must equal the candidate) and the tests it ran; Mac game
coverage of the candidate comes from integration CI's macOS job, not this qualifier. The
hosted fallback cannot reach the queue and still plays every game itself.
Any production reservation refuses new Mini verification admissions, including
the same source SHA. Admission is not preemption: a production request arriving
after qualification starts waits for that admitted job to finish or time out.
Do not terminate accepted jobs or bypass the shared gate to claim immediate
production priority. A timeout/cancellation terminates the owned queue child and
preserves failed evidence; it is not permission to relabel the result as a pass.

Every test that plays one game at a time uses CTest `PROCESSORS 2`: the hosted Mac has two
slots (one game at a time), and the AWS queue weights tests by its own table. Only
the tests listed in `scripts/tests/test_headless_parallel.py` (`EXCLUSIVE`, each
with its reason) keep `RUN_SERIAL`: real-window/GPU and calibrated performance
tests, the AI gates and other tests that run several games or path workers at
once, and the PHP-backed network tests. CI fails if any other test adds
`RUN_SERIAL`. Profiles and output paths stay separate; no timeouts or assertions
are relaxed. The PHP-backed network
test runs in the stable Mini lane, with missing PHP or a skipped case fatal; both
qualification backends exclude that separately required network scope.

This verifies the exact source, trusted repository/workflow/attempt, successful
required jobs, identical control recipe, immutable Actions artifact digest, CMake
identity and complete non-skipped CTest results. Read-only GitHub 500/502/503/504 failures receive at most three attempts with
one- and two-second delays; authentication, missing inputs and other failures
remain errors. A missing, expired, changed or failed receipt stops production
immediately, before any platform job. It never
silently launches another broad suite. Preserve the frozen evidence; an expired
Actions artifact currently needs a new qualification before a new release.
For archived history, pass `--run-id` from the frozen record; discovery paginates
and refuses to treat truncated history as missing qualification.
A successful staging-to-main promotion at the **same SHA** skips duplicate platform
CI. Unknown/failed evidence falls back to running CI, never to a guessed pass.

Production still builds official-identity packages, signs/notarizes them, checks the
actual package, publishes and verifies live channels. Dev qualification is not
proof of signed package behaviour. Gate scripts and exception policy are owned by
the reviewed candidate, as in the previous tag workflow; their digests are visible
in the receipt. This is source provenance, not an independent sandbox for hostile
repository maintainers. Check signing identity/keychain and Apple
notary account readiness at candidate selection, so account failures surface before
waiting for game tests. Keep private signing operations in the existing Mini lane.

| Scope | Owner/run | Reuse rule |
| --- | --- | --- |
| Ordinary source/platform integration | staging push | exact SHA; main promotion reuses |
| Mac headless nightly | pre-production qualifier | exact source + recipe + complete result artifact |
| Mac GUI nightly | daily nightly | separate GUI scope; no headless replay |
| Linux nightly | daily nightly | separate platform coverage |
| Official package, signing and packaged smoke | production | exact official package; never inferred from dev tests |
| Delivery recovery | existing publication workflows | immutable successful artifacts; no rebuild |

### Carry an explicit known-failure decision forward

`releases/qualification-exceptions.json` starts empty. A reviewed entry requires
`test`, `failureSha256`, `owner`, `reason`, `trackingUrl`, `runnerImageVersion`
and `inputTree`.
The owner and linked durable decision must establish explicit acceptance; agents
must not add an exception merely to make CI green. `failureSha256` is produced by
`failure_digest` from the failure/error metadata and all structured `*_FAIL:`,
`FAIL:`, `*_ERROR:` and `ERROR:` lines. Random scratch paths and timings outside
those markers do not change the signature; changed or additional markers block.
A test without stable markers cannot use an exception. Raw output is always retained.
For every path in `EXCEPTION_INPUTS`, `inputTree[path]` is the exact output of
`git ls-tree BASELINE_SHA -- PATH` (empty only when that input was absent). Additional
input paths may tighten the scope. Freeze these values when the decision is made.

The qualifier compares those Git objects at the new candidate before accepting
anything. Changed game, test, asset, dependency, harness or workflow inputs invalidate
the decision. The hosted toolchain image must also match `runnerImageVersion`
from the original receipt. Changed failure output also blocks. Skips and missing/duplicate tests
are never accepted. The original JUnit remains FAIL; the receipt reports
`accepted-known-failures` and includes the decision, rather than rewriting it as PASS.
A passing test needs no exception. A stale entry must be reviewed/removed before the
next qualifier; it is never silently expanded. Decisions can carry forward unchanged
without another approval while their recorded scope and failure remain identical.

Safety checks exercise wrong source/repository/workflow/attempt, failed jobs,
modified/expired artifacts, incomplete coverage, changed exceptions and duplicate
main admission. These are bounded contract tests, not proof that every game or
publication service is correct. Verify the first real qualifier and production
consumer after rollout; retain the old active-release workflow binding until its
coordinator hands off, then review/rebind the new `build.yml` hash on Mini.
During a main-only rollout with staging still frozen on the previous release,
that old staging source has no matching qualification recipe. Its existing release
keeps its original gate; bring staging forward as the first step after the release
handoff to activate the new automatic headless scope. Hosted GUI nightly still
contains the existing hardware-sensitive performance gate; that pre-existing
limitation is separate from headless qualification and must remain visible.

Staging and recovery use the existing automation, with `FULL_SHA` set to the
committed, qualified source and the workflows first deployed on default `main`:

```sh
gh workflow run build.yml --repo dunecity-project/dunecity --ref main -f staging_sha="$FULL_SHA"
python3 scripts/release-automation.py prune-staging --dry-run
gh workflow run build.yml --repo dunecity-project/dunecity --ref "$STAGING_TAG" \
  -f ios_staging=true -f staging_sha="$FULL_SHA"
```

The weekly iOS lane exports a signed **internal dev IPA** with unique build
number and source provenance. It cannot upload, install or claim device coverage.
Its Mini admission is denied during an active production reservation.

The nightly tier otherwise runs once a day from its cron. Run it on demand,
without packaging, to reproduce or check a nightly defect:

```sh
gh workflow run build.yml --repo dunecity-project/dunecity --ref integrate/feature-batch -f nightly_probe=true
```

It has its own concurrency group, so it neither cancels branch CI nor is
cancelled by a later push. Job logs are readable only after the whole run
ends. Cancel normally (`gh run cancel`); a force-cancel discards the logs.
Build and test jobs use `!cancelled()`, never a bare `always()`, in their job
condition: a running job whose condition is `always()` ignores cancellation.

Publication/request/pruning use GitHub's shared staging concurrency group with
`queue: max` and no in-progress cancellation; coalescing belongs before expensive
builds, not after frozen artifacts exist. Retention keeps the newest seven
successful snapshots, known-good and investigation holds, and admitted consumers.
After actual qualification, the existing `latest-dev` body records
`<!-- dunecity-staging-tag: STAGING_TAG -->`; an individual staging release's
`<!-- dunecity-retain: reason -->` pins an investigation. Missing/ambiguous state
holds cleanup. Retired inputs fail explicitly, never silently rebuild.


## Release checklist: every channel (verified for 1.0.864, 2026-11-01)

One release touches all of these; each is a separate gate. Report each one as verified,
held or untested. Never claim one channel from another channel's evidence.

| # | Channel | How it is produced | Verify |
|---|---|---|---|
| 1 | Version and notes | `scripts/bump-version.sh X.Y.Z` (+ `--check`). Bump the network protocol for deterministic AI/sim changes and the save version for format changes. Write `releases/desktop/X.Y.Z.md`. | `--check` passes; notes say which protocol/save players need |
| 2 | Tests on every computer | `dunecity-queue ctest` (below), one agent per native platform, PR CI | Report names the machine for each check |
| 3 | Windows, macOS, Linux | Merge the PR, push tag `vX.Y.Z`. **Build Dune Legacy** builds Windows EXE/ZIP, macOS DMG/ZIP (signed and notarized on the mini's self-hosted runner, `docs/macos-release-runner.md`), Linux AppImage/DEB/RPM/tar.gz, and signs the update feeds on the mini (`docs/desktop-updates.md`) | 13 assets on the GitHub release, which is marked Latest: 8 packages, 3 `updates-*.txt`, 2 appcasts |
| 4 | SourceForge Files | Automatic: **Sync SourceForge release** after the stable build | 7 packages + README + SHA256SUMS read back; `dunecity-vX.Y.Z` tag; three OS defaults |
| 5 | Browser (`/play`) | Automatic: **Publish browser build** commits to the website repo, then **Deploy to Droplet** | Live `play/build.json` has the version and the tag commit; every listed artifact hash matches; a real browser reaches the main menu |
| 6 | Website pages | The release job updates links, labels and `changelog.html`. The "New in X.Y.Z" prose on `website/index.html` and `website/dune-city.html` is manual | Live pages show the new prose; Android and TestFlight labels match what is actually published |
| 7 | iPhone/iPad (TestFlight) | `scripts/build-ios.sh --testflight` on the mini, then App Store Connect steps (below) | Build `VALID`, in the Public group, Beta App Review submitted |
| 8 | Android | Independent version line; signed with the existing upgrade key (below) | `android-vX.Y.Z` release has the APK and `SHA256SUMS.txt`; downloaded hash and upgrade certificate match |
| 9 | Records | `docs/handover/YYYY-MM-DD-release-X.Y.Z.md` (docs-only, `[skip ci]`); Hindsight memory | Machines per check and untested platforms are listed |

Order: 1 → 2 → merge + tag (3) → 4 and 5 start automatically. Do 6 after the release job's
website commit. 7 can run while 3 builds; 8 has its own gates. Cancel main's duplicate
**Build Dune Legacy** run started by the merge (and runs started by docs-only merges); never
cancel the tag build, the SourceForge sync or the browser publish.

Not part of a normal release: the legacy SourceForge web page (its download link follows
the SourceForge default), `/Applications` on Stefan's Mac (only when asked, see step 2
below), the Discord bot and the relay/signaling services (deploy them separately before a
client that needs them).

## Platform coverage without personal-machine dependencies

Use reachable existing Linux workers and hosted native CI under the current
workspace policy. Pro/PC availability is not a prerequisite; Air's running game
is not a test resource. Classify the actual CTest registry into complete, disjoint
headless and graphical sets. Only positively headless cases use the pinned queue;
graphical work uses the coordinated non-Air native lane. A regex does not select
a host, and queue acceptance is not completion.

Hosted Windows/Mac jobs provide their actual platform coverage; Linux does not
stand in for Windows or Cocoa. Mini owns required signing and packaged native
GUI/iOS phases, serialized. Browser compilation uses pinned Emscripten in hosted
CI rather than consuming Mini by default. Android requires only the correct
upgrade signer; no phone test or publish approval. Name the execution
environment and every untested surface in the report.

## An authorized desktop release

1. Inspect dirty files and current tags; preserve other work. Follow `AGENTS.md`
   and `CLAUDE.md` version/build rules. Use `scripts/bump-version.sh` and its
   `--check` mode; commit all intended source before tagging.
2. If a local build was requested, build and verify it separately. Remote CI
   success does not update the app on Stefan's Mac. Use dependency audits and
   CTest as described in `AGENTS.md`; do not launch a game merely to check version.
   If local deployment is requested, also inspect `/Applications/dunecity.app`:
   it may be an independent stale installation rather than a link to the build.
   Preserve the old app, stage the new bundle, verify its signature, replace it,
   and compare version/binary SHA256 against `build/bin/dunecity.app`. Do not
   interrupt a running game or launch it merely for verification.
3. Merge through a pull request. Since the 2026-09-30 transfer to
   `dunecity-project/dunecity`, main ruleset 23003149 permits repository admins
   to bypass with Always allow. `ggtothemax` owns the organization and `VR48`
   has repository Admin access. After checks pass, an authorized release can use
   `gh pr merge --merge --admin --match-head-commit SHA`.
   Push the authorized release and its `vX.Y.Z` tag. **Build Dune Legacy** in
   `.github/workflows/build.yml` gates publication on tests and Windows, Linux
   and macOS success. Verify the EXE, portable ZIP, DMG, Mac update ZIP, AppImage, DEB, RPM,
   tar.gz and all signed update feeds.
   The `stable-publication` environment has no required reviewer, wait timer or
   other human protection rule: production releases never require Stefan's or
   anyone's manual action (Stefan, 2026-12-01). The release job runs as soon as
   every package and signing job succeeds. Its gates are automated: green CI, the
   exact-SHA qualification receipt, signed-package verification, the producer-context
   native pointer fixture and automated browser/network gameplay. Never substitute
   a developer build for an official-package gate.
4. **Publish browser build** prepares the website release copy, current desktop
   labels and URLs, release history and already-built browser package together.
   It uses the exact game source and `releases/desktop/X.Y.Z.md` notes, preserving
   mobile versions and history. An isolated preview must pass automated browser
   gameplay before one frozen stable website commit is pushed. The desktop
   publisher no longer pushes a separate version-only website commit.
   Watch **Deploy to Droplet** and verify the live pages separately.
5. A successful stable-tag build triggers **Sync SourceForge release** in
   `.github/workflows/sourceforge.yml`. Verify its success separately. It copies
   the user-facing packages without rebuilding (seven from 1.0.731), adds README and SHA256SUMS,
   reads uploads back to verify hashes, publishes `dunecity-vX.Y.Z`, advances
   SourceForge's `dunecity` branch and changes the three OS defaults.
6. Report only destinations actually verified. Checksum/upload success, source
   refs, download defaults, main website deployment and local app are distinct.

**Source policy:** no source archive in SourceForge Files. README links to the
matching GitHub tag; source remains available in Git. Never force-push Legacy
master or mirror-delete historic releases. Website-only updates to Legacy master
are separate deliberate changes, such as `dc69c5a`.

## Retry without rebuilding

```sh
python3 scripts/release-automation.py resume build --run-id "$PACKAGE_RUN_ID"
python3 scripts/release-automation.py resume browser --tag "$TAG"
python3 scripts/release-automation.py resume sourceforge --tag "$TAG"
python3 scripts/release-automation.py resume deploy --run-id "$WEBSITE_RUN_ID"
python3 scripts/release-automation.py verify "$TAG" --live
```

Resume uses frozen successful inputs and reconciles actual channel state; it
does not replace published bytes or rerun completed platform builds merely
because a later upload failed. A draft/incomplete staging set requires explicit
resume. Investigate missing secrets, host verification, conflicting tags and
non-fast-forward refs instead of retrying the entire pipeline. Historical
SourceForge backfills never advance current download defaults or source branches.
Documentation-only pushes may use `[skip ci]`; game changes may not skip their
required CI.

`resume build` requests only failed jobs. A late native pointer failure now retains
`macos-resume.json`, the exact signed/stapled ZIP and DMG, signing/build receipts
and the producer-built static SDL pointer diagnostic. A retry of that same run
authenticates both Actions artifact digests and the original failed attempt.
It checks the source, package hashes, Developer ID, staples, SDK/SDL recipes and
producer toolchain before running the full native pointer consumer. It does not
compile, sign or submit either package to Apple again.

Earlier failures without a sealed pointer checkpoint still take the normal build
path. Missing, expired, tampered or mismatched checkpoint evidence fails closed;
it cannot silently select another package. The successful Mac lane alone uploads
`DuneCity-macOS-DMG` for publication. Failed-package evidence never publishes
directly. Publication records the original Mac producer attempt separately from
the successful retry.

Mac lane timings retain admission, configure/dependencies, compilation, tests,
signing, app/DMG notarisation, stapling and the pointer gate separately, including
failed phase durations. Do not change Mini privacy grants to repair a runner
restriction. App stapling must precede its first launch.

## SourceForge presentation and web hosting

See [sourceforge-releases.md](sourceforge-releases.md) for credential **names**,
SSH transport, metadata, paths and evidence. The project description in
Admin → Metadata feeds both the project overview and download landing page.
Project display name is **Dune Legacy & Dune City**; shortname remains `dunelegacy`.

The old URL `https://dunelegacy.sourceforge.net/website/downloads.html` is a static
HTML page served separately from the main website. Its evergreen download link
uses SourceForge's platform default, so a normal release needs no version edit.
For content changes: edit/commit both tracked copies, push the intended repository
branches, back up the current remote file, SFTP only the changed file to a temporary
name under `/home/project-web/dunelegacy/htdocs/website/`, rename it into place,
read back and compare bytes, then inspect the public page. CDN caching can briefly
show old HTML; a cache-busting query helps distinguish that from a failed upload.
Keep old manuals/maps and other files. No PHP upgrade is needed for static HTML.

## Knowledge maintenance

Keep this runbook and SourceForge guide authoritative in Git; entry links exist
in both `AGENTS.md` and `CLAUDE.md`. Put dated outcomes in `docs/handover/` (one file each; `HANDOVER.md` is frozen history), correcting
stale current-state claims. When available, retain verified outcomes in Codex
context-memory and deliberately promote shared engineering knowledge; memory is
an index to evidence, not a replacement for repository documentation. Never put
private keys, API tokens, raw secrets or browser session data into docs or memory.

## Play Online browser releases

Play Online has its own Emscripten package. **Publish browser build**
(`.github/workflows/web.yml`) selects the already-built immutable package from
the successful stable desktop publication. It never recompiles the tag.
`build.yml` packages it with `scripts/package-web.py` and precompresses the six
browser assets with Brotli quality 11 while Mac work runs independently.
The website consumer checks security, source, recipe and both source/encoded
hashes before preparing preview gameplay and the combined stable website commit.
It refuses to overwrite a newer browser version. Verify browser and website
deployment separately from desktop and SourceForge publishing.

GitHub rejects files over 100 MB, and from 1.0.863 (Tornie-family mods) `dunecity.data`
exceeds that. `package-web.py` then commits it as ordered 64 MiB parts
(`dunecity.data.part-000`, ...) listed under `split` in `build.json`, whose `sha256` stays the
hash of the whole file. Game CI streams the parts into Brotli without joining them
in memory. The website's `deploy/play_parts.py` joins them in the staged web root.
`check-web-security.py` hashes the parts in order. The live site serves only the joined
`dunecity.data`: the part URLs return 404 by design. Check the joined file against
`build.json`'s hash.

For an authorized browser hotfix, build current committed source locally:

```sh
source /path/to/emsdk/emsdk_env.sh
emcmake cmake -S . -B build-web -G Ninja -DCMAKE_BUILD_TYPE=Release -DDUNECITY_RELEASE_BUILD=ON -DDUNECITY_BUILD_TESTS=OFF -DDUNECITY_ENABLE_PCH=OFF
cmake --build build-web --parallel 8
python3 scripts/check-web-mods.py --build-root build-web
python3 scripts/package-web.py --build-root build-web --play-root ../dunelegacy.com/website/play
python3 ../dunelegacy.com/deploy/check-web-security.py
node --test scripts/tests/test-web-shell.cjs
```


The `DuneCity-browser.tar.gz` package includes `browser-precompressed.json` and
six root `.br` files: `dunecity.data`, `dunecity.wasm`, `dunecity.js`,
`p2p-direct.js`, `shell.js` and `shell.css`, each with `.br` appended.
The manifest has `schema: 1`, `recipe: "brotli-q11-v1"`, the full `sourceCommit`
and `files[name].sourceSha256` / `encodedSha256`. Source hashes must equal
`build.json.sha256`; compressed assets are not added to its runtime inventory.
The archive digest is frozen in `publication-inputs.json`. The website verifies
all six compressed hashes and decoded bytes before using them. Recovery uses
this exact package and never replaces published binaries or browser archives.

Windows `package-web.ps1` uses the same packager (Python 3 required). The manifest
records version, source commit, artifact hashes and packaging time. Every script,
WASM and data URL carries the same version/content token; unversioned artifacts
must revalidate. Verify the live `play/build.json` and download/hash every listed
artifact after deployment. Browser-test fresh defaults, Display aspect changes,
Options resolution changes, reload persistence, viewport resize and fullscreen.

Current clients use direct peer-to-peer gameplay. The PHP introduction service
provides rooms, invitations and signaling; it does not carry gameplay packets.
See `docs/direct-play.md` and `tools/p2p-signaling/README.md`. The packaged
manifest must identify `gameTransport=direct-webrtc`, contain no relay origins,
and match the candidate's source and artifact hashes.

Hold stable publication until actual public browser/browser and browser/native
gameplay, non-relay ICE selection, artifact checks and bounded client recovery
have passed. Exercise endpoint failures only against an owned isolated preview;
never stop a live production service or other players' rooms to manufacture a
recovery result. Where the production trusted-local analytics hook is enabled,
verify SQLite delivery for the acceptance test's own room through an authorized
server-side reader. Do not substitute unrelated legacy HMAC receiver tests.
Successful localhost tests or desktop CI alone do not establish public gameplay
readiness.

The relay, HTTPS polling queue, signed HTTP analytics receiver and Node watchdog
described in `tools/room-relay/deploy/README.md` belong to historical clients,
including 1.0.661. They are not the current client's transport or acceptance
path. Do not deploy a relay or TURN service for a current release.

### Introduction service and preview persistence during website deployments

Website deployments use rsync --delete, including scheduled statistics updates.
Introduction-service code and deployment/preservation rules must be committed
to the website repository before relying on them. Keep private configuration,
room/session state and SQLite data outside the replaced web root.
Untracked play-test-* previews can be removed by the next deployment; use an
explicitly preserved candidate preview or finish its tests before deploying.
Historical gateway persistence failures do not establish current P2P readiness.

## iPhone and iPad: TestFlight

Details: `IOS_PORT.md` ("Distribution"). Upload from the Mac mini, where the team's Apple ID
is signed into Xcode. The upload command uses no API key. Test first on the mini's
simulators (iPhone and iPad), then build the exact committed release tree:

```sh
agent-workspace run --project dunecity --owner OWNER --tests --wait -- nice -n 10 env JOBS=4 /bin/bash -c \
  'scripts/build-ios.sh --device --release-build && /usr/libexec/PlistBuddy -c "Print :NSBluetoothAlwaysUsageDescription" build-ios-device/bin/dunecity.app/Info.plist && scripts/build-ios.sh --testflight'
```

`--testflight` (like `--ipa`) selects official release identity automatically;
ordinary simulator/device builds do not. The `CFBundleVersion` build number remains
the UTC time (`YYYYMMDD.HHMM`); App Store Connect shows it without the leading zero
(`20261101.356`). After processing, use the App Store Connect API key
(1Password `Agent-Operator`, "App Store Connect API key", read with `agent-op`) to set the
en-US "What to Test" text, add the build to the **Public** group (public link
https://testflight.apple.com/join/nsEVY7Eb) and submit it for Beta App Review. A missing
usage string is rejected at upload (ITMS-90683 needed `NSBluetoothAlwaysUsageDescription`,
1.0.864); check `IDE/iOS/Info.plist` before uploading. The website's TestFlight engine label
changes only after Apple approves the build for external testing.

## Android

Android has its own version line (`android-version.json`, `net.dunecity.dune2r`, e.g.
0.2.33 / 1000553 on engine 1.0.858) and is never the repository's Latest release.

1. Official release candidate:
   `gh workflow run build.yml --ref BRANCH -f android_package_probe=true -f android_release_build=true`,
   then download `DuneCity-Android-Runner-Candidate`. The explicit release input selects
   `-DDUNECITY_RELEASE_BUILD=ON`; omit it for ordinary dev package probes. The runner
   signs it with a throwaway debug key, so it cannot be installed over a public APK.
2. Re-sign it locally with the existing upgrade key (certificate SHA-256
   `a29825bfecef94665244e1963e3c7dc64eadb387ae52820a793d26e193c21b60`, DN "Android Debug").
   Use `zipalign -P 16`, then `apksigner sign` and `verify`. Compare every non-signature entry
   before and after. Never upload the key to a hosted runner, and never generate a new key:
   installed copies could then no longer upgrade.
   **As of 1.0.864 nobody can find this keystore** on the mini, Air, Pro, Windows PC or in
   1Password. Once Stefan finds it, store it in 1Password `Agent-Operator`.
   **2026-11-07 update:** PRED's existing
   `%USERPROFILE%\.android\debug.keystore` was inspected read-only and its
   public certificate exactly matches the required upgrade SHA-256 above.
   The key was not exported, replaced or uploaded. Use that existing key locally.
3. Verify automatically: `apksigner verify --print-certs` shows exactly the upgrade
   certificate SHA-256 above, `versionCode` is higher than the last public `android-v*`
   release, and the payload check passed in the candidate run. There is no phone test and
   no publish approval (Stefan, 2026-12-01: no manual gates).
4. `gh release create android-vX.Y.Z DuneLegacy.apk SHA256SUMS.txt --target SOURCE_SHA --latest=false`,
   download it again and compare the hash. Then update the Android links and labels in both
   website pages.

Without the upgrade signer, Android stays on its previous version. Say so in the
notes, on the website labels and in the report: an older Android build cannot play online
with a newer protocol.

## In-game feedback service

From 1.0.664, the client POSTs to `https://dunelegacy.com/metaserver/feedback.php`.
Before publishing clients, deploy the corresponding website service and provision
`FEEDBACK_GITHUB_TOKEN` as documented in the website repository's
`docs/game-feedback.md`. Use a fine-grained token scoped to `ggtothemax/dunecity` with
Issues read/write only (plus mandatory Metadata read); never embed it in binaries,
web assets or Git. A successful native build alone does not activate this service.

### Direct-P2P release transition (1.0.663 candidate)

The candidate uses actual P2PKit RTC/framing in browsers and compatible libdatachannel
on desktop. Apache/PHP at `/p2p` handles admission, lobby/chat and introductions only.
No gameplay relay or TURN fallback is present. Native ENet remains available.

The web workflow copies matching PHP source with `scripts/package-p2p-service.py`
into the website repository's private `p2p-service` directory. Its normal deploy
installs a verified snapshot outside the webroot, preserves private configuration
and worker-owned state, and keeps the tracked `/p2p` entrypoint across hourly updates.
See that repository's `deploy/p2p-signaling.md`. Back up the existing SQLite database
before its additive schema-3 migration. Old relay records and clients stay compatible.
Package production browser clients with `--signaling-origin https://dunelegacy.com`.

Hold stable publication until full public browser/browser and browser/native matches
pass, including gameplay after signaling outage and SQLite runtime attribution.
Transport fixtures alone are insufficient. Networks unable to establish direct ICE
connectivity fail visibly; there is no hidden relay fallback.

## Native pointer alignment release gate

Require the native mouse/menu regression on the Mac mini against the candidate's
exact SDL implementation. Native motion/down/up must cross SDL's live Cocoa
application dispatcher and the real menu hit-test. Keep the existing off-centre,
edge/outside, drawable/window scaling, letterbox, render-target restoration,
fullscreen/windowed and settings-reinitialization assertions unchanged. Log actual
window/drawable/logical/viewport dimensions, loaded images and `SDL_GetVersion`'s
resolved Mach-O image. An unavailable sample, skipped opt-in, hidden-window pass
or SDL-boundary-only run is **not** a passing full release gate.

The fixture is **not the actual packaged executable**. Its own-window NSEvents
execute inside its process; they are not external actual-app input evidence.
With automated browser/network gameplay, this producer-context fixture is the
native production gate; no human launch or observation of the packaged app is a
gate (Stefan, 2026-12-01). No new Accessibility/global event-posting
permission, physical-pointer automation or external event framework is required
or authorized. Never run graphical checks on the Air or change the user's app.

### Static SDK: normal producer builds, Mini only consumes

The normal `build-macos` producer uses its existing cached `build`/compiler/vcpkg
context, not a second SDK or build tree. Before the candidate build it freezes
source, compiler/toolchain/platform SDK settings, Ninja link recipe and installed
static SDL hashes. After packaging it compiles the existing full pointer fixture
through the same frontend. Export refuses drift from that pre-build snapshot.
No game objects/behaviour are instrumented in the candidate.

Set `CCACHE_DIR` outside the candidate checkout **before** either the normal Mac
package producer or hosted release-headless qualifier restores its compiler
cache. Hosted builds use `$RUNNER_TEMP/dunecity-ccache`; Mini qualification uses
the persistent `$HOME/.cache/dunecity-qualification/ccache`, bootstrapped once
from the compiler action in restore-only mode and retained locally thereafter:
even the bootstrap run does not upload a Mini compiler cache. Both have a 2 GB budget:
the observed 500 MB cache was full with 41 cleanups. The lane sets
`CCACHE_BASEDIR` to its actual checkout, including private candidate trees.
Do not add an ignore rule, delete unexpected source
or relax the source guard to accommodate cached compiler outputs. In failed
producer 43361782831, checkout/selection/build-inputs all named
`8291a8142993a43100466f6c5d035e1955faae07`, but the cache action restored its cache
into the source-root `.ccache` before the pre-build snapshot. That directory was
not ignored and belonged to the live source fingerprint, not the committed tree.
The original aggregate failure retained no per-file delta, so this proves a
wrong input boundary, not the absence of additional differences. Source-admission
failures now retain `source-head-mismatch` versus `source-fingerprint-mismatch`,
expected/actual HEAD/root, aggregate hashes and bounded dirty paths in the existing
`gate-status.json` and error text, never source contents. The real temporary-Git
regression requires external-cache churn to preserve the exact source identity
while real untracked source still fails it.
This failure preceded `cmake --build`: retained Mac artifacts held only
`build-inputs-macos-arm64.json` and `gate-status.json`, no Mac package, fixture or
SDK archive/receipt to recover. Preserve the other platforms' successful
artifacts. A helper-only overlay onto that old source, or reusing those receipts
under a different source SHA, requires an explicit separately pinned game/helper
input contract; do not silently substitute either or rebuild unchanged packages.

The Mac CI script enters `tests/performance/probe_profile.py -- COMMAND ...`
once for the entire lane. It allocates one existing leased
`scratch_dir('ci-headless-mod-cache')` outside the checkout and exports
`DUNECITY_HEADLESS_MOD_CACHE` to every preparation/game. Self-hosted runners
require the registered Scratch lifecycle; only the explicit `github-hosted`
runner environment permits the standard standalone temporary-directory helper,
and the selected scope is logged. All cases share the same content-addressed,
byte-validated publications; placement is not part of their format-2
binary/source/bundled-input identity. Local/research callers retain their normal
build-local cache unless they explicitly supply the new override.

Cache readers acquire the scratch root's existing `.cache-reader.lock` SH pin
before publication/use, then check `.cache-retiring` after locking. The same open
file description is passed to every native seed/game/controls/measured launch
and APFS-copy subprocess. Launchers close their descriptor without `LOCK_UN`;
detached native readers keep the pin independently of session/group membership.
Publication files remain 0444 and mods directories 0555 while any reader lives.
The existing owned-process runner still performs cancellation; it is not proof
that every detached descendant has exited.

Retirement closes admission with `.cache-retiring` before attempting a separate
EX descriptor for at most ten seconds. Only an acquired exclusive barrier permits
the fresh canonical, owned, no-symlink cache tree's directory-only owner-write
transition. Timeout/interruption fails explicitly and retains sealed failed
scratch; it never thaws a live cache or kills inferred PIDs. The registered
Scratch `reader_cache` lifecycle later reclaims eligible failed/crashed runs only
under its own nonblocking EX barrier and existing live-owner/hold/retention rules.
This requires the matching reader-cache-aware Scratch helper on managed runners.
Hosted standalone roots use the same stable 0600 lock payload
`{"format":1,"root":[st_dev,st_ino],"uid":st_uid}`; no cache or lock is adopted
from a checkout or arbitrary user-selected directory.

This needs no pre-checkout source/helper and remains checkout-safe if abrupt
termination leaves scratch behind. It does not repair older
`build/headless-mod-cache` publications: preserve the recorded checkout failure
and use only the separately authorized, ownership/lease-reviewed migration of
that exact old tree. Never ignore a failed `git clean`, recursively thaw a
checkout, or delete other runs. After source handoff, the one focused check is
`python3 tests/test_probe_profile_lifecycle.py`.

`DuneCity-macOS-pointer-fixture-FULL_SOURCE_SHA-RUN_ATTEMPT` is a **separate standard
Actions diagnostic artifact**, retained for 90 days. Its single
`pointer-fixture.tar.gz` contains only the compiled fixture and `receipt.json`;
no SDK, resources, test payload or receipt enters the app/public runtime assets.
The receipt binds source commit/content fingerprint, producer repository/run/
attempt/workflow commit, checked-out workflow/frontend hashes, configuration and
link inputs, final package ZIP, every candidate bundle file (including Mach-O),
fixture bytes and the actual compile/link commands.

Static SDL identity is not inferred from its filename/version: each archive's
SHA256 must match its installed vcpkg SPDX binary-file hash; the SPDX binary ABI
must hash the installed ABI-info bytes, whose port recipe/patch hashes must agree.
Require pinned port Git objects, hashed upstream resources, the source-controlled
baseline/overrides and the SDL header hash/version. Missing/uncertain archive
provenance blocks export/consumption; there is no local/Homebrew SDK fallback.
At runtime only a receipt-verified fixture may resolve `SDL_GetVersion` to itself,
and **no dynamic SDL image** may be loaded. All inherited `DYLD_*` and pointer-proof
environment variables are stripped before installing the verified environment.

The trust root is an independently pinned, frozen `publication-inputs.json`.
Its existing `artifacts` metadata records the producing run's diagnostic ID,
name, raw Actions ZIP SHA256 and size without adding diagnostics to release
assets. Root must review the changed workflow hash and update the protected Mini
admission gate **before trusting a producer using this contract**.

After the active frozen producer settles, combine source changes into the normal
shared next batch. Do not cancel/rebuild it, force an old tag, mutate old manifests
or replace stable assets to manufacture a diagnostic. The observed 31d5b6f30
package (asset 741573212, static SDL 2.32.10) remains blocked for this coverage:
the build-int/Homebrew SDL 2.32.72 fixture correctly failed the packaged-library
guard (`outputs/staging-native-31d5b6f30/pointer/run-1440.log`, line 448).
Preserve that failure; a named old snapshot without its diagnostic cannot PASS.

For a future produced snapshot, obtain `CANDIDATE_SOURCE`, `REPOSITORY`,
`DIAGNOSTIC_ID` and the manifest hash from the trusted frozen publication record.
Keep the actual extracted package in `CANDIDATE_APP`, the frozen manifest in
`PUBLICATION_MANIFEST`, its **independently trusted** hash in
`PUBLICATION_MANIFEST_SHA256`, and use dedicated evidence/download paths:

```sh
gh api "repos/$REPOSITORY/actions/artifacts/$DIAGNOSTIC_ID/zip" > "$POINTER_ARTIFACT"
agent-workspace run --project dunecity --owner "$OWNER" --tests --wait -- \
  env DUNECITY_NATIVE_POINTER_TEST=1 python3 tests/menu/run-menu-probe.py \
  --pointer-mapping --pointer-artifact "$POINTER_ARTIFACT" \
  --publication-manifest "$PUBLICATION_MANIFEST" \
  --publication-manifest-sha256 "$PUBLICATION_MANIFEST_SHA256" \
  --candidate-source "$CANDIDATE_SOURCE" \
  --runtime-app "$CANDIDATE_APP" --output-dir "$EVIDENCE_DIR"
```

Download the **raw Actions ZIP** (not `gh run download`'s unpacked contents) so its
digest remains verifiable. The consumer has no configure/compile/build-dependency
path: authenticate first, extract only bounded regular files into existing leased,
private owned scratch using the shared safe-extraction helper, then verify all
receipt/candidate/source bytes before execution. It reuses candidate resources
read-only and restores foreground ownership. Receipt/reference, profiles and logs
remain in evidence; successful leased scratch is removed by the existing helper.
The launch environment discards inherited `DYLD_*` authority, then derives both
library and framework search paths from the verified candidate's canonical
`Contents/Frameworks`. Dynamic framework imports such as Sparkle must resolve
from that receipt-bound package, not an obsolete producer workspace or Homebrew.

Two preconditions come from the consumer itself. It refuses any harness other
than the producer's exact commit, so once staging HEAD has moved on, run it
from a disposable source-only clone in leased scratch (`git clone --shared
--no-checkout "$STAGING" "$SCRATCH/source"`, then `git checkout --detach
"$CANDIDATE_SOURCE"`); that clone has no build tree and writes nothing to
staging's `.git`. The fullscreen case reads the real pointer where it rests and
never moves it, so a pointer parked on a screen edge fails with `Stationary
fullscreen pointer lies outside the logical viewport`; centre the Mini's
pointer first. `d559d54c8` passed this way
(`outputs/pointer-consumer-d559d54c8fe68624c7a3308dc1e6282ce0ea7a12/run.sh`).

`gate-status.json` distinguishes `blocked-prerequisite`, `blocked-environment`,
`failed-assertion`, other harness/runtime failures and an actual full-menu PASS.
Compilation-only `prepared-not-run` and `--pointer-sdl-only` never satisfy it.

The staging-retention helper protects newest-seven/known-good/active-consumer
snapshots and explicit `dunecity-retain` holds, **not** Actions artifact expiry.
While a consumer/release owns this evidence, retain the downloaded, digest-verified
raw diagnostic ZIP with its pinned manifest under the existing artifact hold.
An expired/missing/unpinned diagnostic is blocked coverage, never a reason to
rebuild an unchanged published package or silently select a newer fixture.

Narrow source-contract check (no SDK or GUI):

```sh
PYTHONPATH=tests/menu python3 -m unittest test_probe_process.PointerArtifactTests
```

### Dynamic packaged SDL

The existing strict packaged-path guard remains: every loaded SDL image and
`SDL_GetVersion`'s symbol must resolve inside the selected app. The registered
CTest `DUNECITY_POINTER_RUNTIME_APP:PATH` still selects the dependency-fixed,
installed app; its default target bundle does not make a Homebrew build an
official package. This local-build CTest route cannot qualify a static package.
Validate SDL's live `sendEvent:` implementation for every native event rather
than pinning an earlier Objective-C class; AppKit may add a KVO subclass during
focus/renderer transitions. Never weaken dispatcher, geometry or coverage checks.

## Windows compile caching


Windows CI uses Ninja with four concurrent MSVC compiler processes and sccache
for game object files. Precompiled headers are disabled in this CI configuration
so compilation is cacheable. Local Visual Studio builds retain their defaults.
Installer DLL collection uses the target output directory for either generator.
The vcpkg cache key hashes dependency fields rather than the app version;
existing cache entries remain available through restore prefixes. Object caches
use runner-image prefixes and a fresh entry per successful run. Main-branch
caches can be restored by later PR/tag builds; PR caches do not seed main.

For explicit validation, dispatch Build Dune Legacy with
`windows_cache_probe=true`. It runs Windows alone, deletes the build tree after
the first build, and requires at least 100 compiler-cache hits and a 90% hit rate
on the clean rebuild. It still validates the relay and packages the installers,
but does not publish a release. Check the first build's sccache statistics on a
second run to verify persisted cache reuse across fresh runners. Normal builds
perform only one compile and print cache statistics.

Linux compiler and dependency caches also use `vcpkg-dependency-key.py`, never the
application version. Before the first tag on a new cache namespace, install the
reviewed workflow on `main` and dispatch it on `main` with
`dependency_cache_sha=FULL_CANDIDATE_SHA`. This runs only Windows and Linux with
dev identity and no package/publication jobs. Their dependency and compiler
caches are saved in default-branch scope, which tags can read. Check the cache
entries' `ref=refs/heads/main`, successful jobs and compiler statistics before
calling the namespace warm. An integration-only cache does not qualify.

The first-use transitions remain separate evidence: main-scope warming,
official tag cache hits, reduced Mini feed transfer, retained-package native
pointer recovery and producer-to-website precompression reuse. Unit tests and
workflow approval do not establish those live results.
