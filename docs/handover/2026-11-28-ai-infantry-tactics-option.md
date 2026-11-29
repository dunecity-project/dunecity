# Garrisoning and Capturing rule — 2026-11-28

## Corrected request and acceptance (recorded before rework)

Stefan: “i didn't ask for an ai infantry tactics button. i asked for a button for allowing garrisoning and capturing”. The earlier AI-only bundle below was the wrong feature despite its passing tests.

| Requested outcome | Observable acceptance assertion |
| --- | --- |
| One rule, not an AI infantry button or mod | The normal Options and match Game Rules show **Garrisoning and Capturing**, with an explanation applying to human and AI zone control. |
| Default ON in Dune City | The real city menu initially checks the rule; vanilla does not offer it and keeps normal non-city capture. |
| Human permission ON | Through the real Capture command and map click, soldiers enter an own zone and capture an enemy zone, with at least one observed entry/capture. |
| Human permission OFF | Capture is hidden/disabled for single and multi-selection; C cannot open the cursor; a city zone cannot be captured through an authoritative queued command or legacy damaged-building fallback. |
| AI permission ON | With the six zone-config switches off, real AI garrison/capture orders execute and reach a zone; activation and entry/capture counts are greater than zero. |
| AI permission OFF | Even with those config switches explicitly on, no AI garrison/capture orders or entries occur. |
| Three unrelated infantry switches remain independent | SquadOrders, InfantryLanes and InfantryInMix are read only from their own config switches; the rule cannot enable them. Integrator keeps all three on in the Air copy's DEV_SWITCHES. |
| Shared-human safety remains intact | Human-first and Human-last shared houses retain real-player garrisons 2→2; the AI-only quiet-zone control releases 2→0. |
| INI, settings and multiplayer consistency | One field/key, both states persist/reopen and round-trip, hashes differ, MOD18 bit5 carries OFF, and shipped MOD19 bytes 0/1/2/3 preserve installments bit0 without a stale AI-only setting. |
| Qualification and handoff | Targeted real-path tests pass at an immutable commit, then Integrator immediately lands/deploys to the Air before its extensive AI/nightly qualification. |

## State and compatibility invariants

`GameOptionsClass::garrisoningAndCapturing` is the single city-zone permission. OFF is authoritative for every human and AI, including explicit config requests and legacy capture execution. ON also selects the six AI garrison/capture behaviours. The old `zoneGarrisons` and `aiInfantryTactics` fields are removed, not retained as alternate live settings.

UI, hotkey/cursor handling, AI admission and actual infantry/zone execution enforce the same permission. SquadOrders, InfantryLanes and InfantryInMix do not consult it. Quiet human-shared garrisons remain protected by actual HumanPlayer membership, not the legacy House::isAI flag.

Protocol 152 already shipped on the Air. The corrected rule therefore uses a new compatibility version (Integrator tentatively reserves **157**). The existing MOD18 bit5 remains the zone permission; the shipped MOD19 bit1 is retired but safely ignored while decoding Technology Installments from bit0. No settings layout extension or reinterpretation of a legacy value 2/3 as a whole-byte bool is allowed. Save9906 and its economy counters are preserved; the final protocol remains the Integrator's monotonic choice.

The new INI key is **Garrisoning and Capturing**. A one-time profile migration preserves old Zone Garrisons permission where the new key is absent, removes both obsolete keys, and thereafter reads only the new key.

## Test design and expectation changes

- The real Options → Advanced → Default Game Rules path opens, renders, toggles, applies, persists and reopens the rule. Its saved/multiplayer settings feed the actual game.
- AI ON uses all six raw zone flags OFF; AI OFF deliberately uses all six ON. Real AI orders and completed entries are counted only inside the corresponding arm. This is a permission-wide comparison, not an isolated effectiveness claim for each of the six tactics.
- A real shared-house human uses Capture and map clicks on both friendly and enemy zones. OFF checks the single/multi controls and C shortcut; the unit probe additionally attacks direct/network/queued/old CAPTURE and damaged-zone arrival bypasses.
- Vanilla runs an actual human capture of a damaged ordinary building with the stored city preference both OFF and ON; neither value may remove vanilla's Capture command.
- Four real-startup profiles cover legacy OFF, legacy ON with AI-only OFF, conflicting new-key precedence, and AI-only OFF without an old zone permission. They also check inactive mixed-case mod sections, key retirement and preservation of unrelated sections.
- Synthetic unit-only garrison fixtures switch actual QuantBot controllers to `AIRole::Off`, not the global permission: human ON cases and core unit/weapon simulation must still run. The separate shared-house safety arms retain an active fighter QuantBot and prove both human roster orders keep two occupants while AI-only releases them.
- Existing `garrison_button_rule_off` now requires Capture hidden **and disabled**, rather than visible with a non-garrison tooltip. Baseline/control harnesses pin the unified permission OFF; garrisoned Saboteur cases explicitly pin it ON. No existing threshold or positive-path assertion is loosened.


## Corrected-rule results

