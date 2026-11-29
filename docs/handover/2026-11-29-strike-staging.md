# StrikeStaging (2026-11-29)

Stefan, save "group" (Air build f15493ff1): "the ai needs to test out staging a strike force of a large %
of mlimit before attacking instead of attacking piece meal. ... they never attack with a big enough
[army] to deal real damage if economies are similar". For v4: "the ai needs to monitor the success of its
assaults. if it is unsuccessful at a certain assault size it needs to use a larger assault force next
time, up until it gets to a large percentage of total mlimit. it needs to pool existing units as well as
newly built units into this attack squad." And: "the larger and larger attack waves should not be turned
on in campaign games."

## Diagnosis

A Custom Medium/Hard/Brutal house launches its whole free ground army at the first attack check where
that army is worth the house readiness: `AttackThresholdPercent` of the military value limit scaled by
`WaveReadinessPercent` (Brutal 0.25 x 60% = 15% of the limit; Hard 0.30 x 60% = 18%). The W gate then
waits at most 60 s for 70% of it to stand at the bundle point. Nothing waits for more, so each wave is
about 15-20% of the limit and the army that follows is still being built: piecemeal. On the group save
`tests/ai/strike-staging-save.py --arms off` prints every launched wave as a share of the limit and the
attack-check deferral reasons per house (off, 20 minutes: 22 waves, first waves 10-19% of the limit).

## The switch (v4)

`[Force Concentration] StrikeStaging` (default 0; on in the Air copy via `DEV_SWITCHES`),
`StrikeStagingMaxPercent` (10-100, default 70), `StrikeStagingGrowth` (1.0-4.0, default 1.5, hashed as
`strikeStagingGrowthPercent`) and `StrikeStagingHoldMinutes` (1-60, default 15). The rules are in
docs/formations.md, "Strike staging"; in short:

- Never in a campaign: `QuantBot::strikeStaging` is false in campaign game mode, scenario games, the Dune
  City campaign and wherever the campaign policy applies.
- The free ground army (idle field units, new units, survivors) pools at a home staging point
  (`strikeHomePoint`: the army assembly anchor, or the nearest open ground around it outside the city's
  streets) and leaves as one wave through the unchanged whole-army path once the value standing there
  reaches the strike size. Troops bound for a zone garrison and defence-role holders are not in the pool.
  At the military cap it leaves with 70% of what can leave; after the hold it leaves with what it has.
- One strike is out at a time. It is scored when the house recalls its army, when what still attacks is
  worth under 25% of what left, or 6 minutes after it left. Success: the enemy structures its members
  destroyed are worth at least what it lost, and a member came within 10 tiles of the objective or it
  destroyed a structure.
- The size starts at the readiness. A failure grows it to `StrikeStagingGrowth` times the larger of the
  failed size and the value that actually left (a pool that left above its size failed at what left),
  at most `StrikeStagingMaxPercent` of the limit. Two successes in a row take 90% of it, never below the
  readiness.
- Saved after the last QuantBot tail, the Silo recovery latch (`SAVEGAMEVERSION_STRIKE_STAGING` 9921, set
  by the Integrator above the live 9920): size, streak and the strike that is out. An older save
  consumes no bytes and starts at the readiness, no streak and no strike out. Protocol 240 (Integrator,
  2026-11-29: above the live 238; the earlier reservations 210, 221, 229 and 234 were below it).
- Telemetry: `STRIKE_STAGING: event=hold|strike|scored ...`; `strike_home_point`, `strike_scored` and
  `attack_deferred` (`strike_staging`, `strike_out`) in the AI decision log; `strikes_scored`,
  `strike_successes` and `strike_size` in FORMATION_DUEL_HOUSE and houses.csv.

## Earlier versions

