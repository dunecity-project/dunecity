# Garrisoned lots: stable buildings, shelter and safe relocation

Stefan, 2026-11-28: "there's an issue with garrisoned buildings. they change type and the infantry disappear. dont let a garrisoned building change type."

## Current rules and fix

- An occupied lot cannot grow, decline, become vacant, or gain/lose its Hospital/Church designation. The mutation source is gated, not rolled back afterward; population, supply, tax and traffic accounting remain active. The lot becomes eligible again after its occupants leave.
- Capacity is exactly the actual tile density: **0/1/2/3**. Stefan, 2026-11-29: "change the garrison size max to be in line with density - 3 for density 3 and down to 0". This supersedes both five everywhere and 0/1/3/5. All player/AI admission, relocation and panel limits use the same policy. Newest surplus occupants still leave unharmed; the old five-ID read limit remains for saved garrisons.
- Occupants take **zero damage from hits on the building**. This replaces the interim 10% rule.
- **No garrison healing.** Stefan, 2026-11-29: "infantry do not heal in buildings. remove that feature". Occupants retain exact HP during normal cycles and building repairs. The healing algorithm, tuning field, remainder arrays/accessor and digest inputs are deleted, not disabled behind a switch.
- Strictly below **30%** building HP, each crossing attempts the nearest reachable same-owner/friendly building with room, counting in-flight reservations. Occupants deploy, walk and enter; no teleport or ownership theft occurs. Without a destination they stay inside. Another attempt requires recovery to at least 30% and a later drop. Human and AI occupants use the same path.
- Destruction frees the footprint, deploys occupants, then applies `ceil(maxHP * GarrisonCollapseDamagePercent / 100)` through ordinary on-map unit damage. The tunable ObjectData value defaults to **50**. There is no minimum-one-HP clamp or invented blast radius. Wounded occupants can die; their normal map death animation and an owner-local **Garrison casualties: N** urgent message make the loss visible.
- Partial AI release can retain live Soldiers preferentially, then other live occupants in entry order, without momentarily returning a captured building. Dead IDs do not consume the retained quota; destruction ignores it.
- Save **9911** / protocol **184** performs the clean healing-state cutover. Native readers consume/discard old healing-rate and occupant remainder bytes in **9905..9910**, without persisting dummy padding. New writes omit them. The GarrisonGrowRelease introduction marker stays **9910**. Existing shelter immunity, visible collapse injury, ownership and safe overflow remain unchanged.

Safety invariant: each living occupant is either hidden in one registered garrison or visibly active in transit. Collapse deaths use normal unit damage and removal, never an unreported hidden deletion.

## Latest request: required native observables (2026-11-29)

These rules are unconditional, not a new option or an A/B balance study. Older dated receipts below
describe the rules they actually tested and do not qualify this replacement.

| Stefan's request / invariant | Native assertion |
|---|---|
| Capacity=density, panel matches | Real Capture widget/map clicks fill each R/C/I density to 0/1/2/3 and refuse one extra; selected panel shows the live denominator |
| Newest excess leave unharmed | Forced density drops and saved overfull crews conserve every unit/HP; nearest reachable friendly room or safe adjacent fallback |
| No healing inside, zero damage inside | Wounded Soldier/Trooper remain at 1 HP over 60 seconds of real cycles, a building hit and restored building HP |
| Remove the old setting/state | Differing obsolete INI heal keys have no gameplay hash effect; old zone/ObjectData streams retain sentinel/EOF alignment, new9911 writes omit retired bytes |
| Preserve save/load and other rules | Real Save-dialog/load round trip keeps occupants, exact HP, civic census, relocation latch and collapse tuning; shelter/capture/Saboteur/Hold paths retain their assertions |


## Root causes

- `src/dunecity/CityEffectsRuntime.cpp:1304,1381,1434` (original lines): growth, demand decline and power-loss vacancy mutated occupied lots. Civic census at `1658-1670` could also designate/remove Hospitals and Churches. These mutations were real, but the controlled reproduction conserved both infantry.
- `src/structures/ZoneStructureGarrison.cpp:225-233` (original): half of every raw incoming hit, rounded up, hurt the front occupant before building damage. A one-HP chip therefore cost a full hidden infantry HP; repair could leave the building nearly pristine while its occupants died.
- `src/Bullet.cpp:757-763`: a ShellSmall projectile moved only 20 pixels before ground collision. The old edge-tile-centre garrison muzzle could still be inside its own structure. GarrisonStats reproduced self-fire and moved the muzzle beyond the footprint edge; the real firing occupant retains kill/damage attribution.
- Loaded civic overlays were restored too late, after reconciliation could overwrite the saved Hospital/Church roster. Restoration now precedes census. Reconciliation also ran an extra growth tick, declining an unpowered saved lot from population 24 to 16; it now rebuilds derived population/tax/civic census without advancing a city day, demand history or overlay pacing.
- Bundled scenario lots skipped city-tile initialization before the city simulator existed. Placement now initializes those tags, avoiding a pre-existing Dune/city footprint mismatch.
- Spice-bloom egress could resurrect a killed occupant and leave it hidden. Dead occupants now retain lethal health and complete normal visible removal.
- A stale Follow arrival after ownership changed could enter legacy direct zone capture/deletion. Occupied-zone/footprint guards prevent that path. Explicit Capture remains an assault after an enemy takeover rather than being mistaken for ordinary Follow.

