# Dune Bench: model versus model

Status: experimental test-only two-seat harness. Observer/two-seat route parity
passed. Both free start calibrations completed: 576 views, 288 physical games,
12 shared map blocks. They measure QuantBot-builder effects, not model strength.
**The first 16 model games remain held as route proof, not comparisons.**
The corrected model schedule and final public adapter still need qualification;
never mix versus rows into the model-versus-QuantBot ladder.

## What the match measures

Each external model owns construction, placement, production queues, upgrades and
research for exactly one opposing house. The ordinary QuantBot controls harvesting,
movement, army and defence on both houses, at the same difficulty. This compares
build decisions against another model's builder, not a model's tactical ability or
QuantBot's builder. It does not claim to measure general RTS skill.

## Mechanics and authority

Before two-seat support, the seat (then `scenarios/harness/agent-seat.inc`) had one static `seatHouse`, one
set of payment, combat and report counters, and one `Session`. Every order used
`pLocalPlayer` and required its local human house. Its `game_id`, turn receipts,
advance loop, pause, alerts and native victory flag all assumed one seat. The seat now lives in
`src/players/AgentSeat.cpp`; its hooks (`include/players/AgentSeat.h`) return at once while no seat
is registered, and no change enters the save format or network protocol.

The versus probe registers one seat per house, with separate audit state, remembered
observations, notes, plans, reports, ownership checks and command actor. Hooks route
receipts by the event's real owner, never by the seat most recently queried. Commands
use that house's existing QuantBot player identity, and native validation still
rejects another house's buildings/MCVs and all army-control operations.

One transport owns the match and pauses. Its envelope has one match `game_id`, a
common `turn_id`, `cycle`, `digest` and two `seats`. A model sees only its own
single-seat-shaped view, with a distinct `game_id` ending in `-hHOUSE_ID`; neither
side sees the opponent's prompt, notes, pending plans or unexecuted orders. Visible
enemy objects remain available under the same visibility rules as the existing seat.

`send_orders` requires both house batches together. House identities and both
bounded order arrays are validated before either batch executes. Illegal individual
orders return rejection receipts, as in the single-seat harness; they must never
be misclassified as infrastructure outages that grant a free replay. Replaying identical submissions/advances returns the
original receipt; changing an already submitted turn is rejected. The match advances
once, not once per seat. Observer games use `House::isAlive`/native team elimination,
not the observer's unset `Game::finished`/`won` flag.

## Fair timing

1. Stop simulation at a common cycle. Snapshot both views before either model call.
2. Start both decisions, collect both replies and their allowed format correction
   while simulation remains paused. A provider/subscription limiter may serialize
   requests; wall-clock response speed cannot advance the world or reveal a reply.
3. If the round is valid, submit both batches in one native request. Execute primary
   house first on even paired submissions and the opponent first on odd submissions
   (not native turn IDs: cadence coalescing can skip those). Record `application_round`
   and `application_order`. No simulation cycle occurs between the batches.
4. Advance one shared world. Observe both houses each cycle; combine alert wakes.
   Apply the same cadence-v2 coalescing and rejected-order suppression to both.
   Either side's genuine decision wake wakes both; an unchanged rejected order
   alone does not cause another wake. Default timer/minimum interval is 60 game
   seconds, with the same urgent economic/producer-loss exceptions on both sides.
   Standing plans are explicit per-side decisions, executed at common boundaries;
   automatic orders also use paired native submissions, never a second clock.

Application order can matter when enemy construction footprints compete, so it is
not claimed to commute. Alternating it removes a permanently privileged first
seat; house/slot counterbalancing addresses remaining opening/geometry effects.
Both replies always refer to the same pre-application world. Native invalid-order
receipts are not reply-format failures and do not themselves forfeit the game.

Use the same reply-failure policy as [Dune Bench 1.0](CONTRACT.md): every empty
or malformed completion gets exactly one correction for the unchanged paused state.
A second reply failure forfeits that model's game. Two model failures in the same
round are a double-forfeit draw.
An actual provider outage, launch failure, transport interruption, native failure
or imposed turn cutoff voids the game, even if the other side also fails its format
in that round. Retain all attempts and spending; replay the identical cell, never
select the best result. First resolved attempt counts. Do not silently turn unknown
transport failures into model losses, nor paid fallbacks into the requested model.