**Qualified source:** `414d3c73c512b96dd76ed8f3b0a1268d2430edf8`, AWS-mel2 job `20261128T173406-garrison-capture-cutover-v1-2b9cb2`: **6/6 passed**, 2m02s submission-to-result. The last test ended at 2026-11-28 17:36:07 AEDT and its successful receipt was collected at 17:36:08.

| Check | Observed result |
|---|---|
| `garrison_capture_settings` | 7,899 assertions in 2 cases; settings/hash/following-record round trips, permission bit5, legacy MOD19 bytes0/1/2/3 with both old extensions |
| Real AI, raw zone flags opposed to permission | ON (all raw0): 3 orders, 3 completed entries, enemy zone taken (`captured=1`); OFF (all raw1): 0 orders, 0 entries, 0 captures. Each arm ran3,750 cycles |
| Real human Capture | ON: 2 infantry in the friendly zone, 2 in the enemy zone and ownership changed to the human; OFF: 0 in either and enemy owner retained, after actual single/multi widget and C/map paths |
| Shared-house safety | Active AI-only2→0; active Human-first2→2 and Human-last2→2, both shared houses reporting engine_ai=1 over3,751 cycles |
| Vanilla | Actual damaged-building Capture succeeded with each stored city preference0/1 (320 cycles each); city control hidden, zone authority false |
| Startup migration | All4 real-startup profiles passed new-key precedence, old-zone permission retention, AI-only retirement, mixed-case inactive mod and unrelated-section checks |
| Existing positive/negative paths | `zone_garrison_probe`: all33 cases, including health/regeneration/redevelopment/save coverage; `zone_garrison_panel_probe`, `saboteur_zone_probe` and `infantry_squad_probe` all passed |

No corrected-rule targeted failure occurred. The green source was handed to the Integrator immediately for the Air playtest-first landing; its final monotonic protocol, actual installation, four AI gates and broad `-L nightly -LE gui` qualification belong to that integration lane and are **not claimed passed here**.

**Unverified manually:** the menu's appearance on a real screen and a live old-save playthrough. The headless probe did render and bound-check the real640×480 menu and wrapped explanation; legacy settings bytes were tested, not a human's whole saved session.


## Superseded AI-only implementation evidence

### Latest human-safe green source

- **Test commit:** `453629d86acbd123235911e4ec3ae29dffb2a57c`; test-snapshot parent `a0ed4bc273125782dab2dcf1cea33934e6f90e19`.
- **AWS job:** `20261128T162634-ai-infantry-human-safe-v5-667861`, **3/3 PASS**; green result collected **2026-11-28 16:27:22 AEDT**.
- The real option/gameplay probe passed in **16.4 s**. Settings passed **576 assertions**. The full logic binary passed **1,519 cases and 15,035,906 assertions**, with two existing opt-in asset/network cases skipped.
- The own option patch is relative to green Infantry `e1f7157563cdf47123fc71fcae7ccd439c308640`; no unaccepted EconomyFirst hunks were imported. Staging was never edited during the safety follow-up.

| Acceptance | Observed result |
| --- | --- |
| Real Options/Game Rules path, label, wrapped explanation and bounds | PASS at 640×480 on the headless software renderer, with actual checkbox/OK/APPLY clicks |
| Default on in Dune City; absent/inert in vanilla | `default_city_on=1`; `vanilla_hidden=1`, vanilla effective option `0` even with the stored preference on |
| INI and reopen | Both off and on persisted in the mod's player-options section and reopened with the selected value |
| Saved/multiplayer settings | Both states, installments, three tech levels and the following record preserved; 576 settings assertions passed |
| AI on, all nine config switches off | In 3,750 cycles (60 game seconds), **3 orders, 3 completed entries, one enemy zone captured** |
| AI off, same bundled map/seed and config | **0 orders, 0 entries, 0 occupied/captured zones** |
| Human first, QuantBot second in an ordinary shared house | Two soldiers entered through the real Capture button/map click and remained **2→2** for 60 seconds; legacy `engine_ai=1` throughout the case |
| QuantBot first, Human last in the shared house | Same real player path and **2→2** retention; legacy `engine_ai=1` |
| AI-only quiet-zone control | **2→0** release, proving the human guard does not suppress normal AI release |
| Non-vacuous shared-house check | The owning QuantBot was asserted initialized and active; no direct local-player reassignment or Capture bypass |

### Qualification history and corrected new-test expectations

The initial job `20261128T155335-ai-infantry-options-own-247d66`, source `f3de0ad4032989aee14685d7d742030375a76bc4`, failed all three registrations because the new tests incorrectly expected **City Effects** to serialize. This existing mod-derived field is absent from GameInitSettings, as already documented in `degradation-probe.inc`. The correction retains full equality/hash assertions for every persisted field and directly checks the new option. No existing assertion or threshold was loosened.

