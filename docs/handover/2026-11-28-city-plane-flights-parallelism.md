# City plane flights: independent native games

Immutable patch base: `edad50e5eb68b0ab37061930c6756f53a0a3eea2`.
Baseline authority: qualifier `20261128T222306-qualify-46139415043-7ec1f0`, `city_plane_flights` PASS, 624.1 s. No baseline rerun. This change is source-only and **unverified**; no build, test, formatter, linter or native execution was run by its author.

## Acceptance recorded before code

Preserve every original game, seed, measurement field and assertion exactly once; isolate each native game and profile; merge in original order; keep path workers and game logic unchanged; use the existing owned-process/scratch helpers for cancellation; add an exact, bounded real-native serial/parallel control. The pre-edit acceptance artifact is `local://flight-long-pole-acceptance.md`.

## Inventory and partition

The default full test is unchanged: two maps (`city`, then `metropolis`), seed `4711`, four arms in order `base/000`, `stick/100`, `runs/110`, `purchase/111`: **8 complete games**, 6 game minutes / **22,500 cycles each**. Additional explicitly requested seeds retain the same map → seed → arm ordering. No trajectory is cut, resumed or reseeded.

`city-plane-flights.inc` already executes exactly one complete game per native process. It is deliberately unchanged. The Python coordinator compiles/links that same probe once, schedules the eight independent existing game tasks with at most four native processes, then uses the original `collect`, report and assertions. The first four tasks are the four City arms; Metropolis tasks enter as slots free. Each task owns its existing `games/<map>-<seed>-<arm>` output and a separate scratch profile. Completion order cannot change collection order. Duplicate map/seed inputs are rejected because they would share output/profile ownership.

Manual execution keeps its original `--jobs 2` default; existing `--jobs` explicitly selects parallelism. CTest retains the name `city_plane_flights` and the full original default map/seed/cycle inventory, now explicitly passing `--jobs 4`. `--report` still recomputes the original report and assertions without playing games.

## Preserved measurements and assertions

All native fields remain unchanged:

- `flights.csv`: object, house, first, last, crossed_building, crossed_zone, sight_tiles, bombed_tiles, sight_buildings, bombed_buildings, bombs, on_building, damage, destroyed, credits, last_health.
- `purchases.csv`: cycle, house, credits_after, planes, flights_ended, destroyed_credits.
- `houses.csv`: house, credits, buildings, planes_bought.
- All existing filtered `CITY_PLANE_*` events and the unique native PASS/no-FAIL checks.
- All original merged keys and fields, including bought/end/seconds on flight rows and every aggregate in `games.csv`; the original tables, paired bootstrap seed `20261123`, confidence intervals and `summary.md` are untouched.

Every full-scope assertion is unchanged: base bombing coverage below 50%; each purchase-arm game has positive sight_buildings and at least 95% bombed; runs without purchase destroy fewer than half the initial buildings; stick improves mean buildings destroyed per flight over base; runs do not reduce the share of flights that bomb; no purchases in the three rule-off arms; purchases leave at least 3,000 credits; and each purchase either meets the existing ended-flight/value test (`ended >= 1` and `destroyed * 2 >= 1500 * (ended - 1)`) or leaves at least `30000 + 3000 - 1500` credits. No purchase is required where the original test allowed none. Native menu/default-rule, lobby seating, settings-stream, played-rule and city-simulation assertions also remain unchanged.

## Exact bounded equivalence control

New CTest `city_plane_flights_parallel_equivalence` uses the **four original City/4711 arms**, **3,750 cycles / one game minute each**. It executes the requested inventory once serially and once with four native workers, in disjoint `serial`/`parallel` output and scratch trees, using one compiled probe. It compares complete bytes for each game's three native CSVs and filtered log, complete bytes for all three merged CSVs, and the complete merged Python measurement rows. It removes or normalizes no columns or values. Every control game must produce positive flight activity. Empty purchase tables are compared exactly, not replaced with invented activity.

Only explicit `--verify-parallel` mode exits before the full-cohort statistical report/assertions: this diagnostic's deliberately shorter trajectory is not a substitute full-game scientific result. Its output states this and records every selected map/seed/arm/rule, cycle bound and measurement row count in `parallel-equivalence.txt`. A mismatch remains a hard failure with both controls retained. This establishes a finite reproducibility example only; it does not prove all seeds/times or require a purchase in a cohort where the existing test permits none.

