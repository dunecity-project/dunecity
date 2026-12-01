# Front-line garrisons — 2026-11-28

Stefan: "i want the ai to garrison all buildings facing towards the enemy on the front lines by default. thats where it should put its troopers". Later: "i have still not seen the ai use garrison ever which means i dont think it has been implemented correctly".

## Acceptance, before changing the tactic

- **Front-facing:** each owned R/C/I lot faces its nearest visible hostile building (including hostile territory). It is on the front when no other owned zone lies in the corridor towards that building: strictly forward, before the enemy, at most 12 tiles forward and at most 2 tiles sideways. This follows the actual lots and diagonal street geometry, independently for each colony; no fixed count or radius about the base. Captured owned zones participate, so a captured block moves the front. Damaged/inaccessible front lots are counted separately, not removed from the reported total.
- **All the buildings:** at least 90% of healthy, enterable front-facing zones occupied within two game minutes of becoming front-facing when enough healthy, unassigned infantry exists. Report unavailable infantry, damaged lots and inaccessible lots by count.
- **That's where its Troopers go:** at least 80% of non-attacking/non-defending eligible Troopers occupy front-line garrisons once transit has had two minutes and there is sufficient capacity. Record combat, repair, human/escort/colony assignments and capacity overflow separately. Troopers take the front first; Soldiers are the fallback and capture/rear force.
- **Front before rear, without capture starvation:** rear garrisons do not consume free Troopers while enterable front places need them. A bounded field capture force is an explicit offensive exception: this controller reserves up to three Trooper capture missions, approximately one fifth of healthy Troopers with a one-unit minimum when targets exist. Existing attack/live-defence claims remain protected. Empty front lots are covered before already occupied front lots are reinforced; existing front-transfer crews are not borrowed for the capture reserve. Quiet rear garrisons are recycled, never human-shared houses or a captured lot that would be handed back.
- **Follow the front:** after the owned edge moves, quiet old rear garrisons are released and the newly exposed front meets the same two-minute coverage deadline. No attack or live-defence order is stolen to meet the number.
- **Default:** the city's default-on **Garrisoning and Capturing** permission bundles the six zone tactics. Global OFF forbids them even when a raw QuantBot flag is true. SquadOrders, InfantryInMix and InfantryLanes remain independent. ON/OFF comparisons are permission-wide, not isolated ZoneFrontGarrison experiments.
- **Visible:** a non-fogged enemy-held garrison draws its sandbags and occupant helmets too. No ownership-only hiding; fog remains respected.

## Why Stefan saw no AI garrisons

Read-only copy of his Air's latest profile log, version 1.0.880dev, last modified 15:45, SHA-256 `4a3432cc8077ee46c500ca9197eb259c29067ed18c48cb399428cd125647fb46`. This was a 3waysplit game, not the random-map acceptance fixture. Literal LF line numbers:

- Line 53 initializes HouseToHouse, but line 849 activates dunecity and line 1352 loads `mods/dunecity/QuantBot Config.ini`.
- The Air profile remembers `Custom Game Mod = dunecity` (INI line 9). `PlaySetup.cpp::initialCustomGameRules` restores that remembered mod before the custom-game chooser. This is a separate preference from the globally active mod, not a map-geometry effect.
- Main confirmed that only HouseToHouse had the switches on during this game; the dunecity copy was changed after it. Today's on-disk `=1` values do not prove that earlier match ran with them.
- AI houses 0 and 6: **0 orders, 0 entries, 0 exits, 0 captures**. House 6 started with 9 Soldiers and 56 Troopers (lines 1667,1679), so a complete absence of infantry does not explain this.
- Player house 4: 12 entries into five zones, two enemy-zone captures; two evacuations and two garrisons killed out. Completed occupancy spells lasted 15.888, 19.152, 26.976 and 131.088 game seconds. Zone 6206 remained held for at least 408.480 seconds at the latest logged cycle. These are the player's garrisons, not AI activation.
- Captured player zones 6222 and 7153 were killed out at cycles 31543 and 52040 (lines 32184,38210), consistent with the separately owned damage-reduction fix.
- The log is truncated on every launch. No retained earlier copy exists: **11:00–15:45 is not covered**, and no claim is made about games in that interval.
- The old 19–53 capture test results came from explicitly enabled test arms, not this real game's disabled dunecity config. `ZONE_GARRISON_RULES` now records each actual AI house's option, rule, role, configured flags and effective flags at its first update, including OFF houses.
- `ZoneStructure::blitToScreen` draws sandbags for every non-fogged occupied zone, without restricting it to the local owner. Missing AI garrisons in this log cannot be explained solely by a hidden enemy indicator.

## Before measurements

Source `058d9d22f1e496456e8ff8990f24bf5efac0ca03`, rs160 seed 9101, 30 game minutes, job `20261128T165311-front-before-rs160-v2-f2866a`. This historical baseline had the old top-four front policy and old nine-switch option bundle, not the final unified permission/health rules. It is descriptive evidence, not a controlled attribution to the front algorithm alone.