Corrected combined source `0d4bb0e50de6b95b1049a688d36bd3cfbecdcae7` passed 3/3 in `20261128T155915-ai-infantry-options-own-v2-39e851`. Independent source `7bf4e245612220e0f18f2d5e421acf6658d3a37b`, excluding all EconomyFirst changes, then passed 3/3 in `20261128T160349-ai-infantry-options-independent-be35b6` at **16:05:08 AEDT**.

GarrisonKeepsZone subsequently identified the stale shared-house AI-flag regression. Safety candidate `db8fe386ba60721d4ab7dd2bd7481e59229d2ebb` passed settings/logic but its new UI fixture failed in `20261128T162017-ai-infantry-human-safe-f828e9`: a second offline human took local control because the map loader adopts each offline HumanPlayer in roster order. The corrected fixture gives the shared house the sole local human and uses a real switched-off QuantBot opponent to keep the zone quiet/non-front. Production release logic was unchanged between these safety candidates; the latest job above passed every real-player assertion.

### Integration handoff and remaining coverage

Per Stefan/Main's playtest-first flow, the green source was handed immediately to **Integrator** for landing and Air deployment. Artifacts in `projects/outputs/ai-infantry-tactics-option-20261128/`:

- `option-own-infantry-only-v5-human-safe.patch`: complete own-only option patch against green Infantry.
- `option-shared-human-followup-v5.patch`: three-file follow-up after the original option-v3 patch.
- `option-handover-evidence-human-safe.patch`: final evidence update, superseding the earlier handover-evidence patch.

Integrator owns the subsequent four AI gates and AWS nightly (`-L nightly -LE gui`) on the landed source; those results are **not claimed here**. Real-window appearance/input on a human screen and the installed Air build remain unverified here. The option probe observes representative garrison/capture activation, not a separate activation measurement for every one of the nine underlying behaviours.

## Captured tax and enemy-garrison capture follow-up

Stefan: “ensure captured buildings generate tax for the side that captured them”; “if a building is already garrisoned by the enemy then it cant be captured it can only be attacked”.

| Property | Acceptance evidence |
|---|---|
| Live holder receives the full R/C/I tax | Human and actual QuantBot captures; normal game budget ticks increase the holder's exact fixed-point city credits and gross receipts by the zone's complete calculated tax |
| No duplicate or former-owner tax | Every sampled tick conserves one payout: former owner and unrelated house get zero; per-house budget/tax-base figures agree |
| Tax follows later ownership | Sample original ownership, capture, real evacuation/release and retake through the normal command path |
| Military capture levy is not another tax | `ZoneCaptureLevy` recruits/orders Soldiers and spends their price; the same exact one-payout assertion applies with the city tactics enabled, without adding another credit path |
| An enemy garrison prevents Capture | Healthy/red-health, direct/network/queued/current Capture, Hunt and legacy entry paths refuse another house's occupants; the real Capture cursor/message explains it |
| Attacking and later capture still work | A deliberate Attack has a real effect; after death/evacuation empties the garrison, ordinary Capture succeeds |

Tax observations use ordinary storage capacity, a nonzero live tax base/land value, and no other taxable structures or police costs. They test actual credits and receipts, not just a cached UI figure. Existing city tax storage/credit limits are not bypassed.

Initial source trace: `ZoneStructure::transferOwnership` changes the live structure owner; `CitySimulation::advancePhase` dispatches `runDailyBudget`, whose structure walk selects that live owner and credits it once. `House::addCityTaxReceipts` is a statistic, while `addCityCredits` changes spendable tax money. The budget probe must establish the runtime result before any claimed tax fix.

### Existing-tax baseline evidence

Unchanged production tax accounting passed `captured_zone_tax_probe` at `74a40d739364698a407c2a18147c8d60d38aea7d`, AWS job `20261128T181931-captured-tax-baseline-v2-569692` (20.65s test time). All six real human/QuantBot R/C/I cases passed original → captured → released → retaken, 16 actual budget ticks per phase: 384 sampled single payouts, with full exact fixed-point credits and receipts to the live holder and zero to the other houses. Example R/C: original ownership paid annual107 (980397872 raw credit units per16 ticks); captured ownership paid annual106 (971235264 raw), with zero to the other house in either phase. Industrial likewise followed each holder's own current tax/land-value calculation (28 versus43 annual). No production tax-credit path was added, avoiding double counting.

The first baseline snapshot `95583af0556af07a67362e6a68c5fcf0e31952e1`, job `20261128T181428-captured-tax-baseline-v1-ac8f2a`, failed only native-probe compilation: the fixture used an invented attack-mode command identifier. Replacing it with existing `CMD_UNIT_SETMODE` retained every accounting assertion; no income observation is claimed from that failed compile.

The capture-only registration covers native attack/Hunt behavior alongside occupied-garrison authority; it does not register or claim the separate Trooper-rush controller's qualification.

### Occupied-target qualification and measurement

- Combined candidate `26b531f8dbbd1d51f48baa4353d02f1af05230f1`, AWS job
  `20261128T183525-captured-tax-and-lock-v1-a18d7a`, passed 5/7 selected tests.
  `occupied_zone_capture_probe` exposed an unconditional cursor reset on a refused Capture:
  no responder accepted the order, yet the cursor closed. The reset now belongs only to the
  accepted-responder branch; the refusal assertions are unchanged.
