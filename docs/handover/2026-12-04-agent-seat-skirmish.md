# Agent-seat skirmish and curated learning — 2026-12-04

Stefan: “run skirmish games and try different difficulty ais. get our llm to learn”.

## Experiment and acceptance

- Ordinary vanilla **Random Skirmish, 64×64, map seed 7301**, mirrored terrain, Medium base, no purchased starting army or city, tech 9, **3,000 starting credits per house** (the menu's default). This is not the former campaign level 4, an authored Easy opponent, a Fortress, or a 20,000-credit starting army. Native generation reports zero skipped starting placements. Each Medium base starts with a yard, Heavy/Light Factory, Repair Yard, Outpost, two refineries, Silo, three Windtraps, two ordinary and two Rocket Turrets. Free refinery harvesters arrive normally.
- Four games per difficulty and arm: Harkonnen at RNG seed 42 and Atreides at seed 43, each with both map-slot assignments. The controlled house's army/harvester commander and enemy are both Easy, Medium, Hard or Brutal as selected; plain QuantBot `none` is the matched build-choice control with the same human/controller arrangement. This counterbalances faction as well as geography; an individual Harkonnen–Atreides game is not a faction mirror. The earlier Harkonnen-only pilot is reported separately, not pooled.
- Native elimination or a **30-minute simulated cap**. The model is explicitly told to eliminate the opposing house; income, surviving army, and timeout are not wins. The campaign's 973/min reference is omitted from skirmish prompts. Simulation pauses during external model calls.
- The subscription engines are OMP `openai-codex/gpt-6.1-sol` and Claude Code `claude-haiku-5-5` / `claude-sonnet-5-5`. All use low effort, fog **OFF**, 60-second windows, all actionable native wakes, detail 6, management reports and standing plans. The only approved pay-per-use exception is direct MiniMax `MiniMax-M4`, `MiniMax-M3.1-Flash`, and legacy `MiniMax-M3`; it has one shared spend ledger, not a fallback. Legacy M3 does not honour the requested low reasoning effort. There is no fighter preset, scripted build fallback, model-weight training, public push, or game-rule change.
- Native probes and data are frozen copies, prepared under the workspace wrapper and played outside the project mutex. Sol games are serial; subscription requests share a start clock and active-request lock. The initial model-free control batch used up to twelve games with a minimum sampled available-memory proxy of 4.53 GiB. Subsequent batches were restricted to **five live probes total for this owner**, including controls, leaving three Mini queue slots for other work; already-running games drained without cancellation. The interactive memory reserve is 2 GiB. An explicitly authorised AWS exception ran two M4 proof games on one worker through the same Mini spend ledger; AwsSeat subsequently verified all three workers stopped and restored their holds/alarms.

| Requested property | Targeted evidence |
|---|---|
| Playbook support/dedup/contradiction/bounds | Nine deterministic tests PASS. Same-game evidence cannot confirm itself; exact case-folded duplicate text merges; distinct counts, order, negation, inequalities, faction and Unicode claims do not accidentally confirm one another; contradictions demote; UTF-8 text and evidence lists are bounded; frozen inputs exclude later reviews. |
| Loop and direct paid adapter | 19 loop regressions and nine MiniMax adapter tests PASS; format corrections retain both real charges, and transport failures do not replay orders or switch engines. |
| Shared owner admission | Four tests PASS: count native executables rather than CLI arguments, include pre-existing games, serialize startup through its first native snapshot, and defer an unstarted paid game without leaking transport descriptors. |
| Native authority, retries, standing execution, report/accounting | Current native acceptance PASS, including 15 report tests, using source `59b74fcb3390` and the pinned probe (`native-final-r2.log`, 45.89s including admission). Linux acceptance against the separately pinned native16ee runtime also passed. An earlier local attempt only exhausted its outer timeout waiting for an admission slot; it did not reach a failing native assertion. |
| `none` unchanged | Generated 64×64 Hard/Harkonnen seed42 at cycle3750: instrumented `none` and uninterrupted native scenario both **13019579244894892797**. The old/new private probes also match **16014153936171536384** on the distinct Penny128 custom-map 60-second fixture. These are not the same map/digest. |
| Start swaps are real, not an echoed flag | Native initial states swap Harkonnen `(13,13) ↔ (48,48)` on Random Skirmish and `(31,46) ↔ (38,18)` on Face Off, seed 42; opposite-house yard positions swap back exactly (`slot-swap-acceptance/proof.json`). |
| Atreides builder authority, not just a faction flag | Native one-minute fixture: foreign sale rejected; own refinery placed (2 → 3), own offered Trike produced (150 army value), QuantBot build orders 0 (`atreides-owned-commands-r2/proof.json`). |
| MCV-only starts are playable, not silently hampered | Both controlled houses deploy a real owned MCV (yards 0 → 1); foreign and stale IDs are rejected. QuantBot still moves the MCV; the agent makes the construction/deployment decision. The same fixture proves the old/new `none` world digests match. |

## Additional maps and anti-rush starts

All settings below are vanilla, with the same selected Hard or Brutal QuantBot commanding both armies. Generated map seeds are separate from simulation RNG seeds42/43. Generic two-player slots are tested with both controlled houses and both start assignments. Authored named-house positions cannot be independently swapped: those cells use Harkonnen/42 and Atreides/43 at their real authored positions, rather than reporting a no-op as another start. Authored credits, structures and units are not normalised to the generated-map defaults. No selected map declares a special city-mode requirement.

| Map | Kind | Harkonnen / Atreides starting credits | Simulated cap, min |
|---|---|---:|---:|
| Random64 seed7302 | Symmetric generated64 | 3000 / 3000 | 30 |
| Random128 seed8301 | Symmetric generated128 | 3000 / 3000 | 60 |
| Random64 seed8302 | Non-symmetric generated64 | 3000 / 3000 | 30 |
| 2P - 64x64 - Face Off | Shipped multiplayer | 1500 / 1500 | 30 |
| 2P - 64x64 - Duality | Shipped singleplayer | 1500 / 1500 | 30 |
| 2P - 64x64 - North vs. South | Shipped singleplayer | 1500 / 1500 | 30 |
| 2P - 32x128 - Canyon | Shipped singleplayer, long/narrow | 1500 / 1500 | 45 |
| 2P - 128x128 - Habbanya Crescent | Shipped singleplayer, fixed named houses | 12000 / 7500 | 60 |
| 2P - 128x128 - Sihaya Basin | Shipped singleplayer, fixed named houses | 11000 / 7000 | 60 |
| 2P - 128x128 - 1v1 - Habbanya-Penny | Shipped multiplayer, MCV and military start | 2000 / 2000 | 60 |
| 3P - 128x128 - Habbanya Narrows | Shipped singleplayer, fixed named houses | 11000 / 9500 | 60 |

Narrows is explicitly **controlled house team1 versus the other two QuantBots allied on team2**, using Harkonnen, Atreides and Ordos. It is not a claimed fair 1v1 or free-for-all. The other named-house maps also have unequal authored capital. The native map sweep has 76 matched controls; the separate anti-rush set has 32, all with completed post-game reviews (one review alone was recovered after the provider's advertised overload cooldown, without replaying its game).

The anti-rush set retains generated64/mapseed7301, symmetric terrain, tech9, city0 and **3000 credits each**, with a **45-minute cap**. The generator's army selector is an index, not a literal credit amount:

| Setup | Exact generator change | Initial military, each house |
|---|---|---|
| medium-army5000 | `base=medium,army=3` (5000 budget) | 10 Quad, 2 Siege Tank, 6 Tank |
| medium-army10000 | `base=medium,army=4` (10000 budget) | 2 Launcher, 20 Quad, 4 Siege Tank, 9 Tank |
| fortress-army0 | `base=fortress,army=0` | None |
| fortress-army10000 | `base=fortress,army=4` | The same 10000-budget army above |

Fortress starts with one Yard, Starport, Palace, Hi-Tech Factory, Repair Yard, Outpost, Light Factory and IX; **two Heavy Factories, three Refineries, three Silos, eight Windtraps, four Gun Turrets, eight Rocket Turrets**, and 38 or39 Walls depending on the actual slot. Initial harvester/delivery logistics are retained normally. Army-built accounting excludes the free starting army; army-lost accounting includes losses from both starting and subsequently produced units.

Symmetric terrain does **not** establish equal starting-army/base geometry. Completed native controls by start assignment are:

| Setup | Hard normal / swapped wins | Brutal normal / swapped wins |
|---|---:|---:|
| medium-army5000 | 1/2 / 1/2 | 1/2 / 2/2 |
| medium-army10000 | 1/2 / 1/2 | 1/2 / 1/2 |
| fortress-army0 | 0/2 / 2/2 | 1/2 / 1/2 |
| fortress-army10000 | 1/2 / 0/2 | 1/2 / 1/2 |

Hard Fortress0 has an observed strong position effect, so its single-slot outcomes are not an equal-start test. Hard medium-army5000 does not show the Sonnet pattern in plain controls: Sonnet's two normal wins/two swapped losses are not evidence that every builder loses the swapped side. All agent/control matrices retain both starts and matched faction/seed/slot comparisons; no generator rule was changed. Learning order is N,S,S,N with both houses in each half, and ON/OFF use the identical slot in each pair, so an easier late slot cannot masquerade as memory improvement. Evidence: `anti-rush/start-bias-controls.json`.


## Learning contract

After every measured game, a separate subscription-model review reads the score, a bounded trajectory sample from `report.md`, observed building births/first sightings, enemy composition and a two-minute delivered-income curve. It writes its actual analysis/usage and proposed concrete lessons beside that game's report. Native timestamps are observations, not invented enemy order times.

A deterministic updater maintains **one current general playbook and one per `(mod, map, enemy difficulty)`**, replacing stable document IDs in Hindsight bank `dunecity-play` through its existing `dunecity-play-memory` endpoint. Each lesson has a stable deduplicated key, date, supporting and contradicting game IDs. One game is one vote. A lesson stays **hypothesis** until at least two distinct games support it; any contradiction marks that same claim **demoted**, rather than appending its opposite. “Supported” means repeated observational support, not a causal proof.

Each book holds at most five lessons; rendered books are at most 3,200 UTF-8 bytes each and the combined next-game **playbook text** at most 6,500 bytes before JSON framing (not the whole state/report prompt). Full evidence IDs and whole claims are retained rather than chopped assertions. Raw memory recall is disabled. Learning ON gets curated text snapshotted before either game in a matched pair; OFF gets none. Both arms are reviewed only after their games, and a subsequent learning pair begins only after both prior reviews finish. Thus ON can learn from both previous-pair trajectories, never the current seed's completed OFF trajectory. This is explicitly a two-observation-per-round learning sequence, not isolated self-play training. Held-out games use a fixed post-training snapshot even while their reviews continue updating the current memory documents.

| Guarantee | Enforcement | Limit |
|---|---|---|
| Advice cannot issue native orders | Existing separate native ownership/validation and one batch per turn | Native acceptance is bounded, not formal verification. |
| No raw-record retrieval leakage | Loop selects only the two rendered curated books; rejects simultaneous raw recall hooks | Reviewer receives measured game evidence; decision model does not receive episodes. |
| Deduplicated current memory | Directory lock, atomic local replacement, stable Hindsight document IDs, synchronous completed write receipts | Interrupted memory writes stop the batch; no claim of crash-restart transactions across two remote documents. |
| Evidence-count integrity and demotion | Game-ID sets, update/dedup tests, contradicted status | Review model's causal interpretation remains a hypothesis. |
| Bounded external execution | Existing per-call timeout and native turn/deadline bounds | Thinking latency is wall time, not simulated idle time. |

## Difficulty and handicaps

Source audit finds no difficulty-linked starting-credit grant, price discount, build-speed multiplier or spice-income multiplier in ordinary custom skirmishes. `GameInitSettings::HouseInfo::spiceIncomeMultiplier` defaults to the explicit lobby factor; the loader copies it to `House`, and refinery unloading applies it. These games do not set a per-house override, so both use **1×**. Difficulty instead changes AI policies: aggression/attack thresholds, military budget, unit-count treatment and planned economy/fleet limits. Hard normally ignores the ordinary unit-count ceiling, as does Brutal without an explicit override; the selected same-difficulty commander retains those same house rules in the agent and control arms. On maps at most 64×64, the small-map configured harvester targets are deliberately not a custom-game hard ceiling; remaining spice and other ordinary limits still matter.

The seven-worker Brutal enemy cap, campaign helper caps, and campaign repair restrictions are guarded by campaign predicates and do not apply to these custom games. This does not assert that the agent's build policy is constrained by every soft QuantBot build target: replacing those decisions is the experimental treatment. Sources: `src/players/QuantBot.cpp` (custom budgets/configured fleet limits and unit caps), `src/players/QuantBotCampaign.cpp` (`harvesterCountCeiling`, `campaignPolicyApplies`), `src/players/QuantBotBuild.cpp` (`canAddRepairYard`), `include/GameInitSettings.h`, `src/INIMap/INIMapLoader.cpp`, `src/structures/Refinery.cpp`.

The generated Medium/Fortress starts already have refineries. A distinct **combat** policy, `airliftHarvesterDropActive`, enables Carryall-delivered raids against enemy harvesters on vanilla Hard/Brutal CY/no-refinery starts and excludes human-allied houses; it does not grant a free harvester or income. The retained dummy human can also select human-allied readiness policies. Consequently equal difficulty does not prove identical tactical branches between opposing houses. Agent and plain-control arms retain exactly the same human/controller arrangement, so their build-choice ablation is matched, but especially the CY-only authored games are not literal autonomous-AI mirrors. These source predicates alone do not prove that a particular raid fired. Sources: `QuantBotAirlift.cpp:108-119,695-724`, `QuantBotArmy.cpp:1133-1139`, `QuantBotCampaign.cpp:49-61`.

## Why the initial control column was biased

The Harkonnen-only native pilot lost 15 of 16 games: Easy 0/4, Medium 0/4, Hard 0/4, Brutal 1/4, despite swapping map slots. This was not a same-faction mirror. Removing the idle human entirely reproduced **all four Hard end cycles exactly**, with Atreides still winning. Attaching the human to Atreides instead gave four wins at the same physical end cycles. Native eliminated-house and winner-team markers agree with the reported outcomes; `none` did not disable the controlled QuantBot.

| RNG seed | Harkonnen start swapped | Harkonnen human-seat loss, seconds | All-AI Atreides win, seconds | Atreides human-seat win, seconds |
|---|---|---:|---:|---:|
| 42 | no | 720.816 | 720.816 | 720.816 |
| 42 | yes | 773.424 | 773.424 | 773.424 |
| 43 | no | 700.944 | 700.944 | 700.944 |
| 43 | yes | 684 | 684 | 684 |

Both Hard houses start at 3,000 credits, military limit 20,000 and planned harvester limit 7; both later report spice-target 52. Their **normal faction build priors differ**: runtime `strategy.start_mix` and `QuantBotConfig.cpp` agree that Harkonnen assigns 22% Devastator / 33% Quad, versus Atreides 22% Sonic / 13% Ornithopter. `UnitMixPolicy.h` defines that ordering. The calibration establishes a faction-matchup bias in this setup, not whether unit balance, build policy or both cause it.

The later eight-game Sonnet trace analysis found an immediate cheap-army timing advantage: the third refinery appeared at19.216s, army value was about6× control at minute4, and first waves launched at3:22–4:09 versus about7–8minutes for controls. No upgrades or Carryalls were produced in that cohort, and neither Devastators nor Sonic Tanks were actually produced. Thus different priors alone are not evidence that specialist-unit balance caused those wins. The observed control delay involved economy/upgrade/transport gates. These observations concern that primary cohort, not proof that rushing explains every anti-rush result. Evidence: `outputs/agent-seat-why-it-wins-20261204/report.md`.

Counterbalancing the controlled faction as well as starts gives plain-QuantBot controls **Easy 2/4, Medium 2/4, Hard 2/4, Brutal 3/4**. No game-rule, AI-strength or resource change was made to force those results. Evidence: `asymmetry-proof.json`, `asymmetry/`, `balanced-control-rows.json`, `balanced-schedule.json`. The initial Medium/42 agent's 26.30 exchange includes 17 enemy building kills; it is an all-assets replacement-value ratio, not army-only trading.

## Provenance and readable evidence

Evidence root: `/Users/stefan/Documents/projects/outputs/agent-seat-skirmish-20261204/`. Every measured game retains `report.md`, `score.json`, exact command, review/usage/evidence and before/after playbook receipts. Raw traces stay node-local. `native.log`, `acceptance-summary.json`, `none-skirmish-digest-proof.json` and `runtime-manifest.json` hold bounded acceptance/provenance evidence.

Initial planner source: `e9da349f76b93908b67fd3d8622804c608f6896b`; prepared private probe source: `7d0abd5d5298bf7b04b169034f8f64235dc5d872`; compiled ordinary engine-object baseline: `374adbdabc808a1fa57b320556449e3a0cadf166`. Probe SHA-256: `bced51a4af5610b3bf68b6fe8fdf6ead68e5d4eb4badf2393f31559585e75b2e`; copied-runtime manifest SHA-256: `1bd3ee1a8d27514bc84b4fbe82a49b4447dbf98812555cacdf4aa20eaaf6ad30`.

The MCV-capable private probe was prepared from16ee97 and has SHA-256 `c5abe07c179db049ab904d63f5d09d65ee5fc9766824ee1edbcf8626b54b7774`, using the same frozen data. A staging-relative preparation initially selected an older adapter and was discarded; the actual fixture and scored MCV-capable runs use the absolute private-source preparation. AWS used a complete Linux/arm64 native16ee build, not a claim that the original Mini objects were rebuilt from that commit. It independently matched both 60-second reference digests and the full generated Hard/Harkonnen42 control: lost at720.816s/cycle45051, digest **18227238830763331439**. AWS proof results remain labelled by host/source.

## Infrastructure failure retained separately

The first Medium/43 agent trajectory (`58973cc5ebe349cc8c028d186ae0e2d9`) was capacity-aborted at 934.256s after 129 CLI attempts, not eliminated or timed out in simulation. It had 940.15/min income, 11,800/12,640 army built/lost, and 0.2544 exchange. Those partial numbers are **not** a completed difficulty cell or a strategic defeat. The CLI emitted `turn_rate_limit_exceeded` with a 280,000ms provider retry delay; the old 120-second invocation bound cancelled that wait. Its immediate post-game review hit the same window (158,000ms advertised delay), and both raw error envelopes were retained.

After the first advertised cooldown, its automatic review completed. Two further censored trajectories are retained: Medium/43 `07d5fcd14e97437fa20ada46e4450c6e` stopped at 259.168s and Hard/42 `bbe41b0e3d28425991b9b0bc9f2d052d` at 376.768s. In the latter, a 555,000ms provider pause exceeded the CLI's own former 300,000ms backoff ceiling even after the outer bound had been raised to 600s.

Subsequent Sol games are serial. Their decisions and reviews share a ten-second start clock **and an active-request lock held across provider waits**. The explicit OMP profile permits one retry with an advertised backoff up to900000ms inside an1800s outer call bound; implicit model and usage-aware fallback are disabled. This is bounded provider waiting against the same paused native state, not automatic game replay, substitute orders, a paid fallback or extra simulation ticks. Unfinished attempts remain censored; replacement cells have fresh game IDs. Initial decisions identified `gpt-6.1-sol` (347 replies); the first capacity failure occurred while weekly quota still showed96%, so weekly allowance did not describe the shorter admission limit.

## Paid-model and format failures

The initial10 USD MiniMax phase settled at **10.164661845 USD accounted**, with zero in-flight requests and no unknown-cost flag. It includes a conservative0.003 USD allowance for initial successful probes whose input/output split was not retained; known priced usage was10.161661845 USD, not a provider invoice. Seven already-admitted requests caused the0.164662 USD overshoot. Stefan then raised the allowance and explicitly **removed the cap entirely**: the single shared ledger is now record-only, including unknown-cost calls, and never refuses a decision on monetary grounds. Running totals are reported at each25 USD milestone; provider insufficient-balance errors are reported immediately. AWS's first two M4 proof games used0.529447 USD API cost in the same ledger.

All eight attempts in the **initial** legacy M3 ladder were budget-censored, not wins, losses or simulated timeouts; fresh full-ladder replays were authorised after the cap was removed. Its successful ten-decision smoke had a mean199.32s response latency and187139 output tokens; low effort is not supported by that legacy model. The first8192-token attempt spent its completion allowance on reasoning without a decision; a32768-token allowance made the smoke valid. The original censored cohort alone cannot establish combat strength.

Three Flash cells were censored by reasoning-only/empty completion content, not combat defeats. The adapter now treats that as a format failure and uses the same single correction path, preserving all actual charges. One initial Haiku game was censored at0s because an oversized standing plan escaped that path; standing-plan validation now participates in it. These fixes do not replay native orders or advance simulation during correction.

## Primary generated-64 ladder: completed cells

All rows use the 30-minute cap, normal 3000 credits, Medium base, no gifted army, and the balanced four-case house/start roster. Means include losses; calls are totals. Exchange is pooled enemy **all-asset** value killed divided by our all-asset value lost, not army-only. Sol's first 16-game ladder is complete (14 wins). Flash Brutal and the fresh M3 ladder remain incomplete and are excluded from this completed-cell table.

|Model|Difficulty|Wins/games|Mean min|Income/min|Army built|Army lost|Exchange|Calls|
|---|---|---:|---:|---:|---:|---:|---:|---:|
|MiniMax-M3.1-Flash|hard|2/4|12.76|1360.22|9112.5|6427.5|0.43|568|
|MiniMax-M4|hard|4/4|10.30|1143.04|10475.0|2902.5|3.75|128|
|MiniMax-M4|brutal|4/4|10.44|1050.61|9300.0|2557.5|3.79|145|
|claude-haiku-5-5|hard|3/4|15.39|1901.24|16775.0|7880.0|0.96|456|
|claude-haiku-5-5|brutal|2/4|16.01|1875.49|12362.5|8292.5|0.45|647|
|claude-sonnet-5-5|hard|4/4|7.85|1040.75|6837.5|382.5|23.20|67|
|claude-sonnet-5-5|brutal|4/4|9.02|1035.28|8750.0|1527.5|6.49|105|
|openai-codex/gpt-6.1-sol|easy|3/4|18.29|1265.26|19300.0|9997.5|0.97|488|
|openai-codex/gpt-6.1-sol|medium|4/4|10.38|1149.69|9950.0|2525.0|3.85|189|
|openai-codex/gpt-6.1-sol|hard|3/4|10.81|1180.65|9287.5|5010.0|0.93|327|
|openai-codex/gpt-6.1-sol|brutal|4/4|13.73|1358.55|16225.0|7365.0|1.98|324|
|plain-QuantBot|easy|2/4|22.77|1191.61|10487.5|7115.0|0.90|0|
|plain-QuantBot|medium|2/4|12.39|1050.23|8200.0|3010.0|0.86|0|
|plain-QuantBot|hard|2/4|12.00|979.76|7300.0|2445.0|0.90|0|
|plain-QuantBot|brutal|3/4|15.20|1372.32|16475.0|7405.0|1.69|0|

There is no demonstrated monotonic difficulty threshold: Sol lost a Hard case yet won all four Brutal cases. Sonnet and M4 have no primary-map defeat in these eight-game samples; Haiku lost one Hard and two Brutal games. Four games per cell is a small sample, not a ranked skill estimate.


## Execution handover — not final acceptance

The first complete Sol ladder was reported before learning began. The remaining baseline model/map/anti-rush games continue from immutable images. The newly prepared paired study has not played a learning game at this snapshot: no learning improvement, held-out success, or unseen-map transfer is established.

The automatic continuation joins the expanded and uncapped baseline completion events, then trains Sonnet and M4 on **all four** anti-rush setups, fortresses first, plus Sol on the original Hard map where it lost. Four training seeds (44–47) use houses/starts H-normal, A-swapped, H-swapped, A-normal. Each pair freezes advice before either arm, alternates ON/OFF order, and reviews both arms before its next round; its matched plain control is played and reviewed afterward. General advice is shared across tracks, so this is a carried-forward shared coach, not isolated per-model learning. Both arms receive the same known map/house/difficulty facts.

After every training track finishes, the entire store is frozen before any held-out game/control. Seeds 48/49 cover both houses and starts. The unseen map is generated96, Fortress/no army, map seed9351, asymmetric, 3000 credits, 60-minute cap; ON receives **general advice only** there. The tested frozen advice and final current playbooks are distinct artifacts.

The continuation holds at four Claude, one Sol and four AWS MiniMax study slots, with the existing five-native-probe Mini admission policy and 2GiB reserve. API spend remains record-only. `outputs/agent-seat-skirmish-20261204/start-study-after-baselines.py` owns the phase join; `run-fortress-learning.py` owns the paired study. `relay-results-to-main.py` emits actual result lines, M3's eight-attempt summary, $25 milestones and balance failures on stdout: **Main must host this reader under its own supervisor** to receive its notifications. Redirecting into `agent://` from a supervised background service failed with “no filesystem provider”; that relay was stopped and the tool issue reported. No game or study controller was stopped.

One fresh uncapped M3 Hard Atreides/43 normal attempt was censored at8.5507min: its first reply had a wrong game/turn ID and its single correction exceeded ten standing items. This is a model reliability failure, **not a combat defeat**. It is retained rather than silently replayed. Reviewed format failures in the learning sequence likewise remain failed attempts; unrecovered execution/review errors stop the affected track, never substitute a builder or replay its existing game.

Still unverified in this snapshot: completed map/anti-rush comparison tables for every requested model, the ON/OFF trend, held-out and unseen-map outcomes, and the final verbatim playbook appendix. Raw score/report/receipt artifacts and the live bounded curated store are retained under the output root; none of these unfinished results is claimed as a win or as evidence of learning.