## Before/after evidence

- Assertions-only baseline `3ba4c20907f9f80abdb6e351a49fe57c8c7b7cb1`, AWS `20261128T154842-garrison-keeps-zone-before-6f77d8`, reproduced occupied residential density **2→0** and population **24→0**, with tracked living occupants **2→2**. Commercial/industrial and civic mutations also activated. This is not evidence that a type change alone deletes infantry.
- The Air's copied log records two Troopers entering zone 6222 at cycles 30346/30387 and `killed_out` at 31543 with **199/200 HP**; zone 7153 similarly lost two at 52040 with **132/200 HP**. These are recorded deaths, not an established city-sync recreation.
- Old-rule arithmetic for two full 45-HP Troopers and repeated one-HP hits, with the building repaired between hits: first death at **45**, both dead by **90** [INFERENCE]. Under the final immunity rule, the observed **450 hits** leave **2→2** occupants with zero HP lost. No number of non-collapse building hits can kill sheltered occupants.
- A real 40-HP building loss and ten separate one-HP losses each leave both occupants unchanged. A 200-HP building reduced to **1 HP** still holds **2→2** living occupants.
- At 30 seconds, a Soldier starting at 1 HP reaches **11 HP**, and a Trooper reaches **23.5 HP**. Tests verify saturation, no healing after exit, independent damaged-building healing and a 30-second tuned rate.
- Collapse with an odd 91-HP maximum applies **46** damage: the wounded occupant dies normally, the full-health one survives at **45 HP**. A standing-unit control receives the same hit; both death animations and the friendly-building victim-owner ticker activate.
- Bloom egress before the fix left **2 living / 0 deaths / 1 hidden** after a lethal bloom. Afterward it leaves **1 living / 1 normal death / 0 hidden**.
- Five real Capture entries succeed; the sixth remains outside. Type/density/civic controls change again after real Evacuate. Both demolition commands eject **2→2**, visibly active and injured.
- The independent directional firing fixture records **21 real kills**, correct live statistics and **zero source-building HP lost**.

## Qualification receipts

- Final shelter qualification: `d9f3544aa9792b9da5723c4b1ec18318c692c108`, AWS `20261128T184029-garrison-shelter-160-v4-a6f95d`: **4/4 passed**. Main probe **52/52 cases**, 102.8 seconds; panel 21.8 seconds; statistics 43.7 seconds; Saboteur-zone 17.2 seconds. Green was observed and handed to Integrator at **2026-11-28 18:44:14 AEDT**, before starting broader coverage.
- Both Hospital and Church real Save-dialog round trips preserve **2→2**, exact fractional healing, unchanged population/tax census and both footprints. They cover both saved crossing-latch values. The cancellation case executes the real four-argument forced Move command and proves superseding orders revoke automatic ally-entry permission.
- Earlier previews exposed the extra load-time growth tick and invalid fixture setups. Repairs preserve every count/health assertion and the 45-second walking bound: compact journeys respect Soldier speed, active AI faces a real enemy front instead of legitimately recycling quiet-rear troops, and the failed-attempt save fixture has no healthy alternate shelter. Exceptions now print their reason rather than silently incrementing the failure count.
- Integrator landed the green source as `d6e273c9a38ee99db7d47123da09bcc9857785d8` and triggered automatic Air delivery without waiting for broad coverage. Installation/playtest is not independently verified here.
- Additional settings coverage: AWS `20261128T184442-garrison-shelter-capture-settings-2d1f42`, **1/1 passed**, `garrison_capture_settings`, at the same qualified source SHA.
- Historical interim core `c98b65daa3f4ff67c7e7c8fab46db887bff5944a`, AWS `20261128T164807-garrison-core-assault-command-6f0eca`: 2/2 passed, including all 33 then-current cases, and was handed to Integrator at 16:50:54 AEDT. That receipt qualifies the superseded 10% rule, not the final immunity/relocation rule.
- Independent muzzle/statistics `ad8beab4c57a58743e609b8ba2fabaa578137b97`, AWS `20261128T175506-garrison-stats-current-e0a409`: 2/2 passed before integration as protocol 159.
- Private Air save inspection `df50be0f065c54e6b199af7d26752c97242d8fd4`, AWS `20261128T165347-private-air-garrison-save-inspection-5c8f80`: passed in 37 seconds. **It contains personal saves and must not be landed or pushed.** Exact pinned Workshop assets matched the committed compatibility fixtures.

## Extended nightly coverage