- `infantry_zone_capture_probe` initially stopped after its first delivered squad child's
  target lost 1 HP. That observer measured all target HP decline, not infantry-inflicted
  damage. The native power-shortage timer also reduces structure HP, independently of combat.
  The corrected observer requires complete attacker/target combat telemetry, zero hit and
  signed-damage deltas for the whole attacking house/type cohort, and exact equality between
  gross target HP decline and independently witnessed native power-timer loss. It never
  subtracts an assumed background loss. All three delivered children are attempted.
- The existing assault case now first proves Capture refusal, then uses explicit Attack to
  clear the occupied lot, defeats the evacuee, repairs the lot, and issues a fresh Capture.
  This replaces the retired Capture-as-Assault expectation, not a failed capture assertion.
- Rebasing retains the integrated shelter immunity, exact 30% relocation rule and friendly
  automatic relocation. Such relocation never transfers ownership and is not a player Capture.
- The targeted cursor candidate `14cfcd68d2047649822856bc202ec5fb88c92cc5`
  (`20261128T185259-captured-tax-and-lock-ui-v3-27b7a1`) passed the tax probe and the
  occupied probe's healthy, red-health and existing-order cases. The next legacy fixture
  reported its Soldier lost while waiting for an interior position that ON-rule hostile
  Follow rejects. Its replacement separately asserts that ON rejection, then drives the
  unchanged exact `0.5`-tile legacy-arrival assertion with permission revoked on the already
  occupied zone. Soldier survival, object identity, ownership and foreign occupation remain
  mandatory in both healthy and red cases; no damage or capture assertion is waived.
- Candidate v3 was cancelled with the broad garrison probe unrun; v4 and v5 were cancelled
  before their test registries were listed. None is reported as a successful qualification.
- The final overlay rebases onto landed Rush/identity source
  `b16f24dbfd1aafdc7809448cba4ca62dd24a8580`, retaining its current shared runner and Rush
  implementation, including the 16-order, near-4/far-12 and protected-5/5/4/3 assertions.
- Candidate `cf4ce7b1e04d4c21fdab45518aa86150399f5772`, job
  `20261128T194445-captured-tax-and-lock-v6-377543`, finished 6/9: tax, all seven occupied-target
  cases, settings/menu option, RTS controls, identity and combat stats passed. The full garrison
  probe passed 50/52 cases. Its friendly-crew owner reinforcement exposed an over-broad admission
  predicate; all map/cursor/command paths now share the corrected occupant-scanning predicate.
  The other case still required Capture-as-Assault and is migrated under Main's explicit approval.
- Stefan's rule is quoted in that case: "if a building is already garrisoned by the enemy then it
  cant be captured it can only be attacked". It now requires both live Capture cancellations and
  a separately issued Attack with actual Trooper damage credit, preserving the takeover/defender
  activation preconditions and verifying no Attack ownership transfer.
- The Native Capture and Rush tests in v6 stopped at a shared observer-only compile error:
  `const UnitBase::getOwner()` returns `const House*`, but the new observer member was `House*`.
  Its member is now const-correct. Neither Native Capture nor Rush runtime is claimed from v6.
- Mixed friendly crews are checked member-by-member, not only by their first house. A new occupied
  case requires real allied relocation and owner reinforcement, then refuses an ownership takeover
  whose first crew matches the proposed owner but a later crew does not. The final ownership-transfer
  boundary uses the same all-occupants requirement; ordinary allied shelter and own reinforcement
  remain non-capturing operations.

- Candidate `879c0acb446063e8d8edf33940c9bcc23adb0d3d`, job
  `20261128T200905-captured-tax-and-lock-v7-25c080`, passed 8/9, including the full garrison
  probe, mixed-crew authority, Native Capture and preserved Rush. Its sole failure was the old
  option probe rejecting the newly landed `ScrollView` container. That probe now uses the
  established real wheel/window-click routing and scroll-offset bounds calculation, retaining
  all viewport, label, tooltip, persistence, permission and activation assertions.

## Game Rules minimum-viewport layout repair

The added city rule exposed a pre-existing fixed-height limit in the two-column
form. Its rule columns now use the existing `ScrollView` widget, preserving
checkbox sizes and both original columns. The caption and OK/Remember controls
remain fixed, while mouse-wheel/scrollbar input reaches rules below the viewport.
Future rows such as All Units for All Houses do not require a taller window.
No match-rule semantics, protocol or save version changes.

The original `city_zone_power` and `research_lab_probe` fit assertions remain
unchanged. `city_zone_power` additionally exercises every actual checkbox through
the window's real click/wheel routing, checks that the last controls can be fully
revealed, and saves offscreen top/bottom PNGs for DuneCity/Tornie in all three UI
skins at 640x480 and Air 960x600 logical at 2x/3x physical scale. The research UI
bounds helper now accounts for the viewport's actual scroll offset.
Real-screen/touch scrolling remains unverified.

