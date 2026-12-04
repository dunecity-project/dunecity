# QuantBot anti-rush results — 4 December 2026

Stefan: “propose some changes from medium difficulty onwards which allow quantbot to better handle the LLMs rush strategy - test (again make these toggle options for the ai, not a game option) so we can test”. Follow-up: let the commander launch its **first** wave with the affordable early force it has paid for, without holding a launch the native policy already permits.

All results below are for the **treated opponent QuantBot**, not the LLM/builder seat. W/L/T means win/loss/time-limit draw; times are game minutes. Scores remain +1/-1/-0.25, with no kill-value adjudication. These are small, selected research samples, not promotion or release qualification.

## Switches and native acceptance

All four are independent `[Force Concentration]` QuantBot settings, shipped **0**, active only for Custom Medium/Hard/Brutal, never campaigns or builder-only helpers. They are AI toggles, not game options, and none was added to `DEV_SWITCHES`.

| Switch | What was actually proved | Result |
|---|---|---|
| RushArmySpending | Real affordable current-tier orders complete paid military units; preserves existing worker, recovery and accepted-queue funding. | Native activation and births in both houses and all three difficulties. |
| RushUpgradeDelay | Real optional upgrade/purchase holds, no premature producer upgrade, and current-tier military births. | Native positive cases and negative scope cases pass. |
| RushFirstWave | Only the first wave's readiness/value gate may fall to at most 2,400. The existing smaller native minimum is never raised; unit-count, visibility/target, defence ownership, repair and army-safety gates remain. An under-ready first wave uses the existing nominal 15-second retry; actual checks are quantized by the AI update cadence (the observed retry spacing can be 16 seconds). | Six Base-tempo house/difficulty cases launch 2,500–2,550 paid value at 2:26/2:44; every dispatched member moves at least six tiles. A separate shipped-Swarm case launches its already-legal 2,000-value first force at 2:10 instead of 3:22. |
| RushStartKitGuard | Uses saved **own** initial army and initial High Tech Factory, not surviving units or enemy knowledge. With an initial army at least 2,400 or initial High Tech Factory, all rush interventions stand down. | Both protected starting-kit types retain the complete OFF native world; four full controls also replay exactly. |
| First-wave boundary | The saved `customWave.launched` latch disables both the relaxation and extra retry after the first launch. | Native boundary assertions pass; all eight new Medium ON games contain exactly one commander launch and zero commander retries after it. Later native waves still occur. |
| Enemy-only treatment | The builder commander receives none of the candidate overlays. | Native HOUSE_STYLE acknowledgement and zero builder-side switch events in measured games. |

The 2,400 value and six-minute production window are explicit experimental choices, not game-rule changes. Spending/Delay require an income source, yard and ground factory and stop at 2,400 completed army value or minute six. The commander is first-wave-only, not a six-minute override. It changes no production budget, prices, damage, fog or unit limits. The guard is a separate switch, not an unreported condition baked into the other switches.

Native activation was green **before** the fresh scores were admitted: `b8119775cf933c3a803bb3122abae4b7130c0848`, Mini queue `20261204T202231-anti-rush-first-wave-proof-45e85f`, **7/7**, followed to terminal and its report read. This includes `quantbot_anti_rush`, its config round-trip/OFF-hash test, genome registry, builder-seat API and all three `quantbot_air-defense_*` tests. Earlier failed proof attempts remain preserved; no assertion was loosened. The Base-tempo proof still requires at least 2,400 paid value, and the additional Swarm case explicitly protects the native smaller launch.

## Medium ordinary-play regression

All 16 new ordinary games completed on the same pinned native image. The opponent is a non-rushing native QuantBot builder, not M4. The guard does not apply to these vulnerable starting kits, so the three-switch and guarded four-switch results are identical.

