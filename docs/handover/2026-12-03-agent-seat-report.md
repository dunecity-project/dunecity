# Agent-seat build plans and management reports — 2026-12-03

Stefan: “yes more build orders, and each turn should explain how they have progressed like a management report. will also need this for fighting. kills, lost etc”.

## Defaults and use

The outside loop now defaults to OMP `openai-codex/gpt-6.1-sol`, finite standing plans, 60-second requested turns and minimum-window setting (native actionable alerts can wake it earlier), low effort and observation detail 6. Agent-authored compact `count` items are executed at idle boundaries; the loop chooses neither items nor sites. Guidance asks for **funded work for every producer**, budgeting all producers together and reserving the next economic investment. Ten unaffordable promises are not productive utilization; plans may be shorter than ten when funding or the deadline demands it.

```sh
python3 tests/ai/agent-seat-loop.py --build-dir build-int --results /path/to/game
# Matched legacy-state comparison; report.md is still saved for the human:
python3 tests/ai/agent-seat-loop.py --build-dir build-int --results /path/to/game-off --no-management-report
```

Army/harvester movement and defence remain QuantBot-controlled. No fighter preset, game rule, shipped player, save-format or public-release change is introduced.

## What each decision receives

A short management report leads the model input and is saved verbatim in `report.md`, one section per decision plus an end-of-game summary. `model-turns.jsonl` retains the same text. Automatic native advances are coalesced: every delta is measured **since the preceding model decision**, not merely since the final native advance.

- **Economy:** delivered spice plus tax, this-period income/minute, previous-period rates and game mean; actual gross debits split into military production, building construction/upgrades and remaining economy/operations; credits; refinery/harvester additions and real losses; completed unload-to-unload trip timing. Sales, storage loss, exposure-normalized harvester income and open/bay observations remain available rather than being silently discarded. Debits are not netted against cancellation refunds or treated as escrow.
- **Orders:** accepted intent is not completion. Native births/deliveries and queue/upgrade/research/repair state distinguish completed, progressing, stopped, rejected and blocked work; percentage/conditional ETA, per-producer remaining plans and native-cycle idle seconds are shown. Repairs that stop below the engine’s five-credit minimum are reported as stopped, not completed merely because credits return or displayed HP rounds up. Exact native repair completion is observed separately; later native automatic repair can finish a stopped goal. Import ETA is a lower bound plus unmeasured carrier transit, not a promise of arrival.
- **Goals:** the agent’s preceding notes are quoted with measured changes and the native deadline. Optional agent-authored `goals:[{"metric":"refineries","target":8}]` gets explicit met/not-yet-met checks; other supported metrics are harvesters, game-mean income/minute, surviving army value and army value built. Arbitrary qualitative notes are not automatically declared achieved.
- **Fighting:** own units built/lost by type, period and lifetime; credited unit/building kills and damage by attacker type; killed/lost replacement-credit value and exchange ratio; building losses, own loss positions and army value versus the preceding decision; actual QuantBot hunt/posture/check observations and reasons. Damage credits measure hostile HP removed, without kill bonuses. Replacement value is not money actually paid or a calibrated combat-strength score. Starting units can be lost; free refinery harvesters are fleet additions, not factory builds; departing delivery Carryalls are not battle losses. Actual harvester deaths remain real losses.

Enemy figures come only from native visibility-filtered hits/sightings. Under fog, hidden-enemy readiness thresholds and derived reasons are withheld; unseen losses are not inferred from disappearing sightings. The fighting calculations are separate from production planning and do not branch on who owns army control.

The model projection replaces redundant cumulative/per-native-advance histories and previous-order blobs while retaining actionable options, native queues/plan IDs/sites, own assets, current army composition and visible enemies. Each decision’s UTF-8 payload/report byte counts before and after projection are recorded; provider framing is not included in those byte measurements.

## Safety and bounded progress

| Guarantee | Evidence |
|---|---|
| Native authority and one batch per native turn remain enforced; the report cannot issue orders | Existing complete native agent-seat acceptance passes; native `none` digest comparisons below |
| Standing work really executes, rather than only appearing in a model reply | Native standing fixture accepts automatic orders and builds at least 400 military replacement credits; measured-game automatic-order counts below |
| Logistics do not inflate combat/build accounting | Unit delta cases plus actual native refinery delivery/departure activation; per-type accounting reconciles to native counters after the departure exclusion |
| Stopped repairs and cancel/requeue replacements are not false completions | Unit regressions; real low-cash repair stop at 74.56s in native acceptance |
| One malformed decision does not submit stale/foreign orders or tick twice | One existing format-correction retry against the same paused state; wrong IDs are never silently rewritten; real fixture takes four native turns with eight CLI attempts |
| Failure reporting preserves actual work | CLI attempts are counted separately from decisions and available usage from every attempt is retained; infrastructure errors stop without a paid fallback or blind retry |

