# Test-code budget and slow-case staging proposal

## Enforced counting rule

`scripts/test-budget.py check BASE_SHA HEAD_SHA` prints the signed net nonblank
line count first, the resolved immutable range, effective allowance and the ten
largest positive file contributors. Exit 0 means within allowance; exit 1 means
over budget; exit 2 means invalid/unrelated revisions or another census error.
The base must be an ancestor of the head. It reads committed Git blobs only;
dirty files, Git diff context/rename heuristics and working-tree checkout line
endings do not affect the result. Net growth is the endpoint sum, so a rename
within scope adds zero and consolidation offsets growth. No model/network calls.

The default is **400 net lines per hand-over**. A real Git trailer in any commit
reachable in `BASE..HEAD` may raise the total range allowance:

```text
Test-Budget: 650 — independent save-load regression needs a real continuation fixture
```

The integer is the **total allocation**, not an extra 650 lines. It must cover the
whole range and carry a nonempty reason after the literal em dash. The largest
valid allocation wins; small allocations cannot be stacked. Body quotations,
malformed/empty reasons, trailers reachable only from the base and allocations
below actual growth do not grant an exemption. `--allowance N` is an explicit
operator policy setting, not an alternative for contributors to avoid a trailer.
Review the stated reason; this tool cannot judge whether a safety contract is
independent or whether a proposed consolidation is safe.

### Census scope (same as the 5 December audit)

Count tracked C++ `.cpp .cc .cxx .h .hpp .hh .hxx .inc`, Python `.py`, shell
`.sh .bash` and JavaScript `.js .mjs .cjs .jsx` under `src/ include/ tests/
scripts/ tools/ web/ platform/ benchmarks/ cmake/`, or eligible root files.
Test/support means `tests/**`, `scripts/tests/**`, `runUnitTests.sh`, source in
`test`, `tests`, `fixtures`, `test-support` or `test-utils` directories, or audit
filename patterns (`test-`/`test_` prefix; `.test`, `-test`, `_test`, `.spec`,
`-spec`, `_spec` suffixes for JS/Python; `test.js`/`test.mjs`/`test.cjs`).

Exclude `src/enet`, `include/enet`, `src/fixmath`, `include/fixmath`; directory
components `node_modules`, `vendor`, `third_party`, `generated`, `__generated__`
or ending `.generated`; audit generated-name patterns and `.min.js`.
Data fixtures (saves/INI/JSON/images/etc.), docs, CMake/YAML, assets and build
outputs are outside the eligible extensions/roots. **Fixture/helper source is
included**, even in research harnesses. Like the audit's nonblank companion,
`bytes.splitlines()` followed by `bool(line.strip())` counts **comment lines**;
this is nonblank source maintenance surface, not lexical noncomment SLOC. The
phrase “code lines” here does not promise a language parser. Audit physical-line
totals (including blanks) must not be compared as the same metric.

## Landing integration: proposed insertion, not activated policy

Integrator-13 runs the trusted, already-landed script on **every hand-over after
importing its immutable object and before landing**, including test-only and
metadata hand-overs. Do not execute a candidate's modified guard to approve that
same candidate. For a branch based behind staging, use its merge base rather
than unrelated staging HEAD; combined-candidate qualification remains separate.
From the staging checkout:

```sh
HANDOVER_SHA=<full imported hand-over SHA>
BASE_SHA=$(git merge-base HEAD "$HANDOVER_SHA")
python3 scripts/test-budget.py check "$BASE_SHA" "$HANDOVER_SHA"
```

A failed command blocks landing. Retain its output with the durable hand-over;
ask the owner for a covering trailer/reason or safe consolidation. Re-run on a
replacement SHA. This is a landing guard, not another release/game replay; it
should not allocate a queue worker. The initial guard cannot self-enforce its
first landing; Integrator reviews that bootstrap. No POLICY, AGENTS, release
entry point, scheduler or AWS daemon is changed by this commit.

Proposed **three-line** insertion into POLICY's contributor/landing rule and the
matching AGENTS landing instructions (apply once per document; not applied here):

```diff
+- Before every hand-over lands, run `python3 scripts/test-budget.py check BASE_SHA HANDOVER_SHA`; net test/support growth over 400 lines needs a covering `Test-Budget: <lines> — <reason>` trailer or equal consolidation elsewhere.
+- Never delete an independent safety contract to make room for test-code growth.
+- Deleting duplicates requires showing that a retained test fails when the protected behaviour is broken.
```

## Measured history

