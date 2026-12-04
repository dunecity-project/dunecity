# Dune Bench public contract

Suite identity: `dune-bench`, initially `1.0.0`. This document is the integration contract for the game runner and the website, not a claim that unpublished staging code is already available on public main.

## Files and stable links

Repository: https://github.com/dunecity-project/dunecity (GPL-2.0).

After this change is integrated and published, the page can fetch these paths from `https://raw.githubusercontent.com/dunecity-project/dunecity/main/`:

- `benchmarks/dune-bench/1.0.0.json` — immutable suite manifest.
- `tools/dune-bench/suite.schema.json` — JSON Schema 2020-12.
- `tools/dune-bench/result.schema.json` — JSON Schema 2020-12.
- `docs/dune-bench/AGENTS.md` — one end-to-end agent quick-start.
- `docs/dune-bench/PROTOCOL.md` — harness protocol and authority boundary.
- `docs/dune-bench/SUITE.md` — cells, controls, exclusions and changelog.
- `docs/dune-bench/SUBMITTING.md` — result submission.
The page publishes `https://dunelegacy.com/dune-bench/source.json` with full `source_sha`, `manifest_sha256`, and immutable manifest/protocol URLs. AGENTS.md resolves that pin and verifies the checkout; the guide never embeds a circular self-commit SHA.


Use a full source SHA rather than `main` when reproducing a run. The public page must not call these URLs runnable until the commit containing them and the existing seat code is public.

## Manifest

Top level: `schema_version` (1), `suite_id`, `suite_version` (semantic version), `description`, `tiers`, `cells`, `control_reference`, `exclusions`, `planned_modes`.

Every cell is explicit, never a Cartesian product expanded differently by different harnesses:

- `id`, `tiers` (array of `smoke`, `core`, `standard`, `full`).
- `map`: `source` (`generated` or repository-relative authored path), `name`, and, for generated maps, `size`, `seed`, `symmetric`.
- `mode`: `vanilla` or `city`.
- `starting_kit`: base (`medium`, `fortress`, or `authored`), army selector, nominal army budget, city selector. Authored maps retain their authored kit.
- `credits`, `tech`, `fog`, `time_limit_seconds`, `difficulty` (`medium`, `hard`, `brutal`), `house`, `game_seed`, `start_slot` (0 normal, 1 swapped).
- `cadence` (`5311` for the legacy core; `cadence-v2` for new cells), `expected_control`: evidence id, outcome (`won`, `lost`, `time_limit`) and digest/time when available. Historical outcomes are references, not expectations forced on later game builds.

Major: changes to authority, scoring or protocol incompatible with prior runs. Minor: any changed/added/removed ranked cell, deadline, starting conditions, visibility, cadence or tier membership. Patch: documentation/schema clarification or implementation fixes that do not change the evaluated game/decision schedule. Results are comparable only within the same `major.minor`, the same tier and compatible harness conditions; game version/source SHA is a separate comparison axis because game changes can alter outcomes. Legacy published rows remain explicitly labelled with their original game and harness revisions.

## Tiers and run budget

`smoke`: two one-minute setup cells, one per house; no leaderboard score. They test actual orders, native progress and result writing, not strategic victory.

`core`: the existing eight ranked cells unchanged: generated symmetric 64×64 seed7301, vanilla, Medium base, no initial army or city, 3,000 credits, tech9, fog off, 30-minute cap; Hard/Brutal × Harkonnen seed42/Atreides seed43 × both starts. The original 5311 decision schedule is retained.

`standard`: 32 cells, the default ranked tier: core8, eight samples from the other generated map families, and sixteen harder-start cells. The page shows core as the legacy column; complete standard runs provide the broader ranking.

`full`: 96 cells: four generated-map families × Medium/Hard/Brutal × two houses × both starts =48; four harder kits on generated7301 × the same difficulty/house/start roster =48. Generated128 has a60-minute cap; harder starts45minutes. Authored candidates must pass the numerical physical-start/opening audit in SUITE.md; none is admitted on baseline controls. Position bias and a possible controlled-side/human-seat effect are diagnosed separately, never declared unfair terrain from aggregate losses. Every passing authored map must be included in a future changed minor suite version. City and fog are planned only: city starting-budget selector is not the mode flag, and the present city/fog seat boundary is not adequate.