Targeted verification: **15 report unit tests, 14 loop regressions, complete native agent-seat acceptance PASS** (`native-r6.log`). These are the feature’s bounded checks, not a full project suite or broad platform qualification.



## Matched games

Eight new subscription-model games: report/compact input ON or legacy-state input OFF × seeds 42/43 × two independent model runs per cell. Four native QuantBot controls use the same seeds, twice each. Both model arms use OMP `openai-codex/gpt-6.1-sol`, low effort, detail 6, finite standing plans, requested/minimum window 60s, vanilla campaign-balance level 4, 20-minute deadline, native hard QuantBot army/harvester control, authored campaign opponents, fog OFF, recall/lessons OFF. No paid fallback, AWS worker, army command or hand-written automatic build choice was used.

Preparation used the workspace wrapper once per private probe revision; games ran outside the project mutex from immutable probe/data copies. All final model games pin planner/probe source `4dfcabaaa6ab83046d49f6b4607e12bdb9c7a20f`; native `run.build_sha` is `374adbdabc808a1fa57b320556449e3a0cadf166`. Probe SHA-256 `2bcd6d1d62fb814671adf02f8dc4f8a43a34622eb8e157eb662fc1958a8db6af`; data manifest `bdedd00aa3760e2d2243109e978c268c9e85769e82128971bc8774b2a94cf8e2`. Per-game commands, model identity, source/runtime manifests and receipts are retained with the results. Admission/5-second samples recorded at most two games, one subscription-model caller, and at least **3.60 GiB** free+inactive+speculative memory proxy against the 2 GiB reserve.

Every game completed and won before the deadline. Times are simulated minutes. R/H are surviving refineries/harvesters. Military built/lost and exchange values are replacement credits, not unit counts or paid invoices. Exchange uses all physically lost assets, including actual harvester/building deaths; delivery departures are excluded. Kills are credited unit kills; building kills and damage by attacker type remain in each report/score. Idle is weighted native producer idle/exposure, not a measure of funded productive utilization: an unfunded nonempty queue can still appear non-idle. Calls count real CLI attempts, including corrections; token totals include all available attempt usage.

| Game | Win/time m | Income/min | R/H | Army built/lost | Kills | Value killed/lost (ratio) | Idle % | Calls | Tokens |
|---|---|---|---|---|---|---|---|---|---|
| control-seed42-rep1 | won 18.18 | 972.6 | 8/8 | 10900/2930 | 72 | 13180/3230 (4.08) | 56.4 | 0 | — |
| control-seed42-rep2 | won 18.18 | 972.6 | 8/8 | 10900/2930 | 72 | 13180/3230 (4.08) | 56.4 | 0 | — |
| control-seed43-rep1 | won 19.11 | 1022.9 | 8/8 | 11400/3390 | 74 | 13690/3690 (3.71) | 58.3 | 0 | — |
| control-seed43-rep2 | won 19.11 | 1022.9 | 8/8 | 11400/3390 | 74 | 13690/3690 (3.71) | 58.3 | 0 | — |
| off-seed42-rep1 | won 17.88 | 870.3 | 10/10 | 10600/3260 | 71 | 13220/3260 (4.06) | 13.1 | 61 | 442,801 |
| off-seed42-rep2 | won 16.32 | 1044.2 | 14/12 | 11000/1200 | 76 | 14060/1800 (7.81) | 22.4 | 71 | 506,025 |
| off-seed43-rep1 | won 16.39 | 836.2 | 9/8 | 10000/1800 | 70 | 12350/2100 (5.88) | 22.6 | 50 | 338,737 |
| off-seed43-rep2 | won 17.17 | 842.4 | 8/8 | 9800/2500 | 66 | 12580/2800 (4.49) | 28.9 | 61 | 420,401 |
| on-seed42-rep1 | won 17.85 | 851.0 | 8/8 | 11000/3480 | 66 | 12410/4180 (2.97) | 17.8 | 68 | 457,607 |
| on-seed42-rep2 | won 16.79 | 939.1 | 9/9 | 10200/2530 | 70 | 12330/3430 (3.59) | 33.9 | 62 | 409,463 |
| on-seed43-rep1 | won 16.84 | 1035.6 | 11/10 | 12000/730 | 69 | 12500/1030 (12.14) | 33.1 | 61 | 415,787 |
| on-seed43-rep2 | won 18.21 | 791.5 | 8/8 | 8800/3730 | 74 | 13020/4330 (3.01) | 45.9 | 68 | 436,887 |