## Captured tax and occupied-capture targeted green

- Tested commit: `a4b59dcbeda3f0b115337f73740addcc3acaac16` (parent
  `4bd6f788cebd5a24cbb5c5ba3eb44ef5199b66d8`).
- AWS job: `20261128T202002-captured-tax-and-lock-v8-255d4e`; terminal report read at
  **2026-11-28 20:23:15 AEDT**. **9/9 passed**, 2m47s submission-to-completion:
  `rts_controls_tests`, `captured_zone_tax_probe`, `occupied_zone_capture_probe`,
  `zone_garrison_identity_probe`, `garrison_capture_option_probe`,
  `zone_garrison_stats_probe`, `zone_garrison_probe`, `infantry_zone_capture_probe`,
  `zone_trooper_rush_probe`.
- Tax: all six human/QuantBot R/C/I cases completed original/captured/released/retaken windows,
  16 real budget ticks each: **384 exact conserved payouts** to the current holder, zero to the
  other houses. Existing production tax accounting was already correct; no duplicate payout
  implementation was added.
- Permission/menu: default city ON, INI/settings retention and vanilla-hidden assertions passed.
  With configured tactics OFF and the permission ON, AI occupied **5** and captured **1**;
  with configured tactics ON and permission OFF, both counts were **0**. Human ON occupied
  own/enemy zones and captured; OFF did neither. The checkbox was fully visible at
  `(31,362,314,24)` without needing a wheel event; checkbox and OK used real window input.
- Capture authority: all **8** occupied-target cases and all **52** full garrison cases passed,
  including mixed allied crews, actual owner reinforcement, live Capture cancellation and a
  separately issued Attack with real attacker damage credit.
- Native capture: **17/17 eligible captures**, **13** properly excluded engagements and **0**
  infantry-inflicted damage on eligible captures; all three genuinely purchased squad children
  completed physical entry. The independent power-timer witness accounts for background loss.
  Preserved Rush: **16/16 entries**, all 16 orders within 1s, **4** near entries within 20s and
  **12** far deviations, with protected-role assertions retained.
- Stefan: "if a building is already garrisoned by the enemy then it cant be captured it can only
  be attacked". The ownership-change regression quotes this rule and tests the corresponding
  live cancellation plus credited explicit Attack, not the retired Capture-as-Assault behavior.
- This is the bounded targeted green, not a claim for the four AI gates or broad nightly on
  this SHA. Integration/qualification owns those subsequent checks. Real-screen menu appearance
  and the installed Air build remain unverified by this worker. No new save state was introduced;
  the integrator owns any protocol allocation.

## Core menu navigation follows the scrolling rules form

The frozen `edad50e5e` qualifier's three core navigation shards exited with
`MENU_PROBE_FAIL: Research control has an unknown container`. Their retained
native logs are named `run-640.log`, `run-854.log`, and `run-1280.log`, not `run.log`.
The rules viewport landed in `28453bc6` (parent `06f4e7cc`), but the core menu
probe's separate research-control ancestry walker still knew only static/H/V boxes.

The walker now subtracts the real ScrollView offset. Existing screen/crest
assertions remain, with additional full-control viewport containment assertions.
If a rule needs scrolling, the probe reveals it through the actual window's wheel
route. Research Pace opening/selection now also use real window-level clicks,
rather than bypassing the viewport by calling the dropdown directly.
ScrollView forwards popup hover/left-click input using the same content offset as
its existing popup drawing; dropdown choices may extend outside the viewport.
No match rules, protocol, save layout, or assertion thresholds change.

## Post-push capture-controller regression acceptance

- Freeze the reported failures at `edad50e5eb68b0ab37061930c6756f53a0a3eea2` and
  isolate each introducing landing with source-pinned AWS evidence.
- Preserve real human/QuantBot capture, evacuation and retake of every R/C/I zone,
  including the default shared arsenal. All 384 exact tax payouts and zero payments
  to other houses remain mandatory; no accounting assertion or retake is waived.
- Every legitimately cancelled native Capture records its actual terminal outcome.
  Foreign occupation still refuses Capture and allows a separately issued Attack;
  genuine controller redirection must never be relabelled as a successful entry.
- Keep all twelve real-game acceptance predicates unchanged, including A9's 2%
  redirect ceiling, positive refusal activation and 85% own-zone entry floor.
  Use a previously failing single seed for bounded landing/fix checks, not a replay
  of the three-seed qualification baseline.
- Hand the integrator the fixed source SHA, exact jobs and terminal results. A
  focused green is not a claim that the broad nightly or GUI appearance was rerun.

### Adjacent landing bisects