AWS `20261128T184442-garrison-shelter-nightly-fc4f88` ran the requested **`-L nightly -LE gui`** at the qualified D9 source: **276/291 passed**, 15 failed. This is standalone D9 evidence, **not qualification of the later combined d6/B build**.

All nine garrison/capture/Saboteur registrations passed: the 52-case probe, occupant panel, live statistics, settings, master-option probe, natural real-game acceptance, and Saboteur zone/target/effect probes. Natural real-game acceptance passed in 406.1 seconds; the three Saboteur probes passed in 18.5/33.1/213.7 seconds. The original strict assertions remain.

The initial 15 failures were triaged without changing thresholds:

| Family | Count | Cause / owner |
| --- | ---: | --- |
| Formation, deviation and two Civ Wars layouts | 4 | Synthetic older records retained the 9907 four-byte relocation tail. Fix `21363e185290e00725c2f016ddfaf855c7dc63c0`, AWS `20261128T191154-garrison-9907-legacy-fixtures-3ee7ee`: **4/4 passed**, with exact-EOF/state assertions unchanged |
| Cross-platform city golden | 1 | All three native platforms agree below. Main-approved pin `2db18612e286b0dd75c842e84a8eb1c640a1ad45`, AWS `20261128T192111-garrison-native-digest-pin-f7051a`: **1/1 passed** |
| QuantBot force/strategy historical records | 2 | Synthetic 9863/9893 records retained EconomyFirst's 9906 tail; QualTriage's `be6a02dc0f729a48554d9dd4de86782988ed390f` qualifies 2/2 separately |
| Game Rules overflow | 2 | Earlier fixed-height layout defect, independently bounded before the occupied-lot guard; GarrisonPanel owns scrolling and unchanged bounds assertions |
| City-redevelopment lane Parks | 1 | Independently fails before the occupied-lot guard; QualTriage owns the earlier regression |
| Pollution relocation | 1 | Lower pollution was accepted despite clamped, unchanged land value; QualTriage owns clamp-aware selection |
| Strategic-site negative control | 1 | Positive guarded arm passes; legacy arm reaches a credits-cap failure instead of the exact idle-yard failure required by the control; QualTriage owns it |
| Economy variants B/C/E | 3 | Experimental economy variants; EconomyFirst owns their analysis |

The complete `research_lab_probe` also passes after historical full-save projection is corrected: `fc2c613af67021a5c0d2a328155f1bcf063fc33e`, AWS `20261128T193047-garrison-research-legacy-layout-ff1ab0`, **1/1 passed**, 57.9 seconds. The synthetic 9882/9883 copies remove the current ObjectData healing/collapse suffix, UnitBase relocation field and newer Palace-worm suffix before the unchanged historical assertions run. This qualification includes GarrisonPanel's approved minimal scrolling prerequisite; the IO-only delta is kept separate from its UI ownership. No narrowed probe mode, production rule or save-version change is introduced by these fixture repairs.


## Native cross-platform digest

Main approved a golden update only after every covered platform agrees. The exact D9 source, seed 9101, 25-minute city case finishes at cycle **93750** with digest **`3b3265b11dc676e5`** on all three native platforms:

| Platform | Measurement job | Final digest |
| --- | --- | --- |
| Linux / AWS | `20261128T184442-garrison-shelter-nightly-fc4f88` | `3b3265b11dc676e5` |
| macOS / Mini | `20261128T190739-garrison-city-digest-mac-68c91e` | `3b3265b11dc676e5` |
| Native Windows / PC | `20261128T190739-garrison-city-digest-windows-07c4df` | `3b3265b11dc676e5` |

Those measurement CTests correctly failed the obsolete **`070bbafc6799818b`** golden; they are not reported as passing tests. No cross-platform divergence was observed. The replacement pin explicitly cites the occupied-zone/shelter rule source `d9f3544aa9792b9da5723c4b1ec18318c692c108`.

## Read-only Air inspection and limits

No game was launched, stopped, or changed on the Air. Copied log SHA-256: `4a3432cc8077ee46c500ca9197eb259c29067ed18c48cb399428cd125647fb46`.

| Save | Cycle | Held zones / occupants | Units / structures |
| --- | ---: | ---: | ---: |
| `drillturrethole.dls` | 450872 | 0 / 0 | 433 / 4919 |
| `moremaginot.dls` | 356134 | 0 / 0 | 518 / 4923 |
| `seewhatiddid.dls` | 270409 | 0 / 0 | 913 / 4736 |

Counts were unchanged after production save/load. Those zero-activation saves cannot qualify occupied-lot preservation or identify Stefan's exact observed lot. No autosave/quick-save path was found in the inspected input/save code; the constructed regression uses the real manual Save dialog. Physical Air UI/readability and the exact Air lot/type-change correlation remain unverified.

## Turret-drill saved-game comparison isolation

