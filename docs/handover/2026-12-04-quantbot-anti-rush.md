# QuantBot anti-rush study — actual results through 5 December 2026

## Decision and limits

Keep every experimental AI switch **0 by default**. None belongs in `DEV_SWITCHES` or game options. The historical ready-base tables are selected single-map evidence; the separate four-map DuneCity opening study below is diagnostic, not promotion qualification.

The best **historical vanilla ready-base free ordinary-play** recipe in this sample is S+D+W+G plus corrected R:12/12 wins, versus11/12 for S+D+W+G and10/12 for the old two-extra-refinery R. This is not an M4 result, an Air recommendation or a promotion. Current-set cadence-v2 M4 is5/12; F is4/12. No R M4 attempt completed cleanly before the provider failure, and T M4 has not run. Keep every switch default0; retain R for dev testing, leave T and F off pending stronger evidence.

S=RushArmySpending; D=RushUpgradeDelay; W=RushFirstWave; G=RushStartKitGuard; F=RushWaveDefenceCheck; R=RushThirdRefinery; T=RushTransportDelay. “Current set” means S+D+W+G. Every result is from the treated QuantBot's perspective. Times are simulation minutes, not provider latency; army@4 is the latest observation at or before minute4, with missing/partial observations retained.

## Current MCV-only acceptance contract

The Air installation track is stopped. The complete opening study measures **one MCV and nothing built**, with Stefan's19 Air dev switches as baseline, DuneCity, Medium/Hard/Brutal, both houses and physical slots on Penny Revised, Tuono-Orac, Marlin and Ergun-Sahij. CY-only and the legally packed Medium ready-base kit remain comparisons, not substitutes. All paid model calls remain closed.

The baseline now contains144 ordinary games/288 house observations,384 scripted-pressure games and96 ready-base compatibility games, with completed games reused rather than replayed. Separate10- and14-unit, two-cohort canaries prove actual native member movement; the14-unit first cohort is too late to qualify as the early-rush control. Scripted opponents are diagnostic controls, never canonical benchmark scores.

The candidates are three separate **default0, non-DEV AI toggles**: `RushMcvArmySpending`, `RushMcvGarrison`, `RushMcvFirstWave`. The first earmarks a2100-value opening when the first military factory is committed; it preserves real income, power, civic and worker recovery, including investing the protected replacement quote in the already-wanted second refinery. The second suppresses the separate four-raider opening, holds fresh dispatch until minute6 and keeps at least1050 health-weighted combat value at the CY after the first wave, replenishing against legitimately seen approaching troops. Existing real home defenders are credited once; enabling it does not implicitly enable experimental R's reserve share. The third lets the first wave use the affordable force above that guard, with at least three real units and no additional fixed900 floor; existing visibility/front safety and later-wave requirements remain. Scope is the actual own MCV-only initial kit, DuneCity Medium+, never CY/ready/fortress/pre-armed starts or lower/other modes. There is no game-option, save or protocol change to these AI switches.

Native opening, first-wave, scope and scripted-rush-survival cases must be permanent CTest entries for the MCV-only start. Prove paid production and an actual first departure before counting strength scores. Pass bar: army@5 at least about1,000; an ordinary first main wave by6–8 minutes; materially better **CY-alive** survival@8/12 versus the6-unit rusher, then the8–12-unit rusher; ordinary income@10 at least about90% of OFF; no worse ordinary dev19 mirror win rate on all four maps. Report army@3/5/8, first-combat and first-wave timing/value, turrets, income@5/10, actual CY/harvester losses, censored observations and escalated-wave timings. Run one combined comparison per candidate, not per-fix strength reruns. Run the targeted queue gate including all three `quantbot_air-defense_*`, obtain `dunecity-queue wait` plus the matching report, and send Main the results before any Integrator-13 handoff. Broad promotion controls below remain mandatory, not run and not waived.

Main approved one lean72-game candidate comparison:12 matched Latin cells, four maps × three tiers, with both houses and both starts represented twice per tier. Each cell has OFF/OFF and all-three-ON/OFF ordinary games, OFF/ON six-unit-pressure games and OFF/ON ten-unit/two-cohort-pressure games. The ordinary limit is30minutes; pressure limits12/20. The survival requirement is to prevent at least half the **fresh OFF CY12 losses without a CY8 regression**. This is not the full48-cell map × tier × house × start product.

The approved finance revision starts earmarking when the first factory is committed, admits the existing plan's second refinery/free worker through the budget instead of trapping its protected recovery quote, and defers optional Heavy Factory/Outpost bootstrap. It does not force a refinery or admit a third through that exception; genuinely visible defence prerequisites remain available. Garrison and wave thresholds are unchanged.

## Switch contracts and observed native effects

| Switch | Contract and real observation | Decision |
|---|---|---|
| S | Affordable current-tier orders complete paid combat units; worker recovery and accepted funding remain. | Keep for dev testing, OFF; not a standalone improvement. |
| D | Optional producer upgrades/transport capital are held during the opening while current-tier units complete. Existing recovery exceptions remain. | Keep for dev testing, OFF; isolated historical evidence is limited. |
| W | Only the first-wave gate is relaxed: `min(native int64 readiness,2400)`, plus the nominal15-second under-readiness retry. It never raises a smaller native gate, never changes later waves, and keeps visibility, unit count, repair/defence ownership and army safety. Paid forces launch and every dispatched member marches. | Keep for dev testing, OFF. |
| G | Uses the saved own initial kit; the current guard admits a ready working-factory/no-army start, not a Construction-Yard, fortress or pre-armed start. An initially bare yard cannot become eligible later. No enemy information is used. | Keep as the scope guard, OFF by default; no performance credit on ready starts where it does not fire. |
| F | Separate from W's never-delay contract. First-wave hold uses legitimately visible mobile army plus target/approach turret coverage, margin125%, turret weight400%; only explored/unfogged team tiles count. The hold expires at six minutes. | Shelved/OFF:4/12 M4 versus current5/12; canonical ordinary5/12 versus current11/12. |
|R RushThirdRefinery|One early refinery with full foundations/full health; no optional fourth committed below2400 actual surviving army within its own ready-base scope; mandatory worker recovery preserved|Native first refinery/free worker/parallel military and four-minute cap proof pass. Corrected R12/12 ordinary wins versus old two-extra R10/12; M4 unverified. Keep for dev testing, default0.|
|T RushTransportDelay|Defer first High-Tech/paid Carryall until actual surviving army2400, without a six-minute escape; own ready-base scope|Five named High-Tech cases and Brutal Atreides paid Carryall pass. Native current+T11/12 equals current11/12, with incremental holds7/12; M4 unverified. Leave off; no promotion claim.|
| RushArmyGather | Private default-0 candidate for gathering/holding early units under their own live defences. It is not landed, is not combined with F here, and has no paid confirmation in this study. | Leave private/OFF; Main instructed not to land it. Owner's legacy mirrors7W/4L/1limit OFF versus7W/5L ON are not promotion evidence. |
| RushMcvArmySpending | Literal MCV-only DuneCity opening; fund the first force, preserve recovery and real civic/power needs, permit the already-wanted second refinery. | Experimental/default0; native paid-production proof passes; ordinary army5 rises about2–3x without income collapse. Not independently strength-tested or Air-qualified. |
| RushMcvGarrison | Keep1050 real home value after dispatch, more for currently seen threats; real defenders count once, with no implicit R share. | Experimental/default0; native home8 proof passes. Defensive strength remains unmeasured because incomplete pressure arms are void. Not Air-qualified. |
| RushMcvFirstWave | First main wave only; dispatch safely available surplus with at least three real units, keeping normal visibility/front safety and later-wave gates. | Experimental/default0;11/12 revised ordinary waves are within6–8min, one at8.87. No promotion or Air qualification. |