- Tax last good: `34ac9eee574763b6e3e65dde89434387e799d612`, AWS job
  `20261128T230020-tax-bisect-34ac-aabe8c` passed all six real human/AI cases.
  Its immediate child `352b068b4b31042e55144d609516ac1d12ae3baf` failed all three
  AI retakes in `20261128T225804-tax-bisect-352-a28722`; every measured payout
  remained conserved. Initial capture-lock landing `9fbcd1919fcfd2969740228236378cb059bc938f`
  passed tax job `20261128T225758-tax-bisect-9fb-1c0194`.
- A9 last good: `818b74ace76518550d10a33333b810ffad2cf3a3`, job
  `20261128T230827-a9-before-818-9102-f90bd2`: 0/958 taken away, 656/672 own
  entries and 382 redirects refused. Immediate child
  `9fbcd1919fcfd2969740228236378cb059bc938f`, job
  `20261128T230833-a9-after-9fb-9102-168ad4`: 75/1410 taken away (5.3%),
  965/989 own entries and 793 redirects refused.
- Those bounded A9 games used original seed 9102, 45 simulated minutes, Brutal
  rs160-dunecity FFA, `default@house-to-house` and the unchanged capture-on INI.
  The identical frozen checker blob `18704fbceb733f610c9b90f67976732754e9e61f`
  evaluated all twelve predicates. Before was **9/12**, not an overall green:
  A2/A6/A7 had zero captures/returns. After was **11/12**, with only A9 red.
- Frozen retained traces correlate 175/182 ambiguous order pairs with another
  house entering the old target. Native occupation cancellation changed Capture
  to Guard without the corresponding terminal event. The repair records that
  real end, records the old house before native deviation/reversion clears its
  target, and records native occupied-dispatch refusal. It changes no gameplay,
  capture permission, serialized state, checker predicate or redirect ceiling.

### Tax fixture: prove no live Capture was overridden before isolation

- Keep the original adjacent Windtraps for diagnostic
  `9c64f0676a8f4950254f2b14ce77f4c1382eeef7`, AWS job
  `20261128T232325-tax-capture-authority-3560da`. Instrument the common native
  attack entry **before** it can cancel Capture, and every Soldier mode setter.
- All three AI cases show real Stop (6) → Guard (0) at cycle 232, then WindTrap
  acquisition at cycle 238 with `before_mode=0`, `before_target=4294967295`
  (NONE), `new_target=7`, `new_item=18`. No Capture-mode transition or garrison
  Capture order occurs during retake. Initial capture had entered at cycle 199;
  real evacuation returned the zone at 216. This is **ordinary autonomous
  acquisition without a live Capture**, not an overridden capture order.
- The actor remained healthy/free/respondable at `(32,29)` and each empty zone
  remained enterable. The shared roster adds CHOAM stock whose normal update
  consumes RNG; actual evacuation also uses the game RNG. An adjacent untaxed
  power fixture was therefore a competing enemy combat target.
- Move only those actual utilities outside the Soldier's acquisition range and
  assert that separation at **both** capture attempts. Never move the Soldier or
  force the AI capture. Retain the real Guard/Fighter path, 20s retake bound,
  all four ownership phases, 16 ticks each, and every exact conservation assertion.
- Expand to **both** native/shared roster arms: twelve human/AI/R/C/I cases,
  **24** physical captures, **12** real releases and **768** exact budget payouts
  are required. No production tax, AI target-selection or capture-authority code
  changes for this fixture repair. Temporary mode/attack diagnostic hooks are
  absent from the proposed final production sources.

### Combined candidate: targeted native green

- Tested source `6b2f3c5fa8a4fc8d8f344471292ac114ca3fcca3` (parent
  `d68a58959380848451fec45d9ac208f829b2b1b7`), AWS job
  `20261128T232834-capture-outcomes-tax-v1-dcc255`: **6/6 passed**, 5m35s from
  submission / 1m48s from first test start, on aws-mel2 and aws-mel4.
- Passed: `captured_zone_tax_probe`, `occupied_zone_capture_probe`,
  `zone_garrison_probe`, `zone_garrison_identity_probe`,
  `infantry_zone_capture_probe`, `zone_trooper_rush_probe`.
- Tax recorded all **12** human/AI/native/shared cases, **24** captures and **12**
  releases; **48** real windows × **16** ticks = **768** exact conserved payouts.
  Every old/new holder transition and zero payment to unrelated houses passed.
- All **9** occupied-target cases passed. The live cancellation recorded exactly
  one end; real Capture commands followed by native deviation and reversion
  recorded two ends bound to their respective old houses. Native pointer/ID
  dispatch refusals had positive observed activation.
- The native capture regression retained **17/17** eligible captures, **13**
  excluded engagements and zero infantry damage on eligible captures. Rush,
  identity and the full garrison assertions passed without changes.
- This is focused native evidence; no broad nightly, four-gate, GUI or installed
  platform qualification is claimed for this source by this worker.

### Combined candidate: unchanged real-game acceptance green

- Same source `6b2f3c5fa8a4fc8d8f344471292ac114ca3fcca3`, job
  `20261128T232842-a9-fixed-6b2-9102-99baf2` on AWS: original seed **9102**
  completed **2700s / 45 simulated minutes**, 222s game wall time. Collection
  finished `done/rc=0`; the unchanged frozen twelve-bound checker separately
  exited **0**, with **all 12 predicates PASS**.
