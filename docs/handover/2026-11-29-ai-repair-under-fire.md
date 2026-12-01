# AI repair under fire: removed with its Palace follow-up (protocol 250, save 9924)

Stefan, 2026-11-29: "i dont think we need the repair rule if we just dont build under fire".

## Removed

- The AI repair-under-fire hold landed as f17dca47a (protocol 248, save 9923) is gone. An AI structure's repair pays
  and heals under fire again, exactly as before 248; human repair was never changed.
- Structures no longer record or save a last-hit cycle. Save 9924 drops the field; a 9923 save's field is read and
  discarded (`SAVEGAMEVERSION_STRUCTURE_LAST_HIT`..`SAVEGAMEVERSION_STRUCTURE_NO_LAST_HIT`). The
  `garrison_legacy_health` case of `zone_garrison_probe` loads a 9923 record with the field and checks the resave
  drops it.
- The `ai_repair_under_fire` probe is deleted.
- The Palace spare-cash follow-up 9e47f7fb0 is reverted too (Main's decision): it existed only because the rule let
  Palaces fall. An AI house again saves the full price for a core Palace that replaces one it lost.

## Why the Palace follow-up went

With only the rule removed (test commit 6a87912b3, job 20261129T232754-rmrepair-v1-1ad377), economy_first and
variant A read 17 vs 10 on "ON zones placed by minute 10 >= OFF + 10", and variant B failed "ON scheduled defence
actually stands" (0). Houses 1 and 5 each lose a Palace in that seed, so the follow-up changed their spending and the
game diverged; house 6, the ON house, lost none. Reverting it as well (diagnostic 56023ebaf, job
20261129T233754-rmrepair-diag-nopalace-644c80) gave 28 vs 11 with A 13/13 and B 15/15, the same as the pre-rule
d85f08324 (job 20261129T233754-rmrepair-diag-prerule-82eebf).

## Targeted tests on the combined revert

Test commit 1d69bc585 (base ebc2423a4), job 20261129T234650-rmrepair-v2-0c56d4: 20/20 pass.

- economy_first and economy_first_variant_A: 28 vs 11; variants A 13/13, B 15/15 (scheduled defence stands 12),
  C 14/14 (24 vs 11), D 15/15 (25 vs 11), E 14/14 (32 vs 11).
- save_compat_tests, save_roundtrip_probe, research_lab_probe, zone_garrison_probe (with the 9923 case),
  quantbot_air-defense_{vanilla,dunecity,Dune2R}, quantbot_city_growth, quantbot_city_lessons, quantbot_no_spice_city,
  quantbot_growth_installments, city_lessons_policy.
- City goldens cross_platform_city_medium and cross_platform_city_medium_units_off pass unchanged; no repin.
