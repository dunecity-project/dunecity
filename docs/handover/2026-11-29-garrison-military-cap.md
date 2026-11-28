# Garrisoned units leave the AI military value limit — 2026-11-29

Stefan, after playing: "most of the ai military value limit is soaked up by garrisoned troopers".
His decision: garrisoned units do NOT count toward the AI military value limit. This applies to every game, with no option, switch or A/B study. It is a direct rule, not a default-off experiment.

## Rule as implemented

- `QuantBot::garrisonedMilitaryValue()` (`src/players/QuantBot.cpp`) sums this house's own occupants of any zone garrison. It uses exactly the units and prices that `militaryUnitValue()` counts: house-priced non-carryall/harvester/MCV/sandworm units, or the Tornie production-house price for military, non-ambient units. Allied occupants are excluded because they are not this house's army.
- `QuantBot::build()` (`src/players/QuantBotBuild.cpp`) starts its `BuildPass` with `militaryUnitValue() - garrisonedMilitaryValue()`. Every production comparison against the military budget/light budget therefore leaves occupants out. These are the field, infantry, air and squad-savings checks, the Brutal rolling budget and spend-at-cap.
- `QuantBot::permitsPoliceReinforcement()` (Brutal police patrol admission, which mirrors the production valuation) also leaves occupants out.
- A unit counts again on the next build pass after it leaves its garrison, because the value is computed live and nothing is cached.
- Occupants still count everywhere else. `militaryUnitValue()` itself (attack/wave readiness), `House::militaryValue` (score/stats/match log), unit counts and the unit limit, and the build pass's composition values (infantry share) are all unchanged.
- Lockstep: `NETWORK_PROTOCOL_VERSION` 171 (allocated by Integrator). No save-layout change (save 9909); no persistent fields were added.

## Evidence

Test commit `bf51d7a87b8d353475b12e04bbe36e2eb1ed7ded`, parent `7da08bc3e6b87493139429bfe01c4c37442f7164`; landed as `bf307397fc38ec32587088e5a55779f8dfd9ec48`.
Queue job `20261129T034804-ctest-a65588` on aws-mel4: both cases PASS, green 2026-11-28T16:51:09Z.

| Case | Observed | Result |
|---|---|---|
| `garrison_military_cap_probe`, garrisoned arm | 15 Troopers inside 3 own residential zones (occupants=15), army value 1500, limit 1499, garrisoned value 1500. Three full `QuantBot::build()` passes produced 2 military field-unit orders. | PASS |
| `garrison_military_cap_probe`, evacuated arm | The same 15 Troopers garrisoned and then evacuated (occupants=0), army value 1500, limit 1499. 0 military orders, so the limit blocks production as before. | PASS |
| Accounting unchanged | `militaryUnitValue()` 1500 and `House::getMilitaryValue()` 1500 in both arms; Trooper count 15 in both. | PASS |
| `police_reinforcement_limit` | The existing Brutal budget and unit-limit admission probe passes unchanged. | PASS |

The probe (`tests/ai/garrison-military-cap-probe.inc`, run by `run-campaign-balance.py --garrison-military-cap-probe`, label `headless nightly`) uses a real city Custom match (dunecity mod, qBotHard), real `ZoneStructure::enterGarrison`/`evacuateGarrison`, and the full planner.

## Not verified

- No extensive qualification yet: no bounded integration run, nightly or AWS qualifier beyond the two targeted cases above.
- No real-game activation count (how often a natural AI match produces extra units because of occupants). The fixture proves the limit decision only, not a balance or score effect.
- The Tornie-family pricing path is not exercised by the probe; it mirrors `militaryUnitValue()` by construction.
