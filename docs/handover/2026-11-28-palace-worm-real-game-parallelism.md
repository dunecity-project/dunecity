# Palace worm real-game parallelism

Base: `edad50e5eb68b0ab37061930c6756f53a0a3eea2`. Owner: `ClusterInfra.PalaceLongPole`. **Unverified source-only patch: no builds, tests, lint, smoke runs or commits run by this worker.** Acceptance-before-code is retained in `local://palace-long-pole-acceptance.md`.

## Acceptance and inventory

Full acceptance still plays four complete, independent QuantBot Brutal matches, each exactly once: ON seeds **9101, 9102, 9103**; OFF seed **9101**. Every game retains all four houses, in slot order **Fremen, Harkonnen, Atreides, Ordos**, the original options INI and **45-minute** game-time cap. Source inspection found no saved trajectory dependency: `campaign-balance-probe.inc` independently generates the map from the requested seed, assigns `init.randomSeed`, and constructs a fresh `Game` per process. No native include or game source changes are needed.

The existing CMake Deserted comment was stale: the actual baseline defaults to **`rs160-dunecity`**, a generated 160×160 four-player DuneCity Fortress start. The harness explains that Fremen does not build its Palace before elimination on bundled Deserted. Changing to Deserted would remove real activation, so the actual baseline map is retained.

Original final coordinator and all six assertions remain unchanged:

| Assertion | Exact preserved condition |
| --- | --- |
| A1 | Every ON game summons ≥1 Fremen-owned worm; other houses summon zero. |
| A2 | OFF summons zero worms. |
| A3 | ≥1 hunt, ≥3 enemy units eaten, and meals in at least half the ON games. |
| A4 | ≥1 spice burst; at least half have ≥30 spice tiles and refinery distance in [0,18]. Original median-distance report retained. |
| A5 | At least one hunted worm and one bloom order; at least half of hunted worms subsequently eat and at least half of bloom orders burst. |
| A6 | Zero redirected worm orders; original bloom-cancellation measurement retained. |

The original finished-game count guard, error handling, activation requirements, all measured values and `--reuse` reporting remain. No threshold or seed-set changes; no dummy/synthetic activation.

## Design and guarantees

- Manual default `--jobs 1` is a full serial reference. CTest explicitly requests `--jobs 4`, now a **global** cap across both arms, rather than only within the ON arm. Live executable caller: this CMake registration; frozen historical prose is not migrated.
- Prepare the same cached campaign probe once with existing `--build-only`; this avoids the old extra one-minute bootstrap matches, not any measured game. All actual games retain vanilla-match's existing `--path-workers 1` (inline) and telemetry/options policy.
- A private Python worker owns one exact arm/seed. It loads the existing `vanilla-match.py` declarations at the established queue AST boundary and calls its unchanged `schedule`/`play` functions. No copied measurement parser or shared campaign-wrapper edits.
- One leased `probe_profile.scratch_dir` contains disjoint per-game scratch/profile paths. `probe_process` owns each worker process tree; on failure/cancellation it stops/reaps owned trees before executor join and scratch finalization. Existing failed-game evidence handling remains active; no retries or preemption of unrelated work.
- Each worker writes private complete CSVs and a console log under `workers/`. The coordinator checks table inventory/schema, game identity and exactly one successful `games.csv` row per worker, then concatenates in original case order. Within-game event order and duplicate event multiplicity are preserved; events are never sorted or deduplicated. All **20** current CSV tables, including every existing field and empty-table header, are retained at original `worm-on/` and `worm-off/` paths.
- Safety assumptions: native child launch follows the ordinary vanilla/campaign execution path; only owned groups/jobs are cancelled. Progress assumes admitted capacity and termination under existing native game/wall caps. No universal wall-time guarantee is claimed.

## Processor budget and parent integration

Full test: **4 × (one simulation thread + zero asynchronous path threads) = 4 native CPU slots**, CMake `PROCESSORS 4`, original `TIMEOUT 2400`. Probe preparation is serial and plays no game. Python coordination/CSV parsing is control work outside the native concurrency bound. Parent must update its runner's external palace weight from **3 to 4** and add diagnostic weight **3**; no runner/admission files are changed here. No source SHA constant, bridge setting, workflow or approval changes.