| Minute | Healthy/enterable front occupied | Eligible Troopers in front | Troopers total | Rear | Idle | Combat |
| --- | --- | --- | --- | --- | --- | --- |
| 10 | 9/28 (32.1%) | 17/38 (44.7%) | 77 | 12 | 7 | 38 |
| 20 | 4/34 (11.8%) | 7/21 (33.3%) | 67 | 16 | 4 | 42 |
| 30 | 4/61 (6.6%) | 2/14 (14.3%) | 55 | 0 | 3 | 37 |

At minute 30 there were 62 geometric front lots; one was damaged/inaccessible. Placement columns are checkpoint stocks, not unique lifetime units; rear defenders also appear in Combat, and transit/repair/reservations are recorded separately in the CSVs.

Air's actual map slots are Neutral, Atreides, Ordos and Mercenary. The first Air attempt used the wrong generic roster and failed before a game; it is not a measurement. Corrected source-058d Air job `20261128T171421-front-before-air-roster-a12002` was cancelled before running after its obsolete harness failed source-parity admission. No Air baseline result is claimed, and the provenance gate was not weakened.

## Bounded front-controller evidence

The old-API prototype `fb4ce1b6ead6e2fe6c87d89ecac48eb95758c27e` passed all 18 real-engine cases in `20261128T170558-front-line-core5-survivors-17d8df` (27.4 seconds). Earlier source `7a721a0a0c50c5f44d060a9ac38c1bb807b57079` also passed the menu permission probe.

- East and west: 7/7 lots occupied, 35/35 eligible Troopers inside; diagonal 5/5 and 25/25; concave 7/7 and 35/35; separate colonies 6/6 and 27/27 surviving eligible Troopers.
- Moving front: all 34 surviving original occupants entered the new front; one real transfer death matched the house loss counter. Its cause was not established. No replacement was counted as an original survivor.
- A real WOR purchased a three-person Trooper squad for 200 credits and all three delivered identities entered. Active-attack protection had 6,732 samples; live-defence protection 748; a shared-human house retained five occupants.
- Enemy-observer rendering asserted visible sandbag/occupant pixels, rather than assuming an issued order was visible.

These are bounded fixture results, **not** after-results on Air/rs160. Subsequent captured-rear and missing-producer changes are not covered by that old green source. The prototype is not a current-API landing patch.

## Current-API all-front handoff

Source `1ddb2b2d3b84e79aed1595116f6ff153e6b1623a`, using the gameplay-165 production API and actual committed-source authority, passed all three selected tests in `20261128T232533-front-line-current-core165-v2-22c752`: `front_line_garrison_probe` 30.1s, `zone_trooper_rush_probe` 18.1s and `garrison_hold_probe` 26.7s. The front probe retained all 18 native cases; its obsolete brown-colour assumption was replaced with the actual occupying-house palette plus the sandbag outline/highlight/tie pattern. No visibility threshold was lowered.

- Within two game minutes: east/west 7/7 front lots and 35/35 eligible Troopers inside; diagonal 5/5 and 25/25; concave 7/7 and 35/35; separate colonies 6/6 and 27/27 surviving eligible Troopers. These are controlled after-results, not natural Air/rs160 milestone numbers.
- Moving front: 34/35 original Troopers arrived, with one death matching the native house loss counter; cause unestablished. Captured-front capacity admitted 4/5 original Troopers alongside its ownership-holding Soldier. When that captured lot became rear, all four Troopers moved again and its Soldier/ownership stayed.
- The real WOR paid 200 credits, delivered three original squad identities, and all three entered. Actual attack/defence protection recorded 6,732/748 samples; a human-shared house retained all five originals. Capacity overflow two and the wounded repair exemption were separately asserted.
- The normal enemy-observer frame contained zero matching marker pixels before entry and 144 after, checking the native sandbag geometry and colours rather than generic building-coloured pixels.
- The existing `ZoneFrontGarrison` tactic is reached through the default-on city **Garrisoning and Capturing** permission, including when its raw config flag is false. SquadOrders and InfantryInMix remain independent; front shortage production uses the current strict squad selector, not a single-unit fallback that evades it.
- Rear reuse preserves human/allied occupants, recent confirmed attacks and native below-30% relocation. Legacy Soldier-filled fronts keep one fallback while Troopers fill the remaining places. A free Soldier can relieve a sole captured-rear Trooper without relinquishing ownership. `GarrisonHold=1` deliberately blocks AI occupant releases, including front reassignment; moving-front results above are the default Hold=0 behavior, not a promise that the permanent-hold variant moves its old crews.

Integrator received `front-line-all-buildings-own-only-core165-v2.patch` immediately after green for the Air playtest, before extensive arms. The seven-file delta preserves existing scan pruning, rush/identity, Hold and capture work; the whole test snapshot must not be landed. The first-producer hook and sole-Trooper Soldier-relief branches compile but are not independently activated by these 18 cases.

## Urgent capture and threatened-shelter work

