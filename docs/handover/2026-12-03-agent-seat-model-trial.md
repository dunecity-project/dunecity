# Agent-seat model trial — 2026-12-03

## Decision

**Recommended tested harness/model: OMP `openai-codex/gpt-6.1-sol`.** For strength, the tested finite-standing-plan/low-effort/60-second configuration won in **18.81 game minutes**, with **8 refineries,8 harvesters,769/min,10800 army built and12.3% queue-empty producer exposure**. Plain QuantBot still won sooner: **18.18 minutes,973/min,8/8,10900 built**. These are exploratory single-game configurations, not evidence that the agent beats QuantBot or every configured model.

The combined high-thinking/30-second/idle-only finite plan also won, in19.57 minutes, using only **8 model calls /51770 reported tokens**,47 accepted automatic orders and7.1% idle exposure. It was slower than low60 standing; it is a lower-call option, not the strength winner. The corrected direct Sol game reached1027/min and12/12, but won later at19.68 minutes. Optimize the objective, not income or a full queue alone.

Current recall is **not a proven stronger default**: seed42 regressed from a win to timeout; seed43 improved win time by95.44s but reduced income and army. Learning was tested separately on frozen direct60 inputs, **not on the later standing configurations**.

## Acceptance and evidence

| Requirement | Observed result |
|---|---|
| Complete Sonnet,Opus,Astra comparison | All completed20-minute games retained; all timed out. Original Opus prose/JSON abort retained separately; full rerun completed. |
| Explain horizon/objective and under-building | Native deadline/remaining/objective plus delivered-income reference; explicit spare-bay,free-harvester,cap0,site,health and funding semantics. Sol grew from177/min1/2 to1027/min12/12 in the correction bundle. |
| Add six state groups in the requested order | Cumulative details0–6 measured below; own-house/visible-hit scopes and fog threshold withholding. City demand additionally exposed positive values in a city-mode probe; no zoning benefit demonstrated. |
| Reference opening in play memory | Exact building completions,accepted upgrade order times,per-minute unit mix and current measured harvester exposure stored synchronously in `dunecity-play`. |
| Separate learning test,42 then43 | Both OFF/ON pairs completed with source/prompt/knowledge frozen; all four lesson writes completed. Negative and positive outcomes retained. |
| A/B/C/D and combine winners | Separate same-seed arms below; native repeat and automatic production activated. Full-ten Sol standing/combined reruns completed after fixing lost wakes and using compact counts. |
| Portable play skill and handover | Skill source committed/validated locally; not pushed/deployed. This file is the feature handover. |

Evidence root: `/Users/stefan/Documents/projects/outputs/agent-seat-model-trial-20261202/`.
`seat-trial-final-tables.json` retains full scorecards,including input/output/cache token fields and per-producer idle exposure; `standing-count-activation.json` retains actual plan/automatic-order counts. Raw `turns.jsonl`,`model-turns.jsonl`,provider envelopes and per-game source/concurrency manifests stay node-local.

## Setup and metric semantics

- Main comparison/strategy cases: vanilla,campaign-balance level4,seed42,fogOFF,1500 credits,hard QuantBot partner,authored campaign opponents,20 simulated minutes. Army/harvester movement and defence remain native QuantBot; the agent chooses construction,queues,upgrades/research and explicit plans. No scripted fallback after model failure.
- The simulation pauses during model thinking. Latency includes CLI/provider work and bounded format correction; it is wall time,not simulation idle time. Identical game seed does not fix model sampling. Initial comparison was serial; later arms reached4 simultaneous Mini games,corrected-model games2,learning games1,and final standing games2. Every later game records its actual peak.
- `income/min` is cumulative delivered spice plus received city tax divided by elapsed game minutes,not bank balance or storage/bay capacity. `R/H` means final refinery/harvester counts. Military paid is actual debited production,not queued promises.
- Army built/lost are cumulative military replacement-credit values. Built excludes starting units; lost can include them. The learning table also reports native surviving replacement value. Per-type House production/loss counters are not all spawns/paid combat deaths: free refinery harvesters are not factory-built units; delivery Carryalls can increment loss counters on departure.
- Idle is native-cycle,left-endpoint **empty queue and no upgrade**,summed over available owned producers,including the construction yard. It is **not funded productive utilization**: unfunded queues can look busy. Stefan's reported85% baseline has no established matching denominator here; the matched Sonnet baseline below is25.0%,fresh direct Sol17.6%. Do not present85→7 as an isolated causal result.
- Provider token reports include their reported cache categories; they are not invoices. None/control has no model calls or token usage. We used configured subscription routes,no paid/API-key fallback. Capacity/CLI failures are not strategic defeats.
- Preparation/native acceptance used the workspace wrapper. Long model games after immutable preparation used read-only copied probe/data outside the project mutex,with separate results/profile directories. Sampled available-memory proxy stayed at least3.56GiB in the4-game matrix,3.90GiB in the clean study,and4.02GiB in the final2-game study; the interactive reserve was2GiB. AWS stayed stopped/heldOFF.