v1 (test commit d5474177e) measured the whole limit and held 5 minutes. Group save, 20 minutes: every
first strike of every ON arm left on the timeout at 27-33% of the limit (house 1 32.7%, house 4 28.7%,
house 5 27.2%, house 7 31.9%), so all 40/60/80 arms failed and played identically. Interim study (Air
16/24 seeds, BigCityLife 24): every arm level with the controls (Air -0.024..+0.013, BigCityLife +0.111,
all 95% CIs across 0); strikes threshold/cap/timeout on the Air 8/1/239, 1/2/248, 0/2/253.

v2 (test commit 3795aacd8) measured the field room and held 10 minutes; gathered meant 70% of what could
leave at the point. Group save, 20 minutes (jobs b96f36 and 94a7f7): the three ON arms were again
identical, every first strike left on the timeout (house 1 32950 = 3295 bps of the limit, house 4 40050,
house 7 38800; 60% arm: house 1 needed 44100, house 4 46680), and house 5 never attacked. The trace
shows why: house 7's point moved five times in one hold and house 4's jumped between (138,16), (162,57)
and (136,10), so the bundled share of what could leave stayed under 39%; house 4 at 9.4 min held 57k of
ground value with 54k idle but only 22k at the point; house 5's clock restarted at four readiness dips,
so it never reached the timeout. The single strike did worse than OFF (kills / structures destroyed /
losses over 20 minutes, OFF vs ON):

| house | kill value | structures destroyed | loss value |
|---|---|---|---|
| 1 | 196110 vs 173080 | 146 vs 114 | 271350 vs 232350 |
| 4 | 301650 vs 258370 | 358 vs 338 | 265750 vs 207910 |
| 5 | 237920 vs 180640 | 55 vs 49 | 151800 vs 152610 |
| 7 | 256670 vs 205040 | 105 vs 84 | 311150 vs 236210 |

v2 study (24 seeds x 4 rotations per arm and map, complete): Air 1v3 +0.091 [-0.033, +0.216] (40),
+0.102 [-0.019, +0.222] (60), +0.102 [-0.019, +0.221] (80); BigCityLife +0.082 for every arm, CI about
[-0.09, +0.26]: all level with the controls. Air strikes threshold/cap/timeout 45/0/233, 24/2/241,
8/7/251; BigCityLife 0/0/27 per arm.

v3 (test commit 8457c8142, protocol 201; CTest 20261129T120631-strike-staging-ctest-v3-5ff404 6/6, save
20261129T120623-strike-staging-save-v3-f3629d red) kept the point fixed while staging and walked the
ready units to it. Every first strike still left on the 15-minute timeout: the pool jammed in the city's
streets on its way to the forward point, 12-60 Troopers per house were on garrison orders and counted as
ready, and base defence held part of the rest. v4 replaces the forward point with the home pool and the
fixed share with the adaptive size.

## Tests

- `ForceConcentrationPolicyTestCase.cpp`: the failure ladder from the group save's readiness (8750,
  13125, 19687, 29530, 44295, 66442, 70000, 70000), the cap boundary, growth from the launched value,
  the success decay (44295 to 39865, 70000 to 63000) and its floor, and the release, end and success
  boundaries.
- `quantbot_force_concentration` (force probe section 9): the campaign gate (campaign mode, scenario,
  Dune City campaign, campaign policy, no recovery), the home point outside the streets, the real
  `updateStrike` growth, cap, recall, expiry and decay, the destroyed-structure credit to strike members
  only, and the save roundtrip (re-saved bytes equal; a stream from before 9921 reads nothing).
- `quantbot_strike_staging_campaign` (`tests/ai/strike-staging-campaign.py`, new CTest: the build tree
  needs a real configure): vanilla Atreides mission 5 (all QuantBots) and Dune City campaign mission 5,
  each twice from one seed with StrikeStaging off and forced on; the forced-on game must carry the switch
  (config hash), play the same simulation (every PROBE_DIGEST equal) and the same ground waves (at least
  one), and print no STRIKE_STAGING line.