| QuantBot | Start | OFF | Spending + Delay | + FirstWave, either guard setting | First wave min | Paid-unit damage before 6m |
|---|---|---|---|---|---|---|
| Atreides | normal | W 11.62 | L 24.89 | W 17.16 | 2.57 | 4549 |
| Atreides | swapped | W 11.96 | L 24.75 | W 6.29 | 2.57 | 6900 |
| Harkonnen | normal | L 12.59 | L 12.88 | W 6.83 | 2.31 | 7695 |
| Harkonnen | swapped | L 13.39 | L 13.02 | W 7.43 | 2.57 | 6207 |

The original **outcome** regression is gone in this sample: OFF 2/4 wins, Spending+Delay 0/4, adding FirstWave 4/4. All four cases actually launch at 2:18–2:34, rather than three never launching and the fourth waiting until 13:49. Paid units inflict 4,549–7,695 damage before minute six and 3,334–4,907 in the two minutes after the first launch; no retreat/defence-response event is recorded after these ordinary launches.

The Atreides normal-start win is **still slower than OFF**: 17.16 versus 11.62 minutes. Its early wave leaves with 2,400 at 2:34; its next native wave does not leave until 13:54 (3,300 value, readiness 2,880). That is a measured remaining tempo cost, not a hidden clean sweep. FirstWave deliberately does not relax that later-wave gate. The other three new ON games finish sooner than OFF.

## Four protected-start ordinary controls

These are Hard, both houses, normal map start; Pre-armed is the existing `army=3` starting kit (artifact alias `army5000`), and Fortress uses the authored advanced starting kit. All 12 new games completed.

| QuantBot | Starting kit | OFF | Original Spending + Delay | + FirstWave, no guard | + FirstWave + guard |
|---|---|---|---|---|---|
| Atreides | Pre-armed | L 5.08 | L 7.77 | L 9.23 | L 5.08 |
| Atreides | Fortress | W 23.35 | W 22.16 | W 21.74 | W 23.35 |
| Harkonnen | Pre-armed | W 10.42 | W 8.87 | W 8.34 | W 10.42 |
| Harkonnen | Fortress | W 17.14 | L 20.02 | L 20.02 | W 17.14 |

The unguarded combination still loses the Harkonnen Fortress win. The guard restores **all four** OFF results, terminal cycles and complete world digests: 3/4 wins OFF and guarded, 2/4 without the guard. It records 190/225/225/225 real stand-down decisions and zero production/commander interventions in the protected cases.

Strict guarded replay also reproduces the original OFF games: **6,328 native checkpoints and 655 order batches**, no model calls. A replay-helper whole-second rounding error initially rejected a one-cycle boundary; using the existing exact-cycle transport fixes it while retaining every cycle/digest/outcome/turn/receipt assertion. Failed evidence is retained, not waived.

## Completed free 48-cell mirror aggregate

Original two-switch image: Medium/Hard/Brutal × both houses × normal/swapped × OFF, Spending alone, Delay alone, both. Every ON arm fires and completes its proximate paid-production effect in **12/12** games. This table does **not** contain the new commander or guard.

| Difficulty | OFF W-L-T | Spending alone | Delay alone | Spending + Delay |
|---|---|---|---|---|
| Hard | 2-2-0 | 2-2-0 | 4-0-0 | 3-0-1 |
| Brutal | 1-3-0 | 3-1-0 | 3-1-0 | 3-1-0 |
| Medium | 2-2-0 | 2-2-0 | 1-3-0 | 0-4-0 |

Only one timeout: Hard Spending+Delay, 1/4; all other arms have 0/4 timeouts per difficulty. All draws retain the negative draw score. Full 48 rows and per-arm aggregates are in `mirror-48-aggregate.json`; do not turn the harmful Medium result into a general “anti-rush improvement”.

## Earlier M4 evidence, not pooled with fresh games