Stefan additionally asked that AI infantry capture enemy R/C/I rather than shoot them, and that human/AI Hunt capture a selected R/C/I when the **unit** is at least half health. Reading “it below50%” as the unit is Main's explicit interpretation. Uncapturable/foreign-occupied targets and explicit human attack commands retain ordinary damaging attacks.

The minimal four-file native chooser delta was given to AiTacticsOption for qualification with the occupied-target authority. Its corrected, independent `infantry_zone_capture_probe` covers actual Player and queued issuers, human/AI Hunt raw-HP boundaries, native idle/attack-move, squad children, impossible entries and real damage. The first two jobs stopped at a missing `sand.h` declaration in the probe main; they establish no gameplay result.

The separate rush controller claims free Troopers within 25 native tiles before idle/rally tasks, gives each threatened shelter one before extra responders, includes flying attackers, reacts directly to confirmed zone damage and holds that contact for 30 seconds. A full AI-only Soldier shelter releases one slot without dropping ownership; shared-human/allied guests and real combat assignments are protected.

Revised rush acceptance is now green on core `168d643ee406a78124c25011cd082392e932d9c3`: source `5703d96ea00f3e8aee0f080e15fc2f1e15fc713c`, job `20261128T184530-trooper-rush-revised-v4-484522`, 1/1 passed in 25.6 seconds. All 16 orders were within one second and all 16 original Troopers entered. The four 3/6/9/10-tile cases arrived in 3.919/10.725/17.532/19.806 seconds: 4/4 within20. Twelve farther exposures were reported as deviations (29.629–53.822 seconds), not mislabeled as fast; 5,543 protected combat-role samples stayed protected. No movement/transport change was made. Main replaced the physically impossible20s/25tile proposal with this measured1s-order/nearby20s criterion. Old weak-zone destruction remains a recorded far-case deviation, not proof an absent Trooper could have saved it.

The rush-only controller/probe/registration patches were handed to Integrator for immediate landing on the green proof above, preserving `a88994770`'s scan pruning. Current-core source `5a5e3fbf5c84942611df6d1c81a9a636c4f52f06`, built from `d6e273c9a38ee99db7d47123da09bcc9857785d8`, then passed `zone_trooper_rush_probe` in 25.9 seconds on AWS, job `20261128T190057-rush-hold-current-d6-f1c0c5`. That combined job was not wholly green: its separate Hold test failed.

Capture qualification found a probe attribution error, not a proven infantry shot: one squad child's enemy lot lost one HP during an independent power-starvation tick. Retained trace lines 11550–11584 witness the power loss, line 11587 the physical entry, and line 11589 the old false attribution; the earlier five-HP Trooper hit at line 11233 belongs to different activity. `StructureBase.cpp` directly removes one HP every 937 cycles under low power. AiTacticsOption received an observer correction matching native attacker/target telemetry, retaining gross/power loss, signed damage and monotonic hit counters, attempting all three original squad children and failing closed on missing telemetry. Integrator subsequently reported 9/9 selected tests green and landed the capture/foreign-occupant chooser as `9fbcd1919fcfd2969740228236378cb059bc938f`; the current all-front qualification inherits that production code. The capture owner's selected tests were not independently rerun here, and no ≥90% natural-game capture-engagement claim is made.

## Independent GarrisonHold variant

`GarrisonHold` is a raw QuantBot boolean, default **0**, not part of the default-on six-tactic bundle. When explicitly enabled, otherwise-authorized quiet release and full-Soldier replacement are blocked; each actual blocked attempt is counted, with rate-limited `hold_blocked` diagnostics. Native below-30% relocation and building destruction are deliberately untouched and must be classified as exceptions. Explicit human commands remain human commands.

The own-only switch/controller/config/probe artifact is `garrison-hold-own-only-after-rush-v2.patch` beside the source archive; apply after the rush, preserving integrated scan pruning. Source `72e0f0e4fbe1cb178a0f8a6e685dd919ed782ccb` passed all nine native Hold cases, job `20261128T193942-garrison-hold-powered-v2-51f1c1` (25.1 seconds). Quiet OFF released 5/5 originals versus ON 0/5 over 75 witnessed policy passes; full-Soldier replacement OFF released one and admitted the real spare Trooper in 1,919 cycles, versus ON zero releases over 75 passes. Exactly-30% stayed held; below-30% walked and delivered 2/2 originals. Collapse deployed two survivors and killed one already-wounded original; global OFF forbade both entry commands; one explicit human command released 2/2. The initial replacement fixtures lacked power; real Windtrap production fixed their independent degradation without waiving the non-firing/no-motion/no-damage assertions. Integrator received the green switch before any extensive arms.

The later integrated `edad50e5e` qualifier exposed a brittle preflight guard: the runner demanded exact five-file hashes from old core `168d643`, before running any native cases. It now records actual committed-source provenance, checks the live whole-source fingerprint against the pinned commit before compilation and after compilation/execution, and retains every native assertion. All nine unchanged native cases passed on Integrator's `762ddd4` gameplay-165 baseline: source `d19757eeaeea83acf97967af6cf1fe4773b70ae8`, job `20261128T225826-garrison-hold-authority-core165-v3-2f4822` (40.3 seconds). The one-file repair landed as `894219eb5190f7f6a89bd042798016199bd8c7d7`.

