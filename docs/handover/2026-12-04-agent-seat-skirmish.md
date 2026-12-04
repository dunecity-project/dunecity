# Agent-seat skirmish and curated learning — 2026-12-04

Stefan: “run skirmish games and try different difficulty ais. get our llm to learn”.

## Experiment and acceptance

- Ordinary vanilla **Random Skirmish, 64×64, map seed7301**, mirrored terrain, Medium base, no purchased starting army or city, tech9, **3000 starting credits per house** (the menu default). This is not campaign level4. Native generation reports zero skipped starting placements. Each Medium base starts with a Yard, Heavy/Light Factory, Repair Yard, Outpost, two Refineries, Silo, three Windtraps, two Gun and two Rocket Turrets; there is no added economy grant.
- Four games per difficulty and arm: Harkonnen at RNG seed 42 and Atreides at seed 43, each with both map-slot assignments. The controlled house's army/harvester commander and enemy are both Easy, Medium, Hard or Brutal as selected; plain QuantBot `none` is the matched build-choice control with the same human/controller arrangement. This counterbalances faction as well as geography; an individual Harkonnen–Atreides game is not a faction mirror. The earlier Harkonnen-only pilot is reported separately, not pooled.
- Native elimination or a **30-minute simulated cap**. The model is explicitly told to eliminate the opposing house; income, surviving army, and timeout are not wins. The campaign's 973/min reference is omitted from skirmish prompts. Simulation pauses during external model calls.
- Subscription models: OMP `openai-codex/gpt-6.1-sol`, `openai-codex/gpt-6.1-terra`, `openai-codex/gpt-6-astra`, `openai-codex/gpt-6-luna`; Claude Code `claude-haiku-5-5`, `claude-sonnet-5-5`, `claude-opus-5-5`, `claude-fable-5-2`. Ten-turn smokes confirmed the five new models' exact returned IDs, without substitution. Default effort is low, fog OFF, detail6, 60-second windows, management reports and standing plans. Only MiniMax-M4, MiniMax-M3.1-Flash and legacy MiniMax-M3 use the explicitly approved direct paid API. Other models remain subscription-only, with no paid fallback. Legacy M3 ignores requested low reasoning effort.
- Native probes/data are immutable prepared copies; games run outside the project mutex. Global Mini admission is eight native games across owners with a2GiB reserve, but **this seat study is now capped at three** to leave queued tests capacity. Both limits apply atomically, and an owner waiting on its own quota releases the shared startup lock. Existing games drain without cancellation. MiniMax and plain study controls use the one authorised AWS worker, up to48 slots, owned by AwsSeat; the other workers remain held.

| Requested property | Targeted evidence |
|---|---|
| Playbook support/dedup/contradiction/bounds | Eleven deterministic tests PASS. Same-game evidence cannot confirm itself; exact duplicate claims merge without merging differing counts/negation/factions; contradictions demote; UTF-8/evidence/frozen prompts stay bounded. One malformed curator reply can be corrected; both scopes validate before any publication, and two bad replies leave existing books/documents untouched. |
| Loop and direct paid adapter | 23 cadence/loop tests, including separate analyst-input bounds, and11 MiniMax adapter tests PASS. Transient429/529/5xx and network failures retry against the same paused state, with recorded backoff; no substitute orders or engine fallback. |
| Shared owner admission | Six tests PASS: native executables rather than CLI arguments; old games included; first-snapshot startup serialization; no deferred transport leak; independent owner/global limits; an owner blocked on quota does not hold the other owners' admission lock. |
| Native authority, retries, standing execution, report/accounting | Historical acceptance PASS using source `59b74fcb3390` and the pinned probe (`native-final-r2.log`,45.89s); Linux native16ee acceptance also passed. This is not a current cadence-v2 receipt: the queue subsequently exposed the old CY-only standing fixture as timing-dependent. Its ready-base replacement preserves production assertions and is owned by SeatArena; full-target confirmation after integration is outstanding. |
| `none` unchanged | Generated 64×64 Hard/Harkonnen seed42 at cycle3750: instrumented `none` and uninterrupted native scenario both **13019579244894892797**. The old/new private probes also match **16014153936171536384** on the distinct Penny128 custom-map 60-second fixture. These are not the same map/digest. |
| Start swaps are real, not an echoed flag | Native initial states swap Harkonnen `(13,13) ↔ (48,48)` on Random Skirmish and `(31,46) ↔ (38,18)` on Face Off, seed 42; opposite-house yard positions swap back exactly (`slot-swap-acceptance/proof.json`). |
| Atreides builder authority, not just a faction flag | Native one-minute fixture: foreign sale rejected; own refinery placed (2 → 3), own offered Trike produced (150 army value), QuantBot build orders 0 (`atreides-owned-commands-r2/proof.json`). |
| MCV-only starts are playable, not silently hampered | Both controlled houses deploy a real owned MCV (yards 0 → 1); foreign and stale IDs are rejected. QuantBot still moves the MCV; the agent makes the construction/deployment decision. The same fixture proves the old/new `none` world digests match. |

**Do not pool harness revisions.** Standard ranked ladders, including the five new models and HIGH-effort checks, use decision pin `5311f4a66a1e3a31e5df5059d2a2dfa3ae051bcc`. New map/starting-army/base comparisons and learning use `cadence-v2`, pin `d1963ce8bbd50489ab6c2cdddec61f685e42b6fe`: ordinary combat deaths no longer cause immediate decision bursts, rejection feedback is retained, and nonurgent calls have a five-second wall-clock floor. Both pins have availability-only retry overlay `76770624` and reporter repair `b4cb0db5`; these do not change a valid ranked decision. The reporter repair passed17 tests on Mini and Linux; native bytes were unchanged. Sonnet's old29 anti-rush cells and its three new-cadence replacements remain separate, never a pooled32-game comparison.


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

The valid sweep has **72 controls on ten two-player maps**, plus32 anti-rush controls, all reviewed. **3P -128×128 -Habbanya Narrows is withdrawn as INVALID_SETUP**, not a loss: controlled team1 faced the other main house and Ordos allied on team2. Four M4 games, four controls and one captured Sonnet game are excluded; remaining queued Sonnet cells are blocked before launch. Its controls lost at Hard Hark11.7549/At4.5347min and Brutal Hark26.1629/At5.2493min. Atreides received ten preplaced buildings and two MCVs, but no initial Yard/refinery; subsequent buildings were genuinely destroyed. Unequal authored capital on remaining named-house maps is retained. `withdrawn-setups.json` is the exclusion authority; raw evidence remains intact.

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

### Completed harder starts: M4 and Sol versus matched control

All32 cells per model below use cadence-v2, learning OFF; Sol has no format failures. Times are simulated means, including losses; every difficulty/setup cell has four games.

|Setup|Difficulty|M4 wins|M4 min|Sol wins|Sol min|Control wins|Control min|
|---|---|---:|---:|---:|---:|---:|---:|
|Medium+5000 army|Hard|3/4|9.10|3/4|8.50|2/4|9.23|
|Medium+5000 army|Brutal|2/4|9.88|2/4|10.88|3/4|12.28|
|Medium+10000 army|Hard|3/4|7.10|1/4|6.14|2/4|5.61|
|Medium+10000 army|Brutal|2/4|6.59|2/4|7.35|2/4|7.96|
|Fortress/no army|Hard|0/4|17.34|2/4|16.30|2/4|19.81|
|Fortress/no army|Brutal|1/4|20.73|3/4|17.50|2/4|20.03|
|Fortress+10000 army|Hard|1/4|16.31|2/4|17.08|1/4|15.33|
|Fortress+10000 army|Brutal|1/4|13.24|3/4|18.10|2/4|17.48|

M4 totals **13/32**, Sol **18/32**, control **16/32**. The primary-map rush advantage does not generalise: the two Fortress setups give M4 only3/16 wins, versus Sol10/16 and control7/16. Sol is stronger than M4 here despite its worse primary-map Hard result; neither a single rush map nor a shorter mean defeat time establishes general skill.

### Completed other-map sweep, learning OFF

All rows are cadence-v2. Wins include failed model cells in the denominator; mean minutes use completed native games only. M4 has four format failures, Sonnet one. A timeout is not a win.