- A9: **1/1410** orders still classified taken away (**0.1%**, unchanged limit
  2%), down from 75/1410. Own-zone eligible entries **965/974**; **793**
  competing controller orders refused. This is not a zero-redirect claim.
- Actual native terminal events activated: **161** `held_by_other` and **4**
  `owner_changed`, alongside 121 existing `no_zone` ends. The game captured
  **74** zones, returned **35**, trained **189** levy Soldiers at 30 credits,
  and issued 575 defend, 204 reinforce, 369 front and 146 chain orders.
- Read-only result authority and collected tables:
  `/Users/stefan/Documents/projects/outputs/a9-fixed-6b2-9102`.
  No checker/default coverage was narrowed, no acceptance bound was relaxed,
  and the original three-seed qualification baseline was not replayed.
- Only stronger expectations were added: tax six → twelve cases / 384 → 768
  payouts, and positive/unique native terminal outcomes in the ninth occupied
  capture case. Full nightly, four AI gates, all three original real-game seeds
  and real-screen menu appearance remain integration/qualification work.

## Occupied-zone combat repair acceptance — 2026-11-29

Stefan: "you need to attack occupied buildings". He reported an enemy-garrisoned
Industrial zone beside a police station, with the opposing army around it, apparently
not shooting in either direction. The reported game PID had started at 10:18.
Integrator's later read-only installed-source inspection still identified `f154` /
protocol188 before the first Air191 installation at 11:04:42. That earlier observation
is not an Air191 scene capture and is not evidence of stale CMake configuration.

- Native automatic Guard, Hunt and Area Guard, plus the real QuantBot army
  chooser, must acquire an enemy-occupied zone as an Attack target and cause
  positive real projectile damage. A rejected Capture must not strand autonomous
  combat, but explicit/player/queued Capture refusal remains refusal, not assault.
- Garrisoned Soldiers retain their default range **3**, target actual visible
  enemies within that range, fire repeatedly through normal weapon cooldowns,
  remove enemy HP and credit actual occupant shots/kills. Hidden containment must
  not remove the building's ability to observe a target.
- Exercise an Industrial-zone/police-station/nearby-army native scene with positive
  attack **and** counterfire activation. Player modes use their actual widgets;
  the AI arm uses a live QuantBot. No forced target, visibility cheat, injected
  damage or counter reset may make the result appear successful.
- Preserve friendly/allied and incompatible-weapon exclusions, the global capture
  permission, occupied door/ownership rules, empty-zone capture-first behavior,
  and the independently pending no-low-HP/Hospital rules.
- Protocol **195** is reserved by Integrator. No new persistent field is planned;
  preserve SAVE 9912 if the independent pending rule lands first. Existing native
  registrations are reused; report exact pinned AWS assertions and untested save
  or real-screen scope, then hand the artifact to Integrator for immediate Air.

### 2026-11-29 occupied-zone combat: native evidence and repair

Stefan's reported occupied-zone standoff prompted a new native Industrial-plus-Police
scene with fog enabled and the default Soldier weapon range at three tiles. Actual
Guard, Hunt and Area Guard widgets, and a separate live QuantBot worker-defence
response, must damage the enemy-occupied Industrial while its occupant fires back
repeatedly. Explicit Capture remains refused, and the occupant stays inside.

The unchanged-runtime control `067c0a8768e6827fb08cb18f262da64b3f1c14d2`
(parent `edecb8788d74b5031d009fe59da1171a7695a1dc`) failed
`occupied_zone_capture_probe` on AWS job
`20261129T110537-occupied-combat-control-b29083`, at the new assertion:
`occupied_combat_guard: native Guard rejected the reachable three-tile structure edge`.
Native acquisition and weapon range use the closest structure footprint, but the
Guard/attack leash used its centre. Both leash checks now use the closest footprint
centre consistently; ordinary moving-unit centre semantics stay unchanged.

Garrison bullets still name the actual occupant as shooter for damage and kill credit.
Native retaliation and QuantBot defence instead resolve that hidden shooter to its
physical host. The shared lookup checks only the bounded neighbourhood of the retained
ingress tile and verifies actual garrison membership: no citywide scan, heap allocation,
cache or saved field. AI response strength includes the live crew, rather than treating
an occupied civilian building as an unarmed contact.

Garrison target eligibility now follows the actual crew's weapons and allegiance and
revalidates a cached target against them. Reload uses the ordinary contained-unit
clock exactly once; the zone's extra decrement was removed. The old double decrement
sped firing up, so it is not presented as the cause of a no-fire scene. A crew/zone
allegiance mismatch after deviation expiry is a reachable target-selection edge case,
not an established explanation of Stefan's particular save.