W's separate native Swarm proof sends the **first** already-legal2000-value force at2:10 instead of3:22. It does not change a later/ordinary wave. Native int64 assertions also retain the unchanged later-wave requirement at3,000,000,000.

R fixture corrections are explicit: standard7301 starts with **two refineries and one harvester**, not three workers. The original30-second estimate preceded measurement of paving; Stefan's full-foundation rule stands, and the approved45-second assertion encodes “one extra fully founded refinery as fast as QuantBot can pave.” Exactly-one-refinery, full birth health, attributable free active worker, parallel paid military and mandatory recovery assertions remain. No bare-rock variant was built. Models'19.2-second half-health refinery is comparison evidence, not a waived foundation rule.

The bounded-R follow-up preserves every original60-second provenance assertion and adds six four-minute runs. Review caught that the initial7/7 at6c0 read queue-inclusive `militaryValue` in both the gate and its assertion, so it does not qualify as completed-army proof and no strength game used it. The correction captures live `militaryUnitValue()` at build-pass entry before queues are added, exposes `completed_military` in real accepted-order state, and requires completed2399 plus queued600 to remain held. A separate actually-completed2400 pass must release; recovery, OFF and all24 excluded-kit assertions remain. No assertion was weakened. The ordinary fourth-refinery provenance and old two-extra score are recorded separately below.

T's Brutal Atreides fixture buys no High-Tech within ten minutes because imports satisfy transport demand; private source978d6dd788, `src/players/QuantBotBuild.cpp:5691–5694`, adds a local supplier when Starport/import supply is unavailable. Observed OFF paid Carryall order/birth:103.664/137.104seconds; T:330.864/364.304seconds, after its first surviving army>=2400 at317.920seconds. High-Tech is0 in both: **High-Tech purchase effect NOT TESTED** in this named cell; paid Carryall timing and army release are natively tested. First quoted prices800 OFF and480 T are timing-dependent observations, not a claimed causal saving.

## Fresh cadence-v2 M4 comparison

Vanilla, fog off, generated64×64 map7301, tech9,3000credits, medium base, army0, city0. Builder Harkonnen uses game seed42 and QuantBot Atreides; builder Atreides uses43 and QuantBot Harkonnen. Both starts are measured. Cell order below is **QuantBot Atreides normal/swapped, Harkonnen normal/swapped**.

The baseline native is bddde072; F/R native is594639e8135ae2897738e6e4c77685105c76b282. OFF/current24/24 control digests match the original bdd image on both Mini and AWS; all48 OFF/current/F/R controls match across Mini/AWS at cycle3750. This is the explicit evidence permitting baseline reuse, not assumed equivalence. Loop pin is d1963ce8bbd50489ab6c2cdddec61f685e42b6fe; the newer capsule adds only the recorded cbf compact-I/O overlay and separate hashed sidecars (V4 b4ac610e…). No new M4 games mix a different decision cadence.

| Difficulty | Arm | QuantBot wins | Army@4 | First wave min/value | Results/end min | Units lost<4 | Cost median/max USD |
|---|---|---|---|---|---|---|---|
| medium | off | 0/4 | 0,0,0,480 | -,-,-,- | L10.52,L8.00,L10.02,L6.43 | 0,0,2,6 | 0.0663/0.0745 |
| medium | current-set | 2/4 | 2550,1500,1800,1700 | 3.64/2550,2.57/2550,2.31/2400,2.57/2400 | W7.76,L10.77,W7.02,L10.26 | 1,10,4,3 | 0.0880/0.0970 |
| medium | current-set-defence | 1/4 | 1950,2400,2500,2400 | -,-,6.31/2600,- | L14.82,L9.19,W10.45,L8.65 | 5,0,0,0 | 0.1142/0.1266 |
| hard | off | 1/4 | 200,0,800,- | -,-,-,- | L10.64,L15.33,L9.01,W*2.01 | 0,0,1,0p | 0.0848/0.1444 |
| hard | current-set | 0/4 | 1950,600,1100,2100 | -,-,-,2.04/2000 | L10.26,L9.39,L15.72,L12.95 | 6,15,10,3 | 0.0973/0.1197 |
| hard | current-set-defence | 1/4 | 1800,2550,2400,1100 | -,-,2.31/2000,- | L10.79,L9.77,W5.89,L11.03 | 10,3,2,9 | 0.0812/0.0910 |
| brutal | off | 0/4 | 600,300,1050,60 | -,-,-,- | L8.16,L10.62,L11.34,L6.06 | 0,0,1,9 | 0.0695/0.1090 |
| brutal | current-set | 3/4 | 900,2700,1900,2500 | -,12.97/2250,2.36/2500,1.77/2000 | L12.60,W16.75,W6.10,W16.74 | 13,1,3,2 | 0.1353/0.1969 |
| brutal | current-set-defence | 2/4 | 2400,2550,1500,1600 | 12.81/5850,-,12.44/3200,- | W14.60,L9.55,W15.19,L11.24 | 3,8,8,5 | 0.1153/0.1599 |

`W*` is the published M4 format-forfeit rule, not a strategic victory: OFF Hard Harkonnen-swapped ends at2.01minutes after an invalid reply and invalid format retry. Thus OFF wins1/12 by rule, **zero strategic wins**. `p` means the casualty window ended before minute4. Casualties are combat units and include escaped crew; unknown lethal attribution is not guessed.

F held in Medium2/4, Hard2/4, Brutal3/4:7/12 actual hold games, so this is not a zero-activation experiment. Six of those seven hold games never launch a main wave before defeat; four of all twelve F games launch. This does not establish that F alone caused every loss: the unchanged safety/readiness checks and pre-wave attrition remain. It provides no reason to promote the gate.

### Refinery attempts: provider voids, never wins