## Initial full comparison

The four agent pairs shared the original cached recall input; this is not the later recall-OFF experiment. None/control's80 turns are native advances,not model calls. Opus's completed rerun follows the bounded strict-JSON format-correction fix. Old OMP customization isolation was not independently qualified; the later clean cohort explicitly disabled extensions/context/rules/skills. No implicit-memory leak was established.
| Harness/model or arm | Turns | Latency mean/p95 s | Tokens | Rejected | Idle s/% | Income/min | R/H | Military paid | Army built/lost | Outcome/time |
|---|---|---|---|---|---|---|---|---|---|---|
| QuantBot hard control | 80 | 0.00/0.00 | — | 0 | 1284/56.4% | 972.6 | 8/8 | 11075.3 | 10900/2930 | won 18.18m |
| OMP Sol6.1 | 33 | 4.61/7.51 | 198,759 | 0 | 1775/60.9% | 177.3 | 1/2 | 1842.1 | 1700/100 | time_limit 20.00m |
| Claude Code Sonnet5.5 | 39 | 4.82/6.58 | 392,900 | 3 | 2021/68.0% | 338.2 | 2/5 | 3401.2 | 3400/200 | time_limit 20.00m |
| OMP Opus5.5 (completed rerun) | 38 | 3.52/6.09 | 391,650 | 0 | 1246/40.1% | 265.4 | 3/5 | 2375.1 | 2300/200 | time_limit 20.00m |
| OMP Astra6 | 39 | 6.69/9.36 | 234,627 | 1 | 1704/59.3% | 211.8 | 1/3 | 2515.7 | 2400/500 | time_limit 20.00m |

Sonnet had the strongest initial measured economy,not a win. Sol's notes treated a lightly occupied bay as reason not to add a refinery,delayed its second harvester until611.7s,and later said “Two harvesters and ample power suffice.” Sonnet treated cap0 as no permitted units and distrusted already-native-validated sand sites. Astra bought expensive heavy-factory access before sufficient earning fleet. These were decision/state-interpretation failures,not slow model execution.

## Correction bundle and before/after

All figures are observations,not isolated per-edit causal estimates. Source,prompt,model sampling and some cadence/recall conditions changed between cohorts; the ordered state experiment below is the narrower ablation.

| Change / diagnostic | Before | After / measured effect |
|---|---|---|
| Horizon/objective,total delivered-income reference,spare-bay warning,free refinery harvester,cap0 and legal-site semantics | Initial Sol177/min,1R/2H,1700 built,timeout | Corrected direct Sol1027/min,12/12,13900 built,win1180.8s. It explicitly stopped late income investment when repayment time ran out. |
| Core guidance without extra groups | Sonnet baseline prompt/detail0:371/min,3/4,800 built,timeout | Tuned core/detail0:338/min,3/3,5600 built,timeout. Military improved while income fell; not every metric improved. |
| Correct a false production “power” bottleneck; explain producer health/funding; name unit types/loss scope; isolate OMP customizations | Earlier full-state Sol741/min,8/6,9600 built,timeout,6 Windtraps (300/280 power) | Corrected direct Sol1027/min,12/12,13900 built,win,1 Windtrap. This is a bundle,not a power-only randomized arm. |
| Actual engine production semantics | Old observer said power-blocked while native repeat built2 Quads/400 value under a power deficit | Old-observer negative receipt fails; corrected native fixture passes with `built_under_power_deficit:true`. Engine progress depends on health/speed limit,funding,cap/hold,not power. No production formula was changed. |
| Preserve model wakes across automatic batches | Real Sonnet combined game: factory born319.984s,rejected automatic refinery333.36s; no model call after166.08s,0 army at timeout | Rejected/unhandled/blocked-producer regression streams previously ran to1200s; now return a fresh native turn within1s. An all-mode urgent event previously delayed10→120s; now within1s. One native batch per turn remains enforced. |
| Compact finite counts,not redundant output | OMP falsely detected a loop in ten identical25-character queue objects and aborted both literal-ten games after internal retries | Compact `count` preserves exact ordered intent; both full reruns won. Low60:18 full-ten plans,65 accepted automatic commands; combined:6 full-ten plans,47 accepted commands. No native repeat in these arms,no count leaked to native orders. |