## Fair setup and the idle-human caveat

Use the existing generated symmetric 64x64 map, map seed 7301, tech 9, 3000 credits,
medium ready-made base, no army, vanilla, fog off, 30-minute limit. QuantBot difficulty
is equal on both sides. Freeze the complete source, map, rule and harness identities.
Fog is off to isolate building choices and avoid conflating them with a scouting
controller/information policy. Fog-on evaluation is a separate planned suite; the
native observer still must never disclose information forbidden by the game's rules.

The first 16 games used the following four cells per pairing. A is the primary
model and B is its opponent. The map seed was always 7301; the separate game
seed controls the match's random stream and is shared by both houses:

| Cell | A house | B house | Shared game seed | A slot | B slot |
|---|---|---|---:|---:|---:|
| H42-p0 | Harkonnen | Atreides | 42 | 0 | 1 |
| H42-p1 | Harkonnen | Atreides | 42 | 1 | 0 |
| A43-p0 | Atreides | Harkonnen | 43 | 0 | 1 |
| A43-p1 | Atreides | Harkonnen | 43 | 1 | 0 |

All four used the same symmetric 64x64 terrain, medium base, no army, tech 9,
3000 credits, fog off, Hard commanders and 30-minute limit. B does **not** get
game seed 43 when A gets 42, or vice versa.

Although each model received both houses and both slots, its house was confounded
with the game seed. That is not a complete crossed block. Harkonnen won seven of
eight games across the M4 mirror and Sonnet–M4 pairings, and all 16 games ended
by elimination in approximately 7–11 game minutes. This is a warning, not proof
of the cause or a model ranking. The known 4-tile versus 10-tile rocket-turret
spacing also means symmetric terrain does not imply symmetric ready-made kits.
Keep the 16 as route evidence only; do not publish them as comparisons until the
free controls have been reviewed and publication explicitly cleared.

The old single-seat setup adds an idle human to the controlled QuantBot house.
`House::isAI` and controller initialization can therefore differ from ordinary
all-AI play. The versus design removes this caveat, rather than doubling it:
create the real houseless observer; register exactly one QuantBot and no human on
each playing house. Both model commands are authorized as their own existing bot.

The shared API keeps the historical route as its default. New public runs select
`Game(..., observer=True)` or `--observer`, which sets `AGENT_SEAT_OBSERVER=1`,
removes the registered human, and authorizes commands as that house's QuantBot.
Record `seat_route: observer` in the harness and integrity identities; never
silently relabel the historical human-seat rows. The `none` preset leaves ordinary
game rules unchanged, including planning-site defaults;
`AGENT_SEAT_PLAN_BUILDING_SITES=0|1` is an explicit test-rule pin.

The single-seat observer acceptance passed against detached all-AI on both required
fixtures. These are decimal deep-state digests, not merely matching winners:

| Fixture | Cycle 0 | Cycle 3750 (60 s) | Native end cycle / digest |
|---|---|---|---|
| Duality, CY start | 3689918564604378304 | 13561709360854705381 | 56305 / 8161826242551806702 |
| Symmetric ready medium base | 16406306348894936645 | 7776043957780389690 | 42750 / 13638417174019285110 |

Both used Atreides, game seed 43, start slot 0, Hard on both sides and fog off.
The effective rules in both arms were planning sites on and QuantBot AI planning
off. A deterministic builder also produced the same 10 buildings, 1800 army value
and loss at cycle 50539 on both routes, with no sampled commander divergence.
Their world digests differed from cycle 0 because their player rosters differ.
That one scripted seed does not establish unchanged model rankings.

The mandatory negative control is two seats with preset `none`: no model calls,
no build suppression and no orders. Compare native deep state digests at matching
cycles against an ordinary all-AI scenario with the same roster, rules, seed and
assets, with no seat-specific rule mutation. Require identical initial, intermediate
and terminal digests, not just an identical winner. The parity test is evidence
only once the queue reports PASS; design intent is not proof.