Pinned source: `b7b039e9f622a6232167269286d82a7394edea8b`, the audited staging
snapshot; no moving-HEAD claims. Reproduce with the shipped script:

```sh
python3 scripts/test-budget.py history b7b039e9f622a6232167269286d82a7394edea8b --days 30 --handovers 50
```

Thirty **rolling 24-hour bins**, each ending at **07:02:31 UTC**, exactly match
the audit's snapshot-minus-30-days cutoff (5 November 07:02:31 through 5 December
07:02:31). The start revision is
`18a9e1a0589f2eeed60f9f58ea3315d4843f72c4`. Each boundary uses the latest
first-parent ancestor before that instant; the final endpoint is the pinned
head. These are net endpoint changes, not patch churn or calendar-midnight bins.
Total **+102,224 nonblank test/support lines**, versus the audit's **+109,019
physical lines** including blanks. Average net growth is **3,407.47 lines/day**;
this is not a justification to lower coverage or delete a percentage of tests.

| Bin ending (UTC, 07:02:31) | Net nonblank lines |
|---|---:|
| 2026-11-06 | +1,896 |
| 2026-11-07 | +14,187 |
| 2026-11-08 | -1,406 |
| 2026-11-09 | +6,490 |
| 2026-11-10 | +813 |
| 2026-11-11 | +52 |
| 2026-11-12 | +1,527 |
| 2026-11-13 | +7,870 |
| 2026-11-14 | -85 |
| 2026-11-15 | +2,375 |
| 2026-11-16 | +812 |
| 2026-11-17 | +320 |
| 2026-11-18 | +0 |
| 2026-11-19 | -203 |
| 2026-11-20 | +621 |
| 2026-11-21 | +338 |
| 2026-11-22 | +887 |
| 2026-11-23 | +6,133 |
| 2026-11-24 | +912 |
| 2026-11-25 | -42 |
| 2026-11-26 | +206 |
| 2026-11-27 | +8,839 |
| 2026-11-28 | +6,436 |
| 2026-11-29 | +22,795 |
| 2026-11-30 | +3,036 |
| 2026-12-01 | +1,897 |
| 2026-12-02 | +0 |
| 2026-12-03 | +3,656 |
| 2026-12-04 | +2,373 |
| 2026-12-05 | +9,489 |

### Ten largest surviving test/support files introduced during the window

“Added” here means eligible path absent at the starting endpoint and present at
the pinned head, ranked by head nonblank lines. This deliberately excludes files
added and removed inside the window and pre-existing files merely expanded;
a rename into a new path can appear here. It is not an attribution to one author.

| New path | Head nonblank lines |
|---|---:|
| `tests/units/hospital-care-probe.inc` | 1,864 |
| `scripts/tests/test_release_automation.py` | 1,772 |
| `tests/units/city-plane-effect.inc` | 1,556 |
| `tests/ai/garrison-hold-probe.inc` | 1,295 |
| `tests/units/zone-garrison-probe.inc` | 1,256 |
| `tests/ai/agent-seat.inc` | 1,238 |
| `tests/ai/research_report.py` | 1,108 |
| `tests/ai/genome_search.py` | 1,093 |
| `tests/ai/ai_baseline_scorecard.py` | 1,057 |
| `tests/ai/test_research_report.py` | 1,029 |

### How often would 400 lines require a reason?

**11 of the last 50 first-parent merge landings (22%)** exceeded 400 net lines;
none has a covering `Test-Budget` trailer. Those merge landings are the
reproducible **hand-over proxy**, not a claim to reconstruct an unavailable
historical hand-over ledger (the new durable ledger was empty when inspected).
Direct staging commits are excluded from this proxy; they are still covered by
the proposed every-hand-over rule. The sample spans merge heads
`3e19a8aa941fcc00b51400e7588ee51ff00fe4fa` through
`a25af13e70daa37da211aa3997832be4ccbe9d81` on the pinned first-parent history.
The JSON report includes all 50 full heads, first parents and counts.

| Merge landing needing justification | Net nonblank lines |
|---|---:|
| `17c6d64ff7f3` | +662 |
| `fd7e698aa94a` | +587 |
| `0a1ece88874d` | +690 |
| `ffcf4faaa66b` | +548 |
| `ad0fd986ee12` | +525 |
| `93e5e7d32060` | +449 |
| `8ca06359a507` | +647 |
| `595e92de2b0f` | +1,028 |
| `970688410353` | +1,453 |
| `db6f6f9b99ff` | +491 |
| `3e19a8aa941f` | +432 |