- `tests/ai/strike-staging-save.py`: the group save (frozen `--game-options` `[Research Lab Save]`, never
  committed; its mod revision 95bbf1b9 is archived under tests/saves/data/workshop/revisions), 30 game
  minutes off and on. On: a hold, strikes and scored strikes happened; every scored line's next size is
  the exact rule; no size passes the cap; each strike gathers for the last scored size; one strike out at
  a time; at least one escalation; new units joined the pool. Off: no STRIKE_STAGING line. `--report`
  compares kills, structures destroyed and losses per house.
- Unchanged and required green: `quantbot_strategy`, `zone_garrison_real_game`,
  `genome_registry_contract`, `quantbot_activation_report`, `dunelegacy_tests`, `test_air_dev_install`.

## Study

The EconomyFirst harness and score: `vanilla-match.py` 4-seat FFA, Brutal, one candidate
(`default@air-dev-strike-staging-on`) against three `default@air-dev-strike-staging-off` controls,
rotated, 24 seeds (9441-9464) x 4 rotations, on the Air 1v3 map (90 min, its game options) and
BigCityLife (120 min, Stefan's game options). Every arm plays the Air dev switch set, so the result is
StrikeStaging's effect in Stefan's Air configuration. Report: `tests/ai/strike-staging-report.py
--results DIR...` (score delta with 95% CI, mean wave share of the limit, structures destroyed, losses,
releases by rule, strikes scored and succeeded, final size, activation).

v4 results (test commit 13cfe0e6b, the same StrikeStaging logic as this commit; the study's play
styles predate AiParallelYards/AiRockExpansion in the Air dev set, so neither arm has them):

- Group save, 30 minutes (job 20261129T155731-strike-staging-save-v4c-c64e81, 2/2 passed): OFF printed
  no STRIKE_STAGING line. ON held in every house, 7 strikes were scored and all 7 failed, 3 escalations,
  house 4 reached the 70% cap (next 70000), 1582 pool joins and 374 new units launched; every scored
  next size matched the rule. OFF vs ON per house (kills / enemy structures destroyed / losses):

  | house | kill value | structures destroyed | loss value | ON |
  |---|---|---|---|---|
  | 1 | 309410 vs 271700 | 227 vs 272 | 475040 vs 403810 | better |
  | 4 | 545450 vs 486350 | 487 vs 386 | 448640 vs 395870 | worse |
  | 5 | 397170 vs 353720 | 132 vs 178 | 269460 vs 236830 | better |
  | 7 | 438250 vs 387030 | 265 vs 270 | 521310 vs 498820 | better |

- Study, 24 seeds x 4 rotations. Air 1v3 (job 20261129T155753-strike-staging-v4-air-3c5319): +0.039
  [-0.082, +0.155], level with the controls. The candidate launched 3.86 waves per house-game at 29.5%
  of the limit (controls 12.31 at 13.0%), destroyed 466 structures (379), killed 269450 (227485) and
  lost 254685 (231292); strikes threshold/cap/timeout 225/40/102, 356 scored, 11% succeeded, final size
  47803; activation 95% hold, 100% strike at size.
- BigCityLife in city mode (`--map-mod dunecity`; job 20261129T172230-strike-staging-v4-bigcity-city-10a645
  on 615e6fba5, 96/96 games): +0.026 [-0.054, +0.107], level with the controls. The candidate launched
  7.11 waves per house-game at 23.5% of the limit (controls 24.83 at 19.8%), destroyed 1038.5 structures
  (1030.6), killed 756925 (759286) and lost 695895 (783396); strikes threshold/cap/timeout 457/43/183,
  674 scored, 2% succeeded, final size 53766; activation 100% hold, 100% strike at size. The earlier
  BigCityLife arm (job 20261129T155758-strike-staging-v4-bigcity-60d93a, +0.145 [-0.004, +0.293])
  omitted `--map-mod dunecity` and so played vanilla rules without the city; it does not measure the
  Dune City game.
