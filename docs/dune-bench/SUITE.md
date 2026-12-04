# Dune Bench 1.0

The executable cell list is [1.0.0.json](../../benchmarks/dune-bench/1.0.0.json).
[1.0.0-controls.json](../../benchmarks/dune-bench/1.0.0-controls.json) contains the
native observations, original evidence hashes and build identities. Historical
native winners are references, not assertions that a newer game must reproduce
those winners. No gameplay, protocol or save rule is changed by this suite.

## Tiers and exact settings

| Tier | Cells | Ranking | Coverage |
|---|---:|---|---|
| `smoke` | 2 | None | Separate one-minute Medium setup checks, Harkonnen42 and Atreides43 |
| `core` | 8 | Legacy | Original generated64/7301 Hard/Brutal ladder, unchanged `5311` cadence |
| `standard` | 32 | Default | Core8 + other generated maps8 + harder starts16 |
| `full` | 96 | Ranked | All48 map cells + all48 harder-start cells; includes core/standard |

A tier is a list of explicit manifest cells, not an implementation-dependent
Cartesian expansion. Smoke is **not** a shortened core result and contributes no
win-rate score. Its checks concern actual owned orders, native progress and result
writing; a one-minute native `time_limit` is not a strategic failure.

All admitted cells are vanilla, fog **off**, tech9 and 3,000 starting credits per
house. Map seeds and simulation RNG seeds are different fields. The controlled
roster is Harkonnen with game seed42 and Atreides with game seed43; both normal
(`p0`) and swapped (`p1`) slot assignments occur. QuantBot commands both armies
at the selected difficulty and retains harvester command; the harness replaces
only the controlled house's permitted building/production choices. Each model
cell needs a native-building yardstick on the same game build/data and settings.
There is no automatic model fallback or replacement builder.

### Full map cells: 48

Every row has Medium/Hard/Brutal × Harkonnen42/Atreides43 × p0/p1: 12 cells.
All use a Medium base and army selector0, nominal army budget0, city selector0.

| Map | Terrain | Cap | Manifest ID prefix |
|---|---|---:|---|
| seed7301, 64×64 | Symmetric | 30 min | `g64-s7301-medium-a0-` |
| seed7302, 64×64 | Symmetric | 30 min | `g64-s7302-medium-a0-` |
| seed8302, 64×64 | Asymmetric | 30 min | `g64-s8302-medium-a0-` |
| seed8301, 128×128 | Symmetric | 60 min | `g128-s8301-medium-a0-` |

Suffixes are `{difficulty}-{house}-g{42|43}-p{0|1}`. The eight seed7301
Hard/Brutal cells retain `5311`; seed7301 Medium and all other new cells use
`cadence-v2`. No extra cadence-v2 copy of the legacy eight is counted.

### Full harder-start cells: 48

Every row has the same 12-cell roster on symmetric64 seed7301, with a 45-minute
cap. Army selectors are indices, **not** literal credits. Starting army value is
not an extra cash grant and is excluded from newly-built-army accounting.

| Base | Army selector | Nominal army budget | Manifest ID prefix |
|---|---:|---:|---|
| Medium | 3 | 5,000 | `g64-s7301-medium-a3-` |
| Medium | 4 | 10,000 | `g64-s7301-medium-a4-` |
| Fortress | 0 | 0 | `g64-s7301-fortress-a0-` |
| Fortress | 4 | 10,000 | `g64-s7301-fortress-a4-` |

The recorded 5,000-budget army is 10 Quads, two Siege Tanks and six Tanks per
house. The 10,000-budget army is two Launchers, 20 Quads, four Siege Tanks and
nine Tanks. A Medium base already has two Refineries and normal factories;
Fortress adds advanced production, more power, repair capacity, walls and
substantial turrets. These are existing native generator recipes, not new rules.

### Standard selection

Besides all core8 cells, standard selects:

| Family | Hard | Brutal | Count |
|---|---|---|---:|
| generated64/7302 | Harkonnen42 p0 | Atreides43 p1 | 2 |
| asymmetric64/8302 | Harkonnen42 p0 | Atreides43 p1 | 2 |
| generated128/8301 | Harkonnen42 p0; Atreides43 p1 | Harkonnen42 p1; Atreides43 p0 | 4 |
| Each of the four harder-start kits | Harkonnen42 p0; Atreides43 p1 | Harkonnen42 p1; Atreides43 p0 | 16 |

This samples every admitted map family and kit at Hard and Brutal, with 16 house
assignments each and 16 normal/swapped assignments each. A sample cell is not a
map-wide fairness claim. Full results retain every matched cell, not the best
start or the best attempt.

## Legacy core: every native result

These are the original native-building controls, not model scores. Normal and
swapped refer to the controlled house's actual slot assignment.

| Difficulty | House / game seed | Slot | Native result | Simulated seconds | World digest |
|---|---|---|---|---:|---|
| Hard | Harkonnen42 | p0 | lost | 720.816 | `18227238830763331439` |
| Hard | Harkonnen42 | p1 | lost | 773.424 | `9947479030224881203` |
| Hard | Atreides43 | p0 | won | 684 | `9632038855520747430` |
| Hard | Atreides43 | p1 | won | 700.944 | `15720021949800575599` |
| Brutal | Harkonnen42 | p0 | lost | 796.032 | `7288512672142799136` |
| Brutal | Harkonnen42 | p1 | won | 757.920 | `13303995431112237712` |
| Brutal | Atreides43 | p0 | won | 1365.328 | `8148986160510522990` |
| Brutal | Atreides43 | p1 | won | 728.768 | `12767818964166601376` |

The Hard Harkonnen0/2 versus Atreides2/2 split is a recorded faction-matchup
sensitivity. Earlier ordinary detached all-AI calibration reproduced the same
physical end cycles without the idle human. Core remains frozen for historical
comparison, not advertised as a faction mirror or a general skill ranking.

## Authored-map admission and exclusions

No authored map is currently admitted. Existing authored controls cannot be
called fair merely because their aggregate is near50%. The admission gate is:

1. A real two-player roster, both houses and both **physical** starts across the
   audited Hard/Brutal cells. Fixed named-house maps do not gain fictitious swapped
   games from a flag that cannot move their authored positions.
2. At least one native win at **each physical start** across those houses and
   difficulties; no all-losing physical side hidden by pooled results.
3. Every audited opening has at least one Refinery, one Harvester and positive
   delivered spice by240 simulated seconds; no zero-income side. Existing
   Refineries satisfy the building requirement. Retain actual observation times.
4. Compare same-build seat-`none`, uninterrupted ordinary execution with the same
   human/controller arrangement, and detached all-AI. A two-sided ordinary match
   but one-sided seat result is a controlled-side/harness defect, **not** proof of
   unfair terrain. Do not diagnose causality from win totals alone.
5. An admitted authored family needs actual native references for every full
   Medium/Hard/Brutal cell. Retain authored credits, tech, units and structures;
   do not normalize away an inconvenient authored kit.

The old records below are seat-`none` observations. A missing ordinary comparison
is not a passing audit. “First new refinery” is the observed addition time;
“income near4” is cumulative delivered spice at the freshest checkpoint at or
before240 seconds, **not** an exact-boundary interpolation.