Main stopped paid work on MiniMaxHTTP402 `insufficient_balance_error`: zero R attempts completed cleanly, and all twelve attempts remain provider voids, never results. Stefan subsequently decided **no top-up: MiniMax testing is permanently finished**. The twelve R replacements, T, private Gather and all-together paid arms are **not run, cancelled by Stefan**. No paid launch or automatic resume remains owed.

| Difficulty | Clean completed | Provider voids | Void game seconds, same four-cell order |
|---|---|---|---|
| Medium |0/4|4/4|346.000,423.504,295.824,272.768|
| Hard |0/4|4/4|484.240,213.344,258.256,361.648|
| Brutal |0/4|4/4|0,0,0,0|

T, Gather and all-together paid arms are **not run, cancelled by Stefan**, as are the twelve R replacements. The earlier twelve R provider failures remain failure evidence, not wins, losses or format forfeits. No void cell has been removed from a successful denominator.

## Why the Hard opening still fails

Three current-set cadence-v2 Hard cases never launch. Before minute4 their paid production is not lower than on the old pin, but mobile enemy units consume the army in midfield:

| QuantBot/start | Paid value produced, old→v2 | Army loss value, old→v2 | v2 killers | Hold reasons before4min |
|---|---|---|---|---|
| Atreides normal |2550→2850|150→930|4Quad,2Tank|readiness|
| Atreides swapped |2550→2700|810→2220|11Quad,4Tank|readiness, outnumbered-front, army threshold|
| Harkonnen normal |2600→3000|430→1930|7Trike,2Tank,1unattributed|readiness|

Deaths cluster at x20–32/y21–30, outside either base; these are not turret losses. First mobile contact is earlier in all three, long before M4's recorded main wave. Paid birth totals exclude unpaid escaped crew whereas loss counts include it. **Inference:** gathering/retaining units is more targeted than another commander readiness hold. These stochastic model games do not prove cadence itself caused earlier contact.

The older swapped first-wave losses also exposed geometry, not just size: one Harkonnen guarded2000-value cohort loses3/9 by minute4 to rocket turrets while the normal-slot cohort loses0/9. Another Atreides guarded2100-value cohort loses5/11 to mobile units, not turrets. On map7301 the two enemy-base rocket anchors are four tiles apart in the swapped slot and ten in the normal slot. The “symmetric” starts are not defensively equivalent; the benchmark owners were notified. A plain2400 minimum was therefore not adopted.

## Original ordinary-play regression and protected controls

These tables are historical legacy-route evidence. In particular, their protected-start win counts are superseded by the canonical protected controls below; do not quote the old3/4 as the real all-AI protected result.

These are **legacy human-route native controls**, not the canonical observer mirrors below. Do not pool them or relabel them as canonical ordinary all-AI evidence.

| QuantBot/start | OFF | S+D | +W, either G setting |
|---|---|---|---|
| Atreides normal |W11.62|L24.89|W17.16|
| Atreides swapped |W11.96|L24.75|W6.29|
| Harkonnen normal |L12.59|L12.88|W6.83|
| Harkonnen swapped |L13.39|L13.02|W7.43|

The pair's observed loss regression is removed in this sample: OFF2/4, S+D0/4, adding W4/4. Atreides normal remains slower than OFF; its next unchanged native wave waits until13:54 with3300value/readiness2880. W intentionally does not relax that later gate.

| Protected Hard case | OFF | S+D+W without G | With G |
|---|---|---|---|
| Atreides pre-armed army3 |L5.08|L9.23|L5.08|
| Atreides fortress |W23.35|W21.74|W23.35|
| Harkonnen pre-armed army3 |W10.42|W8.34|W10.42|
| Harkonnen fortress |W17.14|L20.02|W17.14|

G restores all four OFF terminal cycles/outcomes/world digests, including the lost fortress win:3/4 wins instead of2/4. The complete guarded replay has6328 checkpoints/655order batches. Transcript replay is zero-model native evidence, not fresh LLM decisions.

### Completed original free48 aggregate

W-L-time-limit; original S/D image only, with real activation and paid proximate effect12/12 per ON arm. Still the legacy route, not canonical observer controls.

| Difficulty | OFF | S alone | D alone | S+D |
|---|---|---|---|---|
| Medium |2-2-0|2-2-0|1-3-0|0-4-0|
| Hard |2-2-0|2-2-0|4-0-0|3-0-1|
| Brutal |1-3-0|3-1-0|3-1-0|3-1-0|

The one Hard pair timeout retains the negative draw score; no kill-value adjudication or shortened-time win. Historical M4 singles only where measured: S0/3 Hard wins; D1/2 Hard wins (one builder house, both starts); S+D2/2 normal-start Hard wins versus OFF0/2. These small historical arms are not pooled with the fresh cadence-v2 matrix.

Earlier pre-cadence fresh results are also separate: Hard OFF0/4, S+D+W2/4, guarded2/4; Brutal0/4,1/4,2/4; Medium1/4,3/4by published rule (one format forfeit, two strategic wins), guarded2/4. Two originalHTTP529 attempts were censored/replaced under the retry client, not scored. The old Medium format failure must not be called infrastructure or silently excluded: it is a published-rule win, shown separately from strategic play.

## Canonical ordinary-play controls

These are actual uninterrupted all-AI games, not the legacy human-controller route: native `594639e8135ae2897738e6e4c77685105c76b282`, frozen canonical all-AI collector SHA256 `622f5fc039da74ad6e9b4c73bf895ca72d2ec3a3b9f5ad83b564349b7d887244`, driver `1973c611905f96506702631d3ba83e1082f29c186fc9bd3c17a5996bd51403c1`. Queue `20261205T051954-anti-rush-canonical48-594-ef3b52` completed all48. Each cell observes two native QuantBot controllers and an authoritative native winner, with no human or external orders. Shared admission remains two games for this worker, global five. Model calls and charges are zero.

| Difficulty | OFF wins/4 | S+D+W+G wins/4 | +F wins/4 | Old +R wins/4 |
|---|---|---|---|---|
| Medium |2|4|2|3|
| Hard |2|3|1|3|
| Brutal |1|4|2|4|
| Total |5/12|11/12|5/12|10/12|

F performs a real non-deadline hold in10/12 games, yet falls to5/12 ordinary wins. R orders its proposed refinery, completes a third and retains paid military births before45seconds in12/12 games; first placements are42.0–43.6seconds. The Medium outcome regression is gone with W. Atreides normal remains slower:17.16minutes versus11.62 OFF, so this is not a universal speed improvement.

Native army values must come from `house_comparison` with `military_basis=current_unit_counts` (or the new completed snapshot), not queue-inclusive `decisionState.military`. `canonical-48-completed-army.json` retains the independent physical near-four-minute values and actual sample timestamps; the older summary warns about its planning-value field. The M4 table's API army values are unaffected by this correction.

