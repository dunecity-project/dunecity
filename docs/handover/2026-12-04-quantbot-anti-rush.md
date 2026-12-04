# QuantBot anti-rush study — actual results through 5 December 2026

## Decision and limits

Keep every experimental AI switch **0 by default**. None belongs in `DEV_SWITCHES` or game options. This selected, single-map study is development evidence, not promotion qualification.

The best **free ordinary-play** recipe in this sample is S+D+W+G plus corrected R:12/12 wins, versus11/12 for S+D+W+G and10/12 for the old two-extra-refinery R. This is not an M4 result or a promotion. Current-set cadence-v2 M4 is5/12; F is4/12. No R M4 attempt completed cleanly before the provider failure, and T M4 has not run. Keep every switch default0; retain R for dev testing, leave T and F off pending stronger evidence.

S=RushArmySpending; D=RushUpgradeDelay; W=RushFirstWave; G=RushStartKitGuard; F=RushWaveDefenceCheck; R=RushThirdRefinery; T=RushTransportDelay. “Current set” means S+D+W+G. Every result is from the treated QuantBot's perspective. Times are simulation minutes, not provider latency; army@4 is the latest observation at or before minute4, with missing/partial observations retained.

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

Main stopped paid work on MiniMaxHTTP402 `insufficient_balance_error`. There were **zero clean R completions before exhaustion**. All twelve attempts are void, including four Brutal attempts stopped at simulation second0. None is a format forfeit, native defeat or QuantBot win. There are no remaining own paid launches/live games. Replays require main's explicit balance-restored instruction, with new retained attempt identities.

| Difficulty | Clean completed | Provider voids | Void game seconds, same four-cell order |
|---|---|---|---|
| Medium |0/4|4/4|346.000,423.504,295.824,272.768|
| Hard |0/4|4/4|484.240,213.344,258.256,361.648|
| Brutal |0/4|4/4|0,0,0,0|

T, Gather and all-together paid arms are unmeasured. No missing/void cell has been silently removed from a successful denominator.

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

**Still unverified:** corrected R versus M4, T versus M4, a paid all-landed-fixes arm, and the new best R recipe without G. The historical with/without-G W combinations above are separate evidence, not substitute new-R games. The provider pause remains in force; all12 old R paid attempts are void, not QuantBot wins. The private Gather candidate remains unlanded and F remains off; neither is silently included in “all”.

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

There is no spending cap. F12 cost1.2103969; void R attempts0.3441909. The original24 cadence-v2 attempts cost2.1656628 (median0.084694, max0.196905). The old commander ledger's only game above1.50 was Medium OFF42H at1.6022813:247calls,168rejected orders,23.62game-minutes on the old wake/cadence harness. New comparisons retain cadence-v2. Two inherited missing-usage receipts and stale reservations remain unreconciled, so recorded spend is not asserted to equal a complete invoice. Never expose/store the provider credential.

**Mandatory promotion controls NOT RUN and NOT WAIVED:** vanilla and Dune2R all-against-Atreides; full scenario/mode/difficulty/team/start-kit matrix; FFA army deployment; quiet-Mini performance; controls26 (13maps,seeds10801/11810,at least75% native wins); AAA2 and campaign66 alongside it; Outpost120game-minutes, not a60-minute draw; paired95%score interval above zero and no Fortress/Brutal/weak regression.

No general best combination is established. Ready-base protected-scope and native activation do not replace ordinary-play or broad promotion controls. Paid R/T/Gather/all-together measurements remain held by the provider outage/main pause, not waived.

Evidence root: `/Users/stefan/Documents/projects/outputs/quantbot-anti-rush-20261204/`. Primary receipts: `runtime-594639e8.json`, `controls60-mini-594-receipt.json`, `transport-named-native-proof.json`, `aws-cadence-v2-baseline-published-with-losses.json`, `fr594-f-v2-rows.json`, `fr594-f-v2-report.txt`, `fr594-r-v2-voids.json`, `hard-prewave-attrition-old-v2.json`, `mirror-48-aggregate.json`, guarded replay artifacts and the three spend ledgers. `STATE.md` records the live phase; it is not a qualification receipt.