The real-game arm harness remains unqualified and paused behind the all-front Air playtest, per Main's priority. Its intended schedule is 24 seeds on each of Air/rs160: one focal Hold house rotates evenly across four slots, paired with the same-seed all-control match (96 games total), permission ON throughout. It retains unexposed games and separates ordinary exits from relocation/destruction. Private read-only audit/CSV wiring and a standard native `--build-only` attestation path have been prepared, but neither bounded arm qualification nor the priority-10 arms has run; these files are not results and are not part of the front-controller landing.

## Qualification boundary

The controlled current-API passes do not establish natural Air/rs160 after-results at minutes 10/20/30. The 24-seed paired permission arms on both maps have not run: Main explicitly put them after the Air playtest. The Trooper-share checker now includes hidden rear-garrison Troopers in its denominator rather than making ownership holders disappear. Soldier-preferred retention is integrated by the mechanics owner; the full natural-game relief/retarget interaction, missing-producer activation and permanent-Hold trade-offs remain unverified. No arm scores or confidence intervals are claimed.

Damage/relocation deployment to the Air takes precedence. All changes stayed off staging. Startup logging landed separately as `85f9e9052`; newer permission/health/strict-squad and measured performance deltas must be preserved during integration.

Integrator reports the seven-file front delta landed as `f21737440946a1cfbf6d4e24b04a834f4548f01e` (protocol167/save9909), preserving newer infantry/menu/plane/OFF-guard work. The Air service owns building/copying it; its last SSH attempt returned255, so **no Air copy or in-game playtest receipt is claimed** here. The existing city permission/front tactic must be ON for the next real-game trial; extensive arms remain behind that trial.

## Capture starvation isolated and repaired

The unchanged rs160 seed9101/45-minute acceptance failed A2/A6 at integrated source `9b8b76ff4f7e6e5373167dab57630af2888d13b9`, job `20261129T000332-qual2-combined-nine-plus-off-e3516f`: zero captures and zero returns. The other two original seeds captured19/12 and returned7/8. These are the reported failures, not reruns.

AiTacticsOption ran the sole reference seed9101 at `6b2f3c5fa8a4fc8d8f344471292ac114ca3fcca3`, job `20261129T002120-a9-v166-6b2-9101-ff187d`, using frozen checker blob `18704fbceb733f610c9b90f67976732754e9e61f`. All12 assertions passed:31 captures and21 returns. Runtime source comparison isolated the all-front `f217` delta; the other intervening change only added A9 diagnostics. The reference issued133 Trooper capture orders and logged24 Trooper capture entries plus7 Soldier capture entries. The regressed game issued120 enemy-zone orders, all Soldiers; QualTriage reconstructed109 deaths on the way,9 foreign-held targets,1 owner change and1 front move. Its1,676 Trooper front orders and183 front-training activations show that lack of any Troopers was not the explanation. Logs do not identify those deaths' attackers.

The repair keeps the all-front geometry and native capacity. Before ordinary front filling, it dispatches a bounded **actual** Trooper capture force from unassigned field infantry, using the existing take/raid/chain reaches and guard rules. A Trooper may support an already travelling Soldier, with one reserved Trooper per destination and no capacity overbooking. Actual capture missions remain protected; existing front occupants and crews just released for a moved front are not borrowed. Full fronts still fund missing capture Troopers through the real WOR/strict squad selector, without a separate experimental default or a save-field change. Confirmed threats, active combat, human/repair/escort/colony claims and Hold remain authoritative.

An initial candidate exposed two genuine interactions: a just-released front-transfer Trooper was borrowed and died en route, and existing Soldier orders blocked every funded Trooper mission. Neither failure was hidden by changing thresholds. The corrected reserve is field-pool-only and can support the pending Soldier within capacity.

Test commit `0fd735048166c107d3c7c2c06d8f1a106f19d6a2` (actual parent `68d9e6c48e56c8eed58b0eeadd62bc3e15d1a4fd`), job `20261129T005415-capture-trooper-reserve-v2-da1aef`, passed3/3 on AWS: front30.9s, Hold17.0s, rush17.3s. All18 original front cases remained unchanged and passed; two new physical cases cover Hold0/1. Each retained35/35 original front occupants, funded a real Trooper squad while full, issued1 observed Trooper enemy-capture mission and delivered that same identity into the captured zone within120 seconds. This is support of the capture, not a claim that the Trooper was necessarily first across the threshold. Front geometry coverage, enemy-marker144 pixels, combat protection and the4/5-original captured-front transfer also stayed green.

Integrator received the minimal three-file `capture-trooper-reserve-own-only-v2.patch` immediately after that green result, and landed those three paths plus reserved protocol168 as `396bc43eb28af2c3e3c3bbbdf41b0de3a6c89ff6`; save9909 stayed unchanged. No parent-snapshot, golden or policy import occurred. No acceptance bounds, original seeds or45-minute horizon changed. QualTriage owns the single recomposed nine-plus-OFF qualification, based on exact failed P plus only those four runtime/probe/protocol paths; this documentation delta is separate. The repaired natural seed9101 result, automatic Air copy/playtest and extensive24-seed arms are **not yet verified here**.