QualTriage bounded the saved `turret_drill_save` comparison change to the first garrison-health/capacity/type-lock patch, `d2ced4dcc151bff1c05a08e9874473be9abcbba1`. Its immediate parent `d3532aab32d882b1d71a6409bcdc5d59bfb68221` passed (`20261128T201517-qual-turret-garrison-parent-7e271e`); D2 failed identically on two Linux hosts (`20261128T201517-qual-turret-garrison-70ebd1`). Seven of the original eight turret assertions still passed, including 305k versus 219k Rocket Turret damage; only Ordos structures lost versus the control inverted, 282 versus 298.

Retained native logs show the new garrison treatment was active, not an unused rule:

| Ordos continuation | Parent entries / garrison wipes | D2 entries / garrison wipes |
| --- | ---: | ---: |
| Turret drill | 431 / 47 | 597 / 8 |
| Control | 407 / 49 | 689 / 4 |

Control-arm Trooper losses fell from 542 to 491, Soldier losses from 249 to 230. Both versions loaded identical Ordos population R/C/I 15474/952/955, 221 combat units, 4490 credits and 603 lots. Thus the continuation now compares materially different garrison survival/capture dynamics as well as turret construction. The garrison protection, healing, capacity and occupied-type lock are intentional player rules and are not rolled back to satisfy the old turret comparison.

The turret fixture now freezes the existing public **Garrisoning and Capturing** option off in **both** arms, in the same checksummed-save input. The saved-world audit forwards that explicit `[Game Options]` section through the existing frozen-option interface. The native harness parses it once and reapplies only its declared keys after restoring the save, before game cycles and AI styles; otherwise loading replaces the earlier default/control options with the saved setup.

The audit reports the actual engine rule plus held-zone/occupant counts for every house at load, periodic snapshots and the final audit. A ninth, additional acceptance line requires the rule off, no occupied zones/units and no garrison-entry events in either arm. **All original eight assertions, the 23-game-minute horizon, absolute thresholds and drill-versus-control comparisons remain unchanged.** Production garrison behavior, default enablement, type locks, save format and protocol are untouched.

| Guarantee | Enforcement / evidence |
| --- | --- |
| The turret treatment is the only arm difference | Both arms consume the same frozen save and explicit garrison-off rule; only house 0's turret-drill style differs |
| The pin reaches the restored engine, not merely process settings | Post-load frozen-option application and actual per-house JSON rule/count fields |
| No garrison confound is hidden between snapshots | The additional acceptance line also requires zero native garrison-entry events over the entire continuation |
| Turrets still produce the requested outcome | Every original mass, range, engagement, damage and enemy-loss assertion remains in place with its original bound |
| Stefan's gameplay fix remains active outside this fixture | No shipped source or default rule changes; normal garrison/master-option probes accompany the saved-drill test |

Qualification: `c0908b2eddbb890c7394c03151fd9d4c43e2b437`, AWS `20261128T210811-turret-drill-garrison-isolation-1c3966`, terminal wait success and **3/3 passed**. The saved drill passes in 715.8 seconds with all eight original checks plus the new isolation check: both arms report rule/held zones/occupants/entries **0/0/0/0**; drill versus control Ordos structure losses **292 versus 253**, Rocket Turret damage **392k versus 231k**. The drill issues 172 orders, places and engages 136 turrets, leaves 148 new turrets standing, 86% touching, median enemy distance 9 and 38 within eight tiles.

The same source also passes `zone_garrison_probe` (103.9 seconds) and `garrison_capture_option_probe` (36.9 seconds). Normal enabled garrisons still activate, retain **2→2** occupants through blocked R/C/I growth and civic mutation, and permit actual growth after evacuation. The fix was handed to Integrator immediately after green was observed at **2026-11-28 21:22:36 AEDT**. These are targeted test-harness results, not a new combined-build/nightly or Air-installation qualification.

## Live-density capacity and outside capture (2026-11-29)

Stefan: **"density 3 = 5, density 2 = 3, density 1 = 1, density 0 (houses) = 0"**.
His Industrial screenshot showed density **1/3** with **4/5** occupants. Before this change,
`include/dunecity/ZoneGarrisonPolicy.h:24` and
`src/structures/ZoneStructureGarrison.cpp:93` (at `248509fa9`) enforced five regardless of density.

`ZoneStructure::getGarrisonCapacity()` now reads the actual underlying tile, never its visual
L0 house-stack stage. Admission, incoming reservations, player commands, AI defence/reinforce/
rush/front/training/capture planning and panel denominators use that limit. Fixed physical/save
storage remains five (`kMaxCapacity`); no new persistent field or save layout is introduced.
Protocol **175** preserves the existing **9910** schema and Grow's introduced-version guard.

Newest surplus occupants leave without collapse injury, first using the existing reachable
nearest own/friendly shelter and reservation path, otherwise safe adjacent tiles. Their IDs,
health and older retained occupants' healing fractions are preserved. A completely blocked or
bloom-covered perimeter retains surplus pending a safe exit; it does not delete or injure units
to force a number. This is a placement/progress condition, not an unconditional exit-time guarantee.