|Map|Difficulty|Sonnet wins|Sonnet min|M4 wins|M4 min|Control wins|Control min|
|---|---|---:|---:|---:|---:|---:|---:|
|Random64 seed7302|Hard|3/4|15.18|4/4|11.72|3/4|14.61|
|Random64 seed7302|Brutal|3/4|13.30|4/4|9.72|2/4|16.67|
|Random128 seed8301|Hard|4/4|13.85|2/4|13.38|3/4|20.39|
|Random128 seed8301|Brutal|3/4|17.11|3/4|15.65|2/4|24.52|
|Random64 asymmetric8302|Hard|4/4|9.19|4/4|8.06|3/4|14.00|
|Random64 asymmetric8302|Brutal|4/4|11.73|4/4|10.67|2/4|17.06|
|Face Off|Hard|3/4|17.34|2/4|17.87|2/4|11.73|
|Face Off|Brutal|2/4|20.29|3/4|18.09|2/4|11.86|
|Duality|Hard|0/4|14.51|0/4|14.50|2/4|17.24|
|Duality|Brutal|0/4|13.54|0/4|12.52|2/4|15.55|
|North vs.South|Hard|0/4|14.61|2/4|13.95|1/4|16.13|
|North vs.South|Brutal|0/4|21.38|0/4|16.15|1/4|14.86|
|Canyon|Hard|0/4|14.57|0/4|21.99|0/4|27.94|
|Canyon|Brutal|0/4|15.65|0/4|15.35|0/4|28.10|
|Habbanya Crescent|Hard|1/2|11.90|1/2|8.06|1/2|8.67|
|Habbanya Crescent|Brutal|0/2|17.53|1/2|18.39|1/2|12.99|
|Sihaya Basin|Hard|1/2|11.17|1/2|8.00|1/2|8.25|
|Sihaya Basin|Brutal|1/2|8.23|1/2|8.40|1/2|9.28|
|Habbanya-Penny|Hard|0/4|18.60|0/4|17.86|1/4|32.33|
|Habbanya-Penny|Brutal|0/4|18.73|0/4|16.48|1/4|29.83|

Totals: **Sonnet29/72, M4 32/72, control31/72**. Duality and Penny are genuine zero-win failures for both models; Canyon also defeats every matched control. These are not equivalent to the rush-friendly primary map. Their retained human-controller tactical asymmetry is discussed below.

The default management report does expose the own commander's hold tag: `partner.readiness.last_hold_reason` becomes “QuantBot holding (no units on hunt), posture offensive: repair_prerequisite; check age …s, next check …s.” Compact JSON omits readiness, but preceding report text retains it, including under fog. On Hard/Brutal CY starts the main wave can require a Repair Yard; an opaque visible tag is not evidence that the model acted on it. No finished map cell was replayed merely to clarify that information.



## Learning contract

After every measured game, a separate subscription-model review reads the score, a bounded trajectory sample from `report.md`, observed building births/first sightings, enemy composition and a two-minute delivered-income curve. It writes its actual analysis/usage and proposed concrete lessons beside that game's report. Native timestamps are observations, not invented enemy order times.

A deterministic updater maintains **one current general playbook and one per `(mod, map, enemy difficulty)`**, replacing stable document IDs in Hindsight bank `dunecity-play` through its existing `dunecity-play-memory` endpoint. Each lesson has a stable deduplicated key, date, supporting and contradicting game IDs. One game is one vote. A lesson stays **hypothesis** until at least two distinct games support it; any contradiction marks that same claim **demoted**, rather than appending its opposite. “Supported” means repeated observational support, not a causal proof.

Each book holds at most five lessons, 3200 UTF-8 bytes per book and6500 bytes for combined advice, retaining whole claims and evidence IDs. Raw recall is disabled. Each pair freezes advice before its own ON, OFF and matched plain-control games launch concurrently; all three real reviews finish before that track's next seed. OFF gets no advice. The coach is shared across models/tracks, so earlier completed experience from another track can include the same training seed: this is **shared carried-forward coaching, not isolated per-model self-training**. All books are frozen globally after all training and before any held-out game/control; unseen-map ON uses only the frozen general book. Withdrawn1v2 evidence was removed and its two Hindsight scope documents marked invalid before learning began.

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

The initial10 USD MiniMax phase accounted for10.164661845 USD, including a0.003 USD conservative probe allowance; known priced usage was10.161661845 USD, not an invoice. Stefan subsequently **removed the spending cap**: ledgers are record-only, including unknown-cost requests. Skirmish and AWS share `minimax/spend.json`; AWS snapshots are not extra spend. Two separate anti-rush ledgers have disjoint game IDs and are added for all-ledger25 USD milestones. Two abandoned anti-rush reservations have no returned usage receipt, so additional billing is unverified. Prices per million input/output/cache-read tokens are M4 0.80/3.10/0.05, Flash0.15/0.60/0.015, M3 0.30/1.20/0.06. Per-game calls, tokens, latency, rejections and real priced receipts are retained; subscription calls are not assigned fabricated API prices.

All eight attempts in the **initial** legacy M3 ladder were budget-censored, not wins, losses or simulated timeouts; fresh full-ladder replays were authorised after the cap was removed. Its successful ten-decision smoke had a mean199.32s response latency and187139 output tokens; low effort is not supported by that legacy model. The first8192-token attempt spent its completion allowance on reasoning without a decision; a32768-token allowance made the smoke valid. The original censored cohort alone cannot establish combat strength.

Flash's **original eight attempts are3/8 wins**, with three model reply failures: Hard Atreides/43 swapped returned no completion text; Brutal Harkonnen/42 normal had invalid standing count; Brutal Atreides/43 normal returned no completion text. Those cells were mistakenly replayed; all three replays are now excluded from ranking, timing, calls and cost-per-ranked-game aggregates. They remain real ledger spend. The Hard swapped replay win does not turn1/4 into2/4. A separate initial Haiku0s harness-validation fault remains infrastructure-censored; no model-format failure is silently replayed.

## Primary generated-64 ladder: completed cells

All rows use the30-minute primary setup, low effort and old5311 decision pin. Wins use all four assigned cells; numeric means and pooled exchange use completed native games, while calls include original failed-cell requests. Exchange is enemy all-asset value killed / own all-asset value lost, not army-only. Sol completed14/16. Canonical M3 is complete2/8,with six model-format failures after one correction; all three accidental throughput-v2 replicas are excluded. M3 Brutal has no completed native games, so numeric means are unavailable, not zero.

|Model|Difficulty|Wins/games|Mean min|Income/min|Army built|Army lost|Exchange|Calls|
|---|---|---:|---:|---:|---:|---:|---:|---:|
|MiniMax-M3|hard|2/4|8.40|1482.39|6775.0|725.0|7.93|153|
|MiniMax-M3|brutal|0/4|n/a|n/a|n/a|n/a|n/a|337|
|MiniMax-M3.1-Flash|hard|1/4|14.16|1311.68|9450.0|8110.0|0.31|590|
|MiniMax-M3.1-Flash|brutal|2/4|15.23|1981.86|17050.0|5205.0|3.16|416|
|MiniMax-M4|hard|4/4|10.30|1143.04|10475.0|2902.5|3.75|128|
|MiniMax-M4|brutal|4/4|10.44|1050.61|9300.0|2557.5|3.79|145|
|claude-haiku-5-5|hard|3/4|15.39|1901.24|16775.0|7880.0|0.96|456|
|claude-haiku-5-5|brutal|2/4|16.01|1875.49|12362.5|8292.5|0.45|647|
|claude-sonnet-5-5|hard|4/4|7.85|1040.75|6837.5|382.5|23.20|67|
|claude-sonnet-5-5|brutal|4/4|9.02|1035.28|8750.0|1527.5|6.49|105|
|claude-opus-5-5|hard|4/4|11.32|1433.39|12312.5|3310.0|3.44|163|
|claude-opus-5-5|brutal|4/4|12.66|1474.41|14187.5|3945.0|3.08|179|
|claude-fable-5-2|hard|3/4|13.02|1252.01|12075.0|6687.5|0.99|301|
|claude-fable-5-2|brutal|3/4|10.65|1197.25|9362.5|3802.5|1.13|226|
|openai-codex/gpt-6.1-terra|hard|4/4|9.53|1458.92|8625.0|1042.5|7.69|189|
|openai-codex/gpt-6.1-terra|brutal|3/4|12.49|1634.71|13237.5|6810.0|0.80|442|
|openai-codex/gpt-6-astra|hard|4/4|7.99|1107.87|6912.5|345.0|25.08|129|
|openai-codex/gpt-6-astra|brutal|4/4|14.94|1472.47|17850.0|7607.5|2.00|358|
|openai-codex/gpt-6-luna|hard|4/4|11.94|1450.21|13000.0|3675.0|3.10|208|
|openai-codex/gpt-6-luna|brutal|3/4|13.78|1291.04|14887.5|9447.5|0.75|431|
|openai-codex/gpt-6.1-sol|easy|3/4|18.29|1265.26|19300.0|9997.5|0.97|488|
|openai-codex/gpt-6.1-sol|medium|4/4|10.38|1149.69|9950.0|2525.0|3.85|189|
|openai-codex/gpt-6.1-sol|hard|3/4|10.81|1180.65|9287.5|5010.0|0.93|327|
|openai-codex/gpt-6.1-sol|brutal|4/4|13.73|1358.55|16225.0|7365.0|1.98|324|
|plain-QuantBot|easy|2/4|22.77|1191.61|10487.5|7115.0|0.90|0|
|plain-QuantBot|medium|2/4|12.39|1050.23|8200.0|3010.0|0.86|0|
|plain-QuantBot|hard|2/4|12.00|979.76|7300.0|2445.0|0.90|0|
|plain-QuantBot|brutal|3/4|15.20|1372.32|16475.0|7405.0|1.69|0|