## Five slow AWS release cases: proposal only

Times below are the requested earlier-audit rounded AWS measurements; the newest
wave differs slightly. No test/assertion/seed/duration/threshold is changed here.
The affordable first step for the first three is to complete them in the existing
**hourly exact-candidate staging wave**, then have release authenticate that exact
SHA's complete green result. Call the StagingGate-owned combined entry point;
do not build a second scheduler or edit its files. The service's bounded AWS
window/quota/hold restoration remains AwsSeat's responsibility. This placement is
not permission to skip today's gates or reuse a neighbouring source SHA.

| Case / measured seconds | Behaviour protected / source | Why slow | Cheapest safe route below ~6 minutes in the release-time window | Required equivalence/fault evidence before changing execution |
|---|---|---|---|---|
| `turret_drill_save` / 670 | Real saved Metropolis minute-72→95 drill: four paired RNG replicates ON/OFF; orders activate only ON, placement/engagement, dense mass/stand-off, damage and Ordos loss thresholds beat control; Garrisoning off/no occupants in both. `tests/ai/turret-drill-save.py:9–32,139–184`. | Eight full **23-game-minute** continuations. `play` launches save-house-audit per arm; all eight already concurrent (`:198–200`), so splitting names alone adds no parallelism. Save freezing/probe/profile work precedes pooled acceptance; no fixed wall sleep. | **Hourly exact-SHA result consumption**; leaves only authenticated receipt consumption at release, not a shorter simulation. Keep all eight samples and pooled thresholds. Dedicated workers/shards are optional later contention measurements, not evidence of a sub-360s game. | Preserve exact save/options/probe identity and eight unique arm/replicate results. Deliberately disable drill orders, then disable turret building damage; original pooled acceptance must go red for activation/effect. Reject missing or duplicated shards. No sample/minute reduction: one-seed outcomes are known unstable. |
| `quantbot_city_lessons` / 588 | CityLauncherArmy builds ≥half Launcher vehicle value/no Ornithopter; LowValuePalaces plans real low lots, stands at chosen site, lifts value and never reuses pending lots; FrontPalaces stands behind covering turrets and survives five minutes; defaults/OFF remain inactive. `tests/ai/city-lessons-probe.inc:29–225`. | One evolving **192×192 four-house** game, **one initial minute + fourteen further minutes** (`:87–88,124–126`), not merely the stale header's ten minutes. Real build passes, Palace placement, **two-minute** land-value effect and **five-minute** survival delay. Probe setup/compile adds work; no fixed wall sleep. | **Hourly exact-SHA result consumption**. A single causal game cannot be time-sharded safely. Splitting independent launcher/low-Palace/front-Palace fixtures could be a later measured redesign, but may duplicate setup or lose interactions; no shorter equivalent is claimed. | On the same fixture, break launcher mix, suppress Palace value effect, permit pending-lot reuse, or remove front Palace before five minutes; retained acceptance must fail each applicable contract. A future shorter fixture must be red under these same faults and observe all positive activations, not only planning counters. |
| `quantbot_redevelop_low_save` / 488 | Five saved-low-city arms: OFF inactivity, relocation/demolition and safer industrial sites, pollution/value effects, lane/lot Park placement, road-connectivity without speed, fewer second lanes, base exits and ≤2% search-time cost. The table explicitly reports factory relocation NOT DONE and some separation NOT TESTED if no industrial build; do not relabel them covered. `tests/ai/land-value-continuation.py:198–316`. | Shared probe preparation includes a **one-minute bootstrap** (`:94–98`), then five **20-game-minute** full-save continuations (`:319–328,365–368`), already concurrent. Earlier logs put individual arms ~393–404s: splitting alone cannot bring these below 360s. Profile restore/audit output is additional work, not sleeps. | **Hourly exact-SHA result consumption**, preserving every arm and final cross-arm acceptance table. Worker isolation can reduce contention only if measured; it is not a guaranteed six-minute fix. Do not shorten to just initial relocation: delayed pollution/value/path effects are independent. | Disable demolition, suppress pollution/value improvement, grant Parks road speed, obstruct a yard exit, or inflate search cost; original appropriate acceptance row must fail. Any distributed version must retain five unique arm/save digests, the OFF comparison and all acceptance rows (including honest uncovered rows). |
| `palace_worm_real_game` / 429 | Fremen-only summon in each ON seed and none OFF, hunting/eating, refinery-proximate spice bursts, orders reaching effects and no controller redirection, pooled A1–A6. `tests/ai/run-palace-worm-real-game.py:296–344`. | **Seven 45-game-minute matches**, ON seeds **9101–9106** plus OFF **9101**, currently `--jobs 4`: at least two waves, one path worker/game; prepare probe, isolated workers and merge full tables. The six-minute parallel-equivalence sibling does not prove the full effect contract. | Prefer existing hourly exact-SHA receipt first (no new spend). To reduce staging execution itself, schedule **seven independent complete seed/arm units** on available bounded workers plus one mandatory aggregator; one wave may fit <360s, **unmeasured**. No dedicated permanently-on host. | Keep seeds/options/harness/source and ordered per-game measurements identical to serial/current run; existing `--verify-parallel` supports deterministic table comparison but its short fixture is not effect qualification. Disable one seed's summon, suppress eating/spice, or redirect a worm; pooled A1–A6 must fail. Aggregator rejects absent/duplicate/failed arms. |
| `community_maps_startup` / 396 | Every one of **13 manifest maps** has recorded bytes/metadata, advertised size/slots/starts; actual load in its mod, one game minute, every resolved lobby house retains Yard/MCV and final digest. `tests/maps/check-community-maps.py:2–9,85–125`. | **Serial `for entry` loop** (`:119–122`); thirteen separate probe invocations/profile startups and one-minute games on maps of different sizes. Shared preparation/cache cost is not separately timed; 396/13 is not a measured per-map runtime. | **Per-map independent cases**, shared immutable prepared probe, disjoint profile/output, bounded concurrency (start with two), then mandatory full-manifest aggregator. This removes genuine serial work without trimming any map/minute; measure largest map + setup <360s before claiming it. Until proved, consume the full hourly exact-SHA result. | Same manifest membership/bytes/options/roster/digests and outcomes as the serial control. Corrupt a map checksum, remove one lobby house's Yard/MCV, suppress final digest, or omit a map result: retained per-map/static checks or complete-manifest aggregator must fail. |