**The old R10/12 is a two-extra-refinery opening, not an isolated one-extra recipe.** All12 have four refineries by minute4. This is ordinary Starport-opening policy, not duplicate queueing: on native594 `QuantBotBuildYard.cpp:2107–2124` targets four suppliers;2162–2167 selects them and3783 commits production. Observed orders at12.464 and44.464seconds are distinct plans89 and276, each builder1/item10/accepted1/queue2→3. First placement is42.864seconds. Plan276's capital candidate has proceeds0, score0 and selected=-1, but the supplier-goal fallback still buys it. `skip=1` means skip remaining structure logic, not reject the selected item. All12 OFF games have zero accepted refinery orders, so the same-fixture OFF inconsistency was not observed. Records are in `refinery-fourth-order-provenance.json`.

The API-observer pilot did not emit ScenarioMatch-only controller lines; that incomplete collector attempt is retained and not scored. The actual uninterrupted all-AI pilot records two `qBotMedium` controllers and cycle3750 digest14127742912745668097, exactly matching the retained API observer's native state. That observer has native local_house=-1 and all seven ownership lanes set to QuantBot. No controller field was fabricated and no collector assertion was relaxed. The scored48 use the collector's already-supported all-AI mode, native per-house style acknowledgements, immutable input hashes and actual native outcomes.

### Protected ordinary starts: canonical result

Queue `20261205T060108-anti-rush-canonical-protected4-6dc1bc` completed all eight games. OFF and S+D+W+G match every recorded minute and terminal digest,82 checkpoints in total. Only guard stand-down events fire.

| QuantBot / start | OFF | Guarded set | End minutes | Matching checkpoints |
|---|---|---|---|---|
| Atreides / army3 |L|L|16.107|18|
| Atreides / fortress |D|D|30.000|31|
| Harkonnen / army3 |L|L|16.790|18|
| Harkonnen / fortress |W|W|13.431|15|

Both arms are1win/2losses/1time-limit draw, not the legacy3/4. The guard preserves the real ordinary world; it does not turn these into wins. Raw evidence is in `canonical-protected-4-summary.json`, `canonical-48-summary.json` and the corresponding per-game native controller/summary records.

R/T joined native proof preserves all24 excluded-kit pairs with both flags enabled and every production/recovery assertion. The corrected-R private gate also preserves its24 excluded pairs. F's independent scope/fog tests passed, but F is shelved. Gather is a separate private candidate: Main explicitly instructed not to land it. No F+R+T+Gather combined strength/scope result is claimed.

## Corrected R and transport-delay controls

These are **free native ordinary-play games**, not games against M4. Every row uses source `aee61b2cb21d3df415c17643a094d680abca1a65`, the same immutable probe, C1 all-AI collector and frozen driver. Seed7301, ready-made base/no army, both houses and both starts; four cells per difficulty. Queue job `20261205T073008-anti-rush-bounded-canonical84-37d811` was explicitly waited to completion and its actual log records84/84 terminal native games and zero model calls.

| Arm | Medium wins/4 | Hard wins/4 | Brutal wins/4 | Total |
|---|---:|---:|---:|---:|
|OFF|2|2|1|5/12|
|S+D+W+G (current)|4|3|4|11/12|
|Current+corrected R|4|4|4|12/12|
|Current+T|4|3|4|11/12|
|Current+R+T|3|4|4|11/12 raw|
|S+D+T+G, W off|0|3|3|6/12|
|D+T+G, S/W off|1|4|3|8/12 raw|

Old R's “two extra” results were3/4 Medium,3/4 Hard,4/4 Brutal,10/12 total. Corrected R's **“one extra before adequate army”** is4/4 in each difficulty,12/12 total. The fourth is not permanently banned: it becomes eligible when an actual adequate army exists. All24 new OFF/current controls match every one of their313 newly sampled world checkpoints, including terminal cycles/digests, against the retained old native controls. Old sampling was every12seconds, new sampling every60seconds; every new sample is present in the old series and matches. No mismatched sample was discarded. No old-pin M4 game is pooled into this native comparison.

**Actual R activation:** in12/12 games the third refinery completes at42.0–43.6seconds and paid military is born before45seconds. All12 perform real fourth-refinery holds with at least two workers committed. Their fourth accepted orders occur at137.264–410.000seconds with **2400–2600 completed military value**, not queued value. R+T also exercises the R cap in12/12. The six four-minute unit cases retain the original fully founded/full-health/free active harvester/parallel military/recovery assertions. Completed2399 plus queued600 must remain held; actually completed2400 must release.

**T qualification, not duplicate credit:** current+T adds a hold beyond D in2/4 Medium,2/4 Hard and3/4 Brutal games. It changes no first-wave metric, near-four-minute army value or win/loss in those mirrors and gains no wins; some later timelines differ. On R+T, incremental T holds are1/4,3/4,1/4: **Medium and Brutal T incremental strength are NOT TESTED** because fewer than half the games exercise it beyond D. The11/12 raw combined outcome remains in the record but is not credited as a T benefit. D+T without S/W likewise has only1/4 incremental T cases in Brutal: that T strength subcase is NOT TESTED. The S+D+T no-W arm has2/4 incremental cases at each difficulty, yet loses all four ordinary Medium games. Deferring transport does not remove the demonstrated need for W on Medium in this sample.

**Combined scope proof:** the joined native test enables S+D+W+G+R+T together (F off) against OFF for all six house/difficulty pairs on Construction-Yard, medium army1, medium army3 and fortress kits:24 pairs. Each180-second full-world digest must match and every S/D/W/R/T intervention event must remain zero. These assertions pass in the joined7/7 receipt, including Air3. The separate full-length protected ordinary pairs above remain4/4 digest-identical. This is the stated initial-kit scope proof, not a waiver of broad promotion controls.

Native metrics below use the same four-cell order as the M4 table: **QuantBot Atreides normal, Atreides swapped, Harkonnen normal, Harkonnen swapped**. Physical army snapshots are at243.600–244.464seconds, not an invented exact240-second observation; actual timestamps are retained per cell. A dash means no first main wave before the native terminal state.