There is no demonstrated monotonic difficulty threshold: Sol lost a Hard case yet won all four Brutal cases. Sonnet and M4 have no primary-map defeat in these eight-game samples; Haiku lost one Hard and two Brutal games. Four games per cell is a small sample, not a ranked skill estimate.

### Thinking-level check

M4 HIGH on the same old5311 eight cells gives **Hard3/4, Brutal4/4**, versus LOW4/4 and4/4. Its one failed cell produced an oversized standing list, then non-array orders on correction; all seven completed games won. HIGH therefore shows no benefit in this sample, not proof that greater thinking is universally worse.

|Effort|Wins/cells|API calls|Uncached input tokens|Output tokens|Cache-read tokens|API USD|Mean of game-mean latency,s|
|---|---:|---:|---:|---:|---:|---:|---:|
|M4 LOW|8/8|273|1393436|292865|489924|2.047127|15.45|
|M4 HIGH|7/8|476|2618435|1846777|963436|7.867929|59.89|

Sonnet HIGH gives **Hard4/4, Brutal3/4**, versus LOW4/4 and4/4, with no format failures. Neither HIGH sample improves its model's eight-cell win count.



## Learning execution — final acceptance still open

The complete first Sol ladder was reported before learning. The paired controller now waits on real, reviewed eligible baseline rows, not the old dispatchers' false completion markers. It trains Sonnet/M4 on all four anti-rush setups, fortresses first, plus Sol on the original Hard map. Seeds44–47 use H-normal, A-swapped, H-swapped, A-normal; every ON/OFF/control triple uses exactly the same seed, house and start. General advice is shared; both model arms receive identical known match facts and the real elimination objective.

All training tracks must finish before a global immutable book snapshot is made. Held-out seeds48/49 cover both houses/starts. Transfer uses a genuinely unseen generated96 Fortress/no-army map, seed9351, asymmetric terrain,3000 credits,60-minute cap; ON gets general advice only. Current books and tested frozen advice are distinct artifacts. No learning improvement is asserted before the measured ON/OFF, held-out and transfer outcomes.

The Mini honours its shared eight-native admission and2GiB reserve; study controls and MiniMax games use AwsSeat's48-slot worker. Training pairs/control run concurrently, but their reviews gate the next seed. Model-specific baseline dependencies preserve order without holding unrelated native slots. Main notifications are now direct aggregate COMPLETE, all-ledger25 USD milestones and faults only, not per-game relay spam.

Failures retained separately:
- An overbroad former Mini fence caused183 expanded dispatch errors and100 uncapped no-score launch rows. They were not games or strategic defeats. Valid cells were requeued; a refused launch is DEFERRED, never a model result. Old completion logs with unresolved errors are INCOMPLETE.
- Thirteen authored-map trajectories crashed after valid MCV deployment because reporting assumed every order had a builder ID. Fix `b4cb0db5` covers unit-based receipts and cancellation beside them. Both hosts passed17 reporter tests. AwsSeat verified no corresponding live process, archived every remote byte, and the local mirrors were archived before fresh infrastructure-censored replays. All13 replayed cells resolved; Narrows's two replayed cells were subsequently withdrawn with that setup.
- A transient529 after one request was infrastructure-censored, not counted against M4, and requeued. Both pins now retry429/529/5xx/network failures with2/5/15/30/60-second backoff, honour Retry-After, and record retries/wait. The retry scheduling window is300s; an in-flight attempt retains its configured request timeout, so this is not a hard300s total-call deadline.
- One uncapped canonical M3 Hard Atreides/43 normal attempt failed at8.5507min on wrong game/turn ID, then more than ten standing items. That is retained model reliability failure, not infrastructure and not a combat defeat. Three later in-flight replicas are explicitly excluded from ranking.
- Narrows's1v2 cells are INVALID_SETUP, not losses. Their evidence was removed from current playbooks and their two Hindsight scope documents marked withdrawn; no raw history was erased.
- A Sonnet learning review emitted an invalid lesson key or overlength text. The scored game is retained; curator formatting gets one correction with exact constraints. Review-only recovery never replays game decisions, and malformed proposals cannot partly publish the general book before failing the match book.

Still unverified here: the complete game-by-game learning trend, held-out and unseen-map outcomes, and final verbatim playbooks. Sol's four-seed Hard training is ON3/4,OFF2/4,control2/4. Sonnet training across all four harder-start setups and both grades is ON9/32,OFF11/32,control17/32: a negative training result, not an improvement. Neither training comparison establishes generalisation. Canonical M3 is resolved; the three-arm analyst treatment below is separate from ranking.


## Analyst findings as a separate knowledge treatment

Seven dated briefs are retained in `dunecity-play` under stable `agent-seat-analyst:2026-12-04:<situation>` document IDs, tagged **`kind:analyst-finding`**, never `curated-playbook` or `verified-data`. Each records the source report hashes, explicit cohort counts and seeds. The local verbatim collection is `analyst-briefs-20261204/analyst-briefs.md` beneath the evidence root; `memory-receipts.json` records all seven completed publications.

The source reports are `outputs/agent-seat-why-it-wins-20261204/report-variety.md` and `report.md`. Their frozen analysis covers329 completed games; the brief's individual claims use identified two-player cohorts, not withdrawn Narrows1v2 games. Key observations are conditional: the40 standard strong-model games used no upgrades/paid Carryalls, whereas fortress income and repair funding lagged native building. Fortress/no-army median income was578/min M4,751 Sonnet,1327 native; damaged-yard cycles were unfunded31.4% in seven native fortress wins versus89.8–93.9% in the models' winning groups. A real Sonnet fortress win produced25 Sonics plus28 Tanks, with38 Sonic building kills. These are associations and an availability example, not isolated causal proof of a cash reserve or unit ratio.

The third arm receives the **exact frozen playbook bytes used by its matched ON game**, plus the general and relevant situation brief. OFF has neither. The playbook remains bounded at6500 UTF-8 bytes; the separate analyst block is bounded at4000 bytes, retained verbatim with its hash and `ranked=false` in the score. It does not replace or upgrade curator hypotheses into observations. All measured games still receive automatic reviews into the one shared curated store; shared coaching across tracks and treatments must not be described as isolated model-weight training.

Priority comparison: M4 on AWS, then Sonnet within the Mini's three-game owner limit; two fortress recipes × Hard/Brutal × seeds44–47 covering both houses and starts, **16 cells per arm per model**. Existing canonical ON/OFF/control games are reused, never replayed to improve a result. Analyst source games used42/43, so44–47 are held out from those reports, **not globally unseen by prior shared coaching**. This is explicitly a cadence-v2 harness/knowledge experiment, never a ranked ladder row. Three-arm outcomes remain unverified until the scored comparison completes.

## Compact evidence and storage

