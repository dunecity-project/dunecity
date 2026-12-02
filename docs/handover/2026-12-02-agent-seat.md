# External economy/builder agent seat — 2 December 2026

## Scope and acceptance

Stefan: “the agent initially [makes] all the build item decisions, and [gives] them to its construction yards, factories etc.” / “agent will be focused on the economy” / “economy includes military production”. This is the **test-side MVP**, not a shipped game mode, save or network protocol change.

The agent chooses each building and every unit, including harvesters/MCVs/replacements, in a specific producer's queue, and research. QuantBot retains its normal army, defence and harvester movement. An idle producer stays idle until the agent orders something. Construction uses the player's native building planning/blueprint commands, including unfunded future orders and the game's shared-yard queue.

| Requested observation | Acceptance check |
| --- | --- |
| Several real turns; plans actually become buildings | `agent_builder_seat`: turns >= 2, accepted plans > 0, placed buildings > 0 |
| All factory decisions belong to the agent | accepted unit orders > 0 and actual military production spending > 0 |
| No partner production or placement; silence leaves producers idle | no accepted QuantBot build orders; initially idle producers stay empty across an uncommanded interval; no placed buildings in that interval |
| Rejected orders explain themselves | invalid ownership/object, site and wrong producer orders return nonempty reasons |
| Retry does not duplicate construction or advance | exact order and advance retries, including previous turn IDs, return their original receipts |
| Native plan editing | move uses cancel/refund/replan and returns replacement native plan IDs |
| Control arm unchanged | `none` final deep digest equals an ordinary, uninterrupted QuantBot game with the same setup |
| Thin client/MCP/loop drive the engine | real MCP lifecycle and four external deterministic CLI invocations |

The CTest is bounded, headless, integration/nightly, and uses its configured build directory. The handoff also requires the three `quantbot_air-defense_*` registrations and a full real project configure for the CMake metadata change. Queue receipts, not admission, establish passing results.

## Run

Use a built native Ninja tree with tests enabled (the registered staging tree is `build-int`). No AWS workers should be started for this work.

```sh
# JSONL CLI: emits initial state, then reads one request object per stdin line.
python3 tests/ai/agent_seat.py --build-dir build-int --results /path/to/results/game1

# Autonomous loop: game pauses while one CLI invocation decides each turn.
# Default engine is `omp -p`; Claude Code is an explicit alternative.
python3 tests/ai/agent-seat-loop.py --build-dir build-int --results /path/to/results/omp
python3 tests/ai/agent-seat-loop.py --build-dir build-int --results /path/to/results/claude --engine claude
python3 tests/ai/agent-seat-loop.py --build-dir build-int --results /path/to/results/openai --engine omp --model openai/gpt-5.2
python3 tests/ai/agent-seat-loop.py --build-dir build-int --results /path/to/results/codex --engine codex --model gpt-5.2

# Deterministic outside-process agent, zero model calls.
python3 tests/ai/agent-seat-loop.py --build-dir build-int --results /path/to/results/scripted \
  --command 'python3 tests/ai/agent-seat-test.py --decide'

# Dependency-free stdio MCP server; configure these as the server command/args.
python3 tests/ai/agent-seat-mcp.py --build-dir /absolute/build-int --results /absolute/results/mcp
```

The Python `Game` class in `tests/ai/agent_seat.py` exposes `get_state()`, `send_orders(orders)`, `advance(seconds=30)`, `end_game()` and deterministic process cleanup. `Game(...)` starts a real game. MCP exposes `new_game`, `get_state`, `send_orders`, `advance`, `end_game`. `new_game` requires a caller-generated `request_id`; retrying it with identical options returns the original game rather than creating another one.

`--fog`/`--no-fog`, `--seed`, `--minutes`, `--mod`, `--level`, `--credit-floor` and `--preset` configure a game. The default interval is 30 game seconds (1,875 ticks); `advance` accepts 1–300 seconds. The simulator never ticks while awaiting an agent request. `--agent-timeout` bounds each LLM CLI invocation; an error stops/reaps that game, never silently substitutes orders. `--max-turns` bounds the outside loop. `--command` reads a raw state object on stdin and returns a decision object; no shell is invoked.
The external seat disables the ordinary unattended-probe whole-process wall deadline: paused LLM deliberation must not consume a game's simulation allowance or kill a legitimate long match. Each protocol response and each agent/hook invocation remains bounded separately, the loop has a turn bound, and EOF/end/timeout reaps the owned game.

