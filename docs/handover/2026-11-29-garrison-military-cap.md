# Garrisoned units leave the AI military value limit — 2026-11-29

Stefan, after playing: "most of the ai military value limit is soaked up by garrisoned troopers".
His decision: garrisoned units do NOT count toward the AI military value limit. This applies to every game, with no option, switch or A/B study. It is a direct rule, not a default-off experiment.

## Rule as implemented

- `QuantBot::garrisonedMilitaryValue()` (`src/players/QuantBot.cpp`) sums this house's own occupants of any zone garrison. It uses exactly the units and prices that `militaryUnitValue()` counts: house-priced non-carryall/harvester/MCV/sandworm units, or the Tornie production-house price for military, non-ambient units. Allied occupants are excluded because they are not this house's army.
- `QuantBot::planBuildBudget()` (`src/players/QuantBotBuild.cpp`, protocol 174) adds the occupants' value as headroom to every limit-derived budget: `militaryBudget`, `lightBudget` and the SpendAtCap field limit. Every production comparison (field, infantry, air and squad-savings checks) therefore leaves occupants out of the limit. The Brutal rolling budget is already headroom above the whole committed army and is unchanged. `BuildPass.militaryValue` stays the whole army, because it is also the base of the infantry share and the composition.
- `QuantBot::permitsPoliceReinforcement()` (Brutal police patrol admission, which mirrors the production valuation) also leaves occupants out.
- A unit counts again on the next build pass after it leaves its garrison, because the value is computed live and nothing is cached.
- Occupants still count everywhere else. `militaryUnitValue()` itself (attack/wave readiness), `House::militaryValue` (score/stats/match log), unit counts and the unit limit, and the build pass's army/composition values (infantry share) are all unchanged.
- Lockstep: `NETWORK_PROTOCOL_VERSION` 171 introduced the rule; 174 is the headroom fix below (both allocated by Integrator). No save-layout change (save 9910); no persistent fields were added.

## Fix: 171 shrank the composition base (03b29 qualifier A7)

171 subtracted occupants from `BuildPass.militaryValue` itself. That value is also the denominator of the infantry share, while `infantryValue` still counted the garrisoned men. In qualifier run 46168616661 (source `03b29c119eb7`), `INFANTRY_MIX` logged `infantry_value > military_value` in up to 20 of 45 samples per house, which is impossible when infantry is part of the army. The infantry quota looked full, the AI under-bought field infantry, and `zone_garrison_real_game` A7 raid orders fell to [11, 3, 0] (seed 9103 made none). Fix commit `0de3b7fc3c1cde27535ef4211221c01957ee4f3d` (parent `e2c3aa87427f`) keeps the army whole and moves the exclusion into budget headroom. The cap decision and Stefan's rule are unchanged.

## Evidence

Test commit `bf51d7a87b8d353475b12e04bbe36e2eb1ed7ded`, parent `7da08bc3e6b87493139429bfe01c4c37442f7164`; landed as `bf307397fc38ec32587088e5a55779f8dfd9ec48`.
Queue job `20261129T034804-ctest-a65588` on aws-mel4: both cases PASS, green 2026-11-28T16:51:09Z.

| Case | Observed | Result |
|---|---|---|
| `garrison_military_cap_probe`, garrisoned arm | 15 Troopers inside 3 own residential zones (occupants=15), army value 1500, limit 1499, garrisoned value 1500. Three full `QuantBot::build()` passes produced 2 military field-unit orders. | PASS |
| `garrison_military_cap_probe`, evacuated arm | The same 15 Troopers garrisoned and then evacuated (occupants=0), army value 1500, limit 1499. 0 military orders, so the limit blocks production as before. | PASS |
| Accounting unchanged | `militaryUnitValue()` 1500 and `House::getMilitaryValue()` 1500 in both arms; Trooper count 15 in both. | PASS |
| `police_reinforcement_limit` | The existing Brutal budget and unit-limit admission probe passes unchanged. | PASS |

Fix evidence: queue job `20261129T043759-ctest-ad7bb5` (mini, source `0de3b7fc`), all three PASS, green 2026-11-28T17:42:19Z.

| Case | Observed | Result |
|---|---|---|
| `garrison_military_cap_probe` | Garrisoned: 3 field-unit orders. Evacuated: 0. New invariant: in both arms the build plan's `militaryValue` = `infantryValue` = 1500 (whole army), and `militaryBudget` = `lightBudget` = limit + occupants exactly. | PASS |
| `police_reinforcement_limit` | Unchanged. | PASS |
| `zone_garrison_real_game` (bounds, seeds 9101/9102/9103 and 45-minute horizon unchanged) | A7 raid orders [3, 7, 2], 43 zones taken; A1–A12 all PASS. | PASS |

The probe (`tests/ai/garrison-military-cap-probe.inc`, run by `run-campaign-balance.py --garrison-military-cap-probe`, label `headless nightly`) uses a real city Custom match (dunecity mod, qBotHard), real `ZoneStructure::enterGarrison`/`evacuateGarrison`, and the full planner.

## Not verified

- No extensive qualification of the fix yet beyond the three targeted cases above; the next exact-SHA AWS qualifier decides.
- No real-game activation count (how often a natural AI match produces extra units because of occupants). The fixture proves the limit decision only, not a balance or score effect.
- The Tornie-family pricing path is not exercised by the probe; it mirrors `militaryUnitValue()` by construction.
