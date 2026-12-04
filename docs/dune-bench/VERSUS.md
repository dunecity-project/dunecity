# Dune Bench: model versus model

Status: experimental test-only two-seat harness. The opt-in single-seat observer
route has passed native parity; the arena gates and real matches must also pass
before any head-to-head scores are published. Existing model-versus-QuantBot rows remain a
separate benchmark; these scores must not be mixed into that ladder.

## What the match measures

Each external model owns construction, placement, production queues, upgrades and
research for exactly one opposing house. The ordinary QuantBot controls harvesting,
movement, army and defence on both houses, at the same difficulty. This compares
build decisions against another model's builder, not a model's tactical ability or
QuantBot's builder. It does not claim to measure general RTS skill.

## Mechanics and authority

Before two-seat support, `tests/ai/agent-seat.inc` had one static `seatHouse`, one
set of payment, combat and report counters, and one `Session`. Every order used
`pLocalPlayer` and required its local human house. Its `game_id`, turn receipts,
advance loop, pause, alerts and native victory flag all assumed one seat. `agent-seat-hooks.h` is only
compiled into the private probe; no change enters the shipped game, save format or
network protocol.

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

Every unordered pairing plays at least these four cells **per difficulty**:

| Primary model's house | Game seed | Start slot | Swap starts |
|---|---:|---:|---|
| Harkonnen | 42 | 0 | false |
| Harkonnen | 42 | 1 | true |
| Atreides | 43 | 0 | false |
| Atreides | 43 | 1 | true |

The opponent occupies the other house/slot. This balances the measured QuantBot
house effect and the two starting layouts (including the known 4-tile versus
10-tile rocket-turret spacing). Symmetric terrain does not imply identical kits.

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

## Scoring and comparison

Keep a per-game row and per-pairing breakdown by difficulty, model/harness identity,
house and start slot: wins, losses, time limits, draws, forfeits, double forfeits
and void/replayed attempts. A native elimination earns 1/0; a time limit, mutual
elimination or double forfeit earns 0.5/0.5. A single forfeit earns 0/1. Voids earn
no points and are excluded from denominators; retain their calls/costs separately.
Never award a win using surviving army value or income at a time limit.

The head-to-head matrix shows counts of wins, losses, time limits, draws and
forfeits from the first game. Numeric pairing points rates are **suppressed until
20 balanced resolved games per pairing**, five independent four-cell blocks.
A model's round-robin summary, total points / total resolved games, is also
suppressed until every pairing in its declared roster meets that threshold.
Compare summaries only for the same opponent roster, difficulty and balanced
cell counts; otherwise mark the round robin incomplete. Four games per pairing
is a fairness smoke, never a rating. Twenty is an exploratory comparison, not
a calibrated skill estimate; no Elo/Bradley-Terry fit is justified by this sample.
Draws and time limits remain separate counts even though both award half a point.

## Cost and scheduling

Each decision point calls both builders. The cost is the sum of both sides' actual
usage receipts, including corrections and void attempts; missing usage/cost remains
unknown, not zero. Subscription runs report tokens and no additional per-call API
charge. Provider-reported API-equivalent cost estimates are labelled separately,
never counted as actual API spending. Never mix paid API and subscription
throughput claims.

For N distinct models, the minimum round robin is N(N-1)/2 unordered pairings,
4 games each, per difficulty. The planning estimate below assumes $0.25 per M4
model-game, hence $0.50 per two-M4 game. These are estimates from the earlier
single-seat workload, not a spend cap or measured versus prices. Different game
lengths, models and harnesses change both sides' token use.

| Models | Pairings | Games at 4/pair | Model-games | M4-equivalent API estimate | Games at 20/pair |
|---:|---:|---:|---:|---:|---:|
| 4 | 6 | 24 | 48 | $12 | 120 |
| 6 | 15 | 60 | 120 | $30 | 300 |
| 11 | 55 | 220 | 440 | $110 | 1100 |