### Unit production and real losses

Counts are actual factory/import births and physical losses. Starting/free reinforcement troops may be lost without being factory-built. Free refinery harvesters are additions, not paid builds; real deaths still count.

| Game | Quad built/lost | Tank built/lost | Trooper built/lost | Soldier built/lost | Paid Harvester built / all Harvester lost |
|---|---|---|---|---|---|
| control-seed42-rep1 | 26/6 | 19/4 | 0/5 | 0/1 | 1/1 |
| control-seed42-rep2 | 26/6 | 19/4 | 0/5 | 0/1 | 1/1 |
| control-seed43-rep1 | 27/7 | 20/5 | 0/4 | 0/3 | 1/1 |
| control-seed43-rep2 | 27/7 | 20/5 | 0/4 | 0/3 | 1/1 |
| off-seed42-rep1 | 29/8 | 16/3 | 0/7 | 0/2 | 0/0 |
| off-seed42-rep2 | 55/4 | 0/0 | 0/4 | 0/0 | 0/2 |
| off-seed43-rep1 | 50/6 | 0/0 | 0/6 | 0/0 | 0/1 |
| off-seed43-rep2 | 28/8 | 14/1 | 0/6 | 0/0 | 1/1 |
| on-seed42-rep1 | 28/9 | 18/2 | 0/9 | 0/6 | 0/1 |
| on-seed42-rep2 | 33/4 | 12/3 | 0/8 | 0/1 | 1/1 |
| on-seed43-rep1 | 33/2 | 18/1 | 0/0 | 0/1 | 0/1 |
| on-seed43-rep2 | 14/5 | 20/7 | 0/6 | 0/1 | 2/2 |

The measured games actually exercised **8–14 free refinery harvesters and 9–15 departing delivery Carryalls per game**. Paid harvester IDs are separated from their ordinary `added` observations before identifying free additions. No departure is counted as a combat loss or free addition as a factory build. Both model arms used finite standing execution: ON **218**, OFF **228** automatic native orders.

Across seeds, ON won 4/4 at mean **17.42 min**, OFF 4/4 at **16.94 min**, native control 4/4 at **18.65 min**. ON averaged **429,936** tokens and **64.75** CLI calls versus OFF **426,991** and **60.75**. Thus this small run does **not** show a tactical advantage from the report: ON was about 29 simulated seconds slower and used about 0.7% more total tokens despite smaller prompts. Native control’s large empty-queue idle percentage is not evidence it is weak; it also won deterministically.

### Prompt bytes

Same-state legacy versus report/compact UTF-8 byte lengths, before provider framing; each game row is its decision mean. The final row is weighted over all **257 ON decisions** (259 CLI attempts).

| Game | State JSON before → after | Full prompt before → after | Report |
|---|---|---|---|
| on-seed42-rep1 | 14906 → 12006 | 22697 → 21304 | 1968 |
| on-seed42-rep2 | 14647 → 11798 | 22411 → 20914 | 1811 |
| on-seed43-rep1 | 15303 → 12470 | 23038 → 21558 | 1805 |
| on-seed43-rep2 | 14173 → 11321 | 21917 → 20465 | 1834 |
| All ON decisions | 14749 → 11890 | 22508 → 21055 | 1857 |

The state projection saves **19.4%** and full prompt **6.5%**; the report itself is 970–2,507 bytes. The latest projection additionally removes redundant native `army[].lost` columns (mean **26 bytes** in these recorded decisions) so House delivery-departure counters cannot contradict the corrected loss report. This last raw-column cleanup was measured on recorded states, not rerun as a new stochastic treatment.

## Latest observer revision: bounded history, identical game/report

The first complete ON seed-42 game exposed 8,017 repeated automatic repair-stop observations. Private `StructureBase` callbacks now record only the first native cash stop and actual full-health completion of an agent-requested repair goal; ordinary automatic toggles are not an unbounded audit stream. No native repair rule, cash debit, automatic-repair behavior or command changes. The latest code is `540f6b16d2816c451bd028357b9c546e60cffbba`; private probe SHA-256 `c03c4d6bbdeaf309752998113ffa13e873a8bfabf85af5b1669b68b680db5697`.

All **four ON games** were replayed through this real private probe with their captured native orders and advances, **zero additional model calls**. Every native digest/turn/cycle checkpoint matched (**687 checkpoints**) and every report supplied to a model was byte-identical (**257 reports**). Both full-length native controls were also replayed: **292 checkpoints and 242 report texts** matched. These are deterministic verification replays, not extra independent model samples.