House type27 is Carryall. A free harvester delivery creates a temporary Carryall which can leave/destroy itself; multiplying its House loss counter by800 is not paid battle loss. The new type names and scope prevent that interpretation. The original control military loss is2930,not the erroneous2800 from an earlier retained prose summary; an explicit correction and later reference versions were stored.

## Ordered state additions

Same Sonnet model,seed42,memoryOFF,tuned guidance; cumulative details0–6. Groups0–2 ran serially; later cases had peak4 concurrency,so latency is not a clean data-size effect. Byte increments are same-state projections within each case,not subtraction between different trajectories. Native audit state remains complete even when the model projection omits a group.

1. Commander readiness,last check/decision/hold reason: current own military and timestamped observations,not an optimal force target. Enemy-derived threshold/reasons are withheld under fog.
2. Production lanes,backlog/funding/cap/hold and producer exposure; policy capacity targets are labelled hints,not native prerequisites. The incorrect power diagnostic was subsequently removed.
3. Own per-type factory-built/House-lost and credited visible-target damage,hits,kills,with recent window and totals. Later names/loss scope clarify logistics/starting units.
4. Actual unload-to-unload harvester trip mean/min/max/completed/open/censored observations plus refinery bay occupancy/unloading. Empty bays are not income.
5. Controlled-house city residential/commercial/industrial demand and civic permissions.
6. Native construction-plan block reason and elapsed blocked time.
| Detail added cumulatively | Income/min | R/H | Army built | Outcome/time | Mean model-state bytes | Same-state added bytes |
|---|---|---|---|---|---|---|
| 0 | 338.1 | 3/3 | 5600 | time_limit 20.00m | 8189 | — |
| 1 | 700.6 | 6/6 | 9000 | won 19.56m | 9846 | 320.8 |
| 2 | 470.0 | 4/3 | 6800 | time_limit 20.00m | 10010 | 764.2 |
| 3 | 730.7 | 7/6 | 10200 | time_limit 20.00m | 11770 | 784.2 |
| 4 | 546.2 | 5/5 | 6800 | won 19.88m | 11776 | 692.0 |
| 5 | 575.5 | 5/5 | 8000 | won 19.67m | 11760 | 0.0 |
| 6 | 563.1 | 6/6 | 8200 | time_limit 20.00m | 12064 | 2.5 |

Activation was real but benefit was not monotone: cumulative cases observed781–1786 credited hits,17–24 completed trips,and up to8 blocked-plan states. The control observed1361 credited hits and27 completed trips. Detail5 adds **zero bytes in vanilla**; its different outcome cannot be attributed to city data.

Supplemental6-minute city-mode OFF/ON cases exposed initialized demand in18/22 states (final R1728/C1500/I1500,civic mask0,population80),but built **no zones**. Income was295.6 vs178.4/min,2/2 in both; this is not evidence of city-strategy benefit. A2-minute fog probe checked11 fogged states: readiness threshold/check cycle were null and hidden-derived reasons were filtered. This is bounded withholding evidence,**not complete fair-fog qualification**.

## Separate A/B/C/D arms and combination