### Final unchanged natural-game qualification

Frozen P2 `1920ecf8e55e5e1e2d4c0953b3aded47676a8aa9` passed all10 selected tests in `20261129T010058-qual2-final-p2-nine-plus-off-6c0f16`. Its retained natural-game log passes all12 original assertions on rs160 seeds9101/9102/9103 with the unchanged45-minute maximum: captures **3/20/17**, versus failed P **0/19/12**; returns **3/7/11**, versus **0/7/8**. Seed9101 capture/return liveness is restored, not a claim that its capture rate matches the old top-four-front reference. Front orders were1,633/1,220/2,587; chain orders54/20/180; own-zone entries2,210/1,899/3,118. A9 recorded38/7,543 orders taken away (0.5%), within its unchanged bound. Natural test wall time309.45s; games9101/9102 ended normally before the horizon, while9103 reached2,700 seconds.

Integrator reports exact P2 was pushed at14:09:26.255619Z; preceding documentation commit `33d194ad6e9b9d290343c9c16202d3c86fe35b13` was not in that push. These numbers came from the retained final receipt, not a duplicate qualification. The deployment ledger records protocol168 **STAGED** as `3b32de0bb` in102.1s and then `3ba6cf947` in309.1s; later SSH failures do not undo that staged copy. Staging does not establish installation or in-game playtesting, and the24-seed arms remain gated on an actual Air trial.

### Broader qualifier: census spelling and two-front relocation precondition

The earlier10-test gate was not the complete post-push qualifier. QualTriage traced12 failures in `20261129T011157-qualify-46153200423-ab93a8` to the front delta:11 skirmish/civ probes classified the diagnostic field `unknown_enemy=` as an unknown-warning token even when its value was zero; the native relocation-AI case lost occupants because its supposed two-front setup actually had only one front under the new geometry. Its destination at32,30 was screened by its source at20,30 towards the lone enemy Windtrap at17,29. The real AI legitimately recycled each arriving rear occupant before the second could join it.

The production change only renames that census field to `enemy_unseen`; its boolean value and all other fields are unchanged. The front-probe required-field/counter mapping follows the new spelling, while its `unknown_enemy` scenario name stays unchanged. The skirmish warning filter is not modified or relaxed.

The relocation fixture retains the original shelter coordinates, active AI classes, exact30% boundary, below30% trigger, original-unit/reservation checks and45-second walking deadline. A second visible hostile Windtrap at45,29 gives the destination its own east-facing front. At setup, both actual shelters are asserted unscreened towards their nearest actual visible hostile building, using the production `ZoneFrontPolicy` predicate; the parent probe changes only to import that header. The setup witness is `ZONE_GARRISON_RELOCATION_FRONT ... shelters_front=2`. No production release/relocation rule, speed, timeout, save or protocol is changed.

Own-only test source `2511fe031b23b849b8e2e01c5915f4e92f3f3b68` has exact parent `449b50bc2c18c4f0d6e2d3dba275fd747c71ea5f` and only four code/probe paths. QualTriage's single targeted AWS job `20261129T020310-qual3-front-census-relocation-fix-b07ea0` passed13/13: all52 native garrison cases, the front-line native probe, and all11 affected skirmish/civ probes. Retained native logs show `shelters_front=2` for both `AIPlayer:hard` and `qBotSupportHard`. QualTriage also reports the same regression boundary selection green at `8c2be0f5e` and red at `f21737440`. The green four-file delta was handed to Integrator without a protocol/save bump or snapshot import; no duplicate run or complete broad-qualifier green is claimed here.

## 2026-11-29: low-density garrisons and configuration provenance

A bounded read of the Air's 1,634,587,498-byte log found exactly one QuantBot configuration load:
line974 names archived `ws-06b1bf…`. Lines659233/659335/659433/659531 then start a new game at cycle0
for AI houses0/2/3/4 without another configuration load. That archive has Hold1 and no GrowRelease key
(default0); saves `1` and `2` instead pin `003ae258…`, whose exact archived configuration has Hold1/Grow1.
**[INFERENCE]** The process-wide first-load-only cache therefore left Grow0 in the new game, despite
the new saves correctly recording `003a…`. A fresh exact-f9 native load directly confirmed Grow1,
Hold1 and effective front1 for all four houses; its release window was not qualified (headless UI51).

The cache fix follows the active INI path and resolved immutable revision before AI construction,
including native saved-game, multiplayer and replay initialization. Missing legacy keys start from
defaults; old pinned06b deliberately remains Grow0. This is **not** an old-save/current-rules choice.
Game-start logs record the actual source path, revision and config hash; each AI logs its Grow value/hash.