## Setup calibration before model comparison

Both-`none` equality with detached all-AI proves that the observer/seat route
does not change that ordinary game. It does **not** prove that the ordinary game,
its factions, its start kits or its random streams are balanced.

The no-model calibration freezes native source
`764964d1e9ca8093dbb9c6380ae3695bcfdcfeb0` and the qualified AWS runtime. QuantBot
owns building and armies on both houses, with both external presets `none` and a
real houseless observer. No provider credentials or model calls are needed.

Cross these factors for the medium-base start before another model comparison:

| Factor | Values |
|---|---|
| Map seed | 7301 through 7312: 12 independent terrain/start-layout blocks |
| Shared game seed | 42 and 43, each used for **both** primary houses |
| Primary house | Harkonnen and Atreides |
| Primary slot | 0 and 1 |
| Equal QuantBot difficulty | Medium, Hard and Brutal |

This is 288 runs, including the original H42/A43 cells and missing H43/A42 cells
on map 7301. Each house/game-seed/slot/difficulty combination gets 12 map seeds.
There are 144 physical setups plus their primary-role complements: do not count
the complements as independent samples. Compare physical house winners and
terminal cycles across complements; team-label changes can change a deep digest
without changing the physical game.

Retain per-run source/binary/data identities, both houses' physical slots,
map/game seeds, difficulty, start geometry, winner house, native end cycle and
digest. Report wins by house, game seed and slot, separately by difficulty;
time limits, mutual eliminations, failures and primary-role discrepancies remain
separate. Cluster any uncertainty by map-seed block, not by duplicated role.
The 42/43 contrast tests the observed confound, not every possible game seed.

### Measured ready-medium controls

The campaign completed all 288 views with zero failures and zero provider calls:
144 physical games plus their primary-role complements, not 288 independent
games. Every seed/slot/difficulty row below has all 12 map seeds. Source, binary
and data identities match the frozen AWS runtime used for the model smoke.
All 144 complements match the initial digest, winner house, terminal cycle and
final digest. The evidence receipt is `none-controls288/campaign-receipt.json`;
`physical-audit.json` contains undoubled tables and links to all compact cases.

| Equal difficulty | Physical games | Harkonnen wins | Atreides wins | Time limits | Draws |
|---|---:|---:|---:|---:|---:|
| Medium | 48 | 1 | 47 | 0 | 0 |
| Hard | 48 | 5 | 43 | 0 | 0 |
| Brutal | 48 | 20 | 27 | 1 | 0 |

Shared game seed 42 produced H13/A58/one time limit across 72 physical games;
seed 43 produced H13/A59/no time limits. With Harkonnen in physical slot 0 the
counts were H13/A58/one time limit, versus H13/A59/no time limits in slot 1.
Winning physical slots were 0:72 wins and 1:71 wins; the time limit has no winner.
These similar marginal counts do not prove universal seed or slot neutrality:
the conditional cells differ.

| Difficulty | Shared game seed | Harkonnen slot | Games | H wins | A wins | Time limits | Draws |
|---|---:|---:|---:|---:|---:|---:|---:|
| Medium | 42 | 0 | 12 | 0 | 12 | 0 | 0 |
| Medium | 42 | 1 | 12 | 0 | 12 | 0 | 0 |
| Medium | 43 | 0 | 12 | 1 | 11 | 0 | 0 |
| Medium | 43 | 1 | 12 | 0 | 12 | 0 | 0 |
| Hard | 42 | 0 | 12 | 0 | 12 | 0 | 0 |
| Hard | 42 | 1 | 12 | 3 | 9 | 0 | 0 |
| Hard | 43 | 0 | 12 | 2 | 10 | 0 | 0 |
| Hard | 43 | 1 | 12 | 0 | 12 | 0 | 0 |
| Brutal | 42 | 0 | 12 | 3 | 8 | 1 | 0 |
| Brutal | 42 | 1 | 12 | 7 | 5 | 0 | 0 |
| Brutal | 43 | 0 | 12 | 7 | 5 | 0 | 0 |
| Brutal | 43 | 1 | 12 | 3 | 9 | 0 | 0 |