New CLI games record the unchanged native JSONL stream directly as `turns.jsonl.gz` by default; `--plain-trace` provides the legacy form for external consumers. Dataset ingestion, offline timelines, MP4 input and exact transcript replay read both forms. Dataset dates/provenance/cache keys use the selected recording; timeline hashes name the actual physical file. Completion publishes the score only after the recording is closed, including the gzip footer. No native rule or model decision is changed by this storage treatment.

Recording regressions cover pipe backpressure/final records, corruption, recording failures, orphan-child shutdown and explicit plain-format selection. Scoped checks also cover23 loop,11 playbook,6 admission,17 report,11 MiniMax,11 dataset,7 timeline and1 replay-consumer cases. The real60-second generated-map `none` fixture retains digest **13019579244894892797**,cycle3750;26 native state records fit29,894 compressed bytes (`compact-native-none-r2/compact-proof.json`). A separate actual `--plain-trace` run has that same digest; both its raw recording and the earlier gzip recording ingest as two distinct dataset games and produce13-frame offline timelines (`consumer-native-proof.json`). MP4 encoding was not rerun.

Completed historical state traces were transparently APFS-compressed, preserving each original path and byte sequence; every replacement passed `cmp`. Allocated storage in the two owned output roots fell by17.70GiB. No scores, decisions, replays or sole-copy failure evidence were deleted. `trace-compaction-receipts.jsonl` retains per-file allocation and identity receipts. Pinned runtimes were only about0.21GiB; full-state traces, including one4.4GB control recording, were the bulk.

Malformed coach output gets one correction. If that also fails, the review is recorded **skipped**, with both raw responses, usage and exact errors retained. No lesson or supporting vote is published, existing books remain unchanged, and the scored game/batch continues without replaying decisions. A skipped review is not marked completed or counted as a model's decision-format failure.


## M4 analyst treatment: negative result

All48 model cells plus16 matched controls are scored. The two fortress setups use Hard/Brutal and seeds44–47,both houses/starts,45-minute cap. Seeds are held out from the seed42/43 source reports,not globally unseen by the memory bank. This is a non-ranked knowledge/harness treatment.

|Arm|Wins|Mean min|Income/min|Army built|Army lost|Exchange|Calls|Format failures|API cost USD|
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
|off|3/16|14.90|573.77|8378.12|14413.75|0.457|408|0|4.211639|
|on|3/16|17.69|673.92|12250.00|17544.67|0.511|416|1|4.430974|
|analyst|3/16|16.90|417.20|7621.88|14363.75|0.479|429|0|4.747065|
|control|9/16|18.82|1553.96|20118.75|17638.12|1.052|0|0|0.000000|

Means/exchange use completed native games(ON15,others16);wins/calls/cost include the format-failed ON cell(fortress-army10000,Brutal,seed45,Atreides,swapped). No model-format cell was replayed. All16 analyst prompts used the identical saved ON advice hash plus a separate brief; their reviews update live books for future evaluation,not retroactively the saved historical ON prompts.

**No demonstrated improvement:** all model treatments won3/16 versus QuantBot9/16. Analyst input had lower income and slower games than OFF. Small shared-coaching cohorts do not establish a general causal claim. Sources: `learning-analyst/MiniMax-M4/{rows,summary}.json`.

### Matched game-by-game curve

Cells are outcome(W/L/F),game minutes/income per minute/exchange. F is a decision-format failure,not a strategic loss;missing final metrics stay n/a. House numbers:0 Harkonnen,1 Atreides.

|Setup/grade/seed/house/start|OFF|Playbook|Playbook+analyst|QuantBot|
|---|---|---|---|---|
|fortress-army0/hard/44/0/normal|L 13.04/276.28/0.156|W 27.29/1374.24/1.653|L 21.63/804.66/0.405|W 32.50/1231.06/1.821|
|fortress-army0/hard/45/1/swap|W 21.35/1458.58/1.559|L 17.56/220.72/0.149|L 11.95/218.90/0.122|W 19.51/1856.08/1.658|
|fortress-army0/hard/46/0/swap|L 15.71/490.99/0.263|W 16.73/1429.86/2.728|L 23.15/112.73/0.337|L 24.12/906.28/0.632|
|fortress-army0/hard/47/1/normal|W 12.92/651.19/3.286|W 29.84/1584.31/0.983|L 22.31/689.46/0.340|W 16.90/1847.62/1.683|
|fortress-army0/brutal/44/0/normal|W 23.42/817.86/2.553|L 21.34/1272.12/0.516|W 21.58/828.71/2.885|L 23.81/1221.64/0.528|
|fortress-army0/brutal/45/1/swap|L 18.17/424.37/0.278|L 14.37/122.72/0.115|W 36.02/564.62/0.962|W 20.75/2235.70/1.718|
|fortress-army0/brutal/46/0/swap|L 13.27/134.91/0.266|L 20.81/203.53/0.440|L 14.65/145.75/0.162|L 17.35/185.29/0.430|
|fortress-army0/brutal/47/1/normal|L 25.96/1362.86/0.385|L 24.70/511.12/0.340|L 22.93/877.92/0.449|W 13.81/2565.89/2.833|
|fortress-army10000/hard/44/0/normal|L 13.36/295.33/0.512|L 14.52/243.21/0.435|L 12.50/258.47/0.422|W 16.10/2498.62/2.335|
|fortress-army10000/hard/45/1/swap|L 7.57/93.85/0.252|L 9.52/221.76/0.260|L 10.18/313.24/0.291|L 14.67/952.27/0.524|
|fortress-army10000/hard/46/0/swap|L 13.85/253.43/0.488|L 11.54/63.26/0.388|W 13.70/543.34/2.234|W 16.34/2037.31/2.367|
|fortress-army10000/hard/47/1/normal|L 8.91/199.32/0.208|L 13.68/486.55/0.313|L 7.68/53.31/0.235|L 8.58/710.09/0.203|
|fortress-army10000/brutal/44/0/normal|L 14.92/963.31/0.379|L 16.69/1113.63/0.474|L 14.15/628.25/0.493|L 23.77/1256.09/0.616|
|fortress-army10000/brutal/45/1/swap|L 10.67/254.50/0.283|F 0.00/n/a/n/a|L 10.98/314.92/0.257|W 25.52/1652.98/1.612|
|fortress-army10000/brutal/46/0/swap|L 15.03/1137.15/0.433|L 15.29/1199.63/0.367|L 17.13/207.05/0.606|W 14.40/2542.80/2.776|
|fortress-army10000/brutal/47/1/normal|L 10.30/366.30/0.191|L 11.52/62.07/0.199|L 9.83/113.93/0.223|L 12.94/1163.70/0.251|

### Current frozen playbooks,verbatim

This snapshot is frozen after completed Sol/Sonnet training and the M4 fortress study,for the seed48/49 heldout and previously unseen generated96,mapseed9351,asymmetric,60-minute general-book-only transfer test. It does not change during evaluation even though live reviews continue. No heldout result is claimed here until scored. `heldout-learning/protocol.json` records provenance and snapshot SHA. Rendered general+map advice remains bounded to6500UTF-8 bytes.

#### general

```text
Curated playbook: general
Updated 2026-12-05. Empirical lessons are not rules.
- [demoted; 2026-12-05] Budget reinforcement queues against delivered credits and remaining commitments, not harvester counts: this game's early expansion left factories cash-blocked despite a large fleet. Support:5c8c5f11c5cd48959ac710c2cc68d319,34ffaf54831e4edd9a053651227cc714,f3d77a6b6bd942c0a80fbd75f0dfb2de,15a9fef7ef214eb38716d08612a29208,9171987ef8854e428932fbe98098b1bb,c5639857bf874a8f95ca55aaf2b50b59,ac6d03049b554b18b73af344194268a2,7010ca898d4144a580b75787d1d5d7d8,a1260e018fb54abd9c688d0d3fa1204c,9a26b5e878be4e23a684a8654dbc07b4,0aa84b69222847c48914607c72337f45,7597be65088f4d8a9e1b2d7bfb6c879e; against:082fed18388f4155b8682dc4210061ee
```

#### vanilla|2P - 128x128 - 1v1 - Habbanya-Penny.ini|brutal

