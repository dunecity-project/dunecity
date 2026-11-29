# AI repair under fire (protocol 248, save 9923, unconditional AI rule)

Stefan, 2026-11-29: "i think the ais are spending all their money building under turret fire and also repairing
under fire".

## Rule

- An AI house's structure hit within the last 5 s (`StructureBase::kAiRepairHoldCycles`) neither pays for nor
  gains repair. Its repair stays switched on and resumes once 5 s pass without a hit. Rocket Turrets are included;
  there is no exemption and no switch.
- Human auto-repair and manual repair are unchanged.
- Each structure records the cycle of its last hit that took hit points (`ObjectBase::handleDamage`) and saves it at
  the end of the StructureBase record (save 9923). An older save's structures start unhit.
- Landed as f17dca47a (test commit c3c61f841). New native probe `ai_repair_under_fire`.

## Exposed defect, fixed in the same handoff (9e47f7fb0, test commit 25b49d272)

The economy_first ON arm (seed 9461) diverged at cycle 5068. House 1 Ornithopters hit house 6's Palace (id 720).
Before the rule, repair under fire kept it alive (lowest point 81 HP); with the rule it fell at cycle 6619.
PalaceDistricts then saved the full price of a replacement core Palace with no cash (`save_palace_district`,
spendable 0). That skipped all yard structure logic and protected the price from every producer: no zone was
ordered from cycle 16,700 to 26,500. The default OFF house hit the same freeze from cycle 20,700.

Fix: a core Palace that replaces one the house has lost (`House::getNumLostItems(Structure_Palace) > 0`) is bought
from spare cash only (price plus `kSpareCashReserve`/working reserve), never saved for, like the other
beyond-core landmarks. A house that never lost a Palace still saves for its core Palaces as before.

## Slow-save audit (SlowSaveAudit harness, minute-77.6 slow save, 10 minutes on, 3 replicates, all AI houses)

| measure | before (d85f08324) | rule (c3c61f841) | rule + Palace fix (25b49d272) |
| --- | --- | --- | --- |
| repair spent on structures hit within 5 s | 85,548 ± 3,186 | 0 ± 0 | 0 ± 0 |
| all repair, replicate 0 | 92,751 | 22,012 | 22,012 |
| total spent | 518,807 ± 2,130 | 503,533 ± 4,596 | 503,533 ± 4,596 |
| credits gained | -1,843 ± 1,509 | 3,184 ± 4,434 | 3,184 ± 4,434 |
| placed in enemy turret range | 127,050 ± 3,425 | 139,667 ± 5,358 | 139,667 ± 5,358 |
| structures lost | 1,258 ± 30 | 1,443 ± 21 | 1,443 ± 21 |
| structure value lost | 185,733 ± 4,103 | 210,817 ± 2,822 | 210,817 ± 2,822 |
| Dune score gained | 3,964 ± 55 | 4,478 ± 74 | 4,478 ± 74 |

Jobs: 20261129T215923-rufire-audit-before-372afe, 20261129T215933-rufire-audit-after-db464c and
20261129T224805-rufire-audit-palace-20f04d. The Palace fix did not act in this save; its numbers equal the rule's.
The money no longer spent on repair under fire goes partly into more building in turret range.

## Targeted tests on 25b49d272

- Pass (job 20261129T224732-rufire-palace-v1-rest-09e853, 15/15): save_compat_tests, research_lab_probe,
  ai_repair_under_fire, quantbot_air-defense_{vanilla,dunecity,Dune2R}, cross_platform_city_medium,
  cross_platform_city_medium_units_off, save_roundtrip_probe, zone_garrison_probe, quantbot_city_growth,
  quantbot_no_spice_city, quantbot_growth_installments, quantbot_city_lessons, city_lessons_policy.
- Pass (job 20261129T223526-rufire-palace-v1-e7d4d8): economy_first_variant_B, C, D and E.
- Known red, not waived and expectations unchanged (Main's decision, routed to the EconomyFirst owner):
  economy_first and economy_first_variant_A, "ON zones placed by minute 10 >= OFF + 10", which reads 30 vs 24
  (before the rule: 28 vs 11; rule only: 3 vs 9). The ON arm recovered. The default OFF house, which also lost its
  Palace, no longer freezes and placed 24 zones, so EconomyFirst's +10 lead on this one seed is not met.

## Not verified

- Human games: human repair is unchanged by code inspection and by the ai_repair_under_fire probe only.
- The Palace fix in long games where a rich house loses a Palace: such a house now rebuilds it only from spare cash.
