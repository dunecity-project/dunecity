# QuantBot anti-rush experiments — 4 December 2026

Stefan: “propose some changes from medium difficulty onwards which allow quantbot to better handle the LLMs rush strategy - test (again make these toggle options for the ai, not a game option) so we can test”.

## Proposal and acceptance

All switches are independent `[Force Concentration]` QuantBot settings, default **0**, not menu/game rules. The opening applies only to Custom Medium/Hard/Brutal, never campaigns or builder-only helpers, with a standing yard, refinery/worker and ground factory. It ends at 2,400 completed military value or six game minutes. It reads only the bot’s own assets; existing visible-aircraft responses and placement/army safety remain authoritative.

| Switch | Observable acceptance, before any score counts | Assertion |
|---|---|---|
| RushArmySpending | At least one real affordable ground order and one paid military birth, without taking accepted queue commitments or the first two workers’ funding. | `quantbot_anti_rush` |
| RushUpgradeDelay | At least one real optional purchase/upgrade hold; no fresh producer upgrade while restricted; at least one current-tier military birth. Foundation/recovery and observed anti-air upgrades are exempt. | `quantbot_anti_rush` |
| EconomySeed prototype — NOT TESTED, parked | No activation: the existing AI siting policy found no additional refinery site. Excluded from the candidate and installer. | No score admitted |
| BasicMix prototype — NOT TESTED for Atreides, parked | Hard Harkonnen produced two basic units; Hard Atreides produced none in three minutes, exactly like its OFF control. Excluded from the first candidate rather than weakening its paid-birth assertion. | No Atreides score admitted |
| OFF / scope | No activation with all switches OFF, below Medium, with an adequate army, after six minutes or in campaign mode. OFF native digests must match the frozen baseline. | `quantbot_anti_rush`, matched native controls |
| Enemy-only treatment | Only the opponent’s QuantBot receives the overlay, on both house identities and both map starts. The builder commander remains native. | Native `HOUSE_STYLE` and configuration receipts |

The army floor and time window are bounded experimental choices, not game-rule changes. EconomySeed was parked on Stefan’s instruction after its real activation gate rejected it; no siting, foundation or safety rule was relaxed. No new turret controller is added: the existing rules forbid non-rocket structures in enemy Rocket Turret fire and allow Rocket Turrets only within at most one enemy Rocket Turret’s range. No prices, damage, fog or unit limits change.

## Evidence standard

LLM OFF baseline: SeatSkirmish’s eight completed MiniMax-M4 games, Hard/Brutal × Harkonnen seed 42 / Atreides seed 43 × normal/swapped, on symmetric 64×64 map seed 7301, technology 9, 3,000 credits, medium base, zero army, fog OFF; 30-minute limit, low effort, standing plans, 60-second/all wakes, detail 6 and management reports ON. These eight OFF games all won. They are a small sample on one geography, not a general strength estimate.

Each ON arm must record its own activation and immediate effect in the measured games. Fewer than half of house-games reaching the effect means **NOT TESTED**, never “no benefit”. Record army values at minutes 2/4/6, first main-wave time and actual defensive engagement, including normal non-rushing QuantBot controls. If a funded early army neither launches nor defends, test the separate commander-side switch before interpreting its score.

The current mandatory regression controls are vanilla and Dune2R All Against Atreides, scenario matrix (full tier for broad economy/mix/timing changes), FFA army deployment, the three `quantbot_air-defense_*` cases and Mini performance. `docs/ai-scenario-matrix.md`, “Fixed promotion controls”, additionally requires controls26 (13 maps × seeds 10801/11810, candidate-only, at least 75% of native wins retained), AAA2 and campaign66 for promotion; Outpost’s 120-minute schedule may not be shortened. Historical 1.0.796/1.0.807 numbers are not substitutes. This work uses Mini only. Stefan removed the MiniMax spending cap; the separate task ledger records every reported charge. SeatSkirmish’s files remain read-only.
