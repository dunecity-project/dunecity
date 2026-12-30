# Dune Bench 1.x

The executable cell lists are the versioned manifests in
[benchmarks/dune-bench/](../../benchmarks/dune-bench/); the newest version is the default for a new run; validating a result or resuming a run uses its own version.
Each `X.Y.Z-controls.json` beside its manifest is the compact
index: cell outcome, end digest, cycle, and the URL/SHA-256 of each complete native
reference document. Full observations, original evidence hashes, build identities,
research and historical results belong to the [website repository](https://github.com/VR48/dunelegacy.com)
under repository-relative `website/bench-results/`, not to the game source tree. Historical winners are
references, not assertions that a newer game must reproduce those winners. No
gameplay, protocol or save rule is changed by this migration.

**Reference provenance is build-specific.** The compact index's status and full
records identify the actual native recording source, binary and data. Later
documentation/index commits do not relabel it. Public-tag Linux/macOS acceptance
and subscription-model smoke are separate exercised receipts, not inferred from
an index or reserved URL. Historical observations do not substitute for them.

## Canonical native reference build

All146 cells and the ordinary/observer integrity pair were recorded without model
calls on native source `a3f1003ac81bc9b52c6e95e357b23b36a070dac9`,
game1.0.882dev, observer route, FirstRefineryBridge0 and MCV0.
The completed147-unit queue collection has no failed attempts. The recording
source tag is `dune-bench-1.0.0-controls-source`; the public suite/index release
tag is `dune-bench-1.0.0`. Tag availability must be checked on the public repository;
these names do not claim that a push or public-clone acceptance has happened.

| Tier | QuantBot wins | Losses | Draws (time limit) |
|---|---:|---:|---:|
| smoke (unranked) | 0 | 0 | 2 |
| core | 5 | 3 | 0 |
| standard | 20 | 20 | 0 |
| full | 70 | 65 | 9 |

The matched fixture agrees atcycles0/1875/3750:
`e3aee8b3321e5e45` / `aa31663d5938c318` / `6bea0ec7c5529f3a`.
Its complete [integrity record](https://dunelegacy.com/bench-results/controls/dune-bench/1.0.0/integrity.json)
retains native authority and capability observations; it is one bounded fixture,
not proof of every state/map or remote attestation. BinarySHA-256:
`7f71a2307a2171a50afa5968d2951f1a05a42dca2630488fa247dbddea2bc109`;
dataSHA-256:
`fea857ed0e55a5050d447ff082891c31ac5397c534838a5dfc9fe2124b60426f`.
Every cell's exact outcome, end cycle and digest is in the compact index. New
game builds still record their own matched controls; they do not borrow these
identities. Later notes/index commits leave the native recording source unchanged.


## Tiers and exact settings

| Tier | Cells | Ranking | Coverage |
|---|---:|---|---|
| `smoke` | 2 | None | Separate one-minute Medium setup checks, Harkonnen42 and Atreides43 |
| `core` | 8 | Legacy | Original generated64/7301 Hard/Brutal ladder, unchanged `5311` cadence |
| `lite` | 8 | Ranked (win rate, learning) | Eight popular combat maps from player telemetry (no random or SimCity maps): 2 Medium (`Habbanya-Penny Revised` 1v1, `Moshpit with Garbages` 4P FFA), 3 Hard (`Ergsun-Fwiffo` 3P FFA, `Ergsun-Prometh` 4P FFA, `Alkozeltser 4` 6P FFA), 2 Brutal (`Tuono-Orac` 1v1, `Sardaukar Base` 5P FFA), plus `All against Atreides` 1v4 vs four AI Player Hard opponents, 45-minute draw limit, balanced 4 Harkonnen / 4 Atreides, `informed-v2` seat with `loss_on_last_building`, `concrete_first`, and cross-game reflection memory between every game (1.11.0) |
| `standard` | 40 | Default | Core8 + other generated maps8 + harder starts16 + authored8 |
| `full` | 144 | Ranked | All 48 generated maps + 48 harder starts + 48 admitted authored cells |
| `all-against-atreides` | 5 | Ranked (survival series) | 5-round informed adaptive custom map (`5P - 128x128 - All against Atreides`), 90-minute draw limit, no fog of war, `informed-v2` seat (manual, per-turn intelligence with the army's combat record, early-attack order, decision journal, same-turn order correction), multi-round reflection memory, early-stop on win; from 1.7.0 the seat loses as soon as its last building is destroyed; from 1.8.0 its Construction Yards plan each building's concrete first (1.6.0 to 1.8.0; 1.5.0 used `informed-v1`) |

A tier is a list of explicit manifest cells, not an implementation-dependent
Cartesian expansion. Smoke is **not** a shortened core result and contributes no
win-rate score. Its checks concern actual owned orders, native progress and result
writing; a one-minute native `time_limit` is not a strategic failure.

All admitted cells are vanilla, fog **off**, on the real houseless observer route.
Generated cells use tech9/3,000 credits; authored grants/tech remain as listed below.
Map seeds and simulation RNG seeds are different fields. The controlled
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
| Sihaya-Chvrches128 | Atreides43 p0, MCV(113,55) | Harkonnen42 p0, MCV(14,72) | 2 |
| Four Quadrants128 | Atreides43 p1, MCV(127,127) | Harkonnen42 p1, MCV(0,0) | 2 |
| Tuono-Orac128 | Harkonnen42 p0, MCV(63,92) | Atreides43 p0, MCV(63,34) | 2 |
| Canyon32×128 | Harkonnen42 p1, CY(29,121) | Atreides43 p1, CY(0,10) | 2 |

The40-cell roster has20 per house,20 per slot flag and20 per Hard/Brutal; each
difficulty has10 of each house. Actual coordinate pairs above span both physical
regions per authored family, despite sometimes using the same swap flag. These
positions are actual initial CY/MCV coordinates, not a model-outcome selection.
Generated32 covers northwest/southeast16 each; each authored family covers both
physical regions once. Full retains every
matched cell, not the best start or attempt. A sample is not a map-wide mirror claim.

## Legacy core: every native result

**Retained private observer observations:** native probe
`2c87f1cc7d2105b329101cdde4390743eaa94473c70f1f733a58f6d4857b5b62`,
data`e8f9541579a8ed062610f29f25b19167cf1085916827a46244eaea951f88b475`.
These recorded native results are five wins/three losses, not model scores or
clean-public-source qualification. Exact source identities remain private provenance.

| Difficulty | House / game seed | Slot | Observer native | Simulated seconds | World digest |
|---|---|---|---|---:|---|
| Hard | Harkonnen42 | p0 | lost | 720.816 | `4181403226211520117` |
| Hard | Harkonnen42 | p1 | lost | 773.424 | `16812500162766842084` |
| Hard | Atreides43 | p0 | won | 684 | `13638417174019285110` |
| Hard | Atreides43 | p1 | won | 700.944 | `9678449975043835861` |
| Brutal | Harkonnen42 | p0 | lost | 796.032 | `13752773207387699590` |
| Brutal | Harkonnen42 | p1 | won | 757.92 | `11507937134159645583` |
| Brutal | Atreides43 | p0 | won | 1365.33 | `916530743042629821` |
| Brutal | Atreides43 | p1 | won | 728.768 | `16649797535951412327` |

The old and new core outcomes/end times coincide, but their world digests differ.
That is not permission to merge routes or substitute an old binary/reference.

The table below preserves the original **pre-release human-route** native
controls, not model scores or canonical observer qualification. Core game settings
and `5311` cadence stay frozen; correcting the controller route is explicit.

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

The historical Hard Harkonnen0/2 versus Atreides2/2 split is a recorded faction
sensitivity. It is not a faction mirror or a general skill ranking. Canonical
observer references are recorded independently; an old human result is never
retroactively relabelled observer.

### All against Atreides: 5-round informed adaptive survival series (1.5.0 to 1.8.0)

The bundled `5P - 128x128 - All against Atreides` custom map, vanilla, with the frozen game
options in `benchmarks/dune-bench/options/all-against-atreides.ini` (manifest `game_options`,
path and SHA-256), fog of war off and map explored from second 0. The model builds for Atreides
(100,000 credits, tech 8) and QuantBot Brutal commands its army and harvesters
(`fighter_difficulty`). Harkonnen, Ordos, Fremen and Sardaukar play as AI Player Hard on one team
with 500 credits each and their authored bases (`roster`).

Suites 1.5.0 to 1.8.0 play the series for **up to 5 rounds** (`all-against-atreides-90m-r1..r5`,
`time_limit_seconds: 5400`, 90-minute draw limit) with the informed seat: cadence `informed-v1` in
1.5.0, `informed-v2` from 1.6.0. Their scores are not comparable with 1.4.0, where the model saw only
the shipped prompt and state, nor with each other.

- **Before round 1** the seat writes `brief.md`, part of every prompt: the manual
  (`scenarios/harness/agent-seat-brief.md`: every rule, building, unit and terrain type, their
  dependencies, and how QuantBot decides to attack) plus pages generated from this game: active
  rules, the tech tree with costs, build times and prerequisites, the starting position, each
  enemy house and the terrain.
- **Each turn** opens with INTELLIGENCE: each enemy house's army, buildings, harvesters and
  projected income; enemy groups near the base, with raid warnings and direction; the seat's own
  growth and producer capacity; QuantBot's army posture and why; and, unless the runner passes
  `--no-benchmark`, the native control game at the same minute. Windows are 30 seconds for the
  first 10 minutes, then 60; a producer idle without a plan or credits piling up also wake the model.
- **Army combat (`informed-v2`)**: INTELLIGENCE also reports what the seat's combat units destroyed
  and lost (units and buildings killed, enemy value destroyed, units and army value lost, K/D by
  units and by value, damage dealt and taken) this turn, over the last few minutes and since 0:00,
  the result of each recent ground wave, new QuantBot airlift raids, and the native control game's
  record at the same minute. Harvesters, carryalls, MCVs and turrets are left out. A ground wave
  QuantBot launches on its own wakes the model at once (`wave_launched` alert).
- **Army order**: in `informed-v1`, `{"op":"army","command":"attack"|"retreat"|"auto"}` makes
  QuantBot launch its free ground army now, recall it to recover, or take back the timing. In
  `informed-v2` the only command is `attack`, which launches a wave before QuantBot's own attack
  check would; QuantBot still launches its own waves. QuantBot still moves, targets and defends
  with every unit.
- **Decision journal**: every reply records 1-6 decisions (what, why, assumptions, expected result,
  when to check it) and reviews earlier ones as they fall due (verdict, evidence, lesson).
  `decision-summary.md` summarises them at the end of the game.
- **Rejected orders** return on the same paused turn as a FIX REQUEST, for up to 3 rounds of
  corrections; the next turn starts only after the reply. A reply that also fails its one format
  correction ends the game as `reply_failure`.
- **Round 1** starts with empty memory. Between rounds (after a loss or 90-minute draw) the
  **same model, engine and effort** performs one self-contained reflection
  (`scenarios/harness/agent_seat_reflection.py --informed`) over its prior rounds' visible game
  logs (`round-N/summary.json`, `decisions.txt`, `report.md`) and the informed pages
  `decision-summary.md`, `quantbot.md` (QuantBot's attack and defence log), `losses.md` (what was
  lost when), in `informed-v2` `combat.md` (what the army destroyed and lost, wave by wave, every
  5 minutes and by unit type) and, when shown, `benchmark.json`. It writes a bounded strategy memory (`<= 14000`
  UTF-8 bytes) injected into the next round via `--prior-memory`: at most 3 changes per round,
  every claim marked checked or unchecked, nothing that contradicts the manual.
- **Early stop on win**: winning an earlier round ends the series immediately (`skipped_after_win`
  records the remaining rounds).
- **Last building (1.7.0, `loss_on_last_building`)**: the seat loses as soon as its last building
  other than walls and parks is destroyed, even with combat units left, so a loss's survival time is
  the moment that building fell. A start without buildings counts only once the seat has owned one.
  In 1.5.0 and 1.6.0 one leftover fighting unit kept the house alive.
- **Concrete first (1.8.0, `concrete_first`)**: the seat house's Construction Yard Concrete first
  switch is on, so each building the seat plans gets the slabs its footprint lacks planned ahead of
  it in the same yard and stands at full health once placed, as the native game's buildings do.
  Before 1.8.0 the seat planned slabs itself or placed buildings off concrete, below full health.
- **Builder guidance (1.7.0, `informed-v2`)**: the Refinery sites offered to the seat are legal
  sites near spice, best first (nearer spice, more spice tiles touched, nearer the yard), as
  QuantBot ranks its own; INTELLIGENCE shows each producer type's upgrade levels and, in UNIT TYPES,
  each combat type's results since 0:00 (also `unit_results` in the state) beside the share of army
  value QuantBot's own unit mix would give it now (`partner.unit_mix`, planned by QuantBot's code from
  the seat's own results) and the army budget QuantBot's build pass plans against
  (`partner.planning_budget`); its Production line gives the longest a factory whose queue runs out
  waits for the next turn, the factories with less queued work than that, and what the factories
  would spend building without a break against income; the manual adds QuantBot's own build rules
  (yards, Heavy Factories, Light and High Tech lanes, refineries, Repair Yards, upgrades, unit mix),
  how queues, credits and harvesters limit production, and what a power shortage costs; the benchmark adds
  Construction Yards, Heavy Factories and those at upgrade 3, Windtraps, and the units the native
  control built with their kills. [quant_builder.py](../../tools/dune-bench/quant_builder.py) plays
  those rules on the native control's timeline (its docstring gives it) and fields QuantBot's own mix
  through `--command` without a model: a scripted research harness, never a ranked entry.
- **Grading (`scoring: "survival_series"`)**: strict lexicographic order — **Win** (earlier round
  beats later round: `R1 > R2 > R3 > R4 > R5`, faster win clock breaks ties) > **Draw** (survived
  full 90:00) > **Loss** (longest survival duration `simulated_seconds`) > **Reply failure** (`0s`).
- **Native benchmark**: QuantBot Brutal (`preset=none`, 1-shot, no learning) wins in ~32 minutes,
  recorded by [publish-controls.py](../../benchmarks/dune-bench/publish-controls.py). Rounds 4 and 5
  reuse the round-1 control record.

## Authored-map admission and exclusions

The 1.0 freeze applied this numerical rule to its **thin detached all-AI observer
cohort**, not the superseded idle-human seat or a pooled near 50%. Its decisions
describe that sample, not proof that an unselected physical start can never win.
The wider research audit below does not change the frozen 1.0 roster.

1. Use a real two-house duel and actual physical starts at Hard/Brutal,
   Harkonnen42/Atreides43. Named-house maps have only their actual fixed positions;
   a no-op swap never creates another sample.
2. Each physical start must win at least once across the audited houses and
   difficulties. A tie is not a win. There is **no separate each-house-win veto**:
   native faction/build-policy sensitivity is reported, not hidden or normalized.
3. Every audited opening must have a Refinery, a Harvester and positive native
   cumulative harvested-spice income by240 simulated seconds. Existing buildings
   count; retain observation timestamps rather than interpolate missing samples.
4. Every admitted full cell also needs a real fixed-observer native reference,
   including its four Medium house/start cells. Retain authored credits, tech,
   units and structures; do not replace an inconvenient kit with a ready base.

The route diagnosis ran112 Hard/Brutal cells in three modes:336 native games on
one Linux binary/data pair. Seat-`none` and ordinary execution **with the same old
human arrangement** match2,535 common-cycle digests, with no sampled mismatch or
outcome difference across112 pairs. Seven terminal polling offsets are retained,
not compared as if they were the same cycle. Detaching that human changes winners
on some maps: that is controller-route sensitivity, not proof of unfair terrain.
These records are [pre-release diagnosis](https://dunelegacy.com/bench-results/archives/20261205/observer-route-audit-20261205.json),
not inherited observer qualification. The retained observer controls and one-minute
parity pairs are separate observations; a public source needs fresh recording.

### Full authored cells: 48

Each admitted family has Medium/Hard/Brutal × Harkonnen42/Atreides43 × p0/p1:
12 cells, vanilla, fog off, `cadence-v2`, authored starting kit retained.

| Family | Initial kit | Credits per house | Tech | Cap | Manifest ID prefix |
|---|---|---:|---:|---:|---|
| Sihaya-Chvrches128 | Authored MCV start | 2,000 | 8 | 60 min | `a-2p-128x128-1v1-sihaya-chvrches-` |
| Four Quadrants128 | Authored MCV start | 2,000 | 8 | 60 min | `a-2p-128x128-four-quadrants-` |
| Tuono-Orac128 | Authored MCV start | 2,000 | 8 | 60 min | `a-2p-128x128-1v1-tuono-orac-` |
| Canyon32×128 | Authored Construction Yard | 1,500 | 8 | 45 min | `a-2p-32x128-canyon-` |

`army_selector:0`/`army_budget:0` for authored cells mean no generated army
purchase; they do **not** erase authored units. Actual initial CY/MCV positions
are retained in canonical control records. Four Quadrants' INI MCV anchors are
(127,127)/(0,0); observed first deployed yards are (110,110)/(15,16). Do not
confuse a configured start hint with a built-yard coordinate.

Free observer-builder probes also verified both Four Quadrants corners, not just
all-AI play. QuantBot moved the owned MCV from(127,127) to(110,110), where the
single `deploy` order was accepted atcycle2250(36s); a real yard existed at2251.
From(0,0), deployment was accepted atcycle1875(30s), with a real yard at1876.
No model calls or explicit MCV movement orders were used. These are bounded
seat-usability checks, not model wins or ranked games.

### Thin 1.0 freeze cohort: physical and faction slices

Admission outcomes use native `SCENARIO_RESULT.winner_team` relative to the
requested house's explicit team1 roster, not generic `CAMPAIGN_BALANCE_RESULT`.
All112 all-AI diagnostic records agree with that requested-house/team mapping.
Canonical seat results use their actual native final-state/end ACK; the generic
campaign observer label can disagree and is never substituted.

Counts below preserve the matched Hard/Brutal diagnostic cohort: four controlled
games per physical start, or two on the fixed-house maps. Starts and H/A house
counts are ordered explicitly. A sampled zero is not a map-wide zero-win claim.

| Map | Physical starts, in column order | Old human wins | Observer/all-AI wins | Observer house H/A wins | 1.0 freeze decision |
|---|---|---|---|---|---|
| Penny | Player1 (81,11); Player2 (46,116) | 2/4; 0/4 | 3/4; 0/4 | 2/4; 1/4 | Not admitted to 1.0 (thin 4-game audit) |
| Penny Revised | Player1 (81,11); Player2 (46,116) | 0/4; 2/4 | 0/4; 3/4 | 2/4; 1/4 | Not admitted to 1.0 (thin 4-game audit) |
| Chvrches | Player1 (14,72); Player2 (113,55) | 2/4; 2/4 | 2/4; 4/4 | 2/4; 4/4 | Admit |
| Ferryman | Player1 (16,114); Player2 (111,114) | 0/4; 4/4 | 0/4; 4/4 | 2/4; 2/4 | Not admitted to 1.0: opening/income failure |
| Tuono-Orac | Player1 (63,34); Player2 (63,92) | 1/4; 0/4 | 2/4; 1/4 | 0/4; 3/4 | Admit |
| Deserted Revised | Player2 (57,120); Player1 (22,17) | 0/4; 4/4 | 0/4; 2/4 | 0/4; 2/4 | Not admitted to 1.0 (thin 4-game audit) |
| Crescent | Atreides (60,24); Harkonnen (66,101) | 0/2; 2/2 | 0/2; 2/2 | 2/2; 0/2 | Not admitted to 1.0: fixed-house/resource kits |
| Basin | Atreides (23,30); Harkonnen (96,37) | 0/2; 2/2 | 0/2; 2/2 | 2/2; 0/2 | Not admitted to 1.0: fixed-house/resource kits |
| Four Quadrants | Player1 (127,127); Player2 (0,0) | 1/4; 1/4 | 2/4; 2/4 | 3/4; 1/4 | Admit |
| Twin Cities | Player1 (7,7); Player2 (185,185) | 0/4; 4/4 | 0/4; 4/4 | 2/4; 2/4 | Not admitted to 1.0 (thin 4-game audit) |
| Canyon | Player1 (0,10); Player2 (29,121) | 0/4; 0/4 | 1/4; 1/4 | 0/4; 2/4 | Admit |
| Duality | Player1 (47,31); Player2 (15,31) | 0/4; 4/4 | 0/4; 3/4 | 1/4; 2/4 | Not admitted to 1.0 (thin 4-game audit) |
| Face Off | Player1 (38,18); Player2 (31,46) | 4/4; 0/4 | 4/4; 0/4 | 2/4; 2/4 | Not admitted to 1.0: opening/income failure |
| North vs. South | Player1 (16,7); Player2 (56,58) | 0/4; 2/4 | 0/4; 3/4 | 1/4; 2/4 | Not admitted to 1.0 (thin 4-game audit) |
| Twin Fists | Player1 (31,18); Player2 (31,46) | 4/4; 0/4 | 4/4; 0/4 | 2/4; 2/4 | Not admitted to 1.0: opening/income failure |

Chvrches, Four Quadrants, Tuono-Orac and Canyon met the 1.0 freeze's observer gate.
Tuono and Canyon have native Harkonnen 0/4 in that sample: that faction sensitivity
is explicit, not an added post-results veto. Crescent/Basin fix house and position
jointly and have unequal authored starting resources; their outcomes cannot
isolate terrain from faction/kit. They are not counterbalanced two-house evidence.
Narrows is separate: its historical setup was **invalid1v2**, withdrawn from
ranking and learning, never an additional model loss.

### Opening evidence, including rejected sides

These are measured all-AI observations. “First seen” includes an already-present
Refinery, not necessarily a new construction time. “Near4” is the freshest saved
sample at or before240 seconds; actual timestamps, Refineries, Harvesters and
last income observations remain in the retained full research JSON.

| Map / physical start | First Refinery seen, seconds | Delivered spice near4 | Credits near4 |
|---|---:|---:|---:|
| Penny / Player1 | 91.6–92.464 | 372–730 | 64–464 |
| Penny / Player2 | 91.6–92.464 | 371–921 | 85–628 |
| Penny Revised / Player1 | 91.6–92.464 | 724–727 | 470–473 |
| Penny Revised / Player2 | 91.6–92.464 | 779–781 | 492 |
| Chvrches / Player1 | 91.6–92.464 | 722–729 | 434–443 |
| Chvrches / Player2 | 91.6–92.464 | 722–724 | 365–437 |
| Ferryman / Player1 | never | 0 | 2000 |
| Ferryman / Player2 | 91.6–92.464 | 721–725 | 434–435 |
| Tuono-Orac / Player1 | 91.6–92.464 | 729 | 439–440 |
| Tuono-Orac / Player2 | 91.6–92.464 | 727–730 | 438–439 |
| Deserted Revised / Player2 | 91.6–92.464 | 726–765 | 437–476 |
| Deserted Revised / Player1 | 91.6–92.464 | 724–729 | 434–440 |
| Crescent / Atreides | 1.264 (already present) | 2491–3459 | 740–914 |
| Crescent / Harkonnen | 0.4 (already present) | 7551–7809 | 1869–2162 |
| Basin / Atreides | 1.264 (already present) | 3270–3535 | 637–837 |
| Basin / Harkonnen | 0.4 (already present) | 4868–5878 | 807–1686 |
| Four Quadrants / Player1 | 122–122.864 | 366–433 | 350–517 |
| Four Quadrants / Player2 | 122–122.864 | 721–725 | 437–439 |
| Twin Cities / Player1 | 0.4–1.264 (already present) | 3535–3903 | 210–1036 |
| Twin Cities / Player2 | 0.4–1.264 (already present) | 3362–3993 | 387–1008 |
| Canyon / Player1 | 91.6–92.464 | 1071–1080 | 342–385 |
| Canyon / Player2 | 91.6–92.464 | 1073–1144 | 380–644 |
| Duality / Player1 | 91.6–92.464 | 1069–1070 | 474–622 |
| Duality / Player2 | 91.6–92.464 | 1072–1079 | 377–563 |
| Face Off / Player1 | 91.6–92.464 | 723–812 | 381–471 |
| Face Off / Player2 | never | 0 | 499 |
| North vs. South / Player1 | 91.6–92.464 | 724–1202 | 402–438 |
| North vs. South / Player2 | 91.6–92.464 | 1047–1084 | 689–692 |
| Twin Fists / Player1 | 91.6–92.464 | 719–1093 | 397–651 |
| Twin Fists / Player2 | never | 0 | 499 |

Face Off south and Twin Fists south share the no-Refinery/no-Harvester/zero-spice,
499-credit signature. Ferryman Player1 also fails the income opening but remains
at 2,000 credits; that is **not** the same 499-credit diagnosis. The other unselected
families establish income; they are not all opening failures or pending slab fixes.
Opening failures need diagnosis/fix and fresh controls. A fix arriving mid-study is
not silently backported into this freeze, nor does a wider sample rewrite 1.0.

### Popularity priority and the wider authored-map audit

Eight priorities came from recorded90-day community use, not personal map taste:

| Candidate | Reported starts | Distinct human identities |
|---|---:|---:|
| Habbanya-Penny Revised128 | 646 | 123 |
| Twin Cities256 | 259 | 61 |
| Tuono-Orac128 | 180 | 36 |
| Sihaya-Chvrches128 | 174 | 68 |
| Sihaya-Ferryman128 | 171 | 56 |
| Deserted Revised128 | 152 | 30 |
| Four Quadrants128 | 130 | 26 |
| Twin Fists64 | 75 | 16 |

The [frozen selection data](https://dunelegacy.com/bench-results/archives/20261205/pre-release-human-controls-20261205.json#popular_map_selection)
records review commit`22d66b626936480854166bff651d30bc8fd3bac1`,
`data/maps/community-map-review.json`, `statistics.windows["90"].ranking`, ending
2026-12-04T12:31:03Z (cutoffSeptember5; retained tracking beginsSeptember7).
Counts group display names, not exact map hashes; tested files are separately
hashed. Identity keys/name fallbacks are not guaranteed unique people. Popularity
sets audit priority, never a fairness exemption. Every family passing the frozen
1.0 cohort's gate was admitted; the later widened audit does not change that roster.

The former “39 not evaluated” status is superseded. The 2026-12-05 wider research
accounts for **all 54 nominal `2P` files**: 50 counterbalanceable two-player maps
and two fixed-house diagnostics were each played 48 times, for **2,496 selected
controls**; two mislabeled four-player maps were statically excluded. Four workshop
metadata sidecars and the Gravel Sand Seam diagnostic remain outside this inventory.

Source: [SUITE-1.1-CANDIDATES.md](evidence://map-balance-audit-20261205/SUITE-1.1-CANDIDATES.md)
and its machine-readable
[suite-1.1-recording-manifest.json](evidence://map-balance-audit-20261205/suite-1.1-recording-manifest.json).
These named evidence-root references identify retained research, not uploaded
public controls or a blanket cross-map/platform qualification.

Suite 1.1 will use the stricter rule: **each physical start wins at least 25%
over 24 controlled games per start** (at least 6 wins). Hard/Brutal, both
Harkonnen/Atreides assignments, seeds 42–47 and both slot orders are prescribed,
not selected after results. In this counterbalanced matrix the equivalent physical
count, including wins when the start carries the opponent, is at least12/48.
Time limits/draws remain in the denominator and are not wins. All 48 observed
openings per start need a present/deployed Construction Yard, a Refinery, a
Harvester and positive cumulative delivered spice in the freshest actual snapshot
at or before 240 seconds. Fixed-house maps are excluded.
**37 maps qualify as research candidates under that rule**, not as official
suite 1.1 controls. Their exact map hashes and recording recipes are in the
recording manifest; official references still need the approved suite pin.

The wider sample corrects the thin cohort's interpretation:

| Map | Controlled wins, Player1 / Player2 | Wider research status |
|---|---|---|
| Habbanya-Penny | 17/24; 7/24 | Qualifies for 1.1 |
| Penny Revised | 12/24; 12/24 | Qualifies for 1.1 |
| Duality | 3/24; 20/24 | Both starts win; Player1 below 25% |
| North vs. South | 4/24; 20/24 | Both starts win; Player1 below 25% |
| Deserted Revised | 20/24; 4/24 | Both starts win; Player2 below 25% |
| Twin Cities | 1/24; 23/24 | Both starts win; Player1 below 25% |
| Habbanya Crescent | Fixed houses and unequal authored resources | Excluded: no house/start counterbalance |
| Sihaya Basin | Fixed houses and unequal authored resources | Excluded: no house/start counterbalance |

Static symmetry, equal credits and a pooled 50% do not qualify a map.

### Conditional biases in retained generated strata

Symmetric terrain does not prove identical placement or faction outcomes.

Recorded seed7301/game43 Atreides starts place the two Rocket Turrets of the
**same defended base**10 Chebyshev tiles apart normally,4 when swapped:
normal(19,20)/(21,10), swapped(45,41)/(49,41). This is not distance to the
opponent or a path-length measurement. The source/probe identities differ
between those traces; this is observed initial geometry, not a causal
matched-order experiment. The retained full evidence keeps both raw trace hashes
and initial-state line hashes. Both starts stay matched in the suite.

Hard Fortress/no-army is normal0/2 versus swapped2/2 at Hard. Across canonical
observer Hard+Brutal it is normal1/4 versus swapped2/4, with functioning openings
on both sides (the older human cohort was1/4 versus3/4). The full requested kit
stratum remains matched, not called equal-start. Observer asymmetric8302 is
physical(12,12)1/4 versus(48,47)4/4; generated128/8301 is(12,13)1/4 versus
(113,113)4/4. Report these slices and faction sensitivity, not only pooled totals.

## Scoring and seat route

A reply failure of any kind (empty completion or malformed/invalid decision) gets exactly one correction/retry. A second failure resolves the cell as `reply_failure`. The correction uses the same paused state without duplicate native orders or advances. The first resolved attempt counts; infrastructure cut-offs are retained, censored and replayed, never treated as strategic losses. A simulation time limit is not a win; boards show it as a draw.

All1.0 cells select the real houseless observer route. Its preset-`none` yardstick is the ordinary all-AI game, without an idle human sharing the controlled house. The old human route lowered controlled-side win rates on some Construction-Yard maps; those triple-audit records diagnose the old setup, not an intrinsic terrain defect. Admission was re-applied to the all-AI observations. Current native references and the historical route audit keep their own source/build identities.

Published human-seat5311 rows remain explicitly pre-release, with `seat_route: human` in both harness and integrity metadata. Observer results use `seat_route: observer`. Do not silently pool the routes or retroactively relabel historical controls.

## Evidence, integrity and costs

The game ships only the compact reference index. Each complete external native
record retains its original game ID, score/summary SHA-256, source/binary/data
identities, simulated time, world digest and observed authority/opening evidence.
The full record's indexed SHA-256 describes its exact sanitized UTF-8 bytes; raw
external evidence hashes still describe the original evidence, not those copies.

Evidence locations use named roots and relative paths, or
`evidence://LABEL/relative/path` strings. These are locators, not download URLs.
Original absolute locations are omitted entirely, including from provenance.
Sanitized copied-document/configuration digests are distinct from original-source
digests; the transfer inventory records both without retaining original paths.
Raw node-local evidence is not the sanitized public payload. Historical archives
retain their research/pre-release labels and never replace current native references.

Historical original probe SHA-256:
`bced51a4af5610b3bf68b6fe8fdf6ead68e5d4eb4badf2393f31559585e75b2e`.
Historical copied-runtime manifest identity:
`1bd3ee1a8d27514bc84b4fbe82a49b4447dbf98812555cacdf4aa20eaaf6ad30`.
The original engine-object baseline, private probe source and then-visible
working-tree source are separate fields. A dirty summary's `sourceCommit` does
not prove all old objects were rebuilt from that commit. The old runtime-manifest
hash and the new data-tree hash may use different recipes; do not equate them.

The historical human-route ready-base one-minute `none`/ordinary fixture matches
`13019579244894892797` atcycle3750. The distinct Penny MCV old/new-probe match is
`16014153936171536384`. Neither establishes authored-CY/controller equivalence.
The pre-release human-route authored-CY Duality fixture uses native source5a3650 and
probe `99312b4beb0871e25f7b9a4a6bb211e536b3d1af3a902d78d642a969de0b15fe`.
Atcycle3750, seat-`none` and uninterrupted same-human execution both produce
`1334142872219067797`; detached all-AI produces`12528189963206549848`.
Per-house credits, structure and army counts match, but the deep world does not.
This establishes bounded transport parity, **not** full-game controller fairness.
The full ordinary/seat/all-AI diagnostic records must be considered separately.
Matching digests demonstrate matched execution, not cryptographic proof against
a dishonest submission.

The historical **Mac observer** fixture uses game1.0.881dev, probe
`5ae462ed0a022324f467e4dd4f917a90abf387f92608e496e0de01b403ae3102`,
data`896c1651aa9fe965039bf887f20c664dcf95b216b2930928bdc096d02c8c80d4`.
Its exact historical native source identity is retained in the external record.
Ordinary native and seat-`none` match atcycles0/1875/3750, with respective digests
`e3aee8b3321e5e45`/`aa31663d5938c318`/`6bea0ec7c5529f3a`. The native assertion
records zero registered humans, one controlled QuantBot commander, native geometry
planning enabled and QuantBot AI-plan access disabled. Its control JSON SHA-256 is
`c834666674450ee7719d23924a61e98aa157f4d25248cc5594c9c08765e0e4b2`.
An independent Linux run of that exact Atreides43 fixture matches the same three
Mac checkpoints, receipt SHA-256
`3d4660f508dd254412333dd26b5fbaf12ddd996762cc4d60191603c9219d7a9b`.
This is bounded historical cross-platform evidence, not qualification of a newer
native source, all146 controls or all states/maps.
The separate fresh Linux Harkonnen42 ready-base and authored-CY pairs match at
cycle3750: `14127742912745668097` and `12528189963206549848`, respectively.
Exact native authority, capability observations and evidence hashes are retained.

Twelve completed native games retain their original native end ACKs after a
post-game collector shutdown failure. The required clean deterministic repeats
match all12/12 on requested-house outcome, final digest, cycle and simulated
seconds, with zero differences. Canonical references use the clean runs; recovered
ACKs, hashes and original failure evidence remain separate. Any mismatch would
halt finalization rather than be silently replaced.

**Measured pre-release human-route accounting, not observer calibration:** the
eight original resolved M4 LOW core games used273 recorded model calls,18–60
per game (median33.5), and **USD2.0471265** of known priced returned usage. Per-game
charges ranged USD0.1230194–0.4702756; meanUSD0.2558908125. Original game IDs,
provider-model receipts, calls/tokens and closed per-game ledger-entry hashes
remain in the [human research evidence](https://dunelegacy.com/bench-results/archives/20261205/pre-release-human-controls-20261205.json).
This is accounting evidence, not an invoice, provider quote or spending cap.
Review calls/other models are excluded. The historical M4 LOW cohorts matching
current cell settings below remain **human/before_release**, never observer scores:

| Historical cohort | Resolved/assigned | Resolved calls | Resolved USD | All-attempt calls / USD |
|---|---:|---:|---:|---:|
| Core | 8/8 | 273 | 2.0471265 | 273 / 2.0471265 |
| Current standard settings, human | 34/40 | 799 | 6.2906674 | 801 / 6.2986818 |
| Current full settings, human | 72/144 | 1,466 | 11.3740335 | 1,470 / 11.3938005 |

Resolved counts include reply failures, not only successful native completions.
Censored infrastructure attempts remain real spend: standard adds two calls/
USD0.0080144; full adds four/USD0.0197670. Canyon contributes8 historical games,
211 calls/USD1.0577694 (seven losses/one reply failure); its two selected standard
cells contribute46/USD0.23272. These additions are actual receipts, not estimates.
[Historical envelopes](https://dunelegacy.com/bench-results/history/20261204/) and
per-game extracts retain exact IDs, score hashes and receipts. Only core8 old
model/native controls share the old recorded probe; all are still human-route
research. Do not fill observer comparisons with old or cross-probe controls.

**Broad planning estimates, not measurements, quotas or provider quotes:**

| Tier | Model calls | M4 USD |
|---|---:|---:|
| Smoke2 | 2–12 | 0.01–0.15 |
| Core8 | 140–2,200 | 1–5 |
| Standard40 | 700–11,000 | 6–40 |
| Full144 | 3,000–45,000 | 30–150 |

These broad planning envelopes extrapolate the recorded human call variation and
M4 usage charges; they are **not measured observer-tier costs** or a complete-full
price. Long maps, effort, corrections and a different route can cost more or less.
Actual calls/cost must always be reported; no paid fallback or implied quota.
Native controls make zero model calls and incur zero model charges; this does
not claim machine execution is costless.

## Native control reproduction

Use [native-controls.py](../../benchmarks/dune-bench/native-controls.py) only with
an already prepared build/probe and its runtime receipt. It never compiles,
invokes a model, changes game rules or overwrites a resolved attempt. A shared
admission policy or inherited **held worker-slot lock descriptor** is mandatory.
The retained146-cell [observer recording request](https://dunelegacy.com/bench-results/archives/20261205/observer-control-jobs.json)
is separate from [one-minute parity fixtures](https://dunelegacy.com/bench-results/archives/20261205/observer-integrity-fixtures.json).
`seat-none` forces `Game(observer=True)` and retains native QuantBot building;
`all-ai` uses uninterrupted ordinary detached-observer execution with no
agent-seat option/environment. Native authority markers prove the requested
house, one commander and zero humans; terminal digest/results must match the
retained final state. Ordinary startup additionally proves its two-house AI
roster. Optional scenario end-of-game house statistics are not authority proof.
Original initial states/CY/MCVs, summaries, hashes and results survive.
Earlier `plain-human` runs are archived research, not a current canonical mode.
When the collector is updated without rebuilding the sealed native runtime,
`--source-root`/`--source-sha` still identify the actual native helpers/build;
`--collector-source-sha` and its separate file hash identify the collector.
`--collect-only --recovery-end-dir` can consume a verbatim native `kind=end` ACK,
never infer a missing outcome or launch another native/model game.

## Versioning and changelog

Results compare only within the same suite major.minor, tier and compatible
harness conditions; game/source version remains a separate comparison axis.
Changing authority, scoring or protocol incompatibly requires a major version.
Changing ranked cells, controller route, deadlines, starts, fog, cadence or tier
membership requires a minor-version rebaseline. Documentation/schema fixes leaving
the evaluated game and decision schedule unchanged use a patch version. Published
manifests are immutable; retain the full manifest SHA-256 with each result.

- **1.0.0:** first public observer-only freeze; legacy core8 game/cadence settings,
  balanced standard40, full144 (48 generated +48 harder starts +48 authored),
  separate unranked smoke2, source-pinned native evidence and numerical exclusions.
  The discovered human-route handicap was corrected **before** publication; old
  human data stays pre-release, not grandfathered. City/fog are planned-only.
- **1.1.0:** added the initial 6-cell 50-minute one-shot `all-against-atreides` tier
  (superseded in 1.2.0).
- **1.2.0:** replaced `all-against-atreides` with a 3-round adaptive survival/victory series
  on the `5P - 128x128 - All against Atreides` custom map (`time_limit_seconds: 5400`).
- **1.3.0:** extended `all-against-atreides` to 5 rounds (superseded in 1.4.0).
- **1.4.0:** set `all-against-atreides` back to 3 rounds (superseded in 1.5.0).
- **1.5.0:** plays `all-against-atreides` for **up to 5 rounds** with the informed seat
  (`informed-v1`: manual and game pages, per-turn intelligence, army attack/retreat/auto directive,
  decision journal, same-turn correction of rejected orders, informed reflection pages). Its scores
  are not comparable with 1.4.0. Every 1.0.0 cell (`smoke`, `core`, `standard`, `full` = 144 cells)
  remains unchanged and keeps its 1.0.0 control record.
- **1.6.0:** plays `all-against-atreides` with `informed-v2`: the army order is `attack` only (no
  retreat or auto; QuantBot still launches its own waves), every ground wave is counted and wakes
  the model, and INTELLIGENCE and the reflection pages add the army's combat record (kills, losses,
  K/D, damage; per turn, over time and per wave) beside a native control recorded on the 1.6.0
  build. Its scores are not comparable with 1.5.0. Every 1.0.0 cell remains unchanged and keeps its
  1.0.0 control record.
- **1.7.0:** the `all-against-atreides` cells set `loss_on_last_building`: the seat loses as soon as
  its last building other than walls and parks is destroyed, even with units left, so a loss's
  survival time ends when that building fell. Its scores are not comparable with 1.6.0. Every 1.0.0
  cell remains unchanged and keeps its 1.0.0 control record; the All against Atreides rounds keep
  their 1.2.0 native control records, since the native game wins without ever losing its last building.
  The `informed-v2` seat also guides the builder: Refinery sites face spice, INTELLIGENCE shows
  producer upgrade levels, which factory queues run dry before the next turn and how much of the
  factories' spending income covers, the manual adds QuantBot's own build rules, how queues, credits
  and harvesters limit production and the cost of a power shortage, and the benchmark adds yards,
  Heavy Factories by upgrade, Windtraps and the control's unit mix.
- **1.8.0:** the `all-against-atreides` cells set `concrete_first`: the seat's Construction Yards plan
  the slabs each planned building lacks ahead of it, so its buildings stand at full health. Between
  rounds the combat page sets what native QuantBot built and killed of each unit type beside the
  seat's, the benchmark page adds the control's army share by value per type, and the reflection
  rules make each claim about the opening, economy, factories or unit mix cite the native game or a
  round whose numbers beat it. Its scores are not comparable with 1.7.0. Every 1.0.0 cell and the All
  against Atreides control records are unchanged: the switch only plans concrete for the seat's plans.
- **1.9.0:** adds the 8-game `lite` tier: popular 2P community maps chosen from live metaserver
  play telemetry (`Habbanya-Penny Revised`, `Bottle Neck`, `Habbanya-Sammy`, `Canyon`,
  `Sihaya-Chvrches`, `Tuono-Restal`, `Tuono-Orac`, `Four Quadrants`; zero random generated maps),
  45-minute draw limit, balanced 4 Hard / 4 Brutal, 4 Harkonnen / 4 Atreides, 4 normal / 4 swapped
  starts, played sequentially with `informed-v2`, `loss_on_last_building`, `concrete_first`, and
  cross-game post-game reflection memory carried from each game into the next (`adaptive_rounds: true`,
  `stop_on_win: false`, `scoring: "win_rate"`). Every 1.8.0 cell and its control records stay
  unchanged; 8 new native observer controls were recorded for `lite-r1..r8`.
- **1.10.0:** updates the 8-game `lite` tier to ramp difficulty across popular community maps and
  end with `All against Atreides` against four AI Player Hard opponents: 2 Medium (`Habbanya-Penny
  Revised`, `Bottle Neck`), 3 Hard (`Habbanya-Sammy`, `Canyon`, `Sihaya-Chvrches`), 2 Brutal
  (`Tuono-Orac`, `Four Quadrants`), and 1 `All against Atreides` 1v4 finale (Atreides 100k credits,
  QuantBot Brutal fighter vs Harkonnen/Ordos/Fremen/Sardaukar AI Player Hard), 45-minute draw limit,
  balanced 4 Harkonnen / 4 Atreides, with `informed-v2`, `loss_on_last_building`, `concrete_first`,
  and cross-game reflection memory between every game. Every 1.8.0 cell stays unchanged; 8 native
  observer controls were recorded for the 1.10.0 `lite` cells. Not comparable with 1.9.0 `lite`.
- **1.11.0:** updates the 8-game `lite` tier to mix popular 1v1 duels, multi-house FFAs, and
  asymmetric sieges (no random or SimCity maps): `Habbanya-Penny Revised` (1v1 Medium), `Moshpit
  with Garbages` (4P FFA Medium), `Ergsun-Fwiffo` (3P FFA Hard, tech 6), `Ergsun-Prometh` (4P FFA
  Hard), `Alkozeltser 4` (6P FFA Hard), `Tuono-Orac` (1v1 Brutal), `Sardaukar Base` (5P FFA Brutal),
  and `All against Atreides` (1v4 vs four AI Player Hard opponents, QuantBot Brutal fighter),
  45-minute draw limit, balanced 4 Harkonnen / 4 Atreides, with `informed-v2`,
  `loss_on_last_building`, `concrete_first`, and cross-game reflection memory between every game.
  Three cells (`r1`, `r6`, `r8`) carry their 1.10.0 controls; 5 new native observer controls were
  recorded for the multi-house cells. Not comparable with 1.9.0 or 1.10.0 `lite`.

City mode needs an audited owned economy/roads/connectivity/workforce state and
appropriate native management orders. The generator's city selector alone is not
a mode switch (`dunecity` enables city simulation). Fog needs a complete native
visibility-safe boundary, including digest/planning/placement information, not
just a compact report. Neither is admitted by this suite.
