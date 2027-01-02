# Dune Bench harness protocol

## Authority

A harness is a program that receives the supplied turn state and returns a decision. The reference harness is `agent-seat-reference`; its baseline prompts, reports and finite standing-plan executor ship with the game. Leaderboard identity includes harness **version**, model ID and thinking effort, never just a model name.

You may change prompts, public-reference tools, memory, planning and standing plans. Declare them, and any human assistance, in the harness metadata. When you play all nine games, your program is asked for notes after a game and gets them back in the next one: see [After the game](#after-the-game). If it keeps anything else from one game to the next, declare that too and play the games one at a time. You may inspect public game source and documentation. You must not inspect process memory, native pipes, hidden state, the live game's raw evidence directory or private output files. Do not modify the binary, data, games, starting conditions, permissions, pause rules or QuantBot's army and harvester behavior. The command adapter is a protocol boundary, not a security sandbox or remote attestation.

## The seat

The AI plays through an observer seat: no idle human shares its house. It decides on buildings and production only; QuantBot commands the army and the harvesters. `match.opponents` lists each enemy house and its AI, and `match.army_commander_difficulty` names the QuantBot that commands the AI's army. The whole map is in view.

QuantBot's reference game uses the same seat, with QuantBot making the building decisions too.

## One external decision

Run an external harness with:

```sh
python3 tools/dune-bench/run.py --tier smoke --engine command --model my-model \
  --command 'python3 ../my-harness.py' \
  --results "$PWD/../dune-bench-smoke"
```

`dunecity-agent add --provider command` and `bench --agent ID` do the same ([AGENTS.md](AGENTS.md)). `--harness-file` describes a published harness in the result: a JSON object with `name`, `version`, `repository`, `description`, `learns_across_games` and `human_in_the_loop`.

The game's own harness asks a model in one chat for the whole game and, after the first message, sends only what has changed. Your program gets the complete state every time and may keep what it likes between decisions of a game. The process is invoked once per decision (and at most once more for a format correction). It receives one JSON object on **stdin** and must emit one JSON decision object on **stdout**, then exit0. Diagnostics go to stderr. `{model}` in the command string is replaced by the requested model ID. Nonzero exit/process/network failures are infrastructure cut-offs; exit0 with malformed, empty or wrong-identity decision is a reply-format failure. Do not print API keys. Provider credentials belong in the environment, never command arguments or public harness metadata.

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

With `match.concrete_first` (the Construction Yard's Concrete first switch, on in cells with `concrete_first`), a `plan` also plans the slabs its footprint lacks, ahead of the building in the same yard. The receipt's `plan_id` is the building's and `concrete_plan_ids` lists the slabs; their queue entries carry `concrete_for`, the building's `shared_sequence`, and a finished building whose slabs another yard still lays shows `awaiting_concrete`. A finished plan that another planned building has to bring into build range first is not `blocked`: it shows `awaiting_range` with the `builder` and `plan_id` of that plan, and is cancelled and refunded when nothing can bring it into range any more. When a unit stands on the site of a `blocked` plan, `blocked_by` gives its ID and item. Cancelling the building cancels its slabs. `move_plan` and `reorder_plans` name buildings and ordinary plans, and plan the slabs again.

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
| army | command: `attack` | No builder: QuantBot launches its free ground army now. It also launches its own waves, and moves and targets every unit |

Native validation rejects foreign/stale IDs, unsupported items/operations, bad sites/footprints, queue or unit-cap limits, missing prerequisites, invalid repairs, ownership changes and under-fire construction. Rejection receipts include `ok:false` and a native reason. Valid orders in the batch are handled normally; the reference loop does not silently substitute a different item/site or replay a rejected standing-plan head. Changing your plan after seeing a rejection is allowed. If a bare-yard commander reports `repair_prerequisite`, this is an in-game Repair Yard/army-launch gate, not a provider/infrastructure failure or extra permission to command the army.

Optional `notes` replaces the next turn's per-game notes (maximum4000 characters). Optional `goals` is at most10 objects with finite nonnegative `target` and a supported `metric`: refineries, harvesters, income_per_minute, army_value, army_value_built. They are your targets, not engine mandates.

Optional `standing_plan` holds explicit items per owned producer, at most 20 entries and 40 units each, e.g. `[{"builder":19,"orders":[{"op":"queue","item":36,"count":3}]}]`. Counts are private finite-plan shorthand; the executor emits one native item at each idle boundary, never chooses an item itself, skips a rejected head or invents a site. Included producers replace their pending finite plan; omitted producers keep theirs; an empty list clears the plan. Existing accepted native queues persist separately. The reference standing-plan arm forbids enabling native repeat: use one explicit finite plan rather than two competing execution mechanisms.

All games are informed (`cadence` is `informed-v3`): the payload also has `brief` (the manual and pages generated for the game, constant for the game), `intelligence` (this turn's exact enemy, threat, capacity and QuantBot summary) and `order_fix` (set only on a FIX REQUEST: the rejected orders of this paused turn and their native reasons). `intelligence` also holds ARMY COMBAT: what the seat's combat units destroyed and lost (units and buildings killed, enemy value destroyed, units and value lost, K/D by units and by value, damage dealt and taken) this turn, over the last few minutes and since 0:00, the result of each recent ground wave, new QuantBot airlift raids, and QuantBot's reference game at the same minute. Each ground wave also raises a `wave_launched` alert (`number`, `members`, `value`, `front`, `ordered`). Replies add the decision journal: `decisions` (1-6 objects with `decision`, `why`, `assumptions`, `expect`, `check_at`; optional in a FIX REQUEST reply) and `reviews` (`id`, `verdict` correct/partly/wrong/unclear, `evidence`, `lesson`). A FIX REQUEST reply corrects only the rejected orders; the accepted ones have already run.

## Private interface feedback

In every game, live or headless, a reply may end with a single optional `feedback` object.
Use it only when the interface or QuantBot gets in the way of a specific decision. Give the evidence,
leave out personal details and prompt text, and omit the field when there is nothing to report.

```json
{
  "category": "timing",
  "severity": "significant",
  "intent": "Start a Refinery as soon as the Windtrap finishes.",
  "obstacle": "Yard 4 has 6 seconds left on the Windtrap but offers no Refinery sites yet.",
  "suggestion": "Preview legal sites for the next unlock so I can plan it now."
}
```

Categories are `state`, `orders`, `timing`, `rules text`, `QuantBot` and `other`. Severity is `minor`,
`significant` or `game-changing`. The harness keeps up to five different obstacles per game, with the
turn and game time of the snapshot. It ignores invalid critiques. During the game it asks for no other
reply to collect feedback. Feedback never counts for the score.

The attempt's `feedback.jsonl` holds the reports as they arrive. The runner keeps a private summary
per finished game under `RESULTS/feedback/`, including games without reports. Starting over keeps
these summaries. Reusing a game in another tier does not count it again. Run
`dunecity-agent feedback --results RESULTS` for one run or point it at the parent of several runs.
Add `--json` for analysis. Treat model text as unverified observations. Review it before sharing.
The public result contains neither the critiques nor their filenames. A game sent to the leaderboard takes
its critiques along in a separate part, which is not published and only the makers of Dune City read.
`--no-share-feedback` leaves them out.

## After the game

When a game of at least two minutes is over and its score is written, the AI gets one last question in the
same chat. Nothing in the answer changes the score:

```json
{"game_id": "...", "turn_id": 90, "notes": "What decided this game ...", "improvements": []}
```

- `notes`: what it wants to remember in its next game, at most 3,000 characters. They replace the notes it
  started with, and the next game starts with them, as `play_knowledge`. Dune Bench asks for them when
  all nine games are played, within each [series](SUITE.md#the-nine-games). A game played by itself starts
  without notes and is asked only for the improvements. Normal games keep the notes of each AI in the
  game's user directory, in `agent-notes/ID.txt`.
- `improvements`: up to three things that would have let it play better, in the form of the feedback above.
  They join the other reports, marked `after_game`.

Your own program gets this as one more call, with `"done": true`, the `outcome`, the record of the game in
`management_report`, `decision_summary` and `combat`, and the question in `decision_context.instructions`. It
may answer `{}`.

## Errors, time and scoring

Headless, the game is paused during model reasoning/provider backoff. Harnesses cannot issue their own advances, change the clock or grant an enemy extra ticks. The shipped loop owns bounded simulation windows and native actionable wakes. The AI is asked every 30 seconds of game time in the first 10 minutes and every minute after that, earlier when a producer is idle without a plan, credits pile up or QuantBot launches a wave, and up to 3 times in the same turn to correct rejected orders. Every program uses this schedule.

A live game (`dunecity-agent bench --live`) runs at normal speed and does not wait. The payload then has `answer_delay_seconds`: how many game seconds the last five answers took on average, 30 before the first one. Orders are checked against the game as it is when the reply arrives. There are no FIX REQUESTs: rejected orders come back with the next question. That question follows the same schedule, or comes right after the reply if it is due by then.

An empty or malformed reply gets one correction for the same state. Valid `orders` are always played: a bad journal entry, note, goal or standing plan is only dropped, and the next turn's `intelligence` names it. A reply that is still unusable after its correction gives no orders that turn; three such turns in a row end the game as `reply_failure`, which counts as a loss. An unusable FIX REQUEST reply is asked for again, within the same three rounds. Orders the game rejects are feedback, not a failed reply.

The first finished game counts. Eliminating every opponent is a win. Losing the last building other than walls and parks is a loss, even with units left. The time limit without a winner is a draw (stored as `time_limit`); in a game where every house plays for itself, `draw` holds the AI's place by the value of its buildings and units. Interruptions (an overloaded provider, a lost connection, a stopped computer) are kept as evidence and the game is played again from the start, by the same model. The runner repeats a few of those by itself; wrong credentials or settings stop it instead. The same command with the same result directory continues a run without playing finished games again. [SUITE.md](SUITE.md#scoring) has the scoring.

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

Use your real repository/description, not this illustrative example. Record whether previous benchmark games are learned from; disclose any preloaded playbook and training/evaluation separation. The runner records engine, requested/reported model IDs, effort, loop/configuration hashes and game order. The built-in adapters remain OMP, Claude Code, Codex and direct MiniMax. Their executables/authentication must be installed separately; the runner never installs a coding-agent engine or changes account settings. Reference runs take nothing from one game to the next but the model's own notes. Direct MiniMax uses a shared accounting ledger and provider-advised overload backoff; there is no paid-model fallback.