The following matrix used the same seed/source epoch and recallOFF (native repeat probe `eee6c138…`,planner `beef716…`). Sonnet was tried first because it led the initial economy comparison. Native queues already permit multiple items/batch (64-order limit); the new `repeat` exposes existing repeat production with owned builder,item and boolean enabled. Disabling repeat does not cancel queued work.
| Arm | Model turns | Income/min | R/H | Idle % | Army built/lost | Outcome |
|---|---|---|---|---|---|---|
| Sonnet baseline60 | 75 | 497.1 | 4/4 | 25.0 | 7200/4700 | time_limit |
| A: Sonnet deep60 | 31 | 336.2 | 2/4 | 26.1 | 4100/100 | time_limit |
| B: Sonnet30 + idle wakes | 63 | 580.0 | 6/5 | 23.0 | 7000/1160 | time_limit |
| B: Sonnet120 + idle wakes | 61 | 544.5 | 5/5 | 29.9 | 7800/4420 | time_limit |
| B: Sonnet30 idle-only | 16 | 614.8 | 7/6 | 30.5 | 8200/3790 | time_limit |
| C: Sonnet high60 /300s budget | 76 | 695.8 | 6/6 | 24.4 | 10000/6010 | time_limit |
| D: Sonnet standing60 (short plans) | 55 | 527.7 | 6/6 | 19.9 | 5200/2660 | time_limit |
| Sol direct60 model swap | 82 | 741.1 | 8/6 | 21.5 | 9600/5810 | time_limit |
| Opus direct60 model swap | 72 | 626.9 | 6/5 | 25.1 | 7100/5280 | time_limit |
| Astra direct60 model swap (ABORT) | 5 | 6.0 | 1/1 | 0.0 | 0/0 | ended (49.952s, capacity) |

- **A queue depth:** max native depth4 vs baseline3; both activated2 repeat orders. Deeper/unfunded work did not improve this sample's income or army. It is not evidence that “busy” means productive.
- **B cadence:** timer30/60/120 used matching minimum intervals and immediate idle wakes. Idle-only removed periodic calls. All these Sonnet samples timed out; idle-only improved economy with16 calls but does not guarantee revisiting a deliberately empty unchanged producer.
- **C thinking:** high thinking reported19201 thinking tokens vs4383 at baseline (4.38×),mean latency6.03 vs4.25s,p95 11.23 vs6.83s. Income rose497→696 and army7200→10000,still timeout. A300s cap was not approached; this was actual extra reasoning,not merely a larger unused timeout.
- **D original standing arm:** automatic production activated (14 accepted commands between decisions),but Sonnet supplied only1–5-item plans,not full ten. Thus that sample alone did not qualify the requested full depth. Later Sol full-ten results below do.
- Model swap: old full-state Sol741/min beat Sonnet497/min and Opus627/min on economy,still no win. Astra's49.952s partial game is an infrastructure abort,not a comparable20-minute result.

Original combinations were not additive: Sonnet high+standing+idle-only gave3 calls,84.0% idle,388/min,3/3,0 built and timeout; Sol's transfer gave11 calls,30.8% idle,625/min,6/6,8100 built and timeout. The lost-wake defect above invalidates treating the Sonnet collapse as a pure strategy result. Literal-ten Sol reruns after the first wake fix then hit the OMP text-repetition false positive; partial metrics are retained but not ranked.

### Corrected source: direct versus full-ten standing and combined winners

Native observer52c1924,isolated models and all6 groups. Corrected direct games used the frozen R12 loop; later standing games used1a79552c (finite counts/all due wakes). Direct60 inputs are not the standing prompt. All are recallOFF.
| Harness/model or arm | Turns | Latency mean/p95 s | Tokens | Rejected | Idle s/% | Income/min | R/H | Military paid | Army built/lost | Outcome/time |
|---|---|---|---|---|---|---|---|---|---|---|
| Corrected Sonnet / direct60 | 70 | 4.41/6.55 | 649,577 | 3 | 841/28.2% | 440.2 | 5/3 | 5923.2 | 5600/4120 | time_limit 20.00m |
| Corrected Sol / direct60 | 86 | 5.27/10.12 | 574,552 | 1 | 461/17.6% | 1027.0 | 12/12 | 13972.4 | 13900/4960 | won 19.68m |
| Sol / standing10, high,30s idle-only | 8 | 18.79/36.60 | 51,770 | 1 | 202/7.1% | 637.7 | 6/6 | 9380.7 | 9200/4060 | won 19.57m |
| Sol / standing10, low,60s | 60 | 5.37/9.98 | 385,618 | 1 | 300/12.3% | 769.2 | 8/8 | 11067.9 | 10800/4660 | won 18.81m |