| Historical arm | QuantBot result | Scope |
|---|---|---|
| Spending alone | 0/3 wins | Hard; completed paid orders in all three, no main wave. |
| Delay alone | 1/2 wins | Hard; one builder house, both starts. |
| Spending + Delay | 2/2 wins, versus OFF 0/2 | Hard normal-start pair, both QuantBot houses. Paid opening orders complete 14/15; paid units deal 4,936/2,927 damage before minute six. |

The previous guard preserves those two recorded M4 defeats at 3,031 checkpoints/162 batches, but this is transcript replay, **not fresh model decision evidence**. Two inherited live games were no longer running at continuation: they ended without score files. Their partial traces and ledger reservations remain; neither is scored or silently restarted.

The exact-cycle replay helper subsequently passed the same complete Mini target set at `1d17bbb543b8b75daadded7f872e5d826d1467c7`, queue `20261204T203537-anti-rush-exact-replay-420945`: **7/7**, terminal wait plus report. This is a harness-only tail, not a different engine used for the model games.

## Fresh M4 completed results (snapshot; unfinished cells are not scores)

| Difficulty | OFF W–L–T | S+D+W W–L–T | S+D+W+G W–L–T |
|---|---|---|---|
| Hard | 0–4–0 (4 games) | 2–2–0 (4 games) | 2–2–0 (4 games) |
| Brutal | 0–4–0 (4 games) | 1–3–0 (4 games) | 2–2–0 (4 games) |
| Medium | 1–3–0 (4 games) | 2–0–0 (2 games) | 0–0–0 (0 games) |

| Difficulty | QuantBot | Start | Arm | Q result / min | Q army @ sampled min ≤4 | First wave / min |
|---|---|---|---|---|---|---|
| Hard | Atreides | normal | OFF | L 11.72 | 300 @3.94 | none |
| Hard | Atreides | normal | S+D+W | W 8.23 | 2280 @3.47 | 3.80 |
| Hard | Atreides | normal | S+D+W+G | W 9.96 | 2250 @3.78 | 6.57 |
| Hard | Atreides | swapped | OFF | L 8.19 | 300 @3.95 | none |
| Hard | Atreides | swapped | S+D+W | L 9.64 | 1650 @3.72 | 2.31 |
| Hard | Atreides | swapped | S+D+W+G | L 16.39 | 1800 @3.99 | 2.31 |
| Hard | Harkonnen | normal | OFF | L 10.74 | 800 @3.87 | none |
| Hard | Harkonnen | normal | S+D+W | W 11.94 | 1800 @3.91 | 2.41 |
| Hard | Harkonnen | normal | S+D+W+G | W 6.51 | 2200 @3.81 | 2.73 |
| Hard | Harkonnen | swapped | OFF | L 8.19 | 800 @3.85 | none |
| Hard | Harkonnen | swapped | S+D+W | L 14.98 | 800 @3.88 | 2.04 |
| Hard | Harkonnen | swapped | S+D+W+G | L 18.50 | 1860 @3.82 | 2.04 |
| Brutal | Atreides | normal | OFF | L 9.65 | 0 @3.96 | none |
| Brutal | Atreides | normal | S+D+W | L 10.50 | 900 @3.99 | none |
| Brutal | Atreides | normal | S+D+W+G | L 15.18 | 900 @3.80 | none |
| Brutal | Atreides | swapped | OFF | L 8.66 | 0 @3.87 | none |
| Brutal | Atreides | swapped | S+D+W | L 10.18 | 900 @3.94 | 2.31 |
| Brutal | Atreides | swapped | S+D+W+G | L 13.96 | 2400 @3.99 | 2.31 |
| Brutal | Harkonnen | normal | OFF | L 13.37 | 650 @3.94 | none |
| Brutal | Harkonnen | normal | S+D+W | W 7.62 | 2500 @3.91 | 3.37 |
| Brutal | Harkonnen | normal | S+D+W+G | W 6.38 | 2200 @3.95 | 2.57 |
| Brutal | Harkonnen | swapped | OFF | L 12.26 | 200 @3.44 | none |
| Brutal | Harkonnen | swapped | S+D+W | L 15.12 | 1800 @3.90 | 2.04 |
| Brutal | Harkonnen | swapped | S+D+W+G | W 13.03 | 2030 @3.85 | 2.04 |
| Medium | Atreides | normal | OFF | W 23.62 | 0 @3.88 | 19.20 |
| Medium | Atreides | normal | S+D+W | W 12.11 | 2400 @3.02 | 5.51 |
| Medium | Atreides | swapped | OFF | L 14.79 | 600 @3.99 | none |
| Medium | Harkonnen | normal | OFF | L 11.05 | 650 @3.85 | none |
| Medium | Harkonnen | normal | S+D+W | W 15.60 | 2000 @3.93 | 2.31 |
| Medium | Harkonnen | swapped | OFF | L 8.31 | 650 @3.99 | none |

