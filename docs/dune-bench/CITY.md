# City and fog audit

## Verdict

Dune Bench **1.0.0 is vanilla, fog off**. City and fog remain planned modes, not ranked cells. The city simulation exists; the external builder seat does not yet expose enough city state or policy actions for a fair city-economy comparison. Fog has a definite hidden-state output and additional unqualified observation paths. A working launch flag is not proof of support.

No gameplay, protocol, save, native harness or seat permission was changed by this audit. No city/fog model game was purchased: **0 model calls, USD 0**. MiniMax-M4 validation is reserved for the admitted vanilla suite.

The precise next-work brief is [CITY-GAP.md](CITY-GAP.md). It lists required observations/actions and existing native enforcement rather than proposing a nominally city-labelled vanilla cell.

## Source findings

Audited baseline: `5a3650be5aebd05e1318575121d14cfe51ba3d99`.

| Question | Finding and source |
| --- | --- |
| Does generated `city=1` enable the simulation? | **No, not by itself.** It selects the 1,000-displayed-population starting target. The active mod selects the mode: [parseSkirmish](../../tests/ai/scenario-match.inc#L74-L128), [modeForMod](../../src/Menu/RandomSkirmishMenu.cpp#L53-L61), [target table](../../include/MapEditor/SkirmishGenerator.h#L70-L81). The generator applies the target only in DuneCity mode ([1845–1852](../../src/MapEditor/SkirmishGenerator.cpp#L1845-L1852)). Use `mod='dunecity'` / `--mod dunecity`, not just `city=1`. |
| Is the city pipeline real? | Yes: the game creates/initializes the simulation and enables effects ([Game.cpp:4508–4516](../../src/Game.cpp#L4508-L4516)), then advances it with the real loop ([4656–4660](../../src/Game.cpp#L4656-L4660)). Budget, scans and growth have native schedules ([advancePhase](../../src/dunecity/CitySimulation.cpp#L316-L356)). Runtime activation must still be observed on the pinned executable. |
| Is the initial kit described exactly? | The Medium template is an authored list of base buildings, then native-catalogue filtering, power and optional city/army placement apply ([baseTemplate](../../src/MapEditor/SkirmishGenerator.cpp#L1547-L1580), [generation](../../src/MapEditor/SkirmishGenerator.cpp#L1834-L1856)). Army selector `0` is zero initial army budget. A city target includes the base's city-role population before additional lots are composed ([planCity](../../src/MapEditor/SkirmishGenerator.cpp#L284-L326)); it is not a promise of that many new residential inhabitants or separate R/C/I zones. Actual kit/census and skipped placements must be retained. |
| Are income/tax/population/demand exposed? | Partly. `tax_received` is cumulative gross receipts; `per_minute.city_tax` is the interval rate; `city_net_applied` is separate. City state adds total displayed population, tax %, average land value, three zone counts, R/C/I demand and a civic-blocked bitmask ([economy](../../tests/ai/agent-seat.inc#L600-L640)). Gross tax is recorded before police charge/storage effects ([budget](../../src/dunecity/CityEffectsRuntime.cpp#L1900-L1928)). |
| What city state is missing? | No road tile/ownership/connectivity view; no per-zone density/occupancy/population/power/growth reason; no separate R/C/I population, workforce/job supply or unemployment; no local service/crime/pollution/traffic map/status; no police funding/expense or complete budget breakdown. Building rows have ID/type/origin/HP, not these city mechanics ([rows](../../tests/ai/agent-seat.inc#L344-L349), [state construction](../../tests/ai/agent-seat.inc#L687-L748)). These are real growth inputs, not optional strategy hints ([growth](../../src/dunecity/CityEffectsRuntime.cpp#L1236-L1355)). |
| Are owned city builds/orders legal? | Existing `plan`/`build`/`place` uses the owned active Construction Yard, its native offered item and true reservation/site checks. Roads and R/C/I are not categorically forbidden: [seat order](../../tests/ai/agent-seat.inc#L887-L924), [all-structure reservation support](../../src/structures/ConstructionYard.cpp#L237-L258). Runtime receipt and completion are distinct. A road changes a tile flag, never becomes a building row ([House.cpp](../../src/House.cpp#L1664-L1689)). |
| Which necessary actions are absent? | No seat tax change, police funding, road removal or explicit zone bulldoze operation. Native operations already exist but are not in the seat's allowlist: [seat dispatcher](../../tests/ai/agent-seat.inc#L869-L959), [city policy/tool commands](../../src/dunecity/CitySimulation.cpp#L402-L523). Do not bypass the seat with direct native commands or private scripts. |
| Does fog filter every output? | **No.** Every state exports a deep world `digest` ([state:651](../../tests/ai/agent-seat.inc#L642-L654)); its inputs include hidden enemy positions/targets and every house's credits ([deep](../../tests/ai/probe-digest.inc#L22-L47)). Compact/model views retain it ([compact_state](../../tests/ai/agent_seat_report.py#L90-L109), [invoke](../../tests/ai/agent-seat-loop.py#L313-L347)). True-world site validation and live explored-spice quantities also require a declared visibility contract. Enemy arrays and visible-hit combat credits have real filters, but that does not close the other channels. |
| Are Rocket Turret coverage and the partner budget proven leaks? | **Not in the generated-custom case audited here.** The turret helper requires visible enemies ([rocketTurretCover](../../src/players/QuantBot.cpp#L1378-L1390), [observedThreat](../../include/players/TacticalSafetyPolicy.h#L33-L40)); the custom base military budget comes from difficulty/map-size settings ([549–585](../../src/players/QuantBot.cpp#L549-L585)). These need negative visibility coverage, not a false assertion that all such fields are omniscient. Readiness has separate enemy-derived paths and existing fog withholding. |

## Reproducible native diagnostic

`tests/dune-bench/city-probe.py` uses only the existing `agent_seat.Game` interface and Python standard library. It requires an explicitly prepared source/build/probe/receipt, never compiles or prepares a probe, and writes to a **new** evidence directory. It records exact commands, driver/probe/source hashes, initial/final native state, each submitted order/result and bounded progress observations. It does not implement a city-playing policy or inspect private evidence to supply builder decisions.

Preparation belongs to the runtime owner, under the workspace wrapper. The native seed validates both vanilla and DuneCity assets ([shared_headless_mods](../../tests/performance/probe_profile.py#L149-L179)). Execute only after preparation releases its mutex and the coordinator allocates a native slot. Pinned diagnostic launches do not rerun preparation against mutable staging.

For reproduction, replace the neutral root placeholders below with your prepared local directories. The recorded audit locations are retained only in `historical_path_provenance` under Evidence identity:

```bash
BASE='<runtime>/dune-bench-city-audit'
SRC='<source>'
RUNTIME='<runtime>'
# The recorded OUT exists already; use a fresh OUT when reproducing.
OUT='<outputs>/dune-bench-city-20261205/native-audit'
for name in "${!BALANCE_@}" "${!AGENT_SEAT_@}" "${!DUNECITY_@}"; do
  test -z "$name" || unset "$name"
done
export SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy SDL_RENDER_DRIVER=software
export PYTHONDONTWRITEBYTECODE=1
# Managed Mac: the coordinator installs the shared admission policy AND lock first.
test -f "$BASE/agent-seat-admission.json" && test -e "$BASE/agent-seat-admission.lock"

# Run from the source snapshot containing this audit driver.
common=(--runtime-source "$SRC" --build-dir "$RUNTIME/build"
        --prebuilt-probe "$RUNTIME/build/bin/dunecity.app/Contents/MacOS/balance-probe"
        --runtime-manifest "$RUNTIME/runtime.json" --wall-seconds 120)

python3 tests/dune-bench/city-probe.py "${common[@]}" \
  --results "$OUT/vanilla-city1-none" --mod vanilla --city 1 --preset none --minutes 1
python3 tests/dune-bench/city-probe.py "${common[@]}" \
  --results "$OUT/dunecity-city1-builder" --mod dunecity --city 1 --preset builder \
  --minutes 2 --audit-orders
python3 tests/dune-bench/city-probe.py "${common[@]}" \
  --results "$OUT/dunecity-city2-harkonnen" --mod dunecity --city 2 --preset none \
  --minutes 15 --house harkonnen --seed 42
python3 tests/dune-bench/city-probe.py "${common[@]}" \
  --results "$OUT/dunecity-city2-atreides-swapped" --mod dunecity --city 2 --preset none \
  --minutes 15 --house atreides --seed 43 --swap-starts
```

All four use generated symmetric 64×64 seed 7301, Medium base, army 0, tech 9, 3,000 credits, fog off, own QuantBot Hard versus enemy QuantBot Easy. This is an intentionally small **diagnostic**, not a proposed city leaderboard section or a replacement for the suite's matched difficulty controls. The builder diagnostic submits each available city item at a newly read native suggested site, a production order, and invalid ownership/site/unexposed-policy orders. An accepted plan is never labelled a completed road or building without a corresponding observation.

The driver bounds simulated duration, per-response transport time, the post-admission simulation loop's wall time and advance count. Shared admission can wait separately; startup/admission and active diagnostic time are reported separately. A zero exit means its diagnostic checks completed, **not city/fog fairness, broad regression coverage or queue PASS**. Queue acceptance alone is not pass authority: any queued verification requires terminal `dunecity-queue wait` and the matching report/status.

## Evidence identity

Prepared runtime receipt: `<runtime>/runtime.json`.
The receipt digest recorded by the completed diagnostics is `444af1a910c63d871926179cefe0ae1d4a83ecc0ad14d04debd758b669df56d8`; driver SHA-256 is `2646127a84ed6cf7dba1ca0dccf541ad1af43c05c88b2803da9cc3f0ee81e4c7`.


- Source: `5a3650be5aebd05e1318575121d14cfe51ba3d99`; game `1.0.881dev`, Darwin arm64.
- Prepared seat probe SHA-256: `99312b4beb0871e25f7b9a4a6bb211e536b3d1af3a902d78d642a969de0b15fe`.
- Prepared data SHA-256: `43884765a5ba6a9c8dfa17230a972ff35d8f14fdb26cc5cb957b01e326749933`.
- Native evidence root: `<outputs>/dune-bench-city-20261205/`.
- Model evidence: none; unsupported city/fog was excluded before paid smoke.

Recorded locations (historical provenance, not public download URLs):

```json
{
  "runtime_base": "<runtime>/dune-bench-city-audit",
  "native_evidence_root": "<outputs>/dune-bench-city-20261205/",
  "native_audit_results": "<outputs>/dune-bench-city-20261205/native-audit",
  "historical_path_provenance": {
    "/runtime_base": "/private/tmp/dunecity-work/omp_01a2411e-a4ff-73ab-854d-01e111fa512d_BenchSuite/public-benchmark-20261204T235451-944aea",
    "/native_evidence_root": "/Users/stefan/Documents/projects/outputs/dune-bench-city-20261205/",
    "/native_audit_results": "/Users/stefan/Documents/projects/outputs/dune-bench-city-20261205/native-audit"
  }
}
```

## Observed native outcomes

All four diagnostics completed with zero exit and their reported checks true, sequentially under the common eight-probe admission policy/lock. No preparation/build was repeated. Each launch log records reuse of the prepared headless-mod cache; the measured four-game batch took 22.07 wall seconds. These are direct native diagnostics, **not a queue-qualified city PASS**.

Per case, read `$OUT/<case>/summary.json`, `initial.json`, `final.json`, `provenance.json`, `native/turns.jsonl`, `native/launcher.log` and `native/game/run.log`.

| Case directory | Native activation / progress | Outcome |
| --- | --- | --- |
| `vanilla-city1-none` | `SCENARIO_MAP city_mode=0`; no `economy.city` in initial/final state; gross city tax **0** | `time_limit`, **60 s**; expected setup boundary, not a strategic control win |
| `dunecity-city1-builder` | `city_mode=1`; first observed census **1,000** at **3.232 s**, positive tax; final population **1,680**, gross tax **138.088800**, net city application **6.931467**; four city plans accepted, three new R/C/I buildings observed, military production completed at value **300**, QuantBot build-order counter **0** | `time_limit`, **120 s**; owned construction/production works, full city management does not follow |
| `dunecity-city2-harkonnen` | `city_mode=1`; first sampled census **4,840**; final population **5,600**, gross tax **3,997.906533**, net city application **3,208.238201**; QuantBot placed **21** buildings and built military value **7,500** | **No finish within bound:** `time_limit`, **900 s** |
| `dunecity-city2-atreides-swapped` | `city_mode=1`; first sampled census **4,680**; final population **9,560**, gross tax **4,500.590800**, net city application **3,589.071306**; QuantBot placed **34** buildings and built military value **8,650** | **No finish within bound:** `time_limit`, **900 s** |

The two native city controls therefore demonstrate real economy, construction and military activity, but **do not confirm an elimination-capable city yardstick within the 15-minute bound**. They are two house/start cases, not a complete paired fairness study. No limit was extended and no time limit was scored as a win.

### Initial kit and observation limits

All four began at cycle 0 with 3,000 credits and two Refineries. The observed common Medium base was one Construction Yard, Heavy Factory, Light Factory, Outpost, Repair Yard and Silo, two Gun Turrets and two Rocket Turrets. Vanilla had three Windtraps. DuneCity `city=1` added one of each R/C/I zone, a Police Station and a fourth Windtrap; initial power/storage was **400/284**, capacity **13,010**. DuneCity `city=2` instead began with **6/3/3** R/C/I zones, one Police Station, one Nuclear Plant and one Windtrap, power **2,100/439**, capacity **13,010**. All generation logs reported **skipped=0**, **army=0/0**.

The initial own-unit summary still includes a delivery Carryall; `army=0` is the generator's combat-army budget, not a promise that delivery/harvester machinery is absent. The starting city census/demand/land value is **zero at cycle 0 despite real starting zones**, then populates during actual scans. An agent must not mistake that initial zero for a missing city, or a sampled post-growth census for the exact authored population. These kit observations match the generated source path and requested settings; **starting roads, lot development levels and connectivity cannot be independently verified through the current seat state**, so full kit/state qualification is not claimed.

### Orders actually exercised

In `dunecity-city1-builder`, yard **5** accepted:

- Road item **23**, at **[27,11]**, native plan **1**.
- Residential item **20**, at **[30,11]**, plan **2**; a building at that exact item/origin was present at the end.
- Commercial item **21**, at **[29,14]**, plan **3**; exact completed building observed.
- Industrial item **22**, at **[25,9]**, plan **4**; exact completed building observed.
- Producer **6** accepted Tank item **41**; the native `produced` event at cycle **1421** records object **48**, price **300**. Completed military value and actual military payments both reached **300**.

The road plan was accepted and left the queue, but **its tile effect is not observable in this state**. No road completion/connectivity proof is claimed from that receipt. The three actual zone buildings account for `placed_buildings=3`; `agent_plans=4` is not four observed building objects.

Negative receipts retained in the same summary: an off-map plan was rejected as an invalid site; an enemy building's sell order was rejected as `not an active owned building`; attempted tax, police-budget and bulldoze operations each returned **`unknown order op`**. Those three probe spellings are unsupported-operation checks, not documented working API names. They did not change native policy or property.

### Retained failures and exclusions

- The first launcher attempt used a hashing helper unavailable in the system Python (`hashlib.file_digest`), before any native game started. The driver now uses a portable streaming hash; original top-level `*.log` files remain under the evidence root.
- The `portable-sha256/` attempt supplied `DUNECITY_HEADLESS_MOD_CACHE` as an external cache without its required reader-pin root lock. It failed before the first native snapshot with `FileNotFoundError: .../runtime-macos/build/.cache-reader.lock`; remaining work was cancelled, not passed or scored. For the successful audit the runtime owner prescribed the existing default cache with that external-cache variable unset: the recorded commands sanitize inherited simulation variables and reuse it without this audit adding a lock, editing runtime data or preparing again. The runtime owner subsequently reported repairing the external reader-pin lock metadata separately; that later operational repair is not a rerun of these diagnostics and does not change their recorded payload/probe hashes.
- No fog-on game was needed after the definite world-digest boundary failure. There is no fog qualification, no city model evidence, no game/save/protocol patch and no general suite/build/test run in this audit.


## Admission boundary

The existing native acceptance's ordinary-versus-`none` digest check is setup-specific ([control_case](../../tests/ai/agent-seat-test.py#L220-L238)); it is not proof that arbitrary city/fog fixtures are fair. A native completion, positive tax income, accepted road order, or model win would not repair missing observations/actions or the fog boundary. No city cells are proposed for 1.0.0. Admit a later city section only after the [gap brief](CITY-GAP.md) is closed and exact matched native controls and bounded model smoke are retained.