```text
Curated playbook: vanilla|2P - 128x128 - 1v1 - Habbanya-Penny.ini|brutal
Updated 2026-12-04. Empirical lessons are not rules.
- [supported; 2026-12-04] For Harkonnen in this matchup, test reallocating funded idle light-factory capacity before adding production buildings: at 14:03 two light factories were empty with 4,955 credits, while eventual producer idle time exceeded 52%. Support:8c114b10d78242fda09277bd45de8c77,f0ddb91bc9014b30890f2027e36424f5; against:-
- [hypothesis; 2026-12-04] For Atreides against Harkonnen here, test reserving delivered credits for anti-armor before extending Trike production: 41 Trikes were built, Starport Launcher queues failed, and the final value exchange was 0.085. Support:e526a51810414a1ebbee63858ca9a1d8; against:-
```

#### vanilla|2P - 128x128 - 1v1 - Habbanya-Penny.ini|hard

```text
Curated playbook: vanilla|2P - 128x128 - 1v1 - Habbanya-Penny.ini|hard
Updated 2026-12-04. Empirical lessons are not rules.
- [hypothesis; 2026-12-04] For Atreides on this map, test sustained mixed siege pressure after economic expansion: launchers and siege tanks credited 22 building kills, while Sonic Tanks credited 76 unit kills. Their individual necessity remains untested. Support:999a41d3a39d4b9c99fa9ffef47e1e15; against:-
```

#### vanilla|2P - 128x128 - Habbanya Crescent.ini|brutal

```text
Curated playbook: vanilla|2P - 128x128 - Habbanya Crescent.ini|brutal
Updated 2026-12-04. Empirical lessons are not rules.
- [supported; 2026-12-04] For Harkonnen against Atreides here, test sustaining tanks and siege tanks through base clearance: they received 43 and 28 unit kills and 4 and 11 building kills respectively, with only one tank and no siege tanks lost. Support:cebcdb853f2249928b8f421c24fcabfc,d4be75c8f44f4a3faeabfdb17997ec82; against:-
```

#### vanilla|2P - 128x128 - Habbanya Crescent.ini|hard

```text
Curated playbook: vanilla|2P - 128x128 - Habbanya Crescent.ini|hard
Updated 2026-12-04. Empirical lessons are not rules.
- [supported; 2026-12-04] For Harkonnen against Atreides here, test early Siege Tank-backed armor pressure through base demolition: five Siege Tanks were built by 1:48, and Siege Tanks ultimately received credit for 14 of 22 building kills with none lost. Support:4ec56cfb4b7b4ec5b98506069b702074,9ec7db375edc46bea6c3d888af15a0c4; against:-
```

#### vanilla|2P - 128x128 - Sihaya Basin.ini|brutal

```text
Curated playbook: vanilla|2P - 128x128 - Sihaya Basin.ini|brutal
Updated 2026-12-04. Empirical lessons are not rules.
- [supported; 2026-12-04] For Harkonnen against Atreides on this setup, test early siege-tank and tank pressure alongside quad screening: armor earned 23 building kills while total losses remained 2,240. Preserve pressure through enemy rebuilding. Support:0dd546818d1c4cab8aefdc2c1ad85369,79389f96e73147658ccad6c3f4d9b651,a6587ac7801f4c5ebcc42719f866cca7; against:-
```

#### vanilla|2P - 128x128 - Sihaya Basin.ini|hard

```text
Curated playbook: vanilla|2P - 128x128 - Sihaya Basin.ini|hard
Updated 2026-12-04. Empirical lessons are not rules.
- [supported; 2026-12-04] For Harkonnen with this prebuilt tech base, test sustained Tanks/Devastators alongside Quads and artillery: these forces achieved efficient exchanges, and heavy units plus artillery were credited with 24 building kills. Support:14dcc4ba570f4b6f812dc1aff2281615,36549a9e005c458095f05c0b68e256b7; against:-
```

#### vanilla|2P - 32x128 - Canyon.ini|brutal

```text
Curated playbook: vanilla|2P - 32x128 - Canyon.ini|brutal
Updated 2026-12-04. Empirical lessons are not rules.
```

#### vanilla|2P - 32x128 - Canyon.ini|hard

```text
Curated playbook: vanilla|2P - 32x128 - Canyon.ini|hard
Updated 2026-12-04. Empirical lessons are not rules.
- [hypothesis; 2026-12-04] Gate Starport dispatch retries on a confirmed native dispatchable order, not shipment notes alone: 19 dispatch rejections here produced no observed recovery. Reconcile contradictory shipment indicators before retrying. Support:7567fbbb1aed4944a44e5ae301ad28c7; against:-
```

#### vanilla|2P - 64x64 - Duality.ini|brutal

```text
Curated playbook: vanilla|2P - 64x64 - Duality.ini|brutal
Updated 2026-12-04. Empirical lessons are not rules.
- [demoted; 2026-12-04] For Harkonnen on Duality against brutal Atreides, test reserving early expansion funds for combat replacements: the starting force was gone by 4:20, while four refineries preceded meaningful reinforcement and later base losses. Support:18feb53c73864c898aae99e0e78398c3,b5e3fa8df80f4467907b5e600a1743e0; against:5a6d135c5a1c4943bda7bb95c2b87422
```

#### vanilla|2P - 64x64 - Duality.ini|hard

```text
Curated playbook: vanilla|2P - 64x64 - Duality.ini|hard
Updated 2026-12-04. Empirical lessons are not rules.
- [hypothesis; 2026-12-04] For Harkonnen versus Atreides here, test earlier combat replacement before further economy and tech spending: the starting force was gone by 5:59, while only 300 combat value had been built by 10:05. Support:dcf20c0fad2a4ea199e05d4fd70e6f64; against:-
```

#### vanilla|2P - 64x64 - Face Off.ini|brutal

```text
Curated playbook: vanilla|2P - 64x64 - Face Off.ini|brutal
Updated 2026-12-04. Empirical lessons are not rules.
- [hypothesis; 2026-12-04] For Harkonnen with an allied controller reporting repair_prerequisite, identify and address that gate before adding more Quads; verify units actually hunt and damage enemy buildings rather than relying on attack intentions. Support:d4c0cf4a27ff41bc9189866d0a0cd0e3; against:-
- [demoted; 2026-12-04] For Atreides on this matchup, test sustained finite Trike reinforcement once deliveries improve: Trikes received all 11 kill and three building-kill credits here. Starport heavies were present, so their contribution cannot be excluded. Support:3e56ca58ea714fd3a51f50478225fb0d,b238061831f445a5bb2bd290e554b487; against:bb336f4d60574c72838c60e4d7d76c12
```

#### vanilla|2P - 64x64 - Face Off.ini|hard

```text
Curated playbook: vanilla|2P - 64x64 - Face Off.ini|hard
Updated 2026-12-04. Empirical lessons are not rules.
- [supported; 2026-12-04] For Atreides, consider supplementing Light Factory Trikes with Starport heavy support: this winning force's Siege Tanks and Launcher received all three building kills. Test the mix rather than treating Trike mass alone as sufficient. Support:d1a0effdcaec474cae9eb590a5da03d0,5e4d905ff2464c06bd21bbc84479d576; against:-
```

#### vanilla|2P - 64x64 - North vs. South.ini|brutal

```text
Curated playbook: vanilla|2P - 64x64 - North vs. South.ini|brutal
Updated 2026-12-04. Empirical lessons are not rules.
- [hypothesis; 2026-12-04] For Atreides here, test resuming combat production promptly after refinery expansion delivers cash: at 9:46, credits were 1696 while the Light Factory had been idle for 60 seconds; only seven Trikes had been built. Support:7437b75d73a24ccb961e60a83e5d1cfb; against:-
```

#### vanilla|2P - 64x64 - North vs. South.ini|hard

```text
Curated playbook: vanilla|2P - 64x64 - North vs. South.ini|hard
Updated 2026-12-05. Empirical lessons are not rules.
- [hypothesis; 2026-12-04] For Harkonnen here, test reserving defense and repair funding before another refinery when the factory is damaged: factory and Yard losses by 7:38 ended reinforcement despite later income recovery. Support:97cfeff58c9344468200a2a6ab146108; against:-
```

#### vanilla|3P - 128x128 - Habbanya Narrows.ini|brutal

```text
Curated playbook: vanilla|3P - 128x128 - Habbanya Narrows.ini|brutal
Updated 2026-12-04. Empirical lessons are not rules.
```

#### vanilla|3P - 128x128 - Habbanya Narrows.ini|hard

```text
Curated playbook: vanilla|3P - 128x128 - Habbanya Narrows.ini|hard
Updated 2026-12-04. Empirical lessons are not rules.
```