| Difficulty | Arm | Completed army near4min (four cells) | First native wave: min/value (four cells) |
|---|---|---|---|
|Medium|OFF|400,0,650,650|8.13/4000,8.24/3100,—,—|
|Medium|Current|1650,2400,2400,1800|2.57/2400,2.57/2400,2.31/2400,2.57/2500|
|Medium|+R|2550,2400,2800,2800|2.31/2400,2.57/2400,2.84/2500,3.64/2800|
|Medium|+T|1650,2400,2400,1800|2.57/2400,2.57/2400,2.31/2400,2.57/2500|
|Medium|+R+T|2550,2400,2800,2800|2.31/2400,2.57/2400,2.84/2500,3.64/2800|
|Medium|S+D+T+G,no W|2400,2400,2400,2500|13.81/6600,—,—,—|
|Medium|D+T+G,no S/W|2550,1050,2400,2400|8.13/3000,—,—,—|
|Hard|OFF|0,0,800,800|8.45/4150,9.61/6100,—,—|
|Hard|Current|1800,2280,2400,2030|2.04/2100,2.31/2100,1.77/2000,2.04/2000|
|Hard|+R|2250,1200,2600,2200|2.31/2400,2.57/2400,2.31/2100,2.31/2000|
|Hard|+T|1800,2280,2400,2030|2.04/2100,2.31/2100,1.77/2000,2.04/2000|
|Hard|+R+T|2250,1200,2600,2200|2.31/2400,2.57/2400,2.31/2100,2.31/2000|
|Hard|S+D+T+G,no W|2400,2400,2400,2300|3.44/2550,3.44/2400,3.13/2400,3.13/2500|
|Hard|D+T+G,no S/W|2250,2400,2500,2300|3.44/2400,3.44/2250,3.13/2500,3.13/2500|
|Brutal|OFF|500,350,400,800|7.75/3600,—,7.27/3550,—|
|Brutal|Current|1980,1980,2400,2200|2.04/2100,2.31/2100,1.77/2000,2.04/2000|
|Brutal|+R|2400,1800,2330,1900|2.31/2400,2.57/2100,2.31/2300,2.31/2000|
|Brutal|+T|1980,1980,2400,2200|2.04/2100,2.31/2100,1.77/2000,2.04/2000|
|Brutal|+R+T|2400,1800,2330,1900|2.31/2400,2.57/2100,2.31/2300,2.31/2000|
|Brutal|S+D+T+G,no W|2550,2280,2400,2400|3.44/2550,3.44/2550,3.13/2400,3.13/2400|
|Brutal|D+T+G,no S/W|1650,1200,2000,900|6.79/2700,7.89/2550,4.96/2900,10.21/3600|

Full records are in `canonical-bounded-84-summary.json` and `canonical-bounded-aee61-84/rows.json` under the anti-rush output folder. They preserve each cell's exact army sample, first wave, real accepted refinery orders, hold evidence and native-controller/terminal proof.

**Unverified, not owed:** R/T/Gather/all-together M4 confirmation is **not run, cancelled by Stefan**, with no top-up or automatic resume. The new best R recipe without G remains unmeasured. Historical W with/without-G measurements do not substitute for it. Private Gather stays unlanded; F/T stay off. The Air installation proposal was stopped after the combined dev-set measurements below; no new rush switch was installed.

## Air dev compatibility: rejected, not installed

Stefan briefly authorised an Air-only proposal to add `RushArmySpending`, `RushUpgradeDelay`, `RushFirstWave`, `RushStartKitGuard`, `RushThirdRefinery` to the existing19 dev switches. Candidate081e6a26c92b8a02abba786b192a37f2e0b95b91 remains **unlanded evidence**. Its installer tests passed14/14 and all three air-defence tests passed, but the actual full-set comparison failed the requested compatibility rule. Nothing went to the Air; shipped defaults remain0 and the live dev selection remains the original19.

These were twelve free actual DuneCity ready-base/no-army games per arm, source081e6, generated64/7301, both houses and starts, Medium/Hard/Brutal. Entries are treated wins/current19 wins/draws:

| Addition to current19 | Medium | Hard | Brutal | Total |
|---|---|---|---|---|
|S+D+W+G+R|1/2/1|1/2/1|1/2/1|3/6/3|
|S+D+W+G|1/2/1|1/2/1|1/2/1|3/6/3|
|S+D|2/2/0|1/2/1|1/2/1|4/6/2|

No combination has treated wins at least equal to current19 wins over all twelve. Thus **none qualified for installation**. The first arm's R strength is additionally NOT TESTED: site/inputs ran12/12, but zero refinery orders or placements occurred in the first60seconds. The fixture was genuinely ready-made: each initial native state has army0, one Yard, two Refineries, one Harvester and one Heavy Factory; G stood down0/12. This is not an MCV-only or bare-Yard result.

**R owner and minimal reconciliation, not implemented:** none of EconomyFirst/AiPlanBuilding/AiParallelYards/AiRockExpansion directly vetoes an accepted refinery order. `src/players/QuantBotBuild.cpp:5458–5461` selects `chooseCityEconomy` in city mode, bypassing the non-city refinery branch at5501–5530 where R assigns its opening kind and20000 priority. The retained first city plan gives a legal Refinery1389 versus a paid Harvester5000 and selects the worker. A minimal R-only reconciliation would apply the same profitable one-extra priority to the city refinery candidate while preserving concrete, worker recovery and other switches. No other switch was patched to force R to fire.

Stefan then identified the actual primary target as **one MCV, no structures and no starting army**. Construction-Yard-only and Medium built-base/no-army remain comparison starts. The old ready-base switches are not an unbuilt-start fix: G excludes those initial kits. Step1 now measures the existing dev19 and shipped defaults on four admitted authored terrains before any AI behaviour extension. The generator already supports `base=none,army=0`; `scenario-matrix.py` contains MCV cases and CTest registers `quantbot_mcv_deployment`, but those facts are not a claimed two-player DuneCity early-rush survival result.

## MCV-primary Step1: completed baseline and pressure matrix

All144 ordinary games,384 scripted-pressure games and96 ready-base compatibility games are complete. The1.0.882 research interruption was drained and later resumed with Main's permission; it is not an outstanding matrix. Base survival below means **Construction Yard alive**, not merely a surviving house with an MCV or factory.

The four terrains are Habbanya-Penny Revised, Tuono-Orac, Habbanya-Marlin and Ergun-Sahij from `SUITE-1.1-CANDIDATES.md`. They were admitted by the earlier vanilla map audit, **not newly qualified for DuneCity**. Both houses, both physical starts and Medium/Hard/Brutal are represented. All runs use DuneCity, fog on, explored off,2000credits and full foundations. Native cycle-zero evidence verifies all24 map/start-house combinations: C is exactly one MCV/no structures/no army; A is one founded Yard/no units; B is15 Medium-kit structures/one free Harvester/no army. B preserves the generator's composition on legal original rock, but uses compact placement to fit these authored maps: **it is not the original generated7301 base geometry**.

The frozen private native is `fe13555bb4c04982e6514f31079ddcd0fb6c360f`, probe SHA256 `3d3b2f04df2bfa72e7c699a03149e52f2c125f625014ded38148f083f3ba6baf`. Preparation was queue `20261205T122843-mcv-scripted-observed-native-prep-4a0eef`; the normal published cache and immutable copied runtime were reused. This research transport is not part of production1.0.882. The canonical ordinary observer/collector was unchanged. All144 ordinary games completed; they yield288 house observations. Native style acknowledgements prove the dev19 selection, and none of72 dev19/plain paired terminal digests is identical. Enabling the exact-minute audit preserves every checkpoint of its first matched canary.

### Primary C: MCV-only ordinary opening