A Flash side is provisionally about $0.05/model-game using its approximately
one-fifth M4 token prices; this is not a measured versus cost. First run four Hard
M4 mirrors (~$2 API total), then four M4 versus Flash (~$1.20), then four Sonnet
subscription versus M4 (~$1). This 12-game mechanical smoke costs roughly $4.20 API,
plus subscription allocation. After mechanics hold, four Sonnet versus Flash games
(~$0.20) complete a first affordable three-model Hard round robin: 12 comparative
games plus four mirror controls, 16 total, roughly $4.40 API. Do not call this a rank.
Then repeat independent balanced seed blocks to 20 games/pairing only after reviewing
observed costs and the smoke's forfeit/void/fairness evidence.

MiniMax-only games run through AwsSeat's existing AWS queue authority, with its key
only in process memory/environment, never AWS disk. Subscription games run on the
Mini, at most two owned matches at once, without touching the existing test queue.
No independent worker starts, cancellations or provider fallback are authorized.

## Runner and public data integration

`tests/ai/agent-seat-versus.py` reuses the existing loop's provider adapters, planning
instructions, reports, standing plans and cadence-v2. It adds `--opponent-engine`,
`--opponent-model`, `--opponent-command`, and separate `--harness` /
`--opponent-harness` JSON configs, so a model can play a different harness without
silently sharing its private memory. Different observation/strategy/report choices
are recorded experiments, not an implicit fair same-harness model comparison.

BenchSuite owns `dune-bench` 1.0; its manifest, scoring and closed schemas are
unchanged. Versus is the separate `dune-bench-versus` suite at version `0.1.0`,
experimental until fairness is proven. Its manifest is
`benchmarks/dune-bench-versus/0.1.0.json`; its adapter and suite/result schemas
live in `tools/dune-bench-versus/`. The adapter consumes BenchSuite's stable
loop/preparation interface and reuses the public `game`, `integrity` and `harness`
blocks unchanged per side. Both harness configurations and model identities
are explicit in the result. Opponent flags select two models through one match
runner, including different external harness commands; no v1 launch waits for it.

The native match `score.json` and per-side turn JSONL must preserve source/hash,
match identity, actual model identities, both harness identities, house/slot, seed,
difficulty, final cycle/digest, native outcome, status/forfeit/void reasons, calls,
tokens and per-side USD/unknown-cost receipts. The website consumes the versioned
public result export, not prompts or credentials. It must separate versus from
built-in-AI results and show N, draws/time limits and forfeits beside every rate.

Public per-pairing entry point:

```sh
python3 tools/dune-bench-versus/run.py --runtime /immutable/runtime \
  --results /fresh/results --engine minimax --model MiniMax-M4 \
  --opponent-engine minimax --opponent-model MiniMax-M3.1-Flash
```

It runs the four manifest cells serially and resumes only unresolved cells.
An external builder uses `--engine command --command 'your-builder {model}'`
and a complete public `--harness-file`; the opponent has the same prefixed flags.
Separate `--harness` and `--opponent-harness` files configure observation, reports,
strategy and effort; neither can override the shared timing or native authority.
Provider keys are read from the environment into the API client, never arguments.
On managed hosts, preparation, tests and games still require the workspace/queue
admission policy; this example does not authorize an unmanaged build or worker.

The website export is `RESULTS/result.json`, validated against
`tools/dune-bench-versus/result.schema.json`. Use `seats[].harness` to label
both model/harness configurations, `matches[].sides[]` for house, start slot,
calls, tokens and cost, and `matches[]` for outcome, winner, forfeit reasons,
attempt history and evidence hashes. `cost_basis` distinguishes API accounting
from subscription API-equivalent estimates or unknown usage. Time limits remain
their own outcome, not a win or an undifferentiated draw. `summary` exposes
pairing counts/breakdowns, a head-to-head matrix and gated round-robin summaries;
rates stay null until the required balanced sample exists.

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
