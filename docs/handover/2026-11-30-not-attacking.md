# AI not attacking (Stefan's save notattacking, 2026-11-30)

protocol: integrator

Stefan, on Air build f6035f7 (StrikeStaging v4 and his Rocket Turret rule on): "the ai isn't attacking...
big buildups of units and not doing anything with them", "they all just not moving. even if they stuck
they should be able to get a carryall to move them", "well blue attacked - purple hasn't".

## Cause

StrikeStaging v4 held every army at home:

- Only the value standing at the home staging point counted as gathered. In the packed city 4,400-22,850
  of 116,650-255,650 free reached it, so every pool waited out the 15-minute `StrikeStagingHoldMinutes`.
- After a failure the next size grew from the value that left. Crowded pools left far above their size,
  so every scored strike set the next size to the 70,000 cap (limit 100,000).
- The armies were 2-4 times the military value limit. Blue (Atreides, house 1) left on the timeout;
  purple (Rebels, house 7) was still waiting.
- The Rocket Turret rule (`a9c913d9a`) only touches building placement. It is not the cause.
- Carryalls did not cause it. At the load each house had 15-21 free Carryalls. Units stalled 30 s while
  wanting to move peaked at 0-8 per house. The 80-523 boxed-in units per house were idle (held) and had
  no move order, so there was nothing to rescue.

## Change

StrikeStaging (switch default 0, on in the Air copy). Approved by main.

- The release: a strike leaves once what can leave is worth the size, wherever the units stand.
- A crowded house (army at least 95% of the limit) leaves at once with everything free. While a
  strike is out, the crowded pool joins it (`event=join`).
- `StrikeStagingHoldMinutes` defaults to 3. Note: the save's own `QuantBot Config.ini` (workshop
  revision 87ad8bd) pins 15. [INFERENCE] Stefan's live config may pin it the same way. The two
  releases above do not depend on it.
- After a failure the next size is 1.5 times the failed strike's size, capped. It never jumps from
  8,750 to 70,000.

Stefan's carryall rule ("if units get stuck trying to move to a location, they can call in a
carryall"), unconditional:

- The long-stall rescue (30 s on one tile while wanting to move) now covers every house with a free
  Carryall, whatever Manual Carryall Drops says.
- The no-progress and no-path requests also apply to a player without that game rule, but only take a
  free carrier. With none free, nothing changes.
- Bots, and players who ticked the rule, keep their old waiting request. See `docs/rts-controls.md`.

## Tests

- `ForceConcentrationPolicyTestCase.cpp`: the release, crowded, join and growth rules.
- `quantbot_force_concentration` section 9: the ladder is 13,125, 56,250, 70,000, 70,000, plus a
  join case.
- `stalled_carryall_probe` phase 5 is now Stefan's rule:
  - a player's unit, without the game rule, boxed in by walls and a tank, is lifted to its goal;
  - with no free Carryall it is untouched;
  - with no path it calls a free carrier, and gives up as before when none is free.
- `tests/ai/not-attacking-save.py`: 10 minutes from the save. It fails when a house sends no wave
  within 240 s.

## Before (base `1fab8aec7`, job `20261130T012503-not-attacking-base-c359ea`, failed as expected)

| house | first launch | launches | units sent | value sent | army at load -> 10 min |
|---|---|---|---|---|---|
| 0 Harkonnen | none | 0 | 0 | 0 | 195,460 -> 55,340 |
| 1 Atreides (blue) | 140 s (timeout) | 1 | 405 | 174,600 | 291,390 -> 76,530 |
| 2 Ordos | none | 0 | 0 | 0 | 406,860 -> 175,900 |
| 7 Rebels (purple) | 597 s (timeout) | 1 | 261 | 102,150 | 285,770 -> 144,740 |

Carryall lifts of army units over the 10 minutes: 334, 398, 429 and 403.

## After

Test commit `ae82fb6eb`, landed as `9db9e8b35` (protocol 253).

- Save run `20261130T014110-not-attacking-fix-0f14ac`: PASS. All 4 houses launch a wave within 1–12 s
  of loading (before: 2 houses launched, both at the timeout).
- Over the 10 minutes: 15 waves, 2,390 units and 971,650 value sent (before: 2 waves, 666 units,
  276,750 value).
- Targeted ctest `20261130T014258-not-attacking-fix-ctest-ac1fea`: 13/13 PASS.

Not recorded here: per-house launch times and carryall lift counts for the fixed run.