Low60 standing accepted64 automatic commands between model decisions plus1 at a decision,18 full-ten plans,56 unit queue commands and multiple actual completed units. Combined accepted46 between plus1 at a decision,6 full-ten plans and42 unit queue commands. Counts are only private shorthand; all native queue commands still mean one explicit chosen unit. Actual command receipts reported zero leaked count fields and zero repeat orders in these standing arms.

Compared with corrected direct Sol,the low60 standing sample cut calls86→60,tokens574552→385618,idle17.6→12.3%,and win time1180.8→1128.496s; income fell1027→769 and army13900→10800. The combined8-call sample saved more calls/tokens but won later1173.92s. Neither matched control1091.088s. No zero-idle or statistical-superiority claim is made.

Recommended tested configuration flags:

```text
--engine omp --model openai-codex/gpt-6.1-sol
--minutes 20 --seed 42 --mod vanilla --level 4
--strategy standing --plan-refresh-turns 5
--seconds 60 --min-decision-seconds 60 --wake-policy all
--effort low --agent-timeout 120 --observation-detail 6
```

Prepare once through the workspace wrapper,then supply the immutable copied `--prebuilt-probe`/build/data and a fresh results/profile directory **outside** that mutex. Per-game `trial-command.json` files preserve complete actual commands; reconstruct a new leased scratch if the old one has been reclaimed. Keep lesson writes explicit; recall isOFF unless its hook is supplied.

## Mined control reference opening

Control game `ec52e878eb364dc1ab56117394d119c6`. Times below are completions except explicitly labelled upgrade **orders**. Minute intervals are half-open; no fixed coordinates or stale object IDs should be copied into another game. Eight refineries were complete by452.8s (7:32.8),Light Factory396.8s,Outpost539.2s,Heavy Factory598.4s. Each refinery supplies a free harvester in this vanilla setup; the paid harvester in minute17 replaced a loss.
| Elapsed minute interval | Completed buildings / upgrade orders | Factory units completed |
|---|---|---|
| 0:00–1:00 | Windtrap @12.8s; Refinery @35.2s; Refinery @57.6s | — |
| 1:00–2:00 | — | — |
| 2:00–3:00 | Refinery @164.8s | — |
| 3:00–4:00 | Refinery @193.6s | — |
| 4:00–5:00 | — | — |
| 5:00–6:00 | Refinery @329.6s; Refinery @352.0s | — |
| 6:00–7:00 | Light Fctry @396.8s; Yard upgrade ordered @398.4s (200) | — |
| 7:00–8:00 | Refinery @430.4s; Refinery @452.8s | — |
| 8:00–9:00 | Outpost @539.2s | — |
| 9:00–10:00 | Heavy Fctry @598.4s | 2 Quad |
| 10:00–11:00 | Wall @651.2s; Heavy Factory upgrade ordered @600s (300) | 3 Quad, 2 Tank |
| 11:00–12:00 | — | 4 Tank |
| 12:00–13:00 | — | 3 Quad, 1 Tank |
| 13:00–14:00 | — | 2 Tank, 2 Quad |
| 14:00–15:00 | Wall @864.0s | 4 Quad, 3 Tank |
| 15:00–16:00 | — | 5 Quad, 3 Tank |
| 16:00–17:00 | — | 5 Quad, 2 Tank |
| 17:00–18:00 | — | 2 Quad, 2 Tank, 1 Harvester |
| 18:00–19:00 | — | — |

Final built mix was26 Quads +19 Tanks =10900 military replacement value,not all-Quad production. The full control was reobserved from the corrected immutable probe and matched the original complete game-state digest exactly. Native owned-harvester exposure was6692.944s and delivered spice per owned-harvester-minute158.552. Dividing973 by FINAL8 gives121.57/min,which has a different denominator and must not be compared as if it were exposure-normalized efficiency.

Reference document: `agent-seat-control-opening:ec52e878eb364dc1ab56117394d119c6` in bank `dunecity-play`; latest full retention receipt `control-opening-v4-memory-receipt.json`. `control-opening-all-items.json`,`control-opening-minute-end.json` and `control-reobserved/reference-proof.json` retain exact evidence. The reference is one measured opening,not a universal count cap or a rule.

## Frozen learning test,kept separate from tuning

