# Garrison A7: observe undefended captures, not tactic labels

Stefan: "the ai tries capuring undefended buildings".

## Mechanism and approved correction

The retained `3abb54f71f659eef57bb5a806bc553a38e3023d9` failure had named Raid orders `[0, 7, 11]`. Results are in completion order: the zero arm is seed **9102**, not 9101. That game still trained 171 levy Soldiers and captured 18 zones.

A read-only census of all 12,272 house-passes found three passes with eligible free-infantry/unguarded-zone pairs before the later tactics. At cycle 103208, house 2's Soldier 3584 was free, its front was full, and unguarded enemy zone 2710 was 10.4 tiles away. Chain issued that exact Soldier→zone command before Raid, leaving no unassigned pair for Raid. The Soldier died on the way at cycle 103832. The other two passes used the same free Soldier for adjacent Take orders before farther candidates.

Chain and Raid share `dispatch` and `order` in `QuantBotGarrison.cpp`. Both call `Player::doCaptureStructure` and the identical `InfantryBase::doCaptureStructure` path. Their `why` strings affect logs/telemetry only, never command arguments, pathfinding, guards or ownership. Reordering them would not save the Soldier or change this capture attempt. All 4,402 original garrison events matched the instrumented game exactly.

Main approved correcting A7's tactic-label proxy on 2026-11-30. This is **not a changed gameplay requirement**. No tactical priority, default, guard, range, reserve, original game fixture, seed, time limit or other acceptance threshold changes.

Stefan's separate rule, "refineries don't need road between them and the sand", explains changed trajectories, not a changed raid requirement. In seed 9102 the first refinery moved from (9,20), cycle 23941, to (7,23), cycle 24241. The pre-sand game had two named Raid orders; the final game exercised the same undefended capture command through Chain instead.

## Observation contract

- Existing request logs and their truthful `why` labels remain unchanged.
- The actual outgoing Capture command records the original Raid eligibility: the existing caller admitted free, permitted infantry and a visible, accessible enemy zone; no incoming reservation; exact distance at most 24; no visible fighting/capturing enemy within 6 or observed enemy turret within 9.
- `capture_dispatched` is emitted only after the native unit is actually in CAPTURE mode targeting that lot, or really entered/captured it immediately. Unknown/unneeded guard observations are `-1`, not invented zeroes.
- A7 requires at least one matching, confirmed eligible request **in every original game**, and retains the existing captured-zone minimum. Named Raid counts remain separately visible, including zero. All other A1–A12 assertions are retained.
- Bounded native cases exercise a real eligible Chain capture through entry/ownership, a nearby hostile infantry guard, an enemy Rocket Turret guard, and a 25-tile Chain order that is outside Raid's unchanged range.
- The private negative control suppresses the actual qualifying `doCaptureStructure` call, while preserving request logs and eligibility calculation. It must fail corrected A7; hiding a log is not the control.

Original failure, baseline tables and full-census summaries are retained under `outputs/release-1.0.881/red-3abb54f71/`. Full diagnostic traces remain on the playing AWS node; diagnostic and negative-control commits are not release changes.

## Verification

Immutable test commit `3cb98fbe8ee265519224fab31855a5e98d739145`, queue `20261130T225735-garrison-observation-v1-754a4a`: **6/6 PASS**, native queue wait and report read. Includes `zone_garrison_real_game`, `zone_garrison_probe`, `front_line_garrison_probe` (25 cases), and all three `quantbot_air-defense_*` cases.

The unchanged three 45-minute games pass A1–A12. A7 observes confirmed eligible attempts `[1,7,13]`, truthful named Raid orders `[0,7,11]`, and the unchanged 67 captures. All original events are byte-for-field identical to the retained failure: seed 9101 9,128 events; 9102 4,402; 9103 9,657. The four new bounded cases pass: clear Chain enters/captures at eight tiles, infantry guard excluded, Rocket Turret guard excluded, and 25-tile Chain excluded.

Private mutant `2a501719522a0eec11ec8c0c14ee4f95b56f7765` is **not for landing**. Queue `20261130T225853-garrison-dispatch-suppressed-negative-2d2242` plays original seed 9102 for 29 minutes, beyond the first qualifying dispatch. The unchanged assertion reader exits 1, failing **only A7**: zero confirmed eligible attempts despite 714 intact request logs and 18 captures. The original Chain request for Soldier 3584→zone 2710 at cycle 103208 remains present. This disables the actual native command, not its request log.

Failure and verification evidence: `outputs/release-1.0.881/red-3abb54f71/`, including `garrison-observation-v1.log`, `garrison-observation-v1-data/`, `garrison-observation-v1-front-assertions.json`, and `garrison-dispatch-suppressed-negative-assertions.log`.
