# Dune Bench harness protocol

## Authority

A harness is a program that receives the supplied turn state and returns a decision. The reference harness is `agent-seat-reference`; its baseline prompts, reports and finite standing-plan executor ship with the game. Leaderboard identity includes harness **version**, model ID and thinking effort, never just a model name.

You may change prompts, public-reference tools, memory, planning, standing plans and learning between games. Declare all of them, game order and human assistance. A learning harness must run serially; a non-learning harness may run cells in parallel. You may inspect public game source/docs. You must not inspect process memory, native pipes, hidden state, other games' private trajectories, the live game's raw evidence directory or private output files; those are not tool inputs to your decision maker. Do not modify the binary, data, cells, initial conditions, native permissions, advance/pause rules or QuantBot army/harvester behavior. The command adapter is a protocol boundary, not an OS security sandbox or remote attestation service.

Version 1.2 is vanilla with fog off (every 1.0 cell unchanged) and adds adaptive multi-round series (`adaptive_rounds: true`, `scoring: "survival_series"`, `stop_on_win: true`) for `all-against-atreides`. Between rounds, the runner invokes `scenarios/harness/agent_seat_reflection.py` with the same engine, model and effort, giving read-only access to the agent's own prior rounds' visible game logs (`game-logs/round-N/{summary.json,decisions.txt,report.md}`) and an inline multi-round debrief bundle; an external `--engine command` harness receives `{"phase":"post_game_review","round":N,"total_rounds":M,"game_logs_dir":"...","instructions":"...","debrief":{...}}` on stdin and returns `{"round":N,"diagnosis":"...","strategy_memory":"..."}` (or wrapped with `decision`/`model`/`usage`). Fog cannot be enabled as a private harness tweak. See CITY-GAP.md before attempting city/fog work.

## One observer route in version1.0

Every suite1.0 cell uses the real houseless observer route: `Game(observer=True)` / `--observer`, with `AGENT_SEAT_OBSERVER=1` in the native test harness. There is no idle human sharing the controlled house. The model still owns only building/production decisions; QuantBot commands the army and harvesters. Cells with a `roster` (All against Atreides) have several enemy houses: `match.opponents` lists each enemy house and its AI, and `match.army_commander_difficulty` names the QuantBot commanding your army. This is an explicit benchmark opt-in, not a change to ordinary game defaults.

The native yardstick uses the same observer route with preset `none`, preserving ordinary QuantBot planning defaults. Integrity compares it with an independent detached all-AI game. `harness.seat_route` and `integrity.seat_route` must both say `observer`. Historical human-seat rows say `human` and `run_before_release=true`; never pool them silently with canonical observer results.

## One external decision

Run an external harness with:

```sh
python3 tools/dune-bench/run.py --tier smoke --engine command --model my-model \
  --command 'python3 ../my-harness.py' \
  --results "$PWD/../dune-bench-smoke"
```

`dunecity-agent add --provider command` and `bench --agent ID` do the same ([AGENTS.md](AGENTS.md)). `--harness-file` describes a published harness in the result: a JSON object with `name`, `version`, `repository`, `description`, `learns_across_games` and `human_in_the_loop`.

The process is invoked once per decision (and at most once more for a format correction). It receives one JSON object on **stdin** and must emit one JSON decision object on **stdout**, then exit0. Diagnostics go to stderr. `{model}` in the command string is replaced by the requested model ID. Nonzero exit/process/network failures are infrastructure cut-offs; exit0 with malformed, empty or wrong-identity decision is a reply-format failure. Do not print API keys. Provider credentials belong in the environment, never command arguments or public harness metadata.

The runner also supplies `DUNE_BENCH_MODEL_ID` and `DUNE_BENCH_THINKING_EFFORT` to the harness process. Honor that requested configuration and return the actual provider model/usage receipts. These are public engine settings, not access to native game internals.

The stdin object is native visible state plus:

- `decision_context.instructions`: reference protocol/prompt text; custom harnesses may use different strategy prompting, not different authority.
- `decision_context`: per-game notes, prior receipts, disclosed play knowledge, finite standing-plan context, recent native rejections and optional `format_correction`.
- `management_report`: bounded report derived from observations, not permission to read raw native logs.

Native schema1 state includes `game_id`, `turn_id`, `cycle`, `seconds`, `done`, `outcome`, match deadline/remaining time (and `match.loss_on_last_building` in cells with that rule), owned `house`, `economy` (credits, income, storage, harvesters/refineries, power), `builders`, owned `buildings`, current enemy observations, army/commander observations, alerts and prior native receipts. Producers expose exact owned IDs, `idle`, queues/plans and legal `options`: item IDs, current costs, prerequisites/cap flags and item-specific `sites`. `mcvs` are owned mobile constructors; `enemy_mcvs` never confer authority. State values, offered items/sites and native receipts override static prices or prior assumptions.

Return:

```json
{"game_id":"copy-from-stdin","turn_id":7,"orders":[{"op":"queue","builder":19,"item":36}],"notes":"Fund the refinery before extending the tank queue."}
```

This is an illustrative response, not an order to use IDs19/36 in your game. Copy the actual identity and use an actual offered producer/item. A wrapper may return `{"decision":{...},"model":"actual-provider-model","usage":{"input_tokens":123,"output_tokens":45,"cost_usd":0.001}}`; usage/cost must be real provider/accounting receipts. Missing cost stays null, not zero.

`turn_id` must be the exact supplied integer. `orders` is an array of at most64 objects; the complete native order packet must fit64KiB and contain finite JSON numbers. Successful CLI stdout is bounded to2MiB. Malformed/empty decisions and protocol-size violations receive the same one correction, never an infrastructure replay. Native legality/permission checks still decide individual order acceptance.

A worked state/decision pair:

```json
{"game_id":"example","turn_id":7,"economy":{"credits":1200},"builders":[{"id":19,"idle":true,"options":[{"item":10,"cost":1000,"sites":[[12,18]],"at_unit_cap":false}]}]}
```

```json
{"game_id":"example","turn_id":7,"orders":[{"op":"plan","builder":19,"item":10,"at":[12,18]}],"notes":"One refinery at its own currently offered site. Keep the remaining credits available."}
```

Fields are abbreviated for readability. An accepted plan is queued native work, not proof the refinery has finished; observe subsequent state. Offered sites are item-specific and can overlap one another: do not reuse a Windtrap site for a Refinery or plan overlapping footprints.