Stefan's later Hold rule supersedes the original all-density variant above: "dont give up a level 3
density garrison. others u can give up". Hold protects only density3; lower densities use ordinary
release plus GrowRelease's 10-second quiet/12-tile policy. Native hard exits and deliberate captured/
human exemptions remain. Protocol184 changes live capacity to density0/1/2/3 and removes inside healing.

The earlier arm schedule is superseded by **576 games**, not yet run: three one-bit contrasts against
the actual Air Hold1/Grow1 baseline (Hold11vs01, Grow11vs10, front-follow vs force-OFF), Air and BigCity,
24 seeds9441–9464 ×4 candidate-seat rotations. All use one attested private probe binary and the same
candidate-minus-mean-controls, seed-clustered bootstrap estimator. No arm score, interval, actual-save
60-second release rate, or private-save HP-retention result is claimed by the configuration evidence.

### Configuration-cache qualification

Private test source `2eb57c5ef563abe7d12a9fa95537c4d908d183bf` passed `shipped_mod_update` on aws-mel4
in126.3s, job `20261129T063543-FrontLineGarrison-QBcache185-v4-6d2358`: all eight process stages passed.
Both exact private pairs (`gar`→`1`, `notgiv`→`2`) fully loaded their original06b/003a revisions into
the SAVE9911 engine, asserted old Grow0 and new Grow1/hash isolation, then started the recorded new
03a setup after the old save. Native replay deserialization and genuine CustomMultiplayer setup
also asserted each revision's own config in both directions. The fresh real-game setup was stepped
**60 cycles, not60 game seconds**. Network transport and replay command playback were not exercised.

The unchanged production cache delta also passed all14 native Hold cases on aws-mel4 in28.4s at
`23331f052202db806aa8cc945c76df917628f993`, job `20261129T062745-FrontLineGarrison-QBcache185-654aab`.
The two intermediate cache failures were fixture wiring (stock Grow0 data used as the intended
Grow1 fixture; a shared-house constructor mistaken for multiplayer), not relaxed assertions.
Only the public185 patch may be integrated; the private test SHA contains four personal save inputs
and private CTest arguments and **must not be cherry-picked**. No actual Air185 installation receipt,
576-game arm result, saved-world60-second release bound or full HP-retention comparison is claimed.

The nine public paths landed separately as `267a819c2d8f38e9b217c58550c14cfc08f91bc4` (protocol185,
SAVE9911); personal inputs and private CTest arguments were excluded. The automatic native build
completed, but the Air was offline and no installation receipt had been observed at this write-up.

## 2026-11-29: exact-188 saved-world release and current-capacity front proof

These measurements pin public gameplay baseline
`f15493ff1c4cd1f3ae8e754e0fc99b3af28e96d6` (188 / SAVE 9911), not a later integration HEAD.
Private study/audit source `3eed320fc7236f80f64d18ecd3002e2653484ad2` adds read-only
observations and a private front chooser override: follow (-1), OFF (0), ON (1).
There is **no production tri-state, default change or protocol change**. The override cannot
bypass the global permission. All nine Air AI switches, including InfantryCap, are explicit in
the study profiles; the exact old saves instead retain their archived configuration.

All three AWS workers passed four mixed-style canaries each. All twelve games and both
actual-save runs recorded the same executable SHA-256:
`4572c18a3421677210d39873472c01479867e8dacd5fa945beb1fe3b131be470`.
Canary jobs were `20261129T113630-FG188-canary-aws-036c34`,
`20261129T113630-FG188-canary-aws-mel2-fd3fb7`, and
`20261129T113631-FG188-canary-aws-mel4-94373d`. The report's 26 focused tests passed in 1.916 s.

### Natural loaded saves: no forced evacuation or replacement game

Both exact saves `1` and `2` loaded their pinned 003a configuration. All four QuantBots
actually ran Hold = 1, Grow = 1, effective front = 1, and **InfantryCap = 0**;
the configuration hash was `a952fd99b2e7dbe1`. Each loaded world advanced exactly
3,750 ordinary native cycles: **60 game seconds**. The observer changed no AI role,
rule, actor, city clock, garrison policy, or order.

| Save | Initial qualifying quiet own low-density rear lots | Natural Grow releases | Lost eligibility | Violations |
| --- | ---: | ---: | ---: | ---: |
| `2` | 723 | 696 | 27 | 0 |
| `1` | 0 | unactuated for this stratum | 0 | 0 |

Save `2` released qualifying crews after 10.480–11.152 s (median 10.544 s).
For houses 0/2/3/4, qualifying/released counts were 152/143, 195/191, 182/179, and 194/183.
Of 27 eligibility deviations, 26 acquired nearby enemy-unit contact and one became front-facing;
no continuously eligible lot remained held. **1,016** qualifying original infantry retained
exact raw HP at natural release, across 765,415 sheltered HP checks. Nine nonquiet originals
changed HP: these are explicit out-of-scope deviations, not a claim that combat deals no damage.
Job `20261129T113631-FG188-save2-8797c3` passed.