Expected scheduling improvement is inference only: ON and OFF no longer form two serial waves, so runtime is bounded by the slowest of the four full matches plus preparation/merge, rather than the longest ON match plus OFF. The reported prior **521.0 s** PASS is the supplied baseline, not rerun evidence.

## Bounded equality control and approved timing policy

`palace_worm_real_game_parallel_equivalence` explicitly requests ON seeds **9101/9102**, OFF **9101**, **6 game minutes**, first serially and then with three workers, all using the same prepared binary. It requires real ON worm summons (first charge is due at five minutes). It compares every CSV header, game identity, row multiplicity, deterministic field and within-game ordering exactly. `parallel-equivalence.json` retains all raw differences, a separate deterministic-difference inventory, and every actual timing measurement, including equal timing pairs. This diagnostic is distinct from, and never substitutes for, full 45-minute A1–A6 acceptance.

**Conflict escalated before code, then explicitly resolved by Main:** upstream `vanilla-match.py` measures `games.csv.wall_s` using rounded elapsed wall-clock time. Main approved keeping and reporting nondeterministic `wall_s`/`search_us` without equality comparison, while every deterministic game/provenance field remains exact and every existing timing assertion remains enforced. This harness has only `games.csv.wall_s`: that exact field is the sole equality exception, retains its actual value in both full CSVs and the diagnostic report, and is never normalized/replaced. Headers, row counts and all source/probe/config identity fields are still strict. `all_fields_equal` reports raw equality separately from `deterministic_fields_equal`; no raw full-row byte-identity claim is made when clocks differ. Original full-test timeout remains 2400 s; there were no original `wall_s` value assertions to remove.

Parent verification (not run here), on one immutable integrated AWS candidate:

```sh
ctest --test-dir BUILD -R '^palace_worm_real_game_parallel_equivalence$' --output-on-failure
ctest --test-dir BUILD -R '^palace_worm_real_game$' --output-on-failure
```

Full serial manual reference (only when a comparison is required, not a baseline rerun):

```sh
python3 tests/ai/run-palace-worm-real-game.py --build-dir BUILD --output-dir BUILD/palace-worm-real-game-serial
```

The broad qualifier and nine unrelated red tests are explicitly outside this patch and were not run or investigated.

## Parent AWS verification — 2026-11-28

This supersedes the authoring-time unverified status above. Immutable tested source: `ed45914879eea098f44f2bf8d92b73dbedf30bf5`, parent `d68a58959380848451fec45d9ac208f829b2b1b7`. Queue job `20261128T233759-longpole-palace-14d03b` on `aws-mel2`: **2/2 PASS**, terminal report read; equivalence **84.4s**, unchanged full test **205.2s**.

The real serial/three-worker diagnostic retained ON9101, ON9102 and OFF9101, six simulated minutes each. **All40 CSV table pairs** (20 per arm) had zero deterministic-field differences, including every game/provenance field. Both controls observed **2 actual worm summons**. Actual games.csv wall_s values were retained and reported, but excluded from deterministic equality by Main's explicit policy; this run additionally reported all_fields_equal=true. No timing assertion was removed. This six-minute diagnostic covers summons/hunts/meals but not later burst effects; unchanged full45-minute-cap A1-A6 acceptance separately passed for ON9101/9102/9103 and OFF9101, overlapped four-way.

Live runner `53f94c474145b0f5e31b898c7b27132a2f8f2013` persisted/admitted source processor weights **4 full /3 diagnostic**. Path-workers1 remains inline, game logic and all acceptance code unchanged. The original full case/seed inventory and20 complete CSV schemas are preserved; original report/assertions consume the complete merged rows.

Reports, equality JSON, retained clock/provenance receipt and full ON/OFF CSV tables are under `outputs/aws-fleet-20261128/longpole-parallelism/palace-results/`. Native probe SHA256 for this equality pair was `e8fff9b243a650bcc087c47b3a6d9f56163f58dce1b213e390235a7fb87fb983`. Runtime is an observed targeted result under mixed research load, not a controlled cross-source speedup benchmark. Whole-plan ~11-minute packing remains to be measured by the single ProcessSpeed/Integrator three-worker qualifier. Do not land the private lessons control from the combined proof commit.