| Map / physical start | Native wins | First new refinery, seconds | Income near4 | Baseline exclusion |
|---|---:|---:|---:|---|
| Face Off north (38,18) | 4/4 | 61.216–62.080 | 1,077–1,078 | Other side fails opening |
| Face Off south (31,46) | 0/4 | Never | 0 | No Refinery/Harvester;499-credit stall |
| Duality west (15,31) | 4/4 | 61.216–62.080 | 1,077–1,433 | Physical-start dependence |
| Duality east (47,31) | 0/4 | 61.216–62.080 | 1,075–1,430 | Working income, cause unresolved |
| North vs. South north (16,7) | 0/4 | 61.216–62.080 | 1,076–1,427 | Physical-start/faction dependence |
| North vs. South south (56,58) | 2/4, Harkonnen only | 61.216–62.080 | 1,071–1,084 | No clean mirror claim |
| Canyon (0,10) | 0/4 | 61.216–62.080 | 1,076–1,085 | Shared controlled-side failure unresolved |
| Canyon (29,121) | 0/4 | 61.216–62.080 | 1,143–1,634 | Not shown to be terrain-only |
| Crescent Harkonnen (66,101) | 2/2 | 42.016; starts with2 | 9,251–9,560 | Unequal fixed capital; other side0/2 |
| Crescent Atreides (60,24) | 0/2 | 46.080; starts with1 | 3,192–3,520 | Working income, cause unresolved |
| Basin Harkonnen (96,37) | 2/2 | 42.016; starts with2 | 7,407–8,731 | Unequal fixed capital; other side0/2 |
| Basin Atreides (23,30) | 0/2 | 42.880; starts with1 | 3,535 | Working income, cause unresolved |
| Penny first deployed yard (77,15) | 2/4, Atreides only | 72.416–73.280 | 705–730 | Other physical side0/4 |
| Penny first deployed yard (43,119) | 0/4 | 70.816–71.680 | 370–1,098 | MCV opening works; cause unresolved |
| Habbanya Narrows | Withdrawn | Not applicable | Not applicable | Invalid1v2 roster, not a duel |

Only Face Off south shares the recorded no-refinery/zero-income/499-credit
signature. Duality east, North vs. South north, Crescent/Basin Atreides and Penny
all establish income. A common slab-bootstrap defect is **not established** for
those maps. All remain excluded from this baseline even if a fix appears during
preparation; a changed baseline needs fresh controls and a new minor version.
Narrows's withdrawn evidence is retained, never counted as a model loss.

### Popular authored candidates