#### vanilla|size=128,base=medium,army=0,city=0,seed=8301,tech=9,credits=3000,symmetric=1|brutal

```text
Curated playbook: vanilla|size=128,base=medium,army=0,city=0,seed=8301,tech=9,credits=3000,symmetric=1|brutal
Updated 2026-12-04. Empirical lessons are not rules.
- [supported; 2026-12-04] For Atreides against Harkonnen on this setup, test sustained tank production with trike support after economic expansion: 50 tanks built, five lost and all 16 building kills suggest useful finishing power. Support:ad12c9d7f3c1437ba486de4c47839e72,eba21a2b3a4c4ab0b94e3bcf971c03de,c213ca3c1e234b8a94cf2d49ff0713aa; against:-
- [hypothesis; 2026-12-04] For Harkonnen against Atreides on this setup, test a sustained Siege Tank core with mixed support: 16 built, three lost, and credited 37 unit plus eight building kills suggest useful finishing power, not proof of an optimal mix. Support:fc6169c145d74a088ad0c2996bfb7983; against:-
```

#### vanilla|size=128,base=medium,army=0,city=0,seed=8301,tech=9,credits=3000,symmetric=1|hard

```text
Curated playbook: vanilla|size=128,base=medium,army=0,city=0,seed=8301,tech=9,credits=3000,symmetric=1|hard
Updated 2026-12-04. Empirical lessons are not rules.
- [demoted; 2026-12-04] For Atreides against Harkonnen on this setup, test maintaining launchers alongside tanks and siege tanks through base cleanup: launchers received credit for 11 of 18 building kills in the elimination win. Support:dc62b9be2a9e463e89db3d592bad6195; against:04a78c7c37904dba84df68f7d22aeb7c
```

#### vanilla|size=64,base=fortress,army=0,city=0,seed=7301,tech=9,credits=3000,symmetric=1|brutal

```text
Curated playbook: vanilla|size=64,base=fortress,army=0,city=0,seed=7301,tech=9,credits=3000,symmetric=1|brutal
Updated 2026-12-05. Empirical lessons are not rules.
- [supported; 2026-12-05] For Harkonnen against Atreides on this fortress setup, test a delivered-credit reinforcement budget instead of withholding all military until 4–5 harvesters survive: repeated replacements never met that threshold, and military output stopped after six minutes. Support:ac848a0eb31244b8ad0e7c4ecf3fa6cf,0aa84b69222847c48914607c72337f45; against:-
- [demoted; 2026-12-05] For Atreides against Harkonnen on this fortress setup, test sustained Sonic Tank reinforcement from existing heavy factories once deliveries fund it: 20 built, three lost, and 55 credited building kills accompanied the elimination win. Support:5ebafd6444604effa803d2357b77a7b3,cf4324b05b4742119716ab6b9ad563a8,6f49f635b5b24f4497ca75a358e993fb,1bed21226dae4175b8720c3e9c9b0406,7e0268cdeb094418863edb68628543d4,1f14c567e0394da1ab69fef097ac85a0; against:4a9ba5505ac44b03a8cea47d31571cc1,207cb518dfbb4b388e5f5c8519a020cb
- [demoted; 2026-12-05] For Harkonnen against Atreides on this fortress setup, test sustained Tank reinforcement from the starting heavy factories as deliveries rise: 90 Tanks built and 56 credited building kills accompanied elimination despite 55 Tank losses. Support:af0e57875ee5426f97e02f085970ebbb,10a7b6a5960e4fc694ddf1d8e15fd408,eb5e95918ee746dd9e30c69d78706f92; against:3d2c8b0e9308430e9d8ebe3bf0012bf0
- [demoted; 2026-12-04] For Harkonnen on this fortress setup against Atreides, test sustaining launchers and siege tanks behind existing defenses: they credited 64 of 74 building kills, with only three combined losses, during the eventual elimination win. Support:2181fc59f76b4e60b58b9d726cf0e074; against:d60e5df65c3c49a68e12b3ba41bb6cb3
```

#### vanilla|size=64,base=fortress,army=0,city=0,seed=7301,tech=9,credits=3000,symmetric=1|hard

```text
Curated playbook: vanilla|size=64,base=fortress,army=0,city=0,seed=7301,tech=9,credits=3000,symmetric=1|hard
Updated 2026-12-05. Empirical lessons are not rules.
- [hypothesis; 2026-12-05] For Atreides versus Harkonnen in this fortress setup, test sustained Tank reinforcement from the starting Heavy Factories: 24 Tanks built, ten lost and 61 building kills accompanied native elimination without Sonic production. Support:dd102e4fa45f4701bd48cc42f31be207; against:-
- [demoted; 2026-12-05] In this Harkonnen-versus-Atreides fortress setup, test launcher-backed armor for sustained demolition: nine launchers suffered no losses and earned 31 building kills during the elimination win. Support:daf64850b337464490d80ea82fd19186,cd085b93535447fdb0ad9cedf3f9fd33,faae0283e43142a2b8f0e450d5be7ef5,23b90cc65e7f486283ba164631d4d325,511ce236e17a4090840fdd2e45fd56c4,283265a7e66342fcbd8ed8b82bba8ff5,9171987ef8854e428932fbe98098b1bb; against:e5a13a6c41ec4025b0c72914d88e34d0,33be6b16279d45bb811d9bdda512e005
- [demoted; 2026-12-05] For Atreides against Harkonnen in this fortress setup, test Sonic reinforcements behind early Tanks: Sonics recorded 38 building kills with two losses, while Tanks recorded 26 building kills with 25 losses during elimination. Support:1a4f933938954d3b973e3439b5a45a3b,78d588ac54bd405e881f112d75780d0f,161dfef606104173a713ee3eeda551a3,eed8142629824235b5d7865f38023f8c,f9d7f4d7f9254550993e178d9bba4261; against:97197f7b10d8424ab48b626bdc49ad2e,073519ab57d44dc6bf99d039b89ec19e,52f723a483e54249a40f45bb4264973f,b942d365e1e447968c1d5f58a12accc9,34ffaf54831e4edd9a053651227cc714,556e65388bc445e59c8764b97919fb75
```

#### vanilla|size=64,base=fortress,army=4,city=0,seed=7301,tech=9,credits=3000,symmetric=1|brutal

```text
Curated playbook: vanilla|size=64,base=fortress,army=4,city=0,seed=7301,tech=9,credits=3000,symmetric=1|brutal
Updated 2026-12-05. Empirical lessons are not rules.
- [supported; 2026-12-05] For Harkonnen against Atreides on this fortress setup, test sustained Launcher replenishment followed by base demolition: 23 were built, with 101 kills and 39 building kills credited during the eventual elimination win. Support:99bae282b0da4ffa86fc3582e173f50b,25d246be7b1f42e4a008a6abb2a3d972,57083c2981d840e392628f66bd0a0cd4; against:-
- [hypothesis; 2026-12-04] For Atreides against Harkonnen on this fortress setup, test sustained Sonic replenishment and restore a second production lane after losses; 32 Sonics built, three lost, and 46 credited building kills accompanied elimination. Support:f57de64878b04728af61be4a80813cb0; against:-
```

#### vanilla|size=64,base=fortress,army=4,city=0,seed=7301,tech=9,credits=3000,symmetric=1|hard

```text
Curated playbook: vanilla|size=64,base=fortress,army=4,city=0,seed=7301,tech=9,credits=3000,symmetric=1|hard
Updated 2026-12-05. Empirical lessons are not rules.
- [hypothesis; 2026-12-04] For Atreides against this Harkonnen fortress, test sustained Sonic Tank reinforcement from existing Heavy Factories after funding deliveries: 35 built Sonics earned 52 building kills in this elimination win. Support:e9e4351bec5d4b28a177b026f1068ef1; against:-
- [demoted; 2026-12-05] For Harkonnen against this Atreides fortress, test sustained Siege Tank and Launcher reinforcement for demolition: these types received credit for 59 of 73 building kills in the elimination win. Support:1bc250da8abb495396f5b5f917009ce5,0afa3ba95d934295a9a81c3cda32bd28,e2f0f410e29047909dc410ba432451bf,78a9bbf450854da68baddabee9d7d1d5; against:637fd81f23db4d3f971d69498eb9f6e2,4a875584fc4f43f5ad1c43be1973da7f
```