Main clarified that the limit is on **garrisoning, not capture**. An empty enemy density-0 house
can still change owner: `mayCaptureWithoutGarrison`/`captureWithoutGarrison`, the native infantry
order/arrival path and AI legality keep its capturer visible outside. The same building object
survives, the capture is permanent, and no fake `entered` event or original-garrison return marker
is created. Own/friendly houses still offer zero garrison places.

| Guarantee | Native enforcement and observed proof |
| --- | --- |
| No new admission above live capacity | R/C/I Capture-widget cases each admit 0/1/3/5 and refuse one extra; all 12 boundaries activate |
| Exact screenshot repaired without losing infantry | Industrial **4 → 1 inside + 3 adjacent**, all four unharmed; density panel **1/3**, garrison **1/1**, one portrait |
| Newest-first conservation and friendly shelter | **5 → 1 + 1 + 3**, nearest own one-slot shelter first, then friendly three-slot shelter; zero houses used, all five unharmed |
| Safe adjacent progress | **5 → 3+2 → 1+4 → 0+5**; wholly hazardous exits first retain **5/5 living**, then release once a legal exit opens |
| Existing saved representation migrates | Native format **9910** loads an old five-slot overfull state as five, then reconciles to **1 inside + 4 adjacent**, all five alive/unharmed |
| Zero-house capture is not zero-house garrisoning | R/C/I capturers actually walk over, change ownership, stop visible outside, with **0** occupants and no unit/building HP loss |
| AI uses the same rule | Front trial: **3,751** samples, own/enemy houses always capacity/garrison **0**, density-1 front holds **1**, other **4** live outside; enemy house ownership capture **1** |
| Occupied lots still do not redevelop | Native growth holds **2→2** in R/C/I; controls reach R **32**, C **5**, I **4**, and the held lots reach those populations after evacuation |

Urgent source **`c8b59d345392647eeaae6d5099d7a0463c552942`** passed AWS
**`20261129T045147-density-175-urgent-984d58`**, terminal wait success, **4/4**:
`zone_garrison_probe` **57/57** cases (113.8 s), panel (20.2 s), front **21/21** (31.1 s),
and military-cap (69.6 s). Green was handed to Integrator at **2026-11-29T04:57:40+11:00**
(2026-11-28T17:57:40Z), before further checks or documentation.
Integrator confirmed actual landing **`f9e753606f4519176685c8a210832c8cac3cebae`**, protocol 175,
unchanged save 9910, 25 files; physical Air installation is not claimed by this worker.

The first urgent run (`aaccaa3f3`, `20261129T041842-density-173-urgent-19a91c`) was **2/4**.
The exact 4→1 case already passed there. Subsequent fixes preserved every threshold: powered
foundation-backed Capture removes unrelated degradation/prior Guard fire; developed-growth
controls now have real prerequisite supply/roads; fixed front fixtures hold the city census
instead of manufacturing tax-funded repairs and extra armies through per-tick density resets.

The real `gar` input was copied read-only and hash-matched:
`e7670203153c8c3a288ea2eddc603e7d6e7e529f73d2183f413435a45be8281a`.
By Integrator's explicit assignment, **FrontLineGarrison owns the sole composite Mini gar/notgiv
audit** with the recovered exact input revisions; this worker ran no duplicate save audit and
included no personal saves in the public patch. Full 175 nightly, cross-platform digest/replay
and physical-device qualification are not established by the four-test urgent receipt.


### Post-handoff caller fixture qualification

The original twelve-caller run at `c8b59d345392647eeaae6d5099d7a0463c552942`, AWS job
`20261129T045943-density-175-callers-df39fb`, passed 10/12. The two failures were
illegal fixture premises under the new density law, not a production rule change:
the Saboteur fixture tried to hold a Soldier in a density-0 house; Grow contact let
its empty return lot vacate to density 0 before asking two Soldiers to re-enter it.

Test-only follow-up `7093347ed992cff88509c5d2c2701a65d84626f8` (parent
`8428dab30f816f0bc1bd5ea9bacc8f08962fc062`) keeps the lowest legal Saboteur target
at density 1 (16 residents, one slot) and freezes city effects once in the contact-only
fixture. `grow_quiet` still exercises real growth. All original geometry, thirteen
cases per probe, time windows and thresholds are preserved; no production or format
change accompanies this follow-up.

AWS `20261129T051459-density-175-caller-fixtures-8b07c5`: **2/2 PASS**,
Saboteur 20.9 s and Hold 27.5 s; queue wait exited 0 and the report was read.
Native counters report Saboteur **13 cases PASS** and Hold **13 cases, zero failures**.
The explicit own-house native Capture edge reports **attempts=1, entered=0,
live=1, hurt=0**. Positive contact still returns both original far-lot occupants:
`far_back=2, far_occupants=2`; first and second return delays are **50 cycles**,
within the unchanged 2.5-second limit. No private-save audit or new full-nightly,
cross-platform digest, replay, multiplayer or Air-install claim follows from these checks.