The initial candidate order is selected from recorded community use, not personal
map taste. The source is [the frozen community review](https://github.com/dunecity-project/dunecity/blob/22d66b626936480854166bff651d30bc8fd3bac1/data/maps/community-map-review.json),
`statistics.windows["90"].ranking`, ending2026-12-04T12:31:03Z (cutoff
2026-09-05T12:31:03Z; retained tracking beginsSeptember7).

| Authored candidate | Reported starts,90 days | Distinct human identities |
|---|---:|---:|
| Habbanya-Penny Revised128 | 646 | 123 |
| Twin Cities256 | 259 | 61 |
| Tuono-Orac128 | 180 | 36 |
| Sihaya-Chvrches128 | 174 | 68 |
| Sihaya-Ferryman128 | 171 | 56 |
| Deserted Revised128 | 152 | 30 |
| Four Quadrants128 | 130 | 26 |
| Twin Fists64 | 75 | 16 |

Counts group map display names, not exact hashes; each tested file is separately
hashed in the control jobs. Distinct identities use installation keys with a
non-generic normalized-name fallback, not guaranteed unique people. Popularity
selects what to audit, never a fairness exemption. These eight receive the same
plain-all-AI/seat-control physical-start and opening audit before admission.
Every passing popular authored map is included in the initial1.0 freeze, not
arbitrarily deferred to1.1 or capped at one map. Each passing two-slot family adds
12 full cells; the final manifest count is set only after its actual controls.
Static symmetry, equal credits and an aggregate50% are insufficient. No
unaudited authored map is represented by a generated-map result.

### Conditional biases in retained generated strata

Symmetric terrain does not prove identical placement or faction outcomes.

Recorded seed7301/game43 Atreides starts place the two Rocket Turrets of the
**same defended base**10 Chebyshev tiles apart normally,4 when swapped:
normal(19,20)/(21,10), swapped(45,41)/(49,41). This is not distance to the
opponent or a path-length measurement. The source/probe identities differ
between those traces; this is observed initial geometry, not a causal
matched-order experiment. The compact evidence retains both raw trace hashes
and initial-state line hashes. Both starts stay matched in the suite.

Hard Fortress/no-army is normal0/2 versus swapped2/2. Across Hard+Brutal it is
normal1/4 versus swapped3/4, with functioning openings on both sides. The complete
requested kit stratum is retained with per-cell controls, not called equal-start.
Generated asymmetric8302 is physical(12,12)1/4 versus(48,47)4/4; generated128/8301
is(12,13)1/4 versus(113,113)4/4 across the old Hard/Brutal controls. Both physical
starts remain explicit. Report these slices, not only pooled totals.

## Scoring and seat route

A reply failure of any kind (empty completion or malformed/invalid decision) gets exactly one correction/retry. A second failure resolves the cell as `reply_failure`. The correction uses the same paused state without duplicate native orders or advances. The first resolved attempt counts; infrastructure cut-offs are retained, censored and replayed, never treated as strategic losses. A simulation time limit is not a win.

All canonical1.0 cells use the real houseless observer route. Its preset-`none` yardstick is the ordinary all-AI game, without an idle human sharing the controlled house. The old human route lowered controlled-side win rates on some Construction-Yard maps; those triple-audit records diagnose the old setup, not an intrinsic terrain defect. Admission is re-applied to the all-AI results and canonical controls are re-recorded on the observer route.

Published human-seat5311 rows remain explicitly pre-release, with `seat_route: human` in both harness and integrity metadata. Observer results use `seat_route: observer`. Do not silently pool the routes or retroactively relabel historical controls.

## Evidence, integrity and costs

Each compact native record names its original game ID, score/summary SHA-256,
source/binary/data identities where recorded, simulated time and world digest.
Original archives are read-only; their local paths identify provenance, not an
assertion that unpublished local directories are publicly downloadable. The
public compact JSON carries the observations needed to inspect this selection.

Historical original probe SHA-256:
`bced51a4af5610b3bf68b6fe8fdf6ead68e5d4eb4badf2393f31559585e75b2e`.
Historical copied-runtime manifest identity:
`1bd3ee1a8d27514bc84b4fbe82a49b4447dbf98812555cacdf4aa20eaaf6ad30`.
The original engine-object baseline, private probe source and then-visible
working-tree source are separate fields. A dirty summary's `sourceCommit` does
not prove all old objects were rebuilt from that commit. The old runtime-manifest
hash and the new data-tree hash may use different recipes; do not equate them.

The recorded ready-base one-minute `none`/ordinary fixture matches digest
`13019579244894892797` atcycle3750. The distinct Penny MCV old/new-probe match is
`16014153936171536384`. Neither establishes authored-CY/controller equivalence.
The new authored-CY one-minute Duality fixture uses native source5a3650 and
probe `99312b4beb0871e25f7b9a4a6bb211e536b3d1af3a902d78d642a969de0b15fe`.
Atcycle3750, seat-`none` and uninterrupted same-human execution both produce
`1334142872219067797`; detached all-AI produces`12528189963206549848`.
Per-house credits, structure and army counts match, but the deep world does not.
This establishes bounded transport parity, **not** full-game controller fairness.
The full ordinary/seat/all-AI diagnostic records must be considered separately.
Matching digests demonstrate matched execution, not cryptographic proof against
a dishonest submission.

**Measured paid baseline, not a projection:** the eight original resolved M4 LOW
core games used273 recorded model calls,18–60 per game (median33.5), and
**USD2.0471265** of known priced returned usage. Per-game charges ranged from
USD0.1230194 to0.4702756; meanUSD0.2558908125. The compact evidence includes the
individual game IDs, provider-model receipts, calls/tokens and ledger values.
This is accounting evidence, not an invoice, provider quote or spending cap.
Review calls and other models are not included. The frozen historical M4 LOW
receipts also cover the following admitted-cell cohorts; these are accounting
observations, **not** a fresh1.0 run or same-build native-match claim:

| Historical cohort | Resolved/assigned | Resolved calls | Resolved USD | All-attempt calls / USD |
|---|---:|---:|---:|---:|
| Core | 8/8 | 273 | 2.0471265 | 273 / 2.0471265 |
| Current standard selection | 32/32 | 753 | 6.0579474 | 755 / 6.0659618 |
| Full, partial coverage | 64/96 | 1,255 | 10.3162641 | 1,259 / 10.3360311 |

Median resolved calls/cost are33.5/USD0.2483303 for core,
21.5/aboutUSD0.177418 for standard and15/aboutUSD0.116407 for the partial full
cohort. Full includes a resolved reply failure; it is not64 successful native
completions. Censored infrastructure attempts remain real spend: standard adds
two calls/USD0.0080144; full additionally adds two/USD0.0117526. The public
[historical result envelopes](../../benchmarks/dune-bench/results/history-20261204/)
and linked per-game extracts retain exact cell/game IDs, original score hashes
and receipts; their captured hashes are in the compact control evidence. Only
the core8 historical model/control pairs share the same recorded probe. Do not
turn cross-probe map/kit controls into same-build matches to fill a table.

**Broad planning estimates, not measurements, quotas or provider quotes:**

| Tier | Model calls | M4 USD |
|---|---:|---:|
| Smoke2 | 2–12 | 0.01–0.15 |
| Core8 | 140–2,200 | 1–5 |
| Standard32 | 550–9,000 | 5–30 |
| Full96 | 2,000–30,000 | 20–100 |

These rough envelopes use the recorded call variation and returned M4 charges,
not an invented measured complete-full price. They are deliberately wider than
one low-effort M4 cohort; long maps, different effort and corrections can exceed
them or cost less. Authored admissions change the final count and need a revised
planning envelope. Actual calls/cost must always be reported; no paid fallback.
Native controls make zero model calls and incur zero model charges; this does
not claim machine execution is costless.

## Native control reproduction

Use [native-controls.py](../../benchmarks/dune-bench/native-controls.py) only with
an already prepared build/probe and its runtime receipt. It never compiles,
invokes a model, changes game code or overwrites a resolved attempt. A shared
native-admission policy or inherited held worker-slot lock is mandatory. Exact
control-preparation and authored-diagnostic cells live in
[control-jobs.json](../../benchmarks/dune-bench/control-jobs.json); the independent
one-minute CY diagnostic lives in
[integrity-fixtures.json](../../benchmarks/dune-bench/integrity-fixtures.json).
`seat-none` retains QuantBot building, `plain-human` runs the existing ordinary
loop without transport while preserving the same native options/human pairing,
and `all-ai` additionally uses the real detached spectator setup. It is diagnostic
control execution, not a third-party strategic harness.

## Versioning and changelog

Results compare only within the same suite major.minor, tier and compatible
harness conditions; game/source version remains a separate comparison axis.
Changing authority, scoring or protocol incompatibly requires a major version.
Changing ranked cells, deadlines, starts, fog, cadence or tier membership requires
a minor version. Documentation/schema clarifications or fixes that leave the
evaluated game and decision schedule unchanged use a patch version. Published
manifests are immutable; retain the full manifest SHA-256 with each result.

- **1.0.0:** initial public definition; frozen historical core8, explicit balanced
  default standard32 and full96 generated/starting-kit cells, separate smoke2,
  build-specific native controls and numerical authored exclusions. City and fog
  are planned-only, not re-labelled vanilla coverage.

City mode needs an audited owned economy/roads/connectivity/workforce state and
appropriate native management orders. The generator's city selector alone is not
a mode switch (`dunecity` enables city simulation). Fog needs a complete native
visibility-safe boundary, including digest/planning/placement information, not
just a compact report. Neither is admitted by this suite.