Save `1` contained four low-density garrisons classified as front and two density-3 garrisons,
so its requested **nonfront** activation count was zero. The probe deliberately reports
unactuated, not PASS: `20261129T113631-FG188-save1-27a770`. Nevertheless, all five original
occupants of zones 52/57/58/81 naturally Grow-released within the same window, with unchanged
exit HP. This does not prove continuous sheltered HP for an unexposed nonfront cohort.

### Default-follow and force-OFF isolation

The initial extra force-OFF fixture demanded a particular newly spawned defender immediately
after a manual same-cycle policy call. Test-only descendant
`55b6d03f08a098188589f1ce58bc6b702e79cbf4` instead observes the next real Both-controller
response, preserves the active capture, and accepts the actual eligible responding identity.
Only that native fixture changed; study gameplay/audit source and executable remain
3eed320/4572c18a above. Job `20261129T114927-FG188-front-native-natural-e8699d`
passed all 24 cases in 34.9 s.

At the current density-to-capacity mapping 0/1/2/3, east/west covered 7/7 lots with 21/21
eligible Troopers; diagonal covered 5/5 with 15/15, concave 7/7 with 21/21, and separate
colonies 6/6 with 16/16 survivors. A moved front received 20/21 originals; the real loss
counter accounted for the one death. A purchased 200-credit squad delivered all three men.
Both capture-reserve arms retained 21/21 front originals and delivered a real Trooper capture
mission. Human-shared occupants stayed held.

Follow and forced ON produced 120/120 identical full native-state digests. Forced OFF retained
real capture and reactive garrisoning: the actual defender received its order after 38 cycles
(0.608 s) and entered after 71 cycles (1.136 s), without taking the capture crew.
Forced ON with global permission OFF admitted zero occupants. These are controlled-fixture
results, not natural Air/BigCity coverage or efficacy estimates.

### Frozen efficacy design and retained artifacts

The 576-game design comprises three one-bit contrasts against Hold = 1, Grow = 1:
Hold 11 versus 01, Grow 11 versus 10, and front follow versus forced OFF (both 11).
Each contrast uses the Air map for 90 game minutes and BigCity for 120, with the same
24 seeds (9441–9464) and all four seat rotations. Each worker runs eight complete seed blocks;
all jobs use priority 10 on aws, aws-mel2, or aws-mel4. There is no 00 factorial arm.

The estimator is candidate score minus the mean of its three controls within each game,
averaged over four rotations per seed, then over 24 seed means. The percentile interval uses
10,000 bootstrap draws of seed means with RNG seed 20261128 and sorted indices 249/9749,
using the pinned `match_score.py`. No dead, unexposed, lost, or failed case is selectively
removed. Missing actuation or provenance remains an explicit incomplete experiment.

Verdict interpretation treats interval endpoints within 1e-12 of zero as floating-point
roundoff, without changing any score, resample, raw endpoint, or observation. A raw endpoint
such as -5.8e-18 is not evidence of a nonzero effect. This report-only correction leaves the
frozen gameplay source, executable, and experiment unchanged.
The analysis-only correction is `273552ad5b2a9d5ac59a724e45d573629160ad78`; all 28 focused
regressions passed in 1.903 s. `analysis188-provenance.json` records its unchanged inputs.

The immutable source and job ledger are `study188-manifest.json` and
`study188-admissions.json` in external artifact root
`garrison188-save-audit-and-efficacy-20261129T102545-15b5df` under
`/private/tmp/dunecity-work/<owner>/`. Every study result directory is under that root's
`results/`, outside staging. The five completed preflight directories were moved byte-for-byte
to `staging-output-relocation/outputs/`; `preflight188-result-paths.json` preserves their
original-to-retained mapping. Historical queue invocation paths were not rewritten.

## 2026-11-29: density-3 abandonment was a native low-health exit

A read-only Air inspection distinguished the **installed 188** executable
(`8b1bc330362588434de6794e77bc315df7b693f2b20318ddfcaf674f90d93d0e`)
from the separately staged 191 app. PID 36361 started at 10:18; staging or installing a newer
app does not replace a running game's code. This is a historical observation, not a claim
that the subsequent fix is now installed.

The active log proves Hold = 1 / Grow = 1 for all four AI houses. Lines 10940509–10940512
show original IDs 13670/11066/12422 leaving zone 15141 for 12384 at cycle 322016 through
native `relocation_departure`/`relocation_attempt`: building HP 53.1667/200, **26.5833%**.
This native below-30% path bypassed the AI Hold check; no 30-tile voluntary-release rule
was found. **[INFERENCE]** It explains the reported abandonment, but those log lines do not
encode the reported density or enemy distance. Neither is inferred merely from crew size.

GarrisonKeepsZone's no-low-health-exit change uses protocol 200 / SAVE 9912. It **supersedes**
the below-30% relocation exception in the historical sections above. Stefan's rules are
"dont give up a level 3 density garrison" and "at 10% they stay till building blows up".
The supplied native far-retention regression is in green source
`5ca1473bea55f989db65f97b21c246965147e6ee`, job
`20261129T113916-garrison-stay-hospital-200-v3-d17b7b` (9/9, including all 14 Hold cases).