Repair source `6f23fbe94ea501abfbadd37fd3d4862ad55b6153`
(parent `c9bd6b5a38391bee9e8054f2bd251c5c9a69d995`) passed all six selected
AWS regressions in terminal job `20261129T110634-occupied-combat-195-944bdb`:
`occupied_zone_capture_probe`, `zone_garrison_probe`, `zone_garrison_identity_probe`,
`zone_garrison_stats_probe`, `infantry_zone_capture_probe`, and `zone_trooper_rush_probe`.
The occupied-zone log records positive attack damage, counter-damage, repeated fire
and native reload in all four new scenes; the human scenes also assert actual occupant
kill credit. AI response must already target the host on the first real worker hit,
not merely arrive later by an unrelated attack wave. No target, damage, reload timer
or map visibility is injected to satisfy these assertions. No existing assertion was
removed or weakened, and no CMake/test-registration metadata changed.

The nine owned paths from repair test commit
`6f23fbe94ea501abfbadd37fd3d4862ad55b6153` landed in canonical protocol195 source
`cc0edee0b31f0d8dedd653ee9c076f6169437883`. Integrator's deployment record confirms
the actual Air installation at **2026-11-29 11:20:40**, **108.2 seconds**
landing-to-install. The subsequent process-speed metadata source
`43efad15a74bbc25f950188fa29e65801be7551c`, with the same game code, was actually
installed at **11:21:30**. These are installation receipts, not full qualification.

The repair adds no saved fields. Preserve the independent SAVE9912,
no-automatic-low-HP-exit/Hospital0, bulldoze and strike rules. No separate option,
mod, door-permission change, capture conversion or AI front-dispatch change is added.
The six-probe PASS above belongs to immutable worker test source `6f23fbe94`;
it is not a claim that canonical `cc0edee0b` or metadata source `43efad15a`
already passed their own qualification. Exact-source protocol195 checks are separate.
Native Linux headless behaviour is verified within the stated scenes; Stefan's
exact save, its hidden state, and real-screen Air GUI appearance remain unverified
by this worker. No exact-save or fully-qualified release claim is made.

## City turret and garrison building fire acceptance — 2026-11-29

Stefan: "in dune city change it so rocket turrets fire on enemy buildings by
default again (option enabled). it also applies to garrisoned buildings: they
fire on enemy buildings."

- New Dune City setups offer **Turrets Can Fire On Buildings** checked in the
  real Game Rules window. Vanilla stays off; explicit remembered OFF and saved/replayed
  match values remain authoritative, including old streams without the option bit.
- The existing checkbox and tooltip explain that Rocket/Gun Turrets and city
  garrisons auto-target enemy buildings/zones when checked and units only when
  unchecked. No second option, mod or saved field is introduced.
- Native Rocket Turret and occupied-zone scenes show positive projectile
  damage to enemy buildings/zones with the rule ON and none with it OFF.
  Occupants still target eligible enemy units ahead of buildings, exclude
  friends/allies and incompatible targets, and use closest footprint range.
  Building hits retain actual occupant credit. Capture and evacuation use
  the real player's widgets/click path; the settings use the real checkbox/OK.
- EnemyProximitySoftPenalty exempts turrets only while building fire is OFF.
  With it ON, actual turret threat and placement refusal return; keep the
  existing native ON/OFF danger assertions rather than relaxing a bound.
- Protocol **206**, reserved by Integrator, covers deterministic target choice.
  Existing wire/hash bits and legacy save fallback stay unchanged; preserve
  independent Hospital SAVE9914 if it lands first. Reuse existing CTests,
  run targeted AWS assertions, and report exact source/limits without a
  fully-qualified or installed-Air claim.

### Rocket-specific building-damage proof — 2026-11-29

Test-only source `3af9bba33fd787f51e864ddae119bfbc27ffca21` has exact canonical
protocol206/SAVE9914 parent `65dafddb4d58e3ff46f4d9dc8170c9ca7f2a4770`.
Its only change is five native-test lines: the Rocket Turret's own
`hpRemovedMilli` must increase in the building/zone-only ON scene, so Gun
Turret damage alone cannot satisfy the existing aggregate assertion.

AWS job `20261129T135206-city206-rocket-attribution-bd736a` passed
`turret_target_probe` **1/1** (23.2 s), observed green at **13:56:21 AEDT**.
The runner repeats all checks and requires identical records. Actual Rocket
credit was **`rocket_hp_removed_milli=90000`** (cumulative credit, not a
final-health delta). Existing OFF results stayed building **200→200**, zone
**200→200**, Quad **130→71**; ON results were building **200→167**, zone
**200→180**. Fresh city checked, vanilla off, remembered OFF and INI assertions
also passed. No assertion was weakened.

The earlier five-test core receipt remains source
`3068bba008bf4c769b84b763479bac2696bc4e5c`, job
`20261129T133447-city-building-fire206-v1-3b6473`; this targeted extension is not
a fresh full qualification. It changes no runtime code, save fields, protocol
or CMake metadata and does not claim CivWars207 inheritance or Air GUI proof.
Main assigned the separate real CivWars default/shared-OFF assertions to that
feature's owner; no unfinished child code was included here.