## Protocol 184 / save 9911 targeted native receipt (2026-11-29)

The requested rule replacement is tested, not a new switch or an A/B study:
**0/1/3/5 → 0/1/2/3 slots**, and **60-second garrison regeneration → no healing**.
The five-ID legacy read/storage limit remains; no current lot admits four or five units.

Green candidate **`baab2801ebb8b8a9712961568eb3dd91e20a129c`**, parent
`8380e4a2d8f3e12a7d171a9538834a3f001d5d25`, was handed to Integrator at
**2026-11-28T19:09:43Z**, immediately after the corrected targeted report was read.
No staging writes or branch commits were made; ownership was frozen and released.

| Exact source / AWS job | Observed result |
|---|---|
| `c2671f430e69c0b343ce4842ca2c426a9042fe15` / `20261129T055213-garrison-linear-no-heal-184-urgent-ce5518` | 5/7 PASS: panel, occupied capture lock, Hold (14 cases), military/InfantryCap and compact infantry-balance serialization. Two fixture failures below, not silently counted as green |
| `baab2801ebb8b8a9712961568eb3dd91e20a129c` / `20261129T060640-garrison-linear-no-heal-184-fix-8c6a9e` | 2/2 PASS: full garrison **57 cases** (115.8 s), front line **21 cases** (30.6 s) |
| Same `baab2801...` / `20261129T060720-garrison-linear-no-heal-184-callers-908e0b` | 10/10 PASS: captured tax, identity, Trooper rush, stats, infantry capture, capture permission, strict squads, Saboteur zone/target/effects |

Queue waits exited zero for the two green jobs and both reports were read. The five initial
greens belong to their stated source; they were not rerun or represented as a same-SHA receipt.
The follow-up changes only fixture premises in this patch: load-only footprint checks precede
the new post-load observation cycles; the reserve case supplies real front Troopers without
unrelated free Soldiers/Barracks racing to fill the enemy lot's three places. The failed native
trace actually purchased a three-Trooper squad at cycle 7500, then Soldier 42 captured the
target at 9190 and Soldiers 34/38 occupied its other places. No production budget was changed.
All original 120-second reserve, full-front retention and actual Trooper-capture assertions remain.

Measured invariants at the green candidate:
- Twelve real Capture boundaries (R/C/I × density 0..3): exactly **0/1/2/3** inside, one extra refused; the panel uses each live denominator and each occupant's own icon/HP.
- Native save **9911**, assembled legacy occupancy **3+2 → 5 loaded → 1 inside + 4 outside**, all five alive/unhurt. The Industrial screenshot case is explicitly assembled **3+1**, then saved/loaded: **4 → 1+3**, panel **1/1**, all four unhurt.
- Soldier and Trooper both stay at **1 HP for 60 seconds**, including an actual building hit and restored building HP; **2→2**, no healing or interior damage.
- Hospital and Church native Save-dialog round trips each preserve **2→2**, exact HP, density **2/2** panel, civic census, 33% collapse tuning and the failed-relocation latch.
- Native zone/ObjectData readers consume historical **9905/9906/9907/9909/9910** state with exact sentinel/EOF alignment. New writes omit **8 bytes per occupant** and **4 ObjectData bytes**; GrowRelease's introduction stays **9910**.
- Both reserve cases: **21 original front Troopers retained**, **3 real capture missions**, **1 actual arrival/ownership capture**.

Whole-file private `gar`/`notgiv` old-save audits remain FrontLineGarrison's sole responsibility;
this receipt does not claim that audit, Air installation, full new nightly, multiplayer/replay or
three-platform digest qualification. No public city golden was repinned.

## Protocol 188: bounded legacy-overflow recovery (2026-11-29)

Root cause of the reported load hitch: `ZoneStructureGarrison.cpp:610-613` at baseline
`cf96ff9812efadd64368da8491a324b532990a0e` reconciled every overfull lot during its
individual update. `relocateGarrison(true)` could flood-fill the entire map for every excess
occupant, so loading a dense legacy city did all recovery in one structures phase.

Bounded attribution only (not the full slow save): test-only source
`ef9abda622104d69944b9691d0eb3b3cf9be923e`, AWS job
`20261129T064138-garrison-overflow-profile-before-32611c`, first **64** loaded cycles.
At cycle **309954**, **637** capacity-relocation calls ejected **862** occupants and took
**2413.893 ms**; the structures phase was **2429.847 ms**, simulation **2504.635 ms**.
The maximum modeled ten-cycle display frame was **2716.710 ms** (headless; no render measurement).
Private save SHA256: `df5fa54775c505a09c0a93615d6c9c9825f5c67421760de7c063f54b696746ca`;
the Air's exact Workshop revision `003ae258f13cc18f71781035658a5095d66879490ae50fc94d88fd022294a66e`
was installed as both startup and saved-game content. No personal save/profile bytes are public.