Two original Hard attempts ended onHTTP529 and were replaced by fresh games under the retry client; both failures remain censored. A Medium no-guard Atreides-swapped attempt ended at723.232s with a model DecisionFormatError after two invalid responses (overlong standing plan, then non-array orders). This is a **model-format failure**, not infrastructure, a strategic loss, draw or QuantBot win. Live games and unstarted cells are not counted.

## Hard first-wave diagnosis

| Q/start | Arm | Q result/min | Q army ≤4m | Q first wave min/value | First cohort lost ≤4m | First cohort lost next120s |
|---|---|---|---|---|---|---|
| H normal | S+D+W | W 11.94 | 1800 | 2.41/2200 | unknown | unknown |
| H normal | S+D+W+G | W 6.51 | 2200 | 2.73/2000 | 0/9 | 0/9 |
| H swapped | S+D+W | L 14.98 | 800 | 2.04/2200 | 7/10 | 7/10 |
| H swapped | S+D+W+G | L 18.50 | 1860 | 2.04/2000 | 3/9 | 3/9 |
| A normal | S+D+W | W 8.23 | 2280 | 3.80/2350 | unknown | unknown |
| A normal | S+D+W+G | W 9.96 | 2250 | 6.57/2100 | unknown | unknown |
| A swapped | S+D+W | L 9.64 | 1650 | 2.31/2100 | 8/11 | 9/11 |
| A swapped | S+D+W+G | L 16.39 | 1800 | 2.31/2100 | 5/11 | 5/11 |

| Q/start/arm | Wave value | Cohort deaths ≤4m: rocket/tank/light | M4 nominal army at deaths | Rocket hits next120s | M4 first main wave/min |
|---|---|---|---|---|---|
| A swapped S+D+W | 2100 | 4/3/1 | 1000–1700 | 45 | 7.35 |
| H swapped S+D+W | 2200 | 4/1/2 | 750–1350 | 56 | 10.24 |
| H swapped S+D+W+G | 2000 | 3/0/0 | 300–450 | 34 | 14.11 |
| H normal S+D+W+G | 2000 | 0/0/0 | none | 5 | none |
| A swapped S+D+W+G | 2100 | 0/1/4 | 900–1900 | 0 | 11.16 |

The fixed-size hypothesis is only partial: rocket crossfire accounts for many swapped losses, while one guarded Atreides cohort dies to mobile units in the field. Nominal M4 values at deaths are reconstructed from births/deaths and public unit prices, not future or hidden information. Unknown normal cohorts are not assigned invented casualty counts.
Two completed Brutal Atreides-normal games never formed a main wave: losses at10.50min without the guard and15.18min with it. The spending arm completed16/20 tagged paid orders; their highest **recorded surviving** army values were only1,050/1,200, below the unchanged native Swarm1,800-value minimum. The commander shortened retries33/41 times (9/14 at the wave-readiness gate), but no first-wave release occurred. These are not evidence of a successful commander release, and no release benefit is credited to it in those cells. The available observations indicate attrition/insufficient surviving force, not a repeat of the Medium2,400–2,500-value funded-but-idle case.

