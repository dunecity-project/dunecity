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
| Yard target from income/backlog/cap; stall clock; config default, round trip, clamp, hash | `city_expansion_policy` (Catch2 `[city-expansion]`, integration) | PASS (job 20261129T161215-ctest-221b84) |
| Off: income buys no MCV. On: 4,000/min gives exactly 3 home yards and 7,000/min gives exactly 5. A busy backlog orders exactly one MCV, and no MCV when off or a yard is idle | `quantbot_parallel_yards` (engine probe, nightly) | PASS (job 20261129T161215-ctest-221b84) |
| No zone demand: nothing fires. Off: the MCV stays home. On: the stall fires at 5:00 but not at 4:59, and a new zone clears it. No zone site: an escorted MCV founds a far colony, which gets a zone. The trigger survives a spectator checkpoint | `quantbot_rock_expansion` (engine probe, nightly) | PASS (job 20261129T161215-ctest-221b84) |
| Air `DEV_SWITCHES` contains both switches, but not the cap | `scripts/tests/test_air_dev_install.py` | passes locally (14) |

Targeted run: test commit `89dcb3ea732dff85b8a35688fde3dabca2aeca18`, job `20261129T161215-ctest-221b84`. All 10 tests passed (green 2026-11-29T05:16:01Z). The first run (`ecd6bbd4`, job `20261129T160601-ctest-accac4`) failed `quantbot_parallel_yards` because of fixture isolation: the house kept its three map yards in `numItem`, so the AI counted 5 yards against a target of 3. The fixture now zeroes and restores that count, and no assertion changed. Observed in the probes: `ordered` and `deployed beyond=1` (4,000/min gives 3 yards, 7,000/min gives 5); `sent own=1`, `deployed` and `placed zone=1 own=1` on the far colony. It covers the regex `city_expansion_policy`,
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
| air-1v3 (dunecity) | 20261129T161649-city-expansion-air-9bbe6d | 96 | 90 |
| bigcitylife (dunecity) | 20261129T171926-city-expansion-bigcity-city-080434 | 96 | 120 |
| Alkozeltser 4 Cities (dunecity, 6 houses incl. Rebels) | 20261129T161700-city-expansion-alkozeltser-ec8c82 | 142 of 144 | 80 |

Job `20261129T161657-city-expansion-bigcity-a1e2cc` is void. It omitted `--map-mod dunecity`, so bigcitylife
played vanilla, with no city simulation, no zones and no switch events; it was rerun as above.

Measures: yards, zones and tax a minute at 20/40/60 min (the last `economy_state` row at or before the
minute, mean over the house-games still running); each arm's score difference from the control in the same
games (placement score, `match_score.py`; 95% CI from a seed-clustered bootstrap); and activation per
house-game from `parallel_yards.csv` and `rock_expansion.csv`. On Alkozeltser the control is the mean of
its three seats.

### Score difference from the control (95% CI)

| Map | AiParallelYards | AiRockExpansion | Both |
| --- | --- | --- | --- |
| air-1v3 | +0.093 [-0.014, +0.199] | +0.247 [+0.120, +0.372] | +0.051 [-0.055, +0.160] |
| bigcitylife | +0.119 [+0.023, +0.213] | 0.000 (never acted: identical games) | +0.119 [+0.022, +0.214] |
| Alkozeltser 4 Cities | +0.045 [-0.015, +0.105] | -0.017 [-0.079, +0.037] (NOT TESTED) | +0.062 [+0.010, +0.112] |

### Yards / zones / tax a minute at 20/40/60 min

| Map | Arm | Yards | Zones | Tax/min |
| --- | --- | --- | --- | --- |
| air-1v3 | off | 2.1/3.3/4.0 | 114/191/276 | 2,687/5,187/9,157 |
| air-1v3 | parallel yards | 2.1/3.6/6.0 | 116/194/337 | 2,714/5,181/11,048 |
| air-1v3 | rock expansion | 2.1/3.8/5.2 | 115/196/323 | 2,689/5,182/10,784 |
| air-1v3 | both | 2.1/3.5/5.5 | 114/188/293 | 2,675/4,949/9,435 |
| bigcitylife | off (= rock expansion) | 3.2/7.3/8.2 | 96/279/513 | 3,459/11,100/18,758 |
| bigcitylife | parallel yards (= both) | 3.2/8.0/11.1 | 96/286/610 | 3,459/11,179/21,279 |
| Alkozeltser | off | 4.7/3.6/3.4 | 146/156/175 | 8,998/9,944/11,171 |
| Alkozeltser | parallel yards | 12.8/10.4/11.2 | 229/286/392 | 11,932/15,459/21,443 |
| Alkozeltser | rock expansion | 4.8/3.4/3.0 | 139/152/147 | 8,327/9,352/9,219 |
| Alkozeltser | both | 12.8/11.8/7.8 | 242/356/301 | 12,550/19,299/16,110 |

Houses still running at minute 60 on Alkozeltser: 309 of 426 off seats and 103 of 142 in each other arm.
The 60-minute means there cover survivors only.

### Activation (share of the arm's house-games)