Recovery now spends one global surplus exit per cycle after ordinary structure updates. It
selects the lowest-ID overfull lot whose newest occupant has a safe perimeter tile, then uses
the unchanged nearest-friendly-room/adjacent fallback, attribution and unharmed ejection paths.
A pending overfull lot cannot bypass that budget through low-health relocation. Normal legal
garrisons still retain their once-per-crossing low-health and destruction/collapse behavior.

Progress: a blocked lot spends no slot. Every chosen lot loses one finite surplus occupant;
new admissions cannot overfill it. `ObjectManager.cpp:27,37,73` saves/restores the monotonically
increasing object-ID counter, so new/churning structures cannot precede an older pending lot.
Selection has no unsaved cursor and depends only on authoritative saved state. The regression
asserts real Capture entrants, one exit per tick, a blocked oldest lot, four newer pending lots
plus four create/destroy cycles, five native reloads, and all nine units alive/unharmed afterward.
Legacy five-to-one and Industrial four-to-one cases assert each newest-first step and their
original final counts/panel; nearest/friendly relocation still checks actual arrivals.
Protocol **188** changes scheduling; save **9911** and GrowRelease introduction **9910** do not change.

### Protocol 188 targeted and bounded-load receipts

Production-only tested source: `e2b4bf1bc7f865443a32922a1e2edc1b86dd7a33`,
parent `f9c9fcf10681b95dd226b64a6d9a35aa7026cf2c` (preserves protocols 185 and 187).
AWS job `20261129T065645-garrison-overflow-budget-188-dd88f5`: **2/2 passed**;
`zone_garrison_probe` **58 native cases**, `front_line_garrison_probe` **21 native cases**.
The new progress assertion actually recorded **9→9 alive/unhurt**, nine on-map exits in nine
ticks, maximum **one** overflow exit per tick, one blocked oldest source skipped, four newer
pending sources, four create/destroy cycles and **five native reloads** preserving the saved
cycle and newest-first order. Legacy **5→1+4**, Industrial **4→1+3**, the **1/1** panel,
nearest/friendly real walking, destruction/collapse and blocked-perimeter cases all passed.

AWS job `20261129T065645-garrison-overflow-budget-188-profile-06c2b4`: **1/1 passed**.
Private proof source `3d24df2140bdbe8dc6d5e55acf128706f0c815ca` has the same production
C++ as the tested candidate; it adds only a private CMake registration and Python harness.
It does not add C++ timers and must not be cherry-picked into production.
The identical first **64** loaded cycles (**309954..310017**) recorded **64 capacity exits**,
one in every cycle, maximum **one**. No full slow-save run was repeated.

| Bounded save2 measurement (AWS) | Before | Protocol 188 |
|---|---:|---:|
| Maximum structures phase | 2429.847 ms | 21.472 ms |
| Maximum simulation cycle | 2504.635 ms | 80.618 ms |
| Maximum modeled ten-cycle frame | 2716.710 ms | 195.124 ms |
| Maximum modeled ten-cycle CPU frame | 2700.564 ms | 195.115 ms |
| CPU calibration | 6.659 ms | 6.465 ms |

These are headless timings, not measured Air rendering/FPS. The newer source also contains
the independently integrated 185/187 fixes; the direct baseline capacity timers identify
the hitch's cause rather than treating a whole-game digest or total battle casualties as
unchanged. The live battle ended this slice with **3896 versus 3895** units; that individual
battle difference was not traced and is not a conservation claim. The quiescent real-path
fixture supplies the separate **9→9** conservation proof. Full save2 backlog drainage,
three-platform multiplayer/replay digests, a new full nightly and Air installation are not
verified by these targeted receipts. No public golden digest was repinned.

## Protocol 200 / save 9912: no damage retreat; Hospitals have no garrison

Stefan superseded the proposed 10% change before implementation:
"actually make units not vacate. at 10% they stay till building blows up".
He also requested: "make hospitals not be garrisoned". Both are unconditional existing-feature rules.

- Removed the HP threshold, automatic departure/rearm logic, its public predicate/accessors,
  saved attempt latch and object-hash byte. New writes omit the latch completely; native readers
  consume and discard its historical 9907..9911 byte. No replacement flag or padding is added.
  No-healing introduction stays **9911**, GrowRelease introduction **9910**; walking destination
  intents and room reservations are still saved/hashed because density overflow still uses them.
- Any living eligible non-Hospital may retain/admit occupants at one HP. Real hits, free nearby
  shelter and repair followed by renewed damage never order a retreat. Explicit player/AI orders,
  density overflow and GrowRelease remain independent. Destruction/demolition still eject through
  the normal on-map path with the existing default **50% max-HP** collapse injury and visible deaths.