On the original map seed 7301 at Hard, Atreides won all four physical
game-seed/slot controls. That is opposite the H7/A1 result in the mirror and
Sonnet–M4 sample. The controls therefore do not support a universal ready-kit
Harkonnen advantage. They also do not isolate commander strength from builder
policy: both-`none` lets QuantBot choose production and buildings, unlike the
model games. A policy-by-house interaction remains a possible explanation, not
a proved cause. Do not infer model strength from eight games or remove an
unfavourable house. Complete crossed blocks remain required.

### Proposed complete blocks

For a fixed map seed M, game seed S, start type T and difficulty D, every pairing
must complete all four rows:

| A house | B house | Shared game seed | A slot | B slot |
|---|---|---|---:|---:|
| Harkonnen | Atreides | S | 0 | 1 |
| Harkonnen | Atreides | S | 1 | 0 |
| Atreides | Harkonnen | S | 0 | 1 |
| Atreides | Harkonnen | S | 1 | 0 |

The controls keep native QuantBot player IDs fixed by house (Harkonnen 1,
Atreides 17). Configured team labels and roster order can vary with the primary
role, but the hostile relationship and both-`none` physical worlds remain
identical across all 144 complements. Do not “fix” harmless label changes;
retain this negative control whenever roster construction changes.

The revised design must give each model the same application-priority schedule
when assigned the same house, rather than favouring whichever is named primary.
Use a canonical opening house and continue alternating by paired submission.
None controls cannot exercise orders, so native atomic-validation, simultaneous
collection and scripted-builder tests remain separate acceptance requirements.

This can use the existing native engine unchanged: the revised public adapter
always launches Harkonnen as the native primary house and assigns model A or B
to that native role according to the cell. Model A/B identities remain stable in
public results even when native primary/opponent roles swap. Map outcomes,
calls, tokens and billing back by the assigned house, including mirror matches;
keep raw native receipts intact. Acceptance must catch misattributed wins and
charges when model A plays Atreides, not merely check that a match completed.

Thus each model gets each house and slot on the **same** random stream. Repeating
this for S=42 and S=43 is eight games per start/difficulty, not the old four.
Predeclare further map/game-seed blocks, rather than picking favourable seeds.
Keep per-game evidence from incomplete blocks but mark it pending: pairing scores
and model summaries use only complete balanced blocks. A forfeit resolves its
cell; a void does not and must replay that exact cell, with spending retained.
Do not average away a primary-role discrepancy or tune one side's commander to
force parity. Diagnose it before accepting further model comparisons.

### Second start: existing fortress, no army

Use the existing suite's `g64-s7301-fortress-a0` start family: generated symmetric
64x64 terrain, fortress base, no starting army (`army_selector=0`, budget 0),
no city, tech 9, 3000 credits and a 45-minute native limit. Preserve equal
commanders and fog off. The existing suite contains Medium/Hard/Brutal variants;
use the fully crossed blocks above, not its historical H42/A43 assignment.

The generator's fortress tier requests eight rocket and four gun turrets, versus
medium's two of each; three refineries versus two; and two heavy factories versus
one, plus the advanced factory/Starport/IX/Palace infrastructure where available.
That is a concrete defence-and-replenishment distinction, not just a bigger army
budget. All 576 fortress house-views have these counts and eight windtraps,
with native power produced/required 800/710, versus the ready base's 300/240.

The intended distinction is durable defence and production supporting economic
reinforcement/attrition, without giving QuantBot a large initial army. The free
`none-fortress288` campaign now verifies a longer horizon under QuantBot building:
288 views, 144 physical games, zero failures/provider calls, and identical
initial/final digests, winners and end cycles across all 144 role complements.