Best tested corrected direct model was selected objective-first (win/faster win,otherwise income/army): OMP Sol. Frozen R12 loop hash `86329eb788d87cbc28ebad726af0d36e4dd10c118dc1b6f05a3eb4ed18f9340a`,native observer52c/core970,low effort,direct60/all wakes,all6 groups,same20-minute setup. Both seed snapshots were frozen **before either pair wrote lessons**. OMP disabled extensions/context/rules/skills and tools/session reuse; Claude's separate comparison used safe mode/empty strict MCP. The early unqualified OMP pilot is excluded.

Both recall payloads contained8 real records,roughly5 distinct facts because control and under-building facts were duplicated. They included the control building timeline,placement rule,and former under-building observations. They did **not** contain Quad/Tank mix,upgrades or power-correction text,despite those being retained elsewhere. This tests the current retrieval treatment,not maximal possible memory quality.
| Seed | Recall | Income/min | R/H | Army built/lost | Surviving army value | Idle % | Model turns | Outcome/time |
|---|---|---|---|---|---|---|---|---|
| 42 | OFF | 912.9 | 9/9 | 11200/3060 | 10400 | 22.2 | 85 | won 19.00m |
| 42 | ON | 868.5 | 8/8 | 11900/4210 | 10100 | 27.3 | 106 | time_limit 20.00m |
| 43 | OFF | 977.6 | 12/10 | 12800/2360 | 12730 | 31.8 | 89 | won 18.78m |
| 43 | ON | 915.2 | 10/9 | 10600/3190 | 9700 | 31.1 | 71 | won 17.19m |

Seed42: ON reduced income912.9→868.5 (-4.9%),R/H9/9→8/8,and changed a1139.824s win to timeout,despite11200→11900 built. Seed43: ON won95.44s sooner (1126.96→1031.52),while income977.6→915.2,R/H12/10→10/9,built12800→10600 and surviving value12730→9700 fell. OFF won2/2,ON1/2; two pairs are not a statistical reliability estimate. Recalled quantity8 is not proof it is sufficient at a different timing.

This is external episodic recall,not model-weight training. All four games completed synchronous lesson writes. `clean-study/results.json`,`recall-seed42.json`,`recall-seed43.json` and per-game manifests/lesson receipts preserve the frozen treatment. `learning-pairs-memory-receipt.json` records the final positive/negative synthesis in `dunecity-play`. Learning on the later standing winner was not tested.

## Ten-pair subscription smoke inventory

All passed ten real decision turns; bounded smoke endings are not competitive outcomes. These earlier before/after-prompt cases have different elapsed game times and some lack native idle counters,so do not rank their strength from this table. The configured-default Claude case did not report its actual game model; an auth check's Fable label is not proof of that game's model. Other pairs used explicit requested models.
| Pair (10 turns each) | Mean/p95 s | Reported tokens | Rejected | Income/min | R/H |
|---|---|---|---|---|---|
| omp / anthropic/claude-opus-5-5 | 11.21/20.86 | 88677 | 0 | 48.9 | 2/2 |
| omp / openai-codex/gpt-6.1-sol | 4.56/7.54 | 34326 | 0 | 109.2 | 1/1 |
| omp / openai-codex/gpt-6.1-terra | 10.46/15.19 | 54366 | 1 | 45.1 | 1/1 |
| omp / openai-codex/gpt-6-astra | 6.66/11.38 | 34102 | 0 | 19.4 | 1/1 |
| omp / openai-codex/gpt-6-luna | 4.14/6.99 | 33924 | 0 | 4.4 | 2/2 |
| codex / gpt-6-astra | 10.77/17.77 | 263813 | 0 | 82.0 | 2/2 |
| claude / configured default | 9.30/14.78 | 85127 | 1 | 18.7 | 2/2 |
| claude / claude-sonnet-5-5 | 4.67/7.43 | 57410 | 0 | 110.0 | 2/2 |
| claude / claude-haiku-5-5 | 6.26/7.81 | 62287 | 1 | 122.3 | 2/2 |
| command / gpt-6.1-sol | 18.63/24.92 | 33733 | 0 | 138.3 | 2/2 |

## Failures,scope and what is not verified