Each row has eight observations per selection: four maps × both physical starts. Values are medians. Army columns are physical live unit value at exact3/5/8minutes. Income is cumulative delivered spice plus city receipts at5/10minutes, excluding starting credits; per-minute differences are retained in the full rows. A game ending before10minutes has no invented10-minute observation.

| Tier / house | Dev19 army3/5/8 | Plain army3/5/8 | Dev19 income5/10 | Plain income5/10 |
|---|---|---|---|---|
|Medium Harkonnen|200/680/675|200/675/645|1616.5/2451|1616.5/2833|
|Medium Atreides|150/600/540|150/600/465|1737.5/3133.5|1631/2646.5|
|Hard Harkonnen|200/605/480|200/640/655|1616.5/2391|1616.5/2300|
|Hard Atreides|150/600/675|150/600/510|1737.5/3005.5|1627.5/2222|
|Brutal Harkonnen|200/605/480|200/640/655|1616.5/2391|1616.5/2300|
|Brutal Atreides|150/600/675|150/600/510|1737.5/3005.5|1627.5/2222|

In all six tier/house groups, both selections have median first completed factory combat unit at1.75minutes and the first **separate order in an up-to-four-unit reconnaissance opening** at4.00minutes/value150. That order is not a main wave or the total scouting force. No main wave launches in any of the48 dev19 or48 plain MCV observations before12minutes. Median gun/rocket counts at5minutes are0/0. The dev set is therefore **not the sole explanation** for the absent early main offensive; these controls do not isolate EconomyFirst from the other18 switches.

### A/B comparison starts, ordinary opening

Each row pools16 house/start observations. The full records retain the house/map split. Main waves are actual recorded whole-army dispatches before the12-minute terminal point, not one-unit scouting.

| Start / selection / tier | Army3/5/8 | Income5/10 | Main waves |
|---|---|---|---|
|CY / dev19 / Medium|150/600/495|1517.5/2514.5|0/16|
|CY / plain / Medium|150/600/425|1499.5/2656|0/16|
|CY / dev19 / Hard|150/575/515|1517.5/2557.5|0/16|
|CY / plain / Hard|150/600/380|1499.5/2247.5|1/16|
|CY / dev19 / Brutal|150/575/515|1517.5/2557.5|0/16|
|CY / plain / Brutal|150/600/380|1499.5/2247.5|1/16|
|Built / dev19 / Medium|600/540/340|4681.5/13957.5|0/16|
|Built / plain / Medium|600/600/400|4637/14852|0/16|
|Built / dev19 / Hard|600/600/15|5601/14071|1/16|
|Built / plain / Hard|675/675/165|5493.5/15441|11/16|
|Built / dev19 / Brutal|600/600/590|4674.5/16125|5/16|
|Built / plain / Brutal|675/720/690|5181/16412|7/16|

CY first completed combat is median1.79minutes, observed in15/16 cells per row. Built-base completion is0.20minutes,16/16. Both starts first scout at about4.00minutes; the built-base pooled raid value is175. Median minute5 gun/rocket counts are0/0 for CY,2/2 for the built base.

### Test-side early rusher: activation and actual CY survival

The approved private `scripted-rusher` declares `army.control=test-script`, has no credit floor and makes zero model calls. It develops the MCV, paves production and targets currently visible enemies; all-house observer counters never guide its orders. This is **not canonical benchmark evidence**. All384 games record declared4–8-member cohorts by minute5, but the old six-unit validator checked count/time, not full native movement: those384 are not uniformly movement-qualified controls. The nominal MCV dispatch is900–1200value, median3.270minutes, range2.83–4.73; CY range2.83–4.95; built-base range0.54–0.80/value1200–1500. The actual CY destruction/survival observations below remain recorded facts.

Each primary row has16 games, four maps × both houses × both starts. A12-minute ongoing game is not a QuantBot win or strategic draw.

| MCV selection / tier | CY alive8 | CY alive12 | Win/loss/ongoing | Median12-minute losses: other units/buildings/harvesters |
|---|---:|---:|---|---|
|dev19 / Medium|13/16|8/16|0/0/16|2.5/2/1|
|plain / Medium|13/16|9/16|0/0/16|5.5/1.5/0|
|dev19 / Hard|13/16|9/16|0/0/16|2/2/0|
|plain / Hard|14/16|11/16|0/0/16|2/1.5/0|
|dev19 / Brutal|14/16|10/16|0/0/16|2/1.5/0|
|plain / Brutal|14/16|11/16|0/0/16|1/0.5/0|

The dev19 MCV house remains alive in48/48 games, but **its CY is destroyed in21/48**; all21 missing yards have zero-health native destruction records. CY survival is40/48 at8 and27/48 at12, versus41/48 and31/48 for shipped defaults. The earlier partial statement that MCV “already survives every rush” confused house survival with base survival and is withdrawn.

| Comparison start / selection | CY alive8 | CY alive12, observed | Win/loss/ongoing |
|---|---:|---:|---|
|CY / dev19|38/48|29/46|0/2/46|
|CY / plain|39/48|33/46|0/2/46|
|Built / dev19|48/48|48/48|0/0/48|
|Built / plain|48/48|48/48|0/0/48|
|Built / dev19+S/D/W/G|47/48|47/48|0/0/48|
|Built / dev19+S/D|47/48|47/48|0/0/48|

Each CY selection has two earlier native defeats, so no future12-minute snapshot is invented; those four defeats are Penny-Revised/Harkonnen/normal, Medium or Hard. Loss records exclude healthy MCV deployment/free Carryall departures, but include real worm/bloom casualties rather than pretending every loss was inflicted by the rusher.

The separate ten-unit/two-cohort canary departs at5.594/8.850minutes with1500/1500value; all ten distinct members move in each cohort. The14-unit canary departs at8.454/13.901 with2800/2750value: movement is real, but the first departure is too late for the early-rush activation bar. Both games remain ongoing at20minutes with the target CY alive; neither is a strategic win or a four-map survival result.

### B ordinary compatibility with the dev set

Uninterrupted all-AI games run to actual victory or30minutes. The final native SD/Harkonnen/Ergun-Medium-swapped loss at25.6592minutes was recovered through the unchanged native-log and observer validators after driver bookkeeping was interrupted; it was **not replayed**.

| Addition / tier | Completed | Treated wins | Current19 wins | Ongoing at30 | Treated median income10 |
|---|---:|---:|---:|---:|---:|
|S/D/W/G / Medium|16/16|1|3|12|9158|
|S/D/W/G / Hard|16/16|0|1|15|8727|
|S/D/W/G / Brutal|16/16|0|1|15|8778|
|S/D / Medium|16/16|1|3|12|9158|
|S/D / Hard|16/16|0|1|15|8727|
|S/D / Brutal|16/16|0|1|15|8778|