#### vanilla|size=64,base=medium,army=0,city=0,seed=7301,tech=9,credits=3000,symmetric=1|brutal

```text
Curated playbook: vanilla|size=64,base=medium,army=0,city=0,seed=7301,tech=9,credits=3000,symmetric=1|brutal
Updated 2026-12-05. Empirical lessons are not rules.
- [demoted; 2026-12-04] For Atreides against Harkonnen here, test sustained tank production after refinery expansion: 47 tanks built credited 15 of 17 building kills, and late replacement supported completed clearance without launcher production. Support:35d4ae3eecaa4d7c90223a4d77d7f62b,5ff1f7626e10440185418931bfaf6143,f13479ec2aad4a9d8caf46597058b344,c587aef4da7c47a8a4be3e228abecc4a,a6d618f644424fd98552fe6906dd3574,117c388dfd224aa78cdf82b692ce7184,0c1cfb07ebe146b390e6ba9378c2ca91,a4666cc2e2284f45b17ad9aafd3e91cc,55674df844b049539c9b2539f912784e,e4655eda26864bf5b1a8549d3a607071,9ef0bfb82e304f1e9f4f9f4c7a568fe8,168e3f44851d47b49065757b73270561; against:5cb52352fe6f48e08798233139903141,3184f93f3f934424bd05d965e835420e
- [demoted; 2026-12-04] Test tanks with launcher support for base clearance: here they credited 16 of 17 building kills while total army losses stayed at 500; preserve enough cleanup capability to finish surviving enemies. Support:8f75a50b71ce4edd817a3685a4198e1c,d640aae1779f497d81a19691a7604fb7,9da3dffaa8be41b7a5511e5e03af8c08,9fc768befe874670a1969445c12c0e93; against:dfb73dc9710f47cc9d8fc8ab0030c368,9ce08f0ce90c476ea913d50912bc7e8e,44ed11720d9646d59fbcef71806b9886,8e8d23fb717a44cbbaf73bdc83d36c37,ac7d6e2074cb4eb981a8d0fdbcbc5583,b7e0b91afc064e2e8ab75f1f51b1a7dd,420ca18b352e4965a7eb381e70daf938,63e57f8d308343e78cedb830a8af3c3f,2b9b069e9aa4498dba7f13a445eb229c,97c36a6d96664cf79ffd5e06dfe7bd37
```

#### vanilla|size=64,base=medium,army=0,city=0,seed=7301,tech=9,credits=3000,symmetric=1|easy

```text
Curated playbook: vanilla|size=64,base=medium,army=0,city=0,seed=7301,tech=9,credits=3000,symmetric=1|easy
Updated 2026-12-04. Empirical lessons are not rules.
- [supported; 2026-12-04] Once refinery capacity is ample, test funding the existing Tank/Quad factories rather than adding infrastructure; this game stopped at eight refineries and sustained production through enemy elimination. Support:3032e8a36100428fb1ff6b3c6d02c688,90e6b632124949cfb0e63abaa08b638c,30aab498a343455a9ade323f09a3bff7,acf4212014b645ac8c098634fefe5d7b; against:-
```

#### vanilla|size=64,base=medium,army=0,city=0,seed=7301,tech=9,credits=3000,symmetric=1|hard

```text
Curated playbook: vanilla|size=64,base=medium,army=0,city=0,seed=7301,tech=9,credits=3000,symmetric=1|hard
Updated 2026-12-05. Empirical lessons are not rules.
- [supported; 2026-12-05] For Atreides in this setup, test sustained production from the starting Heavy and Light factories after early refinery expansion. Eleven Tanks and 23 Trikes accompanied enemy elimination at 6:52 with only one Trike lost; no Starport was built. Support:25a35744e5a84117a8a66d5de8f8e0e7,e749006cbdf848a2bb51da1dab2556a5,84876fdba5154ba5a0b49186053f8b59,e2bce644cd574448a131bdafadc8ff88,c1737802a5604c6b998ae2ca95c7dbb3,2a2ef81c819d4073a0fea739dd362944,cb948c4ec64841b2aa774e1228af7612,296d66089ad544e38df507bb4eb835ac,42978f3e315d47fc926b63538530c010,d4be9793814d4463a554eb64abd77fa2,083fa1ea50ac4fac94f529eaf6c0d0ff,b86a14915e304099aae274e897562f2a; against:-
- [supported; 2026-12-05] For Atreides in this setup, test early Starport-backed mixed reinforcement pressure: deliveries accompanied growth from 300 army value at 4:16 to 5,150 at 8:12, followed by enemy elimination with an 11.53:1 exchange. Support:cde2f8ce19d749f599fa4fe8eaffef45,e4e3c83fc44f4499ac8fc198baf75279,8af21d6758214ad6b54b51ff13bcda8e,976127e9018b4375a66195e21b25d8e8; against:-
- [demoted; 2026-12-05] For Harkonnen in this setup, test sustained Tank/Quad production from starting factories after refinery expansion: 15 Tanks and 20 Quads accompanied enemy elimination at 7:30 with 700 value lost; no Starport was added. Support:acc50ac3fa0143d3be7b03439c238ebd,6e4e2660a96c4f81882edc624f8e60e1,21283c8bb9e641f094786f623f8b769c,ac9445ee54ab44f58a0aba0d690f10bb,7d501b7ec7ba4522a445ab9a75dcafec,223882c81ec3427b8ad0b9bf77854993,6380d2b45a5c4a8f91f75f11648925f3,61aee3763f4e46dd88e7578d7e1f3d5f,f311eed9dbb44c5796a3628711b6c2ea,5b6bf327d9114b31958b59386f48279f,7f24ed97a03449fabf7b154100feed19,7c50a99cd4d646f3ae2641d991030bf2; against:a06165c31cc1407b9fe2a50f0fc9f127,04e6bb25a05b4d16a025119013348630,7b917715de484849a99893d25c2f6575
```

#### vanilla|size=64,base=medium,army=0,city=0,seed=7301,tech=9,credits=3000,symmetric=1|medium

```text
Curated playbook: vanilla|size=64,base=medium,army=0,city=0,seed=7301,tech=9,credits=3000,symmetric=1|medium
Updated 2026-12-04. Empirical lessons are not rules.
- [supported; 2026-12-04] For Atreides on this setup, test Launcher-heavy reinforcement with mixed vehicle support after economic expansion: 13 Launchers suffered no recorded losses and earned 13 of 17 building kills in this elimination win. Support:f039d9097d9444fa9fb23656fdb21da6,3e015ed2aa7343c987d4589f8099b01f; against:-
```

#### vanilla|size=64,base=medium,army=0,city=0,seed=7302,tech=9,credits=3000,symmetric=1|brutal

```text
Curated playbook: vanilla|size=64,base=medium,army=0,city=0,seed=7302,tech=9,credits=3000,symmetric=1|brutal
Updated 2026-12-04. Empirical lessons are not rules.
- [hypothesis; 2026-12-04] For Harkonnen against Atreides here, test sustained siege-tank reinforcement through a poor midgame exchange: all ten siege tanks survived, credited with 43 kills and six building kills as the exchange recovered from 0.83 to 3.14. Support:243664352caa4bb9828c8fb4c7251a20; against:-
```

#### vanilla|size=64,base=medium,army=0,city=0,seed=7302,tech=9,credits=3000,symmetric=1|hard

```text
Curated playbook: vanilla|size=64,base=medium,army=0,city=0,seed=7302,tech=9,credits=3000,symmetric=1|hard
Updated 2026-12-04. Empirical lessons are not rules.
- [supported; 2026-12-04] For Atreides on this setup, test sustained production from the starting heavy factory before adding another: 22 tanks were built with zero recorded heavy-factory idle time and credited all 16 building kills in the elimination win. Support:1a19a6feb8c54ff28bfd5e8d2d7c44ca,8a3b49027eb54b7aa3493d82c3ca8e73,316cfc55c8814d59ad9c4733502120ef; against:-
- [hypothesis; 2026-12-04] For Harkonnen on this setup, test forward rocket-turret cover followed by siege-tank/launcher reinforcement against Atreides mixed waves: turrets credited 23 kills, while siege tanks credited nine building kills during the eventual elimination. Support:a84634ee953d4da7ab5e948d906d2832; against:-
```