It retained **12/12 same original IDs, zero exits, and unchanged infantry HP** for
19,062 real cycles (304.992 s), across 381 witnessed Both-controller passes.
The measured minimum enemy distance was 50.2426 tiles (>30). Four fixed-density-3 lots
covered healthy, 30%, 10%, and 1-HP buildings; a real alternative shelter stayed empty.
Only city effects were paused to hold the declared densities; ordinary controller and
native game updates continued. Destruction and explicit-order exits remain separately tested.
No separate density-3 switch or extra production protocol was needed.

## 2026-11-29: current-202 stale-save log evidence

A read-only inspection of the running Air build
`d5681d4aa6fdcbac82667117484630ff433aca85` proves that archived revision
`95bbf1b911ce78d3c4624cee685f3e0b9a528fe2bc44593ef1c333beb0d76ad6` contains
Grow = 1 and Hold = 1. All four actual AI houses (1/4/5/7) log effective front = 1.
The archived raw front switch is 0; the saved default-on city option correctly enables it.
This is not another missing-Grow or stale-configuration-cache case.

Within the loaded session's first five game minutes (cycles 366255–385005), native logs record
**30 full low-density evacuations and 41 deployed infantry**, with zero remaining occupants
in all 30 release records. Houses 1/4/5/7 released 8/6/12/4 lots respectively.
Density 1 accounts for 10 releases / 10 men; density 2 for 20 / 31.
Thirteen subsequent entries into previously released lots have recorded order sources:
front 8, grow_return 4, and defend 1. These are infantry counts, not an inferred Trooper-only count.

The later six-house new-game session is excluded from those numbers. The live log alone
does not establish rear geometry, 12-tile contacts, or the reason every remaining lot is held;
neither do re-entry counts alone establish a quiet-refill bug. Exact spatial classification is
the purpose of the separate private 202 diagnostic, not a claim proved by this log excerpt.


### Exact-202 stale-save verdict: retained rear zones are density 3

- The corrected observer at `6b465e0e634e656e1600691470039c5a2a6dbc4f`, based on the exact installed `d5681d4aa6fdcbac82667117484630ff433aca85`, passed AWS job `20261129T135024-FG202-stale5-fixed-879b12`. The earlier diagnostic did not compile because its new observer omitted the existing QuantBotInternal header; it is not counted as a successful run.
- This is an unmodified saved-world simulation: cycles 366255–385005, exactly 18,750 native cycles / 300 game seconds; compiled save version 9913; pinned revision `95bbf1b911ce78d3c4624cee685f3e0b9a528fe2bc44593ef1c333beb0d76ad6`. Probe SHA-256 `50684cfcf4903a793f0a5d24f1f6a75ca0540e9d074ca01273bcce6f2cd7ce91`. The observer reported intact logging, no cross-thread observations and no observer errors.
- Houses 1/4/5/7 all run Hold=1, Grow=1, effective front=1, config hash `abcaff4c899c78e2`. The raw archived front switch is 0; the saved city infantry-tactics option correctly makes it effective. The missing-Grow/pinned-rules hypothesis is refuted for this save.

| Density | Quiet rear lots, loaded → 5 min | Garrisoned, loaded → 5 min | Grow evacuations while quiet/rear | Infantry evacuated |
| --- | ---: | ---: | ---: | ---: |
| 0 | 19 → 21 | 0 → 0 | 0 | 0 |
| 1 | 82 → 87 | 1 → 0 | 8 events / 7 distinct zones | 8 |
| 2 | 66 → 54 | 1 → 0 | 8 events / 8 distinct zones | 12 |
| 3 | 2385 → 2400 | 557 → 554 | 0 Grow releases | 0 |

- Counts are native per-snapshot classifications, not a fixed cohort: fronts, contacts and density can change during the window. Of the 30 total low-density Grow evacuations / 41 infantry, 16 events / 20 infantry were quiet rear events; the other 14 were front/contact classifications. All 30 emptied their zone. These totals exactly match the corresponding first five game minutes in the live Air log.
- Every one of the 554 still-occupied quiet rear zones has native reason `density3_hold`: house 1 has 114, house 4 has 129, house 5 has 172, house 7 has 139. No below-density-3 quiet rear garrison remains and no mature quiet/resting low-density refill is observed. Per-zone IDs, owners, coordinates, density, contacts and reasons remain in the private `rear202.csv.gz`, not this public document.
- The 13 entries following an evacuation are front=8, grow_return=4, defend=1, levy=0, capture-reserve=0. Six front entries and the defend entry followed actual growth to density 3. Four other entries have current enemy contacts. Two front-zone density-2 entries have no current contact, but their quiet clocks are only 3.968 s and 2.816 s, below the existing 10 s release hysteresis; neither is a quiet rear zone.
- Verdict: this particular report reproduces the requested rule, “dont give up a level 3 density garrison. others u can give up”, rather than an evacuation defect. No production rule, archived INI, saved option, role, order or clock was changed to obtain the result. No new gameplay fix or protocol change is justified by this evidence.