- Every Hospital overlay has capacity **zero**, independent of R/C/I type or density; AI garrison
  and capture tactics exclude it. On load, legacy Hospital IDs enter existing safe capacity recovery:
  newest exits first, at most one global exit/cycle, unchanged HP, nearest eligible shelter or safe
  adjacent fallback. Blocked crews wait protected until a safe exit opens and cannot fire. No
  hospital-patient code or wounded-infantry Capture treatment branch is changed.
- Regression assertions cover retention after actual 30%/10%/one-HP hits with free room, one-HP
  capture/admission and explicit return, active AI retention, and native critical-HP round trips.
  Walking geometry, ties, allied ownership, reservations, cancellation/hash and transit saves use
  density overflow instead of the removed HP trigger. The obsolete crossing-latch hash test is
  deleted because that state no longer exists; remaining intent-hash assertions stay.
- Hospital refusal covers all twelve type/density combinations; a native assembled legacy crew
  checks **2 loaded → 1 → 0**, alive and unhurt. Hospital-held census and captured-Hospital portrait
  premises are retired: legal Church/ordinary occupancy keeps the census lock and captured-marker
  screenshot coverage; Hospital non-admission/migration is tested separately.
- FrontLineGarrison supplies the two-file Hold fixture migration: four density-3 lots, twelve
  original IDs, full/30%/10%/one-HP exposures, a free alternative, every enemy over thirty tiles away,
  and 305 real game seconds of Both-role controller passes. No duplicate Hold edits are made here.
- The real-game audit no longer demands an HP-triggered departure/return opportunity. It instead
  rejects non-capacity relocation attempts and returns not paired with a real emptying event;
  forced positive retention, overflow and explicit-return activations remain native assertions.
- ResearchLab's fake 9882/9883 projection contains no ZoneStructures and ObjectData is unchanged.
  QualTriage's landed one-int collapse-suffix correction is preserved; `research_lab_probe` belongs
  in this candidate's focused run rather than repeating the old reported failure.

Prior 188 results above retain their original source identity and are not qualification of this rule.

### Protocol 200 focused receipt (2026-11-29)

- **Green immutable test commit:** `5ca1473bea55f989db65f97b21c246965147e6ee`;
  parent `149df7cd821b599d355fc3c947bca24bc5eb7407`. Protocol **200**, save **9912**.
- **AWS mel4 job:** `20261129T113916-garrison-stay-hospital-200-v3-d17b7b`, **9/9 passed**:
  `zone_garrison_probe` (all 58 native cases), `zone_garrison_identity_probe`,
  `zone_garrison_panel_probe`, `occupied_zone_capture_probe`, `garrison_hold_probe`,
  `front_line_garrison_probe`, `infantry_zone_capture_probe`, `hospital_care_probe`,
  and `research_lab_probe`. Terminal report read; 4m11s submission-to-finish, 2m59s from first test.
- Former low-HP departure branch: `src/structures/ZoneStructureGarrison.cpp:638-647`
  at pre-change commit `30123c0998670f01220ff80cbfc3f7a23ab2b0fe`.
- **Actual real-hit counts:** three hits to 30%, 10% and one HP keep **2→2**, both unhurt,
  despite two free destination places; **automatic departures 0**, explicit exits 2. Critical
  own entry and enemy capture each activate once. A separate nearly-destroyed lot has
  **1/200 HP**, **2→2**, zero occupant HP loss.
- **Hospitals:** all **12** type/density refusals activate with capacity 0. Native legacy
  save/load has **2 loaded → 1 after tick 1 → 0 after tick 2**, **2 live, 2 unharmed**.
- **Civic native saves:** separate Hospital and Church overlays each preserve the ordinary
  lot's **2→2**, one HP, **2/2** selected panel, zero healing, census and explicit evacuation.
- **Both-role Hold:** four density-3 lots, **12→12 original IDs**, **0 departures**,
  **305 game seconds**, **381 real AI passes**, **38,126 critical-HP samples**,
  unchanged occupant HP, all visible enemies over 30 tiles away; alternative shelter remains empty.
- **Destruction:** default collapse 50%, max HP 91 gives injury 46; normal on-map occupant
  and standing-unit deaths activate, the 45-HP survivor lives, and friendly ticker activation is 1.
- Earlier attempts are retained, not green claims: `20261129T112232-garrison-stay-hospital-200-5e5d54`
  had 5/9 pass and four shared native compile failures (one retired-helper caller).
  `20261129T112830-garrison-stay-hospital-200-v2-950392` had 3/4 pass; core reported 3/58
  stale fixture premises. Corrections develop the bundled density-0 lot before checking capacity,
  make the post-load hit nonlethal and freeze fixture decay, and permit ordinary AI repair while
  asserting critical building HP and exact unchanged originals. The final 58/58 does not suppress cases.
- **Unverified here:** new full nightly, long real-game audit, three-platform multiplayer/replay
  digests and the actual Air deployment. No public golden digest was repinned. The exact green SHA,
  production patch and 28-path manifest were handed to Integrator immediately on green; this
  append-only evidence receipt does not delay that playtest.