Observed standard-map calls span roughly17–280 per complete game across models; M4's median is33.5 and an earlier sample cost about USD0.25/game. Planning estimates, not caps or provider quotes: smoke2–12calls/USD0.01–0.15; core140–2,200/USD1–5; standard550–9,000/USD5–30; full1,700–27,000/USD18–90, all M4 dollar estimates. Long maps, correction and different models/harnesses can exceed these ranges. Actual charges remain measured or null. Native controls are free of model charges.

## Result envelope

One `result.json`, validated against `result.schema.json`, with:

- `schema_version`, `run_id`, `created_at`, `suite` (`id`,`version`,`manifest_sha256`), `tier`, `status`, `run_before_release`, `self_reported`.
- `game`: `version`, `source_sha`, `binary_sha256`, `data_sha256`, platform/build description.
- `integrity`: control fixture identity; ordinary-native and seat-`none` world digests, expected reference digest when available, match flag; provenance of the trusted source/build. A digest demonstrates matched execution, not cryptographic proof against a dishonest submitter. Unreviewed submissions are self-reported.
- `harness`: `name`, `version`, `repository`, `engine`, `model_id`, `thinking_effort`, `description` (prompt/tools/memory/playbook), `learns_across_games`, `human_in_the_loop`, and exact configuration digest. Shipped reference harness is `agent-seat-reference`; leaderboard row identity is `(harness, model, effort)`, never the model alone.
- `cells`: `cell_id`, outcome and primary time/call/reply/cost metrics from the first resolved game, matching native control, evidence paths/digests, and all attempts with their classification. Provider-reported model IDs are retained where available.
- `pending_cells` and `pending_attempts` preserve unfinished/censored cells and their actual calls/cost/evidence. Partial tiers and smoke are unranked with null win rates.
- `summary`: completed/resolved cells, wins/losses/time limits/reply-failed cells, all-attempt calls/costs (including censored unfinished cells), win rate and matched native yardstick. Smoke has no ranking score.

## Scoring and retry

First resolved attempt counts. Native elimination is a win/loss; simulated deadline without elimination is a time limit and not a win. An empty reply or invalid decision after the one allowed format correction resolves the cell as `reply_failure` and earns no win. Invalid individual native orders remain visible and do not themselves discard the game. Infrastructure cut-offs/provider overload are not strategic defeats: retain their evidence, report them as censored, and replay the identical cell. Never discard a resolved attempt or keep the best of several. Provider backoff may wait while simulation stays paused; there is no switch to another model. Every model cell has a QuantBot-builds-for-itself yardstick on identical settings, using the same build/data and human/controller arrangement. Controls may be cached only by exact suite cell, binary/data/seat identity; historical controls do not substitute for current-build controls.

## Harness boundary

A third-party harness is a program receiving the supplied visible turn state and returning orders. It may change prompting, tools, planning, memory, standing plans and learning between games; disclose these and game order. Human assistance must be declared and is a separate row. It may not change the binary, assets, suite, starting settings, native seat permissions, simulation pause/advance rules, or read hidden game/enemy state, process memory or private output files. Only owned building/production decisions belong to the builder; QuantBot retains army and harvester command. A third-party tool may inspect its received state and public documentation; exposing the private native transport/evidence to the decision process is forbidden. Fog-on cells require an audited visible-only observation path, not just a flag.

The reference runner reuses `tests/ai/agent-seat-loop.py`, `agent_seat.Game`, existing engine adapters and native validation. `--engine command --command ...` is the documented minimal external-harness entry point. Command stdin is one state object with `decision_context`; stdout is JSON containing matching `game_id`, `turn_id`, and `orders`, optionally notes/goals/standing plans and usage/model receipts. There is exactly one format correction, no substitute builder and no hidden scripted decision fallback.

The public core capsule retains5311's wake/decision schedule, reusing current shared native transport/plans/report/API helpers. Its `reply-format-1` patch correctly sends malformed/empty successful custom-command replies through the existing correction/reliability path; new public runs are labelled `5311+reply-format-1`, not byte-identical5311. Historical rows retain their actual original revision.

Submission: pull request to https://github.com/VR48/dunelegacy.com adding the validated result under `bench-results/submissions/`, with accessible per-game evidence and harness description. The page labels it self-reported unless independently re-run. No upload credentials are required by the runner.