### Receipt boundary and honest timing limit

For hourly-result consumption require the **same full source SHA**, harness,
seed/arm/map inventory, save/assets, options/configuration, toolchain/platform
recipe and authenticated producer identity. Preserve all failures; missing,
stale-source, incomplete, duplicate or red evidence means NOT READY, never green.
Release may wait for that candidate's running staging wave rather than replay it;
that wait is still release latency and must be reported separately. Merely having
an hourly scheduler is not proof a candidate was qualified. Current trusted
qualifier/publication policy remains in force until its owned reuse path is
reviewed, activated and first-used.

**This does not establish a six-minute whole-release or whole-AWS window.** The
audit's fixed-dispatch counterfactual still ends at **7m47.28s** after removing
all five: later-dispatched `quantbot_opening-economy_dunecity` becomes the tail.
Other >360s cases include `quantbot_mcv_opening_shore` and `eight_house_perf` in
the latest wave. A complete exact-SHA early wave and authenticated consumption
can move required work before the release window; it cannot erase computation or
guarantee an unmeasured makespan. No new timing experiment was run here.

## Verification scope

The one lean test file, `scripts/tests/test_test_budget.py`, exercises the CLI on
isolated real Git histories: census scope, endpoint/rename accounting, allowance
boundary/largest contributors, reasoned in-range trailers, unrelated-history
failure and daily/merge-history accounting. Run only it through the queue at
priority 10, one slot, from the committed leased snapshot. It requires Python and
Git, no game build. Do not add another full CTest/release lane just for this guard.
Queue job `20261205T184915-test-budget-46a38d` ran the committed tool/test
at `67a546243864e5681cc53520cdb960d254468879`: **six tests OK, 1.651s**.
Submitted at priority 10 with one slot; `dunecity-queue wait` completed and
`status --verbose` reports done. Its local status prints `rc=None` (reported
as a queue observability issue); the retained job log explicitly reports OK.
Evidence: `~/.local/state/dunecity-queue/logs/20261205T184915-test-budget-46a38d.log`.
No gameplay tests, fault injections or slow-case timing trials were executed.

Sources: the measured audit `outputs/test-burden-20261205/audit-and-proposal.md`
(pinned source and named case/log evidence), direct test source above,
[Vincent Koc's article](https://vincent.build/openclaw-ci-cost-reduction/) (400-line
per-change policy; its reported fleet savings are not predictions here), and
`outputs/test-burden-20261205/x-research.md` (prompt-only budgets failed elsewhere;
enforce in a tool, not just another instruction).