| Equal difficulty | H wins | A wins | Eliminations | Time limits | Draws | Survive beyond 11 min |
|---|---:|---:|---:|---:|---:|---:|
| Medium | 28 | 20 | 48 | 0 | 0 | 48/48 |
| Hard | 25 | 23 | 48 | 0 | 0 | 48/48 |
| Brutal | 27 | 19 | 46 | 2 | 0 | 48/48 |

Observed terminal-time distributions below are in game minutes. They include
right-censored native limits: ready has one Brutal limit at 30 minutes; fortress
has two Brutal limits at 45 minutes. Never call those elimination times or draws.

| Difficulty | Ready median | Fortress min | Fortress Q1 | Fortress median | Fortress Q3 | Fortress P90 | Fortress max |
|---|---:|---:|---:|---:|---:|---:|---:|
| Medium | 12.82 | 13.43 | 20.96 | 23.14 | 24.78 | 28.35 | 32.81 |
| Hard | 12.63 | 12.23 | 19.44 | 21.38 | 24.81 | 27.15 | 33.78 |
| Brutal | 15.21 | 13.25 | 16.83 | 20.71 | 25.81 | 28.29 | 45.00 |

Overall, fortress ends by elimination in 142/144 games (98.61%), with 2/144 time
limits (1.39%) and no draws. Its observed median is 21.94 minutes versus ready's
13.23. All 144 fortress games survive 11 minutes, versus ready's 132/144; the
shortest fortress game is 12.23 minutes. Elimination-only conditional medians are
23.14/21.38/20.61 minutes for Medium/Hard/Brutal, with 48/48/46 eliminations.
Those conditional distributions are not uncensored population lifetime estimates.
The full distributions and censor flags are in
`none-fortress288/endpoint-comparison.json` and `physical-audit.json`.

This qualifies fortress as the proposed longer-horizon **QuantBot-control** start,
not another 7–11-minute knockout in these controls. It has less lopsided house
outcomes than ready-medium, especially at Hard, but is not proved faction-neutral.
Model games on fortress have not been run; their duration, cost and decision
quality remain unverified. Keep the complete house/slot/seed crossing rather than
assuming the better aggregate balance removes the need for it.

Report medium and fortress scores separately. A combined pairing score gives
the two starts equal weight only after each has complete balanced blocks.
The revised comparison suite needs a new experimental version; never rewrite the
old 0.1 route-proof manifest/results to make them appear retrospectively balanced.


## Scoring and comparison

Keep a per-game row and per-pairing breakdown by difficulty, model/harness identity,
house and start slot: wins, losses, time limits, draws, forfeits, double forfeits
and void/replayed attempts. A native elimination earns 1/0; a time limit, mutual
elimination or double forfeit earns 0.5/0.5. A single forfeit earns 0/1. Voids earn
no points and are excluded from denominators; retain their calls/costs separately.
Never award a win using surviving army value or income at a time limit.

The matrix may show per-game outcomes and explicitly pending blocks once
publication is cleared. Pairing totals use complete balanced blocks only.
Numeric pairing points rates are **suppressed until 20 balanced resolved games
per pairing per start type**, five independent four-cell map/game-seed blocks.
A two-start aggregate therefore needs at least 40 games per pairing, not four.
A model's round-robin summary is also suppressed until every pairing in its
declared roster meets both starts' thresholds. Use total points / resolved games
within each start, then equal-weight the starts; compare only the same roster,
difficulty, native identity and declared blocks. No Elo/Bradley-Terry fit is
justified by this exploratory minimum. Draws and time limits remain separate
counts even though both award half a point. The held 16 games have no rating.

## Cost and scheduling

Each decision point calls both builders. The cost is the sum of both sides' actual
usage receipts, including corrections and void attempts; missing usage/cost remains
unknown, not zero. Subscription runs report tokens and no additional per-call API
charge. Provider-reported API-equivalent cost estimates are labelled separately,
never counted as actual API spending. Never mix paid API and subscription
throughput claims.

For N distinct models there are N(N-1)/2 unordered pairings. A complete block
costs four games **per map/game seed, start and difficulty**. Two game seeds and
two starts cost 16 games per pairing before repeats. The planning estimates below
use $0.25 per M4 side, hence $0.50 per two-M4 game; the longer fortress workload
has not been priced and could cost more.

