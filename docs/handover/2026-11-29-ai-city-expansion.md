# AI city expansion: AiParallelYards and AiRockExpansion (2026-11-29)

Owner: omp:01a225b1-7d15-71e2-becf-27301406b91a:AiCityExpansion4 (implementation by AiCityExpansion2 and
AiCityExpansion3). Protocol 233 (reserved as 219, then 229; renumbered above live 232). No save layout change.

## Request

Stefan won his game (Alkozeltser 4 Cities, six Brutal QuantBots, Air build 209) on city tax, not spice.
He had four extra MCVs deployed at home and 18 Construction Yards by minute 20, while the AIs had 4-6. He
then made about 2,300 placements on other rock formations. His tax was 25.8k a minute against the best
AI's 21.2k at minute 40, and 59.4k against 18.1k at minute 80. The AIs' zones stopped at about 300-330
from minute 40, and they never settled other rock.

## Switches (QuantBot Config, all default 0; Air `DEV_SWITCHES` turns both on)

| Key | Behaviour |
| --- | --- |
| `AiParallelYards` | Yard target = ceil(net income a minute / 1,500), or standing yards + 1 while every yard is busy and the soonest finishes more than 20 s away. Clamped to 1..`AiParallelYardsCap` and the lobby yard limit. Extra MCVs deploy on the home rock. Custom city games only, never campaigns. |
| `AiParallelYardsCap` | 16 (range 1-32). It enters the config hash only when `AiParallelYards` is on. |
| `AiRockExpansion` | The city wants zones and has no legal zone site, or its zone count has not grown for 5 minutes. It then sends an escorted MCV to the nearest free rock formation reachable by ground. Zones and turrets grow there under the normal rules. The trigger state is appended to the observer checkpoint. |

Log lines: `PARALLEL_YARDS: event=target|ordered|deployed ...` and
`ROCK_EXPANSION: event=due|sent|deployed|placed ... own=`. `own=1` marks an MCV or colony that only this
switch caused. `vanilla-match.py` writes them to `parallel_yards.csv` and `rock_expansion.csv`.

## Acceptance

| Check | Test | Result |
| --- | --- | --- |
| Yard target from income/backlog/cap; stall clock; config default, round trip, clamp, hash | `city_expansion_policy` (Catch2 `[city-expansion]`, integration) | see targeted run below |
| Off: income buys no MCV. On: 4,000/min gives exactly 3 home yards and 7,000/min gives exactly 5. A busy backlog orders exactly one MCV, and no MCV when off or a yard is idle | `quantbot_parallel_yards` (engine probe, nightly) | see targeted run below |
| No zone demand: nothing fires. Off: the MCV stays home. On: the stall fires at 5:00 but not at 4:59, and a new zone clears it. No zone site: an escorted MCV founds a far colony, which gets a zone. The trigger survives a spectator checkpoint | `quantbot_rock_expansion` (engine probe, nightly) | see targeted run below |
| Air `DEV_SWITCHES` contains both switches, but not the cap | `scripts/tests/test_air_dev_install.py` | passes locally (14) |

Targeted run: test commit `TESTSHA`, job `TESTJOB`. It covers the regex `city_expansion_policy`,
`quantbot_parallel_yards`, `quantbot_rock_expansion`, `quantbot_mcv_deployment`,
`quantbot_strategic_site_stall`, `quantbot_enemy_proximity`, `city_lessons_policy`,
`genome_registry_contract`, `quantbot_activation_report` and `quantbot_cancel_stuck_build`.

## Study (research, priority 10)

There are four arms: `air-deck-city-off` (control), `air-deck-parallel-yards`, `air-deck-rock-expansion`
and `air-deck-city-expansion` (both). They are play styles over the Air dev switches. Each game seats
every arm, rotating through all houses, with seeds 9441-9464. On Alkozeltser the six houses take
off, parallel, rock, both, off, off.

| Map | Job | Games | Minutes |
| --- | --- | --- | --- |
| air-1v3 (dunecity) | STUDYAIR | 96 | 90 |
| bigcitylife | STUDYBIG | 96 | 120 |
| Alkozeltser 4 Cities (dunecity, 6 houses incl. Rebels) | STUDYALK | 144 | 80 |

Measures: yards, zones and tax a minute at 20/40/60 min; each arm's score difference from the control,
with its 95% CI; each switch's activation rate from `parallel_yards.csv` and `rock_expansion.csv`.
Results: pending.

## Not verified

- Activation on real maps is unmeasured until the study reports. AiParallelYards may rarely act on the
  Air map, where the EconomyFirst room target (9) exceeds what the AI's income of 2-4.7k a minute pays
  for. AiRockExpansion fires only once a city runs out of zone sites or stalls.
- No GUI or Air playtest yet.