With `match.concrete_first` (the Construction Yard's Concrete first switch, on in cells with `concrete_first`), a `plan` also plans the slabs its footprint lacks, ahead of the building in the same yard. The receipt's `plan_id` is the building's and `concrete_plan_ids` lists the slabs; their queue entries carry `concrete_for`, the building's `shared_sequence`, and a finished building whose slabs another yard still lays shows `awaiting_concrete`. Cancelling the building cancels its slabs. `move_plan` and `reorder_plans` name buildings and ordinary plans, and plan the slabs again.

## Orders

At most64 direct native orders per batch. Empty orders are valid. Every building operation needs the owned `builder` ID.

| Operation | Fields beyond `op` | Effect |
|---|---|---|
| plan | builder,item,at:[x,y] | Yard construction at a native-valid site |
| queue | builder,item | One offered producer item |
| repeat | builder,item,enabled | Native repeat only for options that support it |
| move_plan | builder,plan_id,at | Relocate an existing owned plan |
| cancel | builder,plan_id **or** item | Cancel the specified work |
| reorder_plans | builder,plan_ids | Complete permutation of that producer's plan IDs |
| upgrade,repair,sell,research,dispatch | builder | Native owned-building action; research needs a Research Lab; Starport queues need dispatch |
| demolish | builder | The building panel's Destroy: removes an owned building at once, without refund |
| deploy | unit | Deploy an owned MCV only when `can_deploy` is true. QuantBot drives it to the spot where native QuantBot would deploy and holds it there for your turn |
| army | command: `attack` (`informed-v1` also `retreat` or `auto`) | Informed cells only, no builder: QuantBot launches its free ground army now; in `informed-v1`, `retreat` recalls it to recover and `auto` takes back the timing. `informed-v2` has `attack` only, and QuantBot still launches its own waves. QuantBot still moves and targets every unit |

Native validation rejects foreign/stale IDs, unsupported items/operations, bad sites/footprints, queue or unit-cap limits, missing prerequisites, invalid repairs, ownership changes and under-fire construction. Rejection receipts include `ok:false` and a native reason. Valid orders in the batch are handled normally; the reference loop does not silently substitute a different item/site or replay a rejected standing-plan head. Changing your plan after seeing a rejection is allowed. If a bare-yard commander reports `repair_prerequisite`, this is an in-game Repair Yard/army-launch gate, not a provider/infrastructure failure or extra permission to command the army.

Optional `notes` replaces the next turn's per-game notes (maximum4000 characters). Optional `goals` is at most10 objects with finite nonnegative `target` and a supported `metric`: refineries, harvesters, income_per_minute, army_value, army_value_built. They are your targets, not engine mandates.

Optional `standing_plan` is at most10 explicit items per owned producer, e.g. `[{"builder":19,"orders":[{"op":"queue","item":36,"count":3}]}]`. Counts are private finite-plan shorthand; the executor emits one native item at each idle boundary, never chooses an item itself, skips a rejected head or invents a site. Included producers replace their pending finite plan; omitted producers keep theirs; an empty list clears the plan. Existing accepted native queues persist separately. The reference standing-plan arm forbids enabling native repeat: use one explicit finite plan rather than two competing execution mechanisms.

Informed cells (All against Atreides: `informed-v1` in 1.5.0, `informed-v2` from 1.6.0) add to the payload `brief` (the manual and pages generated for the game, constant for the game), `intelligence` (this turn's exact enemy, threat, capacity and QuantBot summary) and `order_fix` (set only on a FIX REQUEST: the rejected orders of this paused turn and their native reasons). In `informed-v2`, `intelligence` also holds ARMY COMBAT: what the seat's combat units destroyed and lost (units and buildings killed, enemy value destroyed, units and value lost, K/D by units and by value, damage dealt and taken) this turn, over the last few minutes and since 0:00, the result of each recent ground wave, new QuantBot airlift raids, and the native control game's record at the same minute. Each ground wave also raises a `wave_launched` alert (`number`, `members`, `value`, `front`, `ordered`). Replies add the decision journal: `decisions` (1-6 objects with `decision`, `why`, `assumptions`, `expect`, `check_at`; optional in a FIX REQUEST reply) and `reviews` (`id`, `verdict` correct/partly/wrong/unclear, `evidence`, `lesson`). A FIX REQUEST reply corrects only the rejected orders; the accepted ones have already run.

## Errors, time and scoring

The game is paused during model reasoning/provider backoff. Harnesses cannot issue their own advances, change the clock or grant an enemy extra ticks. The shipped loop owns bounded simulation windows and native actionable wakes. Core retains legacy5311's immediate wake behavior; newer cells use cadence-v2's coalescing and rejected-order feedback. Informed cells use cadence-v2 with 30-second windows for the first 10 minutes, wakes for a producer idle without a plan or credits piling up (`informed-v2` also: a ground wave QuantBot launched on its own), and up to 3 same-turn FIX REQUEST rounds after rejected orders before the next window. These are declared suite conditions, not a model timing penalty. A different decision program still uses the prescribed cell schedule.

A reply failure of any kind (empty completion or malformed/invalid decision) gets exactly one correction/retry against the unchanged paused state. A second failure resolves the cell as `reply_failure`: no win, even if the partial army was ahead. Both actual calls/charges are retained; the correction does not duplicate native orders or advances. Native individual order rejections remain feedback, not an automatic reply-format failure.

Informed cells (Lite and All against Atreides) are more forgiving (`reply-format-2`): valid `orders` are always played, a bad journal entry, note, goal or standing plan is only dropped, and the next turn's `intelligence` names it. A reply that is still unusable after its correction gives no orders that turn; three such turns in a row resolve the cell as `reply_failure`. An unusable FIX REQUEST reply is asked for again, within the same three rounds.

First resolved attempt counts. Only native enemy elimination is a win; own elimination is a loss, and so, in cells with `loss_on_last_building`, is losing the last building other than walls and parks, even with units left; the simulation deadline without elimination is a draw (stored as `time_limit`), not a win. The runner reports every tier as win / loss / draw. Every game records its real simulated duration, whatever its outcome. All against Atreides and Lite rank equal wins by survival: the longer the seat stays in the game the higher it scores (Lite: the average over its games, a win counting as the full time limit). Infrastructure cut-offs (provider overload, process/network interruption) are censored, retained and replayed on the same cell; no substitute model or scripted builder. The runner makes bounded availability/interruption replays per invocation; invalid credentials/configuration stop the invocation for a corrected resume instead of wasting calls across the tier. Resume with exactly the same command/result directory; resolved cells are not rerun. Partial tiers and smoke have no ranked score.

HTTP402 `insufficient_balance_error` is a **provider failure**, never an empty completion or model loss. Preserve its error and censored attempt, stop new paid work, restore the provider balance, then resume the same result directory. The runner does not automatically hammer an exhausted account or substitute another model.

Native end acknowledgements are authoritative observations. The shared client drains backend shutdown within its configured native timeout (default180seconds), not the former hard-coded10seconds. A teardown error after that acknowledgement retains the actual final state and is recorded as `native_shutdown_failure` in the per-game score; it cannot turn an already-resolved model game into a best-of replay. A failure before an end acknowledgement remains a separate transport/execution failure.

Native transport details for harness implementers live in `scenarios/harness/agent_seat.py`: schema1 requests, game/turn IDs, bounded `advance`, one order batch per turn and idempotent identical retries. Public benchmark adapters receive **state and orders only**, not that transport. Native permissions remain outside the model.

## Harness metadata

An optional `configuration` object in your metadata records exact prompt/tool/memory/playbook parameters and immutable source/input digests. The runner preserves it as `harness.configuration.external`, alongside execution settings, and hashes the combined configuration. Prefer immutable repository commit URLs; a version label alone does not prove an external program stayed unchanged.

Per-cell primary time/call/reply/cost fields describe the first resolved game. The `attempts` array retains every censored prefix and charge; `summary` totals calls and known costs across all retained attempts, including unfinished cells. Unknown charges remain null. A provider interruption is not a bad-model reply; summary `reply_failures` counts resolved failed cells, while per-attempt counters retain individual format corrections.

Dollar receipts are summed as decimal amounts before writing the JSON number, so validating a result on a different supported Python version does not change its monetary total.

Declare `--billing subscription`, `pay_per_use` or `unreported`. Direct MiniMax defaults to `pay_per_use`; coding-agent/custom adapters default to `unreported`, never an inference from the executable name. The result records `harness.configuration.billing`; subscription/unreported cash costs are null. Raw token-price estimates remain evidence, not cash charges.


`harness.json` contains these fields (runner adds route, billing/execution configuration, its exact digest and game order):

```json
{"name":"my-harness","version":"1.0.0","repository":"https://example.org/my-harness","description":"Describe actual prompt, tools, planning, memory, playbook and training inputs here.","learns_across_games":false,"human_in_the_loop":false}
```

Use your real repository/description, not this illustrative example. Record whether previous benchmark games are learned from; disclose any preloaded playbook and training/evaluation separation. The runner records engine, requested/reported model IDs, effort, loop/configuration hashes and game order. The built-in adapters remain OMP, Claude Code, Codex and direct MiniMax. Their executables/authentication must be installed separately; the runner never installs a coding-agent engine or changes account settings. Reference runs use no cross-game coaching or post-game review. Direct MiniMax uses a shared accounting ledger and provider-advised overload backoff; there is no paid-model fallback.