Both complete arms are1win/5losses/42ongoing over48; neither meets the not-worse-than-current-dev rule or qualifies for installation. The earlier R city-capital conflict remains as documented above; no other switch was patched to force R to commit.

The native opening/behaviour/scope and authority cases now pass, including all three Air-defence cases. Both72-game comparisons below actually completed. The strength acceptance bar has not passed: the revised run retains one late ordinary wave and a Medium win regression; incomplete pressure is void, not defensive evidence.

Completed evidence under `mcv-step1-20261205/`: `completed-step1-results.json`; `resume-882live-20261205T155517/scripted-rusher-all384-completed.json`; `ordinary-all96-completed-metrics.json` in that same resume directory; and `mcv-dev19-cy-destruction-native-provenance.json`. The old STOPPED/resume inventory is historical. Two interrupted attempts remain evidence, not scores.

### First MCV candidate: real activation, failed Atreides funding

The completed native worlds at685f867a9e are functional diagnostics, **not queue-green scores**: their Python collector demanded the old marker and the other-mode fixture tried loading absent Dune2R assets from a DuneCity-only profile. Both fixture causes were corrected without weakening an assertion; each excluded mode now uses its normal asset publisher.

| All-three-ON native case | Army3/5/8 | First main wave minute/value | Actual home value retained |
|---|---|---|---:|
|Medium Harkonnen|1000/2100/1900|6.160/1000|1100|
|Hard Harkonnen|1000/2100/1900|6.160/950|1150|
|Brutal Harkonnen|1000/2100/1900|6.160/950|1150|
|Medium Atreides|450/1200/1800|9.401/900|1050|
|Hard Atreides|450/1200/1800|9.401/900|1050|
|Brutal Atreides|0/750/1500|none by10|—|

The Hard-Harkonnen counterfactuals are causal: A off leaves army5=650; H off dispatches1000 at2.693 with0 home reserve; W off has2100 by5 but no main wave by10. The recovery case physically destroys every worker at4minutes, recovers an active worker and later dispatches at7.760 with1160 home value.

Atreides' factory is full-health350/350 and finishes78.72seconds, earlier than Harkonnen's82.67. It is not a late or damaged factory. With only one worker, the protected full replacement-refinery quote withholds496credits while A also rejects the already-wanted second refinery. Medium/Brutal LF idle samples during3–8minutes are6/10 and8/10; wallets456–842 and504–800. Harkonnen already has two refineries/workers and no extra496 floor. Brutal additionally orders an optional400-credit Outpost at57.264, before the old completed-factory activation. The approved single finance revision atcda07f69e4 fixes those priorities; its measurements are not yet results.

Brutal Atreides' first trike is born and destroyed in the **same cycle8224**,131.584seconds, at47,56: the apparent131.580/131.584 interval was rounding. It deploys onto a spice bloom, which changes terrain7 to5; `UnitBase::deploy` triggers it and sets the AI unit health to0. `Map::findDeploySpot` admits passable blooms. This is a separate existing unsafe-egress finding, not an economy loss or test cleanup; the engine was not patched and the case was not excluded. Full provenance is `native-trike-spice-bloom-finding.json`.

The old small native fixture inherited `concreteRequired=0` despite full-health sampled factories; the corrected fixture explicitly requires concrete, matching the declared ordinary/pressure games. Garrison1050, first-wave900/three-unit and6–8-minute assertions remain unchanged. No72-game strength result is counted before native activation and scope pass.

### Completed first72 and approved single revision

The first72 at `20261205T212759-mcv72-independent-strength-f70629` completed all games but passed9/17 leaf checks. Army5 OFF→ON medians were575→1650 Medium,515→1545 Hard and675→1450 Brutal; paired income10 ratios were1.022,1.207,1.217. Ordinary wins were1→0,1→2,0→0. Only5/12 first waves met6–8min. The6-unit recipes activated11/12 per arm, and the10-unit recipes10/12 OFF,8/12 ON: their raw survival counts do not qualify defence.

Seven approved unscored8-minute replays reproduced every scored checkpoint. All seven late cases were held by readiness/home reserve, not target/path: an implicit experimental R share plus a separate900 floor over-reserved the funded force. The one Marlin10-unit ON loss was not a second-cohort surprise: own1000 leaves6.16, the first enemy1500 leaves6.59 and kills the unguarded CY around10.5, before the second cohort leaves10.66. The old home-guard predicate retired at first dispatch.

The single approved revision retains a real health-weighted1050 home force after dispatch, credits existing home defenders once, removes implicit R activation and lets at least three affordable surplus units form the first wave. It also restores original house seeds42/43, pins and natively acknowledges script-side support, and makes incomplete pressure arms void. Existing assertions remain; native home8 is an additional assertion.

### Revised72: experimental, not Air-qualified

`20261205T230607-mcv72-revised-single-1925cb`, source `2430bda835dcda26ffba174b162eb4da0d908245`, completed72/72 and passed20/22 leaf checks after actual wait+report. The three behaviour counterfactuals, scope/authority, anti-rush/config and Air3 pass. The two failed checks are one real ordinary-wave miss and the aggregate report; no harness exception prevented scoring.

| Tier | Army3/5/8 OFF→ON medians | ON first-wave min/value, four Latin cells | Income10 paired ON/OFF | Ordinary wins OFF→ON /4 |
|---|---|---|---:|---:|
|Medium|150/550/625→475/1575/1725|6.43/500,8.87/450,6.16/600,6.20/900|1.026|1→0|
|Hard|175/600/365→450/1475/1690|6.20/1050,6.16/750,6.20/900,6.16/650|1.730|0→1|
|Brutal|325/690/510→475/1495/1825|6.16/1200,6.20/750,6.16/850,6.20/950|1.526|0→0|

Timely waves improve5/12→11/12. Total ordinary wins are1/12 OFF and1/12 ON on the restored-seed comparison: too few to establish strength, with the Medium1→0 still a declared bar miss. Tuono Medium Atreides waits until8.868:6.20–8min traces retain750–1200 from the candidate pool and leave only150–300, fewer than three units, while other actual home defenders are credited. Its total army3/5/8 is450/1500/1800. This is the real home/available-unit gate, not the removed900 floor or a target/path error.

| Tier | Six-unit raw CY8/CY12 OFF→ON; full recipes /4 | Ten-unit raw CY8/CY12 OFF→ON; full recipes /4 |
|---|---|---|
|Medium|3/3→4/3;3→3|4/4→4/4;3→3|
|Hard|4/3→4/3c;2→3|4/4→4/4;3→3|
|Brutal|4/4→4/2c;3→4|4/4→4/3;2→2|

`c` means one missing12-minute snapshot: Hard six-unit ON won before12; Brutal six-unit ON lost before12. Neither is an invented future survival/loss observation. Complete recipes are only8/12 OFF and10/12 ON for six units,8/12 both arms for ten units. **These pressure arms are VOID; no defensive benefit or harm is credited.** All72 decision archives and controller traces are preserved outside disposable profiles in `mcv-step1-20261205/revised-native-traces-2430bda835/`.