The loop accepts `--model` for OMP, Claude Code and Codex; OMP can select Anthropic or OpenAI models with its ordinary provider/model identifier. `--command` supports a literal `{model}` argument substitution for other harnesses. Every game is one command with a fixed seed, campaign level, mod and time horizon. `model-turns.jsonl` records requested/reported model, provider-reported token usage (null with an explicit `usage_reported:false` when unavailable), measured CLI latency, exact orders/rejection reasons and economy/army state per turn. `score.json` adds a comparable economy/military scorecard; no invented composite strength score is used.

`--recall-command` and `--lesson-command` are optional bounded subprocess hooks, **off by default**, for the separate `dunecity-play` memory integration. The recall command reads setup JSON and emits advisory play knowledge; the lesson command reads the actual final scorecard JSON and performs its configured post-game write. Neither hook silently substitutes data after failure. These hooks run real supplied commands but this slice does not install/configure the Hindsight bank or assert that a memory write occurred when no hook was supplied.

## Schema 1 and turn contract

Each native/CLI request is one JSON object:

```json
{"schema":1,"game_id":"from-state","turn_id":0,"method":"send_orders","orders":[{"op":"plan","builder":17,"item":18,"at":[20,30]}]}
```

`method` is `get_state`, `send_orders`, `advance` (optional `seconds`, default 30), or `end_game`. Every mutating request includes `game_id` and `turn_id`. There is **one order batch per turn**; the batch can contain up to 64 orders and be empty. Calling `advance` completes that turn and increments the turn ID. Exact retries are cached for that game's lifetime; a reused ID with different orders/advance arguments is rejected. Stale/future reads are rejected. This is in-process retry protection, **not durable restart/recovery**. Maximum request size is 64 KiB; nesting and numeric arguments are bounded. Unsupported schema versions, malformed JSON and unknown methods return errors.

Order replies have `results` in input order: `{ "ok": true, ... }` or `{ "ok": false, "reason": "..." }`. Batches are not atomic: earlier successful orders remain when a later order is rejected. An accepted queue/plan is not a claim that the item has finished; inspect the later queue/building state and alerts. Production persists between turns until completed, explicitly cancelled or invalidated by the real game rules.

| Order `op` | Fields besides `op` | Engine path |
| --- | --- | --- |
| `plan`, `build`, `place` | `builder`, `item`, `at:[x,y]` | All three spellings mean **reserve a native planned build**, not instant/manual placement |
| `queue` | `builder`, `item` | Queue one unit in a specific non-yard producer; unavailable items/limits rejected |
| `dispatch` | Starport `builder` | Send its queued shipment |
| `cancel` | `builder`, `plan_id` or `item` | Native reservation/item cancellation and refund |
| `move_plan` | yard `builder`, `plan_id`, `at` | Validate edited queue, then native cancel/refund/replan |
| `reorder_plans` | yard `builder`, `plan_ids:[...]` | Must name every plan once; native cancel/refund/replan in that order |
| `upgrade` | `builder` | Native factory/yard upgrade |
| `research` | Research Lab `builder` | Start its owner's next tech level, subject to native research rules |
| `repair` | owned building `builder` | Native repair; requires damage and credits |
| `sell` | owned building `builder` | Native sell; only where the active family/rules allow it |

There is no engine move/reorder wire command. Plan edits are explicitly cancel-and-reissue: already funded work is refunded normally and restarted, plan IDs change, and the edited yard's plans receive new shared-queue positions. `replacement_plans` maps old IDs to new IDs. No save/protocol extension or second placement queue is introduced. Queues mixing legacy unplanned work are not editable by this operation.

## State

State objects carry `schema`, `game_id`, `turn_id`, `cycle`, game `seconds`, `done`, `outcome`, map bounds, `fog`, house ID and a diagnostic deep `digest`.