| Models | Pairings | Games: one seed/start | M4-equivalent estimate | Games: two seeds/two starts | M4-equivalent estimate |
|---:|---:|---:|---:|---:|---:|
| 4 | 6 | 24 | $12 | 96 | $48 |
| 6 | 15 | 60 | $30 | 240 | $120 |
| 11 | 55 | 220 | $110 | 880 | $440 |

The historical 16-game route smoke cost an estimated $2.22486694 in usage-priced
API charges, versus its $4.40 plan. Sonnet's $5.733938 API-equivalent receipt is
not additional subscription cash spending. This does not establish a price for
the corrected, longer-horizon suite.

The next affordable order is free calibration first, then (only after clearance)
same-seed crossed M4 mirrors: eight ready-medium games covering seeds 42/43,
then eight fortress games after that start is calibrated. A three-model round
robin with both seeds and starts adds 48 comparative games. The resulting
64-game proposal is roughly $17.60 API using the old M4/Flash price assumptions,
plus subscription allocation; it is an estimate, not spending authorization.
Review actual control/game lengths and costs before approving it. Stop all
further model calls while the present publication hold remains.

MiniMax-only games run through AwsSeat's existing AWS queue authority, with its key
only in process memory/environment, never AWS disk. Subscription games run on the
Mini, one owned match at a time under the shared admission gate, preserving test priority.
No independent worker starts, cancellations or provider fallback are authorized.

## Runner and public data integration

`scenarios/harness/agent-seat-versus.py` reuses the existing loop's provider adapters, planning
instructions, reports, standing plans and cadence-v2. It adds `--opponent-engine`,
`--opponent-model`, `--opponent-command`, and separate `--harness` /
`--opponent-harness` JSON configs, so a model can play a different harness without
silently sharing its private memory. Different observation/strategy/report choices
are recorded experiments, not an implicit fair same-harness model comparison.

BenchSuite owns `dune-bench` 1.0; its manifest, scoring and closed schemas are
unchanged. Versus is the separate `dune-bench-versus` suite at version `0.2.0`,
experimental until model-match fairness is qualified. Its manifest is
`benchmarks/dune-bench-versus/0.2.0.json`: 16 Hard games, two starts and two shared
game seeds, each crossed over both model-A houses and physical slots. The
unreleased 0.1 schedule is not a current comparison manifest. Adapter, summary,
exporter and schemas live in `tools/dune-bench-versus/`. Preparation and the
`game`, `integrity` and `harness` blocks reuse the landed version-one code unchanged.
Public `primary`/`opponent` always mean models A/B; `native_side` records their
actual native role. Native primary remains Harkonnen in every cell.

The native match `score.json` and per-side turn JSONL must preserve source/hash,
match identity, actual model identities, both harness identities, house/slot, seed,
difficulty, final cycle/digest, native outcome, status/forfeit/void reasons, calls,
tokens and per-side USD/unknown-cost receipts. The website consumes the versioned
public result export, not prompts or credentials. It must separate versus from
built-in-AI results and show N, draws/time limits and forfeits beside every rate.

Public per-pairing entry point:

```sh
python3 tools/dune-bench-versus/run.py --runtime "$PWD/../dune-bench-runtime" \
  --results "$PWD/../dune-bench-versus-run" --engine minimax --model MiniMax-M4 \
  --opponent-engine minimax --opponent-model MiniMax-M3.1-Flash
```

Every playing engine, including MiniMax, requires an explicit model identifier
on both sides. No implicit MiniMax label or provider fallback exists. External
builders use `--engine command --model MODEL --command 'your-builder {model}'`
and a complete `--harness-file`; the opponent has the same prefixed flags.
`--harness` / `--opponent-harness` configure observation, reports, strategy and
effort without changing the shared native timing or command authority.