#### vanilla|size=64,base=medium,army=0,city=0,seed=8302,tech=9,credits=3000,symmetric=0|brutal

```text
Curated playbook: vanilla|size=64,base=medium,army=0,city=0,seed=8302,tech=9,credits=3000,symmetric=0|brutal
Updated 2026-12-04. Empirical lessons are not rules.
- [hypothesis; 2026-12-04] For Atreides in this setup, test early refinery expansion followed by Starport and mixed ground reinforcements: this run reached six refineries, then converted rising delivered income into enemy elimination without building losses. Support:490ea27cbeba409bbdb2d9a45fd57ba7; against:-
```

#### vanilla|size=64,base=medium,army=0,city=0,seed=8302,tech=9,credits=3000,symmetric=0|hard

```text
Curated playbook: vanilla|size=64,base=medium,army=0,city=0,seed=8302,tech=9,credits=3000,symmetric=0|hard
Updated 2026-12-04. Empirical lessons are not rules.
- [hypothesis; 2026-12-04] For Harkonnen against Atreides here, test sustaining siege tanks alongside mixed reinforcements: all eight survived, credited 20 unit and five building kills, and contributed during the late exchange recovery and elimination. Support:257320dd47524adcbb9d309dfe6eb356; against:-
- [demoted; 2026-12-04] For Atreides against Harkonnen here, test sustaining siege tanks with mixed reinforcements and Starport deliveries: all seven siege tanks survived and were credited with 30 unit and eight building kills in the elimination win. Support:71ac863ada404a48b75d097ed7725d8d,3b7532b50aca44b6bbb772fb1d3463f9; against:d8fc5d005a4f442fbadf4bdee68e215c
```

#### vanilla|size=64,base=medium,army=3,city=0,seed=7301,tech=9,credits=3000,symmetric=1|brutal

```text
Curated playbook: vanilla|size=64,base=medium,army=3,city=0,seed=7301,tech=9,credits=3000,symmetric=1|brutal
Updated 2026-12-05. Empirical lessons are not rules.
- [supported; 2026-12-05] For Atreides, test converting the expanded economy into Launcher-led followthrough with siege and aircraft support: 15 Launchers built here received credit for 43 unit and ten building kills in the elimination win. Support:80318089a478403bb7c0a9cd32f72bed,e48a8d57d8ad4faa96919e95ffd5a3d3; against:-
- [hypothesis; 2026-12-04] For Atreides, test following economy expansion with Sonic Tanks alongside Siege Tanks and Launchers: seven Sonics survived here and received credit for 22 unit and seven building kills during the elimination win. Support:9354c45f3e904bb1820eb51e9585e2bd; against:-
```

#### vanilla|size=64,base=medium,army=3,city=0,seed=7301,tech=9,credits=3000,symmetric=1|hard

```text
Curated playbook: vanilla|size=64,base=medium,army=3,city=0,seed=7301,tech=9,credits=3000,symmetric=1|hard
Updated 2026-12-05. Empirical lessons are not rules.
- [demoted; 2026-12-05] For Harkonnen in this setup, test following favorable early attrition with Launcher and Siege Tank reinforcement: these types received credit for 15 of 18 building kills as the match reached native enemy elimination. Support:55f98c2386a94f7dad0af509bc875c6a; against:56b1323a1d924daeb3a101599d75db1e
```

#### vanilla|size=64,base=medium,army=4,city=0,seed=7301,tech=9,credits=3000,symmetric=1|brutal

```text
Curated playbook: vanilla|size=64,base=medium,army=4,city=0,seed=7301,tech=9,credits=3000,symmetric=1|brutal
Updated 2026-12-05. Empirical lessons are not rules.
```

#### vanilla|size=64,base=medium,army=4,city=0,seed=7301,tech=9,credits=3000,symmetric=1|hard

```text
Curated playbook: vanilla|size=64,base=medium,army=4,city=0,seed=7301,tech=9,credits=3000,symmetric=1|hard
Updated 2026-12-05. Empirical lessons are not rules.
```


## Sol frozen-book heldout and transfer: completed,negative

All16model evaluation cells and8matched QuantBot controls are scored and reviewed,with no native replay. The earlier4-game-per-arm training row is included for comparison. All use QuantBot Hard for both commanders;this is a non-ranked knowledge treatment.

|Phase|Arm|Wins|Mean min|Income/min|Army built|Army lost|Exchange|Calls|Format failures|
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
|training|on|3/4|11.37|831.04|8500.00|4472.50|1.077|64|0|
|training|off|2/4|12.08|1102.99|9000.00|6435.00|0.433|85|0|
|training|control|2/4|13.12|1017.22|8075.00|2702.50|1.140|0|0|
|heldout|on|4/4|11.51|1026.52|9650.00|3222.50|3.374|47|0|
|heldout|off|4/4|11.01|1207.41|9512.50|2147.50|4.627|47|0|
|heldout|control|2/4|12.13|1048.73|7925.00|3512.50|0.874|0|0|
|unseen-map|on|1/4|24.35|1784.36|33312.50|32192.50|0.633|155|0|
|unseen-map|off|2/4|23.24|2209.00|35637.50|25822.50|0.703|147|0|
|unseen-map|control|3/4|22.37|2259.31|36312.50|17870.00|1.564|0|0|

Training uses seeds44–47. Heldout uses48/49,both houses and starts,on the same generated64,mapseed7301,medium-base/no-army setup(cap30min). Transfer uses the same48/49cases on a previously unplayed generated96,mapseed9351,asymmetric fortress-base/no-army setup(cap60min),with the general book only. Transfer changes starting base as well as geometry;it does not isolate a map-size effect. ON advice remains frozen;later live reviews cannot change these evaluation prompts.

**No demonstrated learning gain:** heldout wins tie4/4,but ON is slower and earns less. On transfer,ON wins1/4 versus OFF2/4 and control3/4,and again has lower income and longer games. These four-pair cells are too small for a general causal claim. The training3/4-versus2/4 advantage did not reproduce as a heldout/transfer benefit.

### Sol matched curve

Cells are outcome,game minutes/income per minute/exchange. House0=Harkonnen,1=Atreides.

|Phase/seed/house/start|ON|OFF|QuantBot|
|---|---|---|---|
|training/44/0/normal|L 18.37/777.96/0.275|L 14.58/969.93/0.118|L 13.35/533.64/0.315|
|training/45/1/swap|W 9.06/822.52/6.341|W 8.54/1236.77/7.495|W 11.50/1515.97/5.470|
|training/46/0/swap|W 8.43/915.99/9.430|L 14.10/1003.15/0.104|L 13.70/542.77/0.255|
|training/47/1/normal|W 9.64/807.67/3.273|W 11.08/1202.11/4.586|W 13.91/1476.48/9.229|
|heldout/48/0/normal|W 11.48/1179.77/3.733|W 11.26/1171.16/9.367|L 10.72/539.40/0.067|
|heldout/49/1/normal|W 14.96/940.30/1.784|W 11.08/1138.35/3.595|W 13.16/1485.26/4.109|
|heldout/48/0/swap|W 9.89/936.04/11.738|W 9.75/1310.89/11.505|L 13.42/715.11/0.124|
|heldout/49/1/swap|W 9.70/1049.97/3.371|W 11.94/1209.22/2.169|W 11.20/1455.14/6.311|
|unseen-map/48/0/normal|L 28.88/1707.45/0.608|L 29.85/2037.44/0.434|L 22.62/1395.75/0.318|
|unseen-map/49/1/normal|L 19.04/1164.61/0.160|L 21.80/1681.43/0.184|W 25.04/2123.58/2.057|
|unseen-map/48/0/swap|W 23.28/2388.03/2.543|W 22.81/2444.93/2.695|W 19.66/2119.66/4.360|
|unseen-map/49/1/swap|L 26.20/1877.37/0.390|W 18.51/2672.22/2.044|W 22.14/3398.28/2.789|

Evidence: `heldout-learning/sol/{rows,summary}.json`,the12training receipts and24evaluation native rows(36unique game IDs). The first coordinator reported8operational errors,all `ModuleNotFoundError: agent_seat_watch` during control-review recovery after mixed old/new imports;they were not failed games. A coherent-source resumable pass recovered all8existing controls without replaying scored games. The evaluation lock stayed owned by the live resume process;no stale-lock deletion or game interruption occurred. Sonnet evaluation remains in progress.