- `economy`: banked credits, exempt starting credits, stored earned credits/capacity/headroom, storage loss, power produced/required, refinery/harvester counts, cumulative spice/tax/sale income, spending and military production payments, army value built/lost and per-minute income/spend since the previous advance. City mode adds population, R/C/I zone counts, tax and mean land value. Military payments are observed at the actual builder payment path, including Starport purchases, not inferred from an accepted order.
- `buildings`: own ID/type/name/position/health. `builders`: each producer separately, with idle/current-item/progress/hold/upgrade, its ordered queue and its currently available items with cost, nominal full-health build time, prerequisites and cap status. A yard queue includes native plan ID, coordinates, queue/shared order, funded credits and blocked state. `committed_credits` is outstanding quoted queue cost, not an escrowed balance.
- Each buildable yard item offers up to six **actually legal** plan sites. These are suggestions, not every legal origin; custom positions may be proposed and are revalidated. The native reservation checker enforces terrain, range, overlapping plans and refinery sand frontage/road rules; QuantBot's existing Rocket Turret range rule is applied too (non-Rocket buildings cannot be in range; Rocket Turrets cannot be covered by two). Dynamic units can still block a future finished plan.
- `harvesters` include location/health/cargo/activity and nearest refinery. `refineries` include nearby/assigned-by-current-target harvesters and observed cargo delivered. Known spice is aggregated into 8x8 cells (at most 12 cells in a state, with total cell count), remaining amounts and nearest-refinery distances. Refinery attribution is a target/nearest-refinery observation, not a permanent assignment contract.
- `army`, `enemy_army`, visible `enemy_buildings`, unit-cap usage and losses since the previous advance serve economic and military production decisions. `partner` reports capability ownership, actual posture/attack timer/rally/military value/budget and build-order counters, not invented commander advice.
- `alerts` wake on base damage, building completion, builder becoming idle, blocked completed placement, harvester/refinery/object loss, storage becoming full, power shortage and credits crossing the configured floor. Alerts are edge-triggered; a persistent shortage does not force a zero-time wake loop.

State stays compact through aggregated armies/spice, available-only catalogues and six-site suggestions. Large established cities can exceed the ~4k-token aim; no producer/building is silently omitted.

## Dial and authority

The schema uses granular capability names rather than encoding authority in a role string:

- `construction.items`, `construction.placement`, `production.queues`, `research`: **agent** in default `builder`, **QuantBot** in `none`.
- `economy.harvester_movement`, `army.control`, `defence`: **QuantBot** in both MVP presets.

`none` is the plain-QuantBot control arm. Builder authority is enforced outside the chooser: a private QuantBot object skips its build/city-construction paths while preserving the ordinary Both-role army/economy controller, and private common Player executors reject its producer/placement/upgrade/deploy orders from other callbacks. The agent uses the existing ownership-authorized `Command` executor. Enemy builders and unavailable/illegal plans cannot be ordered. No hook is compiled into a shipped application; the probe generates and links private replacement objects only.

Stefan explicitly narrowed the first delivery to this working builder/economy MVP. Independent per-capability assignment, `fighter`/`both` presets, bounded QuantBot setting overrides/registry UI and minimap images are deferred, not advertised as working. Capability names and schema version leave room for later per-unit-type targets and group orders without changing this contract.

## Evidence and limits

The CTest emits `AGENT_SEAT_PASS` and writes `summary.json`; each game's `turns.jsonl` retains states, exact submitted orders, outcomes/reasons and economy metrics. `model-turns.jsonl` is the outside loop's model/latency/usage/decision record; `score.json` is its final state plus economy/military scorecard. Native `game/run.log`, `game/build.log` and `launcher.log` preserve failures. The client owns/reaps its child process group on disconnect or timeout. MCP owns at most four live games and reaps them on EOF.

Not established by this slice: strategic strength or economic superiority, a live OMP/Claude gameplay match, durable game recovery, accepted research/repair/sale in every ruleset, comprehensive plan-reorder edge cases, fair competitive fog-of-war, or recorded replays. Fog is configurable and enemy observations are visibility-filtered, but the existing partner AI's knowledge and native planning visibility have not been qualified for fair public benchmarking. The headless runner still does not record replay files. Windows transport is not implemented; this MVP is POSIX (Mini/Linux).