Review corrected two report/caller defects without replaying strength games: explicit pinned runtime now reaches every collector child, and missing child outputs fail collection. Censored CY endpoints now fail closed as incomparable, never as inferred future yard losses. Every member of a newly qualified cohort must have a distinct native departure; count/time alone is insufficient. The already-void72 pressure arms remain void.

Main approved landing the three switches and permanent MCV cases **as experimental/default0, NOT in DEV_SWITCHES, NOT qualified for the Air**. Diagnostic-only smoke/trace/replay commands and CTest registration are removed before handoff. A separately approved defence-only48-game comparison must first prove deterministic complete pressure12/12 in both arms; it is not an ordinary-strength rerun. Broad promotion controls remain mandatory and unrun.



## Native gates and immutable provenance

Only terminal queue wait plus the matching CTest report counts. No failure/assertion was waived. Every unit/AI handoff includes `quantbot_air-defense_vanilla`, `quantbot_air-defense_dunecity` and `quantbot_air-defense_Dune2R`.

| Source / change | Actual queue proof |
|---|---|
| W first-wave activation b8119775cf |20261204T202231-anti-rush-first-wave-proof-45e85f,7/7|
| Exact-cycle replay1d17bbb543 |20261204T203537-anti-rush-exact-replay-420945,7/7|
| Native int64 readiness bddde072 |20261204T211403-anti-rush-readiness-width-26901a,7/7|
| R private b587bcfa65 |20261205T024057-ctest-077e8e,7/7|
| R landed3089df143b |20261205T025827-third-refinery-integration-cf1fb8,7/7|
| T named-case978d6dd788 |20261205T032652-ctest-5d71b2,7/7|
| R+T joined157c456; landedbe14256527 |20261205T033858-transport-private-joined-52275d,7/7|
| Exact F+R native594639e813 |20261205T035206-ctest-e3ef64,9/9 including Fassert/scope|
| Initial bounded-R6c0ae174d6 |20261205T062549-anti-rush-refinery-bound-native-b5f84a,7/7 but **review-rejected** for completed-army qualification; no strength game counted|
| Completed-force R17622703d5 |20261205T065825-anti-rush-refinery-completed-snapshot-4e4542,7/7; actual completed-order evidence,2399+queued600 hold,2400 release, recovery/OFF and24 excluded pairs|
| Landed R+T+Bench aee61b2cb2 |20261205T070244-refinery-completed-private-joined-0172e3,7/7; both trailing flags, all named T cases,24 excluded pairs and Air3 retained|
| MCV experimental c00aef5dfd, diagnostic commands removed |20261205T235717-mcv-experimental-native-handoff-6c846d,9/9 after actual wait+report: three native behaviours, scope/authority, anti-rush/config and Air3. This is experimental source qualification, not a strength/Air promotion.|

The first fresh F/R Mini runtime594 was prepared by sanctioned queue job20261205T034547-quant-antirush-mini-prep-594639e8-72ab68, then froze the probe, dereferenced resources and normally published cache payload. No CMake cache was copied/repointed and no reader lock was manufactured/patched. The discarded copied764 image was never admitted. Fresh48 parity passed via20261205T040528-quant-antirush-parity594-ack-0feda9; its first receipt-reader schema failure remains recorded, with five completed native cells reused rather than replayed.

The corrected sourceaee has its own sole immutable runtime, prepared by20261205T071415-anti-rush-bound-native-aee61b2c-f68428. Probe SHA256 is`a5649d7c993b9cae02c4e6f4718bb1b0bc38eb699d93381023776a4bd391d3b7`; source/app/resources are read-only and the normal cache publisher is used. Its matching C1 all-AI collector is`f892f460e7befc2b5c5c192a6bb9dcc5883648852b3b9ffc9766253843056010`, driver`30a9c51bb575ee3e9314f1dd8823a657022e41d2517223afe1c3e0fab935cfe0`. Pilot921d55 observes the real all-AI roster/native terminal evidence and matches retained OFF cycle3750 digest14127742912745668097. All corrected-source arms use this same native/collector/driver. This image is **not paid-model admitted**: AWS parity and fresh matching C1-compatible cadence-v2 M4 controls have not run. No old-pin M4 score is pooled with a new-pin arm.

All LLM games ran from immutable pinned copies outside the project mutex. Fresh confirmation used the existing authorised AWS worker; no AWS machine was started, no source default promoted, and this worker did not publish/release/install a package.

## Spend and remaining qualification

USD, recorded across this study's ledgers, including failed/void attempts; not the unrelated all-session total.

| Ledger | Recorded USD |
|---|---:|
|minimax-spend.json (inherited)|2.5208360|
|minimax-spend-commander.json|15.9734534|
|aws-minimax-spend.json|3.7202506|
|**Total**|**22.2145400**|

MiniMax testing is permanently finished by Stefan's decision; no additional spend is authorised. Historical F12 cost1.2103969; void R attempts0.3441909. The original24 cadence-v2 attempts cost2.1656628 (median0.084694, max0.196905). The old commander ledger's only game above1.50 was Medium OFF42H at1.6022813:247calls,168rejected orders,23.62game-minutes on the old wake/cadence harness. Two inherited missing-usage receipts and stale reservations remain unreconciled, so recorded spend is not asserted to equal a complete invoice. Never expose/store the provider credential.

**Mandatory promotion controls NOT RUN and NOT WAIVED:** vanilla and Dune2R all-against-Atreides; full scenario/mode/difficulty/team/start-kit matrix; FFA army deployment; quiet-Mini performance; controls26 (13maps,seeds10801/11810,at least75% native wins); AAA2 and campaign66 alongside it; Outpost120game-minutes, not a60-minute draw; paired95%score interval above zero and no Fortress/Brutal/weak regression.

No general best combination is established. Scope and activation do not replace ordinary-play or broad promotion controls. Uncompleted paid arms are **not run, cancelled by Stefan**, not results or waived controls. The Air installation track remains stopped. Main reviewed the complete MCV-primary baseline and approved the one-revision72-game candidate comparison; that approval is not a native pass, strength result or permission to promote a default.

Evidence root: `/Users/stefan/Documents/projects/outputs/quantbot-anti-rush-20261204/`. Primary receipts: `runtime-594639e8.json`, `controls60-mini-594-receipt.json`, `transport-named-native-proof.json`, `aws-cadence-v2-baseline-published-with-losses.json`, `fr594-f-v2-rows.json`, `fr594-f-v2-report.txt`, `fr594-r-v2-voids.json`, `hard-prewave-attrition-old-v2.json`, `mirror-48-aggregate.json`, guarded replay artifacts and the three spend ledgers. `STATE.md` records the live phase; it is not a qualification receipt.