## Ready-base follow-on acceptance (5 December)

Requested: fixes for Medium–Brutal, only for a side that **starts with working factories and no army**, not a bare yard, fortress or pre-built army. Every new behaviour is an independent default-0 QuantBot switch, never a game option or `DEV_SWITCHES` entry. No assertion is relaxed. The first-wave strength hold is separate from `RushFirstWave`, whose own never-delay contract is retained.

| Requested behaviour | Required native observation before any score counts | Current result |
|---|---|---|
| One early third refinery, not a boom | Exactly one additional Refinery admitted in the first20s; three complete refineries by30s including legal native foundation work; a third worker arrives, and paid military production completes in parallel. Both houses and Medium/Hard/Brutal. | Not tested |
| Visible-defence-aware first-wave gate | First force held below the legitimately visible mobile army plus target/approach defence, with overlapping rocket coverage weighted; it then launches with sufficient value and marches. OFF does not add this hold; later waves retain their native gate. | Not tested |
| Delay initial transport capital | No initial paid Carryall or High Tech Factory before an adequate army exists; real military production continues rather than merely hoarding cash. Exact adequacy rule must be recorded with its measured result. | Not tested |
| State scope, every new switch | Construction-Yard, fortress and pre-built-army worlds reproduce the OFF digest; an initially bare yard cannot become eligible merely by constructing a factory later. | Construction-Yard/new-switch coverage not yet tested; existing guarded fortress/pre-armed controls pass above. |
| Strength / ordinary play | Free4-cell mirrors first (both houses, both starts) at each difficulty; then fresh M4 OFF/current-set/new-arm comparisons on matching immutable native/harness inputs. | New arms not tested |

The30s refinery completion tolerance permits the native legal foundation sequence; it is not permission to postpone the initial decision beyond20s or buy several refineries.

## What has not qualified for promotion

All four switches remain **0 by default** and are not in `DEV_SWITCHES`. These results are development evidence, not permission to enable them globally. In particular, the following mandatory broad controls have **not been run for this candidate and are not waived**:

- The vanilla and Dune2R `quantbot_all_against_atreides` sets.
- The full scenario matrix, including mode, difficulty, team and start-kit coverage; a scenario smoke selection is not the full matrix.
- `quantbot_ffa_army_deploys` and a quiet Mini `perf_regression` run.
- The fixed 26-game promotion control batch: all 13 maps at seeds 10801 and 11810, candidate-only overrides, retaining at least 75% native wins.
- AAA2 and the 66 campaign controls alongside that batch. Outpost remains **120 game minutes**: neither a shortened run nor a 60-minute draw substitutes for it.
- A paired 95% score interval above zero and no regression on Fortress, Brutal or `/weak`. This small, single-map study does not establish that requirement.

No AWS machine was started for this work. This worker has not pushed, published, released or changed a production default.

## Reproduction and source provenance

The study uses one generated, symmetric 64×64 skirmish map (map seed7301), tech9, 3,000 credits, medium base, no starting army, city mode off and fog off. Game seed42 gives the builder Harkonnen and QuantBot Atreides; seed43 gives the builder Atreides and QuantBot Harkonnen. Both normal and swapped starts are measured. A timeout at30 game minutes is a negative draw (score−0.25), never a win. Times in the tables are **game time**, not provider latency. Army samples at minute4 are the last available observation at or before that minute, not interpolated or exact-time samples.

The LLM opponent is MiniMax-M4 through the loop's direct-API engine, low effort, with the existing standing-plan, wake and management policy. There is no model fallback. The availability repair retries the same paused request/model on transient transport/provider failures; it does not advance the game during the wait. Native replay evidence reuses recorded builder orders and makes **zero model calls**; it is not another fresh LLM match.