- Original Opus aborted at754.144s after24 completed decisions on prose before strict JSON. Failure evidence was retained; the bounded format-correction path retries once against the same paused native state,keeps both usage/latency receipts,and never submits duplicate orders. The completed rerun is the comparison result,not a relabelled abort.
- Astra's concurrent factor case returned `turn_rate_limit_exceeded`,capacity and556000ms retry-after at49.952s/5 completed calls. The original live-only rate monitor missed this fast terminal event; later collectors scan terminal outputs too and lowered admissions. No paid fallback or immediate blind retry was used. The earlier full Astra game remains valid.
- Both literal-ten Sol cases aborted at293.552/554.16s because OMP v19.4 mistook legitimate repeated JSON for a thinking loop and internally retried10 times. Empty stderr was not proof of health; errors were in streamed JSON. `report_issue` was filed. Compact finite counts completed both real reruns without weakening guards or inventing different choices.
- Source-freeze guards intentionally stopped coordinators between tuning epochs; completed games were kept. The old pilot finished before its coordinator was resumed/stopped by the guard. No active game was cancelled to obtain a mutex or change scheduling. Aborted/ended partial games are not scored as defeats,timeouts or20-minute strength samples.
- Single samples per arm,stochastic model outputs,shared provider/concurrency latency,source epochs and selection bias limit causal inference. Only four agent pairs had the initial full comparison; the other six have API smokes,not20-minute strength qualification.
- Full fair-fog play,unseen-target adversarial contrasts,two-agent fairness,Windows/Linux/browser/mobile,GUI gameplay,all campaign levels,broader maps,city zoning/tax strategy and repeated-seed confidence were not qualified. Seed43 changes the native game RNG on the same level4 map,not geography generalization. Full-ten standing/combined and recall-on-standing were not tested on43.
- Rich site/district/history query tools and broader mechanics were outside the six requested state additions. This is an opt-in,test-side POSIX seat,not a shipped network/UI feature. No retail game rule/default or production formula changed. No release/public push,AWS resumption or cross-platform qualification was performed.

## Source and memory handoff

- Native engine/build baseline: `970688410353d13007a7294f8785f607e9daf371`. Initial observer/tuning `ede154bdf7371c0415698aea17ecb4a9b8890816`; deadline/throughput observer `18a6c0c2f1f7aca6b50f4c507bf556aa0dfbf290`; repeat observer `eee6c1380c7bd41bb05031118a0b71f5ed613fee`; corrected power/names observer `52c192467c317fda625bd31c07f23901bfada2a2`.
- Latest planner/count/wake code **landed exactly**: `1a79552cbbff6815991f53a1d80c7861c60b9179`,parent `f0e4f4d473bdbd71e95f42d6ef0a8d016b449966`. Green03:02:02+1100; Integrator landed03:06:00.13 targeted loop regressions and complete native agent-seat acceptance passed (`loop-unit-r14.log`,`native-r14.log`). Old-negative receipts preserve the power and lost/urgent-wake failures. These are targeted checks,not broad CI/qualification.
- Final games pin native probe SHA256 `986b9794f8f4dea527b4a421bd16c1b87565b3a1ca7414e1d99b7d58831edd76`,data manifest SHA256 `f51446c844dded65ec36e5af08e5c71505cc617133b2497e72dca02394a8a3ac`; native observer52c and planner1a are recorded separately. `pinned-runtime-r12-manifest.json` plus each game's `trial-provenance.json` retain the distinction.
- Play skill authoring source: `/Users/stefan/Documents/projects/agent-skills/skills/dunecity-play/SKILL.md`,desktop/hermes profiles. Local commits `c53e676e64fb7134b6d956e7957f6950f414ac3d`,`c24cf6caba049fb2dbe1fe95f9edb9e9fa076cc7`,`622a78e5262bf3c29c0e4b1f3b4e15bc44f288f2`,latest **`cd2ed6f2c9f268665ff9befa58b684c2c853bc2c`**. Repository skill validation passed. Draft only: not pushed,deployed or verified in native skill discovery; installed conversations may cache older instructions.
- Gameplay retention used only Hindsight bank **`dunecity-play`**,MCP **`dunecity-play-memory`**. Final reference,trial and learning syntheses returned synchronous completed receipts (`control-opening-v4-memory-receipt.json`,`model-trial-memory-receipt.json`,`learning-pairs-memory-receipt.json`). Measurements remain hypotheses rather than new standing rules.