Declare `--billing` and `--opponent-billing` as `pay_per_use`, `subscription`
or `unreported`. Direct MiniMax defaults to pay-per-use; other engines default
to unreported, not an assumption about the account. `cost_usd` preserves the
reported usage/API-equivalent receipt and `cost_basis` explains it.
`cash_cost_usd` is null for subscriptions and unreported accounts, not zero.
Summary accounting includes all retained attempts, including void/pending cells;
unknown amounts remain null and decimal charges are summed without binary-float
rounding drift.

Any empty/malformed reply gets one correction; a second failure forfeits.
Provider/native failures, including HTTP402, are voids, never model losses.
Billing/authentication/configuration faults stop the invocation for correction;
availability cut-offs may replay within the bounded retry allowance. Resuming
keeps the first resolved game and verifies its retained evidence hashes. Models,
settings and native identity cannot silently change on resume.

Full results, caches and spend ledgers must stay outside the game checkout.
Working `RESULTS/result.json` validates against `result.schema.json`, but its raw
evidence can contain private host locations. Export sanitized copies separately:

```sh
python3 tools/dune-bench-versus/export.py \
  --result "$PWD/../dune-bench-versus-run/result.json" \
  --suite benchmarks/dune-bench-versus/0.2.0.json \
  --evidence-root versus-run="$PWD/../dune-bench-versus-run" \
  --location-root source="$PWD" \
  --location-root runtime="$PWD/../dune-bench-runtime" \
  --output "$PWD/../dune-bench-versus-export"
```

Repeat `--result` to collect a round robin. The export uses version one's named
evidence roots, never original absolute paths, including inside provenance.
`index.json` is compact and checksums the exact sanitized per-run record bytes.
Evidence-copy hashes are rewritten; original-source hashes stay separately in
the private sibling transfer inventory. Optional `--base-url` supplies HTTPS
locators only: it does not upload or assert availability. Full exports belong
in the website repository's `bench-results/`, not the game repository.

Combined results must not overlap native match IDs, even identical copies under
different run IDs. Overlaps are rejected rather than silently merging outcomes
but double-counting charges. Distinct games retain all resolved and void-attempt
calls and costs.

The website reads `seats[].harness` for model/harness identity, and
`matches[].{cell_id,block_id,stratum,outcome,winner_side,forfeit_reasons,attempts}`
plus `matches[].sides[].{side,native_side,house,start_slot,calls,tokens,cost_usd,
cost_basis,charge_type,cash_cost_usd}`. `summary.systems` resolves matrix/system
IDs; `summary.strata`, `pairings`, `model_matrix` and `model_summary` expose
complete-block counts and gated points. Time limits stay separate from draws.
No numeric pairing rate appears before 20 games/five complete independent blocks
in every stratum; mirror controls never receive a model rating. The two starts
have equal weight. Round-robin model summaries require every declared pairing.
Different harness configurations are different systems, not silently pooled.

Keys belong only in the provider environment, never arguments or exports.
Managed hosts still require the workspace/queue admission policy. None of these
examples authorize a paid launch or bypass the current provider/publication holds.

## Safety and bounded progress

| Property | Enforcement | Required evidence |
|---|---|---|
| A seat acts only for its own house | Native object-owner validation and own command actor | Cross-seat sell/queue/deploy rejected without digest mutation |
| Neither model sees same-round orders | Freeze both snapshots, collect both futures, paired submit | Block one scripted reply and assert no submit/advance until both settle |
| One shared clock/cadence | Arena advances once and observes both each cycle | Common cycles and asymmetric reply latency give identical application state |
| Audit/payment isolation | Hook routes by real owner to per-house state | Both scripted builders produce real own buildings/units and separate receipts |
| Model failure is not an outage | Explicit decision-format versus provider/native classification | Forfeit, double-forfeit, void precedence and replay scoring units |
| No hidden all-AI gameplay change | Observer roster, both `none`, identical rules | Multiple same-cycle deep digests equal ordinary all-AI control |
| Finite attempted match terminates | Native elimination/deadline; bounded provider/turn limits | Scripted-versus-scripted real match reaches native deadline/elimination and scores |

No claim of formal proof or unlimited provider availability is made. Queue report,
immutable tested SHA, per-game smoke outcomes and actual spending are required to
move each row from planned to verified.
