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