## Safety, progress and processor budget

| Property | Enforcement | Verification / limit |
|---|---|---|
| No shared mutable native state or output | One process/profile/output per complete game; distinct input keys | Source-only; native control pending |
| Stable complete merge | Original game inventory and `collect`; executor results in inventory order | Complete raw/merged equality control pending |
| No orphan owns a released profile | Existing `probe_process.processes.run`, installed signal handlers, batch cancellation inside executor scope, joined executor inside `scratch_dir` | Existing helper reused; signal/timeout execution not run |
| Bounded admissions | `min(jobs, len(games))` native processes | Four maximum in both CTests |
| Preserve evidence on failure | Existing scratch lifecycle; results outside scratch | Failure paths not executed |
| Termination under normal completion/timeout | Per-game native timeout; owned process groups reaped before executor/scratch unwind | Assumes OS process termination; no universal speed guarantee |

`DUNECITY_PATH_WORKERS=1` is unchanged. On this immutable base, `src/PathWorkerPool.cpp:56-64` reads that value, `:167-175` stops/avoids the pool for one worker, and `:197-205` dispatches inline. Maximum game/path execution is therefore **4 game-main threads + 0 background path-worker threads**, not eight native simulation threads. Both CTests reserve **PROCESSORS 8** under the conservative **2 admission slots per native process** policy; the reservation is a scheduling margin, not a thread-count claim. Python coordinator/waiter threads do not run native simulations. Compilation/linking is serial and completes before any games start. Main-test timeout remains **3000**; diagnostic native timeout is **120 s per game**, CTest timeout **600**. Runner CPU/admission ownership is external: update existing `city_plane_flights` weight from 2 to 8 and add the diagnostic at 8 to match this reservation. No shared campaign script or runner policy is changed here.

## Parent verification commands (not run)

On the parent's immutable candidate and existing authorized native build:

```sh
ctest --test-dir "$BUILD" --output-on-failure -R '^city_plane_flights_parallel_equivalence$' -j 8
ctest --test-dir "$BUILD" --output-on-failure -R '^city_plane_flights$' -j 8
```

The bounded control can also be invoked directly:

```sh
python3 tests/units/run-city-plane-flights.py --build-dir "$BUILD" --output-dir "$OUT" \
  --maps city --seeds 4711 --minutes 1 --jobs 4 --verify-parallel --wall-timeout 120
```

No changes to `src/`, `include/`, `city-plane-effect.inc`, other CMake registrations, game rules, experiment defaults, held 67/23 performance bridge, or qualification failure ownership. No commit, deployment or qualifier submission. Runtime improvement and exact row equality remain unobserved until the parent executes the candidate.

## Parent AWS verification — 2026-11-28

This supersedes the authoring-time unverified status above. Immutable tested source: `ed45914879eea098f44f2bf8d92b73dbedf30bf5`, parent `d68a58959380848451fec45d9ac208f829b2b1b7`. Queue job `20261128T233759-longpole-flights-7a6794` on `aws`: **2/2 PASS**, terminal report read; equivalence **60.8s**, unchanged full test **285.9s**.

The real serial/four-worker diagnostic executed City/4711/base,stick,runs,purchase, 3750 cycles each. All per-game flights/purchases/houses CSVs and filtered native logs, all merged CSV bytes, and every merged measurement field matched exactly. It produced **8 flight rows, 0 purchase rows, 4 game rows**, with positive flight activity in every game. The bounded diagnostic does not establish purchase activation or substitute for the full test's statistics. The separate full test retained both maps, all four arms, seed4711, 22500 cycles per game and every original assertion: **8 complete games**.

Live runner `53f94c474145b0f5e31b898c7b27132a2f8f2013` persisted and admitted both units with weight **8**, from the source PROCESSORS property. Four game-main threads, zero background path threads: eight is the conservative two-slot-per-process reservation, not an eight-thread claim. Manual --jobs2 default remains unchanged. Full fixture/native assertions were not edited.

Reports, exact equality receipt and complete merged full-test CSVs are retained under `outputs/aws-fleet-20261128/longpole-parallelism/flights-results/`. Previous full qualification measured624.1s on edad50; source and ambient load differ, so no controlled speedup ratio is claimed. These are targeted greens only; the next single whole three-worker qualifier remains ProcessSpeed/Integrator-owned. Do not land the private lessons paired-control registration/script included in the combined proof commit.
