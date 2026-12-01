# Why infantry were not healed by Hospitals in Stefan's games (2026-11-29)

Stefan, 2026-11-29: "also make hospitals not be garrisoned and then find out why infantry can't get healed
by hospital like i had asked for".

## What was asked and built

- 2026-11-27 (fb6958544, protocol 146, save 9902): "i want troopers and infantry to be able to be healed /
  repaied via a hospital R zone - carryalls can also pick them up in dune city. a single hispital can heal up
  to 5 men at a time. while a hospital is healing ... it cannot change type". Built as the Hospital Care
  match rule (default on): the Repair order sends infantry to the nearest own Hospital; a Carryall flies them
  6+ tiles; five beds; 1 HP every 4 cycles; a claimed Hospital keeps its type. The engine's automatic rule
  (below half health, house owns a Carryall) applies to human houses only.
- 2026-11-28 (3698f1d10, protocol 149, save 9904): "allow a infrantry or trooper to be walked / moved into a
  hospital to heal". Built as walk-in: a move, right-click or Capture click ending on or beside an own
  Hospital heals the soldier there; infantry never use a Repair Yard.
- QuantBot `HospitalInfantry` (AI houses send their own wounded soldiers) was measured level twice in 288-game
  screens and left off by default.

## Why it did not work in play

Stefan's Air session on build f15493f was a four-house free-for-all with only Brutal QuantBots (houses 1, 4,
5, 7; no human house). By city year 39 each house had about 44 Hospitals, yet the 564 MB game log has
**zero** `HOSPITAL_CARE` events. AI infantry go to a Hospital only with QuantBot `HospitalInfantry`, which is
off by default and was never in the Air dev build's `DEV_SWITCHES`. Instead the AI's garrison rules put its
soldiers into zones (976 `entered` events for house 7 alone), Hospitals included, where nobody heals since
dac040bd5 removed in-building regeneration. The player's own path works: `hospital_care_probe` passed
unchanged at f15493f (job 20261129T103935-hospital-heal-baseline-3af88f).

## Change

- `scripts/air-dev-install.sh`: `HospitalInfantry` joins `DEV_SWITCHES`, so Stefan's Air copy has AI houses
  send their quiet wounded infantry to Hospitals. The shipped default stays off.
- `tests/ai/play-styles/air-dev-hospital-on.ini`: the Air dev switches plus `HospitalInfantry`.
- `hospital_care_probe` case `garrisons_on`, with Garrisoning and Capturing on as Stefan plays (every other
  case turns it off).
- Hospitals not being garrisoned is GarrisonKeepsZone's change (protocol 192), not this one.

Spec used: as originally specified. Own infantry ordered (Repair, Capture click, move/right-click onto or
beside) to an own Hospital heal there to full; an enemy is never admitted. AI houses do so by themselves with
`HospitalInfantry` (below 60% health, 500 cycles out of contact). No passive healing radius was added.

## Acceptance

| Check | Evidence | Result |
|---|---|---|
| Player's wounded Soldier (Capture click) and Trooper (Repair order) heal to full at the player's Hospital, garrisons on, bounded | probe `garrisons_on`: whole trip within 6,000 cycles, in bed within (HP deficit + 2) x 4 cycles; never garrisoned | pass: Soldier 3,787 cycles (15 HP in 58 cycles in bed), Trooper 2,755 (34 HP in 133) |
| Enemy unit does not heal | probe `garrisons_on`: an enemy QuantBot Soldier (HospitalInfantry on) beside the player's Hospital, ordered to repair, gets no trip and no health in 1,200 cycles | pass: no trip, 5 -> 5 HP |
| AI house with HospitalInfantry and garrisons on heals its own Soldier and Trooper | probe `garrisons_on_bot` | pass: both sent 513 cycles after start, healed to full, 4,589 cycles in all |
| Real games in Stefan's configuration | AWS 20261129T105109-hospital-heal-airdev-620722: rs160-dunecity 4P FFA, Brutal, seeds 9101-9102, 45 min, `default@air-dev-infantry-cap-on` vs `default@air-dev-hospital-on`, 12 games, 0 errors | ON: 824 sent (823 quiet), 736 healed (402 Troopers, 334 Soldiers), 72 died on the way, 8 lost their Hospital, 3 re-ordered. OFF: 1 sent (a repair order), 1 healed |

Probe: `hospital_care_probe` job 20261129T110050-hospital-heal-probe5-7575d4 on test commit 19c010303 (1/1 pass,
both runs identical, all earlier cases unchanged). Earlier attempts of the new case failed on the test, not the
game: an enemy soldier ordered onto an empty (density 0) fixture zone captures it from outside, and the first
time bound assumed faster walking than the fixture terrain allows.

Not verified: placement effect of `HospitalInfantry` with the current garrison rules (only activation was
measured; the earlier screens were level); a human-played Air session.

## Hospital stats; healing is free (protocol 205, save 9914)

Stefan, 2026-11-29: "make hospitals have stats on how many infantry they have healed. healing is free".

**Healing cost credits before this change:** 0.2 credits per hit point (`kHospitalHealCostTenths`), taken on
every heal tick. A house with no credits healed nobody, so its soldiers stood in their beds forever. Healing is
now unconditional and free, and there is no switch. The Carryall pickup never charged anything.

The Hospital zone panel uses the gap under Powered (the garrison line and Evacuate share that block; a Hospital
is never garrisoned) for three lines:
- `Patients: x/5`
- `Healed: N infantry`
- `Healing: free`

The count is per Hospital and counts soldiers healed to full there (`HospitalCareState::healed`). It is saved
after the pacing record in the CitySimulation stream (`SAVEGAMEVERSION_HOSPITAL_HEALED_COUNT` 9914). An older
save starts every Hospital at 0. A count is dropped when its zone is gone.

There is no house-wide total: the City Budget window shows only the Hospital count. Probe: `hospital_care_probe`
case `stats`; case `cap` now requires 0 credits paid.