For ON seed42 rep1, native repair events fell **8,019 → 3**, and final canonical native-state JSON **1,715,754 → 31,927 bytes** (98.1% smaller), with the same **1,070.992s win** and digest. Reports already excluded this redundant raw history, so the model-visible management text did not change. Latest native `none` digests remain seed42 **17728272534559955891**, seed43 **614377630628176300**, matching both repeated frozen controls and the pre-feature reference. The complete native acceptance additionally matches `none` against the ordinary uninstrumented probe.

Two real model identity typos in ON seed43 rep2 were corrected by the single existing bounded format-correction round, against the same paused native state. There were 66 decisions/68 CLI attempts; both invalid attempts’ token usage is included. No invalid reply submitted native orders or advanced the game. The final matrix has no infrastructure/protocol aborts.

## Preserved pilot and limits

The earlier `b335fa42` pilot is kept separately at the output root: six completed model games (one report-ON timeout), one identity-protocol abort, and one not-admitted cell. The abort was a one-character game-ID typo, not a tactical loss; no invalid native command or extra advance occurred. `pilot-identity-abort-proof.json` retains its failed attempt/usage. Those partial results are **not pooled** with the complete frozen matrix after correction/observation changes.

This is two stochastic model runs per seed/treatment, not statistical evidence of superiority or a broad balance benchmark. Fog withholding has focused delta tests; full fair-fog competitive qualification, other maps/mods/platforms, city rules, fighter commands, release/install and AWS capacity are unverified/not exercised. The fighter preset is deliberately not built. Fighting measurements remain controller-independent. No public push.

## Readable files and one real turn

Node-local evidence: `/Users/stefan/Documents/projects/outputs/agent-seat-report-20261203/`. `final/` holds all twelve `report.md` files (one section for every loop decision plus one end-of-game summary), raw scores/receipts, `results-table.{md,json}`, `acceptance-summary.json`, commands/provenance and memory samples. `native-r6.log` and `native-r6/` hold acceptance; `replay-*` holds latest-probe verification digests/reports. Keep these requested readable reports and compact scores; raw traces are node-local, not a public artifact.

The following is verbatim from ON seed42 rep2, native turn 96, also matched by latest-probe replay. Here `n/a` means no completed trip in this short period; it is not an invented trip estimate.

```text
## Turn 96 — 13:02; period 1.5s; 6:57 to deadline; running
Economy: income 24 (937/min; previous 815, 384, 938; game 774/min; total 10101). Spent economy/military/buildings 20/0/0 (total 229/5461/6703); credits 8.
Refineries 9: +0/-0 (total +9/-0); Harvesters 8: +0/-0 (total +9/-1). Harvester trips 0, mean n/as (total 16, mean 186s).
Orders: #149 queue Harvester: in progress 5%, ETA 29s (if continuously funded)
Const Yard #69: native 0, plan 0 remaining; idle 1.5s (total 199.1s); idle.
Light Fctry #94: native 0, plan 0 remaining; idle 1.5s (total 307.9s); idle.
Heavy Fctry #149: native 1, plan 0 remaining; idle 0.0s (total 0.0s); 5%, ETA 29s (if continuously funded).
Goals from last notes: Reserve next 300 income for replacement harvester via Heavy Factory; current bank 4, delivered income 938/min. Keep other producers idle until funded. Heavy Factory already repairing. After harvester accepted, fund finite tanks and quads; no further refineries before fleet reaches nine. 419s remain.
Goal refineries >= 9: 9 (met).
Goal harvesters >= 9: 8 (not yet met).
Goal army_value_built >= 6500: 5300 (not yet met).
Measured progress: refineries 9→9, harvesters 8→8, army built +0; qualitative notes are not assumed completed.
Fighting: Harvester built/lost 0/0 (total 0/1)
Quad built/lost 0/1 (total 19/1)
Tank built/lost 0/0 (total 5/0)
Soldier kills 0 (total 0), building kills 0 (total 0), damage 0 HP/0 credits (total 23 HP/51 credits)
Quad kills 0 (total 11), building kills 0 (total 0), damage 7 HP/16 credits (total 1104 HP/1970 credits)
Tank kills 1 (total 5), building kills 0 (total 0), damage 19 HP/42 credits (total 350 HP/641 credits)
Value killed/lost 100/200 (total 2180/1100); exchange 0.50 (total 1.98).
Buildings lost 0 (total 1); loss locations: Quad at 35,16 x1.
Army replacement value 7330 vs 7530 (-200).
QuantBot attacking (24 units on hunt), posture offensive: launched; check age 18s, next check 42s.
Kills/value/damage are native credited hostile hits; damage credits exclude kill bonuses.
```