| Map | Arm | PY ordered | PY deployed beyond | RE due | RE sent own | RE zone own |
| --- | --- | --- | --- | --- | --- | --- |
| air-1v3 | parallel yards | 51% | 52% | - | - | - |
| air-1v3 | rock expansion | - | - | 86% | 20% | 5% |
| air-1v3 | both | 44% | 47% | 84% | 33% | 18% |
| bigcitylife | parallel yards | 54% | 54% | - | - | - |
| bigcitylife | rock expansion | - | - | 89% | 0% | 0% |
| bigcitylife | both | 54% | 54% | 94% | 0% | 0% |
| Alkozeltser | parallel yards | 100% | 100% | - | - | - |
| Alkozeltser | rock expansion | - | - | 70% | 10% | 9% |
| Alkozeltser | both | 100% | 100% | 100% | 32% | 31% |

Reading:
- AiParallelYards acts in about half the house-games on the Air map and BigCity, and in every
  Alkozeltser game. There it roughly triples yards (about 11 against 3-4) and doubles tax a minute by
  minute 60 (21.4k against 11.2k). The score gain is significant on BigCity and inside the CI elsewhere.
- AiRockExpansion: the trigger fires often, but the MCV rarely goes. On BigCity every trigger had
  `site_open=0` (no free reachable formation), so that arm played exactly the control's games: NOT TESTED
  there. On Alkozeltser alone it is NOT TESTED (zone on its own colony in 9% of house-games). On the Air
  map it zoned a colony in only 5% of house-games, yet scored +0.25 [+0.12, +0.37], and its yards rose
  too (5.2 against 4.0 at minute 60). How a rarely acting switch does this is unexplained. Treat it as
  unattributed until a trace shows the path.
- Both switches together: the best Alkozeltser arm (+0.062 [+0.010, +0.112]; 19.3k tax at minute 40
  against 9.9k).

Two Alkozeltser games crashed deterministically (seeds 9456 and 9458; both retries reproduced them):
`std::out_of_range`, `Map.h:164 Tile (±33M, …) does not exist`, next to city-plane events. Every arm sat
in those games. The crash was reported to the integrator for the city-plane owner, and the evidence is
kept with the job results.

## AiRockExpansion on Alkozeltser: the own-formation rule and the closed site gate

Owner: omp:01a22707-bab8-72ee-bdae-3598ae8dd195:RockExpansion2 (continuing AiCityExpansion4).

Change (landed as `ef65b3000`, protocol 249). With the switch on and the zone trigger held, a formation the
city already holds also offers 2x2 sites at least `kOwnFormationGap` (6) tiles from its build range. A
yard deployed there is a colony of its own. Native case `own_formation` in `quantbot_rock_expansion`: off,
no site is offered; on, the far end is offered, an MCV deploys there, and the colony counts as `own=1`.
The harness asserts both colonists: the own-formation one, then the free-formation one. Targeted job
`20261129T225314-rock-expansion-own-formation-v2-5770bc` passed 12/12, including `quantbot_air-defense_*`.

Funnel: Alkozeltser, rock expansion on for all six houses, seeds 9441-9446, 60 min, 36 house-games:

| Stage | Before (`32db2c436`, diag2) | After (`ecbf98d28`) | After plus diagnostics (`c2f470645`) |
| --- | --- | --- | --- |
| House-games with the trigger | 20 | 21 | 17 |
| Gate surveys / site closed | 399 / 265 | 468 / 335 | 155 / 107 |
| House-games with a site open | 11 | 11 | 9 |
| Colonists sent by the switch alone (`own=1`) | 6 (4 house-games) | 6 (4 house-games) | 12 (3 house-games) |
| House-games with a colony zone (`own=1`) | 4 | 4 | 3 |

The own-formation rule did not change the result. Every game ended at the same time with the same
winner, and 5 of the 6 `own=1` sends were identical. The third run is on a later base (with
repair-under-fire), so the rule did not cause its extra sends.

Why (diagnostic fields `near0/near1/near3/own_far*` on the gate line, test commit `c2f470645`, job
`20261129T230205-rock-expansion-diag3-alk-c3d6e7`):
- Every free 2x2 site on an own formation lies inside the build range: near0 = 7,305 site-surveys, near1
  and near3 = 0. Only 42 own-formation site-surveys cleared the gap, and the room rule refused all of
  them. [INFERENCE] The map's city roads and buildings give each house build range across its formations.
- The safe-route rule closes the gate. All 107 closed surveys had sites that only a route over enemy
  threat ground reaches (danger_route 35,615 against unreachable 34,478). In 25 of them, that rule alone
  refused a site.
- With a site open, the core-defence gate (`expansionDefenceReady`) was closed in 25 of 48 surveys.

Next lever (not done here): the colonist route over observed-threat ground (`RockExpansionPolicy::choose`
drivable tiles). That changes what risk a colonist takes, so it needs its own switch decision and study.

## Not verified

- AiRockExpansion has no proven effect: it is NOT TESTED on BigCity (no open site). On Alkozeltser the
  own-formation rule does not open the gate (see above), and it rarely zones a colony on the Air map.
- No GUI or Air playtest yet.