Preparation was done under the workspace wrapper. Every LLM game then ran directly from an immutable pinned copy outside the project mutex. Evidence is retained in `/Users/stefan/Documents/projects/outputs/quantbot-anti-rush-20261204/`.

| Evidence / change | Source or receipt |
|---|---|
| Original two switches | Shared8ca06359a507b85194d298c07260f3d507373aaa |
| Guard + first-wave chain | Private3d6f79444b7b29f99d0657adafde6cbb1d5dfe92,8f93a4930d534b6a1913f95ddd6d1d6b334990bc,b8119775cf933c3a803bb3122abae4b7130c0848; integrated81036feb4001be7f4dae415b4993a440ea7cd5ef |
| Exact-cycle replay repair | Private1d17bbb543b8b75daadded7f872e5d826d1467c7; integratedc13a332f268ca7a7bc11bed244a775d42c27d76f |
| Preserve native int64 readiness | Privatebddde0725e896d10e0ace3680f23a23b6cfbcf87; integrated1159d676e8b75f7b779e79faa38b0cf03e4416b3 |
| Provider availability / record-only accounting | Canonical767706246680ca2ab40bf889ed98e834cb44472b; integratedb15a291b767131ee559d33cf70ddf404952468cb; exact private pin56d53d0076f57daeef8d82689d052f306b8854cd |
| First-wave runtime | `runtime-commander.json`, native SHA256`c147662a40ad22258557a976d0c0295f734bc9d3398baf83d0391b0256169f3e` |
| Final AI / reliable-client runtime | `runtime-commander-width.json` and `runtime-commander-reliable.json`, identical native SHA256`e7c84bb3bafb6cb7a73a571d95cfc1b830da4abad8a13f7125befc76295bf7f3` |
| Native ordinary results | `native-commander-medium/rows.json`, `native-commander-protected/rows.json`, `commander-native-results.json`, `medium-residual-tempo.json` |
| Original mirror aggregate | `mirror-48-aggregate.json`, original `native-initial/*/rows.json` and `native-singles/*/rows.json` |
| Fresh model rows | `models-commander/rows.json`; completed replacements under `models-commander-requeued/hard/`; censored originals retained in `m4-censored-attempts.json` |
| Exact guarded ordinary replay | `commander-parity-exact/*/replay-proof.json` |
| Final-width replay evidence | `width-parity-prefix-summary.json`, `width-parity/**/replay-proof.json` |

The readiness helper only takes the minimum of the existing **int64** requirement and2,400. The follow-on width fix preserves unchanged thresholds even above32-bit range; its native assertions use3,000,000,000 to check the first-wave cap and the unchanged later-wave requirement. This is not a change to the native threshold formula.

### Targeted queue gates actually read

Only terminal `dunecity-queue wait` plus the corresponding report counts below. Every batch is Mini-only, with the same seven selections: `quantbot_anti_rush`, `quantbot_anti_rush_config`, all three `quantbot_air-defense_*` mod variants, `genome_registry_contract` and `agent_builder_seat`.

| Queue job | Result |
|---|---|
| `20261204T202231-anti-rush-first-wave-proof-45e85f` |7/7PASS; native first-wave activation, paid births and marching proof |
| `20261204T203537-anti-rush-exact-replay-420945` |7/7PASS; exact-cycle helper repair |
| `20261204T211403-anti-rush-readiness-width-26901a` |7/7PASS; final native AI image / int64 no-delay boundary |

The two initial failures remain recorded: a probe-resolver compilation typo, followed by a fixture that incorrectly expected the shipped Swarm tempo's native1,800-value minimum to be at least2,400. The latter was corrected by keeping the ≥2,400 assertion in a fixed Base-tempo proof and adding a separate Swarm no-delay proof. No assertion was loosened. The availability client's isolated11-test result is supplementary harness evidence, not an extra native queue pass.
