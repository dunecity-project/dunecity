# Dune Bench public contract

Suite identity: `dune-bench`, `1.0.0`, `1.1.0`, `1.2.0`, `1.3.0`, `1.4.0`, `1.5.0`, `1.6.0`, `1.7.0`, `1.8.0`, `1.9.0`, `1.10.0`, then `1.11.0` (every 1.0.0 cell unchanged, the 1.8.0 5-round informed adaptive 90-minute `all-against-atreides` survival series, plus the 8-game popular-map `lite` tier mixing 1v1 duels, multi-house FFAs, and asymmetric sieges — 2 Medium, 3 Hard, 2 Brutal, and 1 All against Atreides 1v4 finale — with `informed-v2`, `concrete_first`, `loss_on_last_building`, and cross-game reflection memory between every game). This document is the integration contract for the game runner and the website, not a claim that unpublished staging code is already available on public main.

## Files and stable links

Repository: https://github.com/dunecity-project/dunecity (GPL-2.0).

The versioned page links use `https://raw.githubusercontent.com/dunecity-project/dunecity/dune-bench-1.0.0/` (or the confirmed full commit SHA), not moving public `main`:

- `benchmarks/dune-bench/VERSION.json` — immutable suite manifests (`1.0.0`, `1.1.0`).
- `benchmarks/dune-bench/VERSION-controls.json` — compact checksummed native-reference index, not the full result collection.
- `benchmarks/dune-bench/options/*.ini` — frozen `[Game Options]` named by cells, checksummed in the manifest.
- `tools/dune-bench/suite.schema.json` — JSON Schema 2020-12.
- `tools/dune-bench/result.schema.json` — JSON Schema 2020-12.
- `docs/dune-bench/AGENTS.md` — one end-to-end agent quick-start.
- `docs/dune-bench/PROTOCOL.md` — harness protocol and authority boundary.
- `docs/dune-bench/SUITE.md` — cells, controls, exclusions and changelog.
- `docs/dune-bench/SUBMITTING.md` — result submission.
The page publishes `https://dunelegacy.com/dune-bench/source.json` with full `source_sha`, `manifest_sha256`, and immutable manifest/protocol URLs. AGENTS.md resolves that pin and verifies the checkout; the guide never embeds a circular self-commit SHA.


Use a full source SHA rather than `main` when reproducing a run. The public page must not call these URLs runnable until the commit containing them and the existing seat code is public.

## Result ownership and URL contract

Full results and evidence belong to **https://github.com/VR48/dunelegacy.com**, under repository-relative `website/bench-results/`, served as `/bench-results/`, not the game repository. The game keeps the runner, schemas, suite documentation, executable manifest, compact control index and native recording tool.

Reserved website URLs:

- `https://dunelegacy.com/bench-results/controls/dune-bench/1.0.0/index.json` — byte-identical copy of the compact game index.
- `https://dunelegacy.com/bench-results/controls/dune-bench/1.0.0/records/CELL_ID.json` — one complete native-reference document per cell.
- `https://dunelegacy.com/bench-results/history/20261204/` — the 17 historical envelopes and their preserved relative evidence tree.
- `https://dunelegacy.com/bench-results/archives/20261205/` — retained research, recording requests and old full collections.

These paths define the publication layout, **not an upload or availability claim**. The index's status and each full record distinguish current native references from historical research. Published qualification receipts must name the actual public tag/source and exercised platform/model. A later notes/index commit never relabels the native recording source; old source/collector identities are provenance, not invented reproduction tags.

The compact index has root fields `schema_version`, `suite_id`, `suite_version`, `seat_route`, `status`, `description`, `controls`. `controls` is an array of `{cell_id, outcome, digest, cycle, sha256, url}`. Each `sha256` hashes the exact UTF-8 bytes of the complete sanitized document at `url`, including its trailing newline. Original external native-control, score, log, receipt, source and build digests stay separately identified in that document; they are never relabelled as hashes of sanitized copies.

Fresh complete control records retain root outcome/cycle/digest/cell identity, a `recording` block for native source/binary/data/compiler/preparer identities, the sanitized original collector document in `native_control`, and separately labelled `original_evidence` hashes. `cell` is the input actually recorded; its earlier `expected_control` is input provenance, not an alternative result. The sibling `integrity.json` retains the matched ordinary/observer fixture and original-versus-public hashes.

The suite's `control_reference.path` locates the local compact index, `sha256` pins its bytes and `url` names its reserved website copy. Per-cell outcomes/IDs and tier membership are unchanged by externalizing the full data. New runs still record matched native controls on their own exact build/data; historical references never qualify a different source.

Published provenance uses named evidence roots and relative paths, or `evidence://LABEL/relative/path` when a string is required. Labels do not identify a user or machine. Original absolute locations are omitted entirely, including from provenance; an evidence URI is a locator, not a public download URL. A separately retained transfer inventory distinguishes original-source and sanitized-copy digests and stays outside the public payload.


## Manifest

Top level: `schema_version` (1), `suite_id`, `suite_version` (semantic version), `seat_route` (`observer` in1.0), `description`, `tiers`, `cells`, `control_reference`, `exclusions`, `planned_modes`.

Every cell is explicit, never a Cartesian product expanded differently by different harnesses:

- `id`, `tiers` (array of tier names: `smoke`, `core`, `lite`, `standard`, `full`, `all-against-atreides`, ...).
- `map`: `source` (`generated` or repository-relative authored path), `name`, and, for generated maps, `size`, `seed`, `symmetric`.
- `mode`: `vanilla` or `city`.
- `starting_kit`: base (`medium`, `fortress`, or `authored`), army selector, nominal army budget, city selector. Authored maps retain their authored kit.
- `credits`, `tech`, `fog`, `time_limit_seconds`, `difficulty` (`medium`, `hard`, `brutal`), `house`, `game_seed`, `start_slot` (0 normal, 1 swapped).
- Optional `fighter_difficulty`: QuantBot difficulty commanding the seat's army when it differs from `difficulty`.
- Optional `roster`: every house on an authored map with its `team` and `controller` (`seat`, `ai-player` or `quantbot`, with `difficulty` for AI sides). Exactly one `seat` side, the cell house. Used for several enemy houses, e.g. All against Atreides.
- Optional `game_options`: repository path and SHA-256 of a frozen `[Game Options]` INI applied to the game.
- Optional `loss_on_last_building` (1.7.0 All against Atreides): `true` makes the seat lose as soon as its last building other than walls and parks is destroyed, even with units left. A loss's survival time is then the moment that building fell. Without it, a house stays in the game while it has a building or a fighting unit.
- Optional `concrete_first` (1.8.0 All against Atreides): `true` switches the seat house's Construction Yard Concrete first switch on, so each building the seat plans gets the slabs its footprint lacks planned ahead of it and is placed at full health. Without it a scenario seat plans with the switch off, as every seat before 1.8.0 did.
- `cadence` (`5311` for the legacy core; `cadence-v2` for new cells; `informed-v1` (1.5.0) or `informed-v2` (from 1.6.0) for informed adaptive tiers `all-against-atreides` and `lite`), `expected_control`: evidence id, outcome (`won`, `lost`, `time_limit`) and digest/time when available. Historical outcomes are references, not expectations forced on later game builds.

Major: changes to authority, scoring or protocol incompatible with prior runs. Minor: any changed/added/removed ranked cell, deadline, starting conditions, visibility, seat route, cadence or tier membership. Patch: documentation/schema clarification or implementation fixes that do not change the evaluated game/decision schedule. Results are comparable only within the same `major.minor`, the same tier, seat route and compatible harness conditions; game version/source SHA is a separate comparison axis because game changes can alter outcomes. Legacy published rows remain explicitly pre-release with their original human-seat route and actual game/harness revisions.

## Tiers and run budget

`smoke`: two one-minute setup cells, one per house; no leaderboard score. They test actual orders, native progress and result writing, not strategic victory.

`core`: the existing eight ranked cells unchanged: generated symmetric 64×64 seed7301, vanilla, Medium base, no initial army or city, 3,000 credits, tech9, fog off, 30-minute cap; Hard/Brutal × Harkonnen seed42/Atreides seed43 × both starts. The original 5311 decision schedule is retained.

`standard`: 40 cells, the default ranked tier: core8, eight samples from the other generated map families, sixteen harder-start cells, and eight authored-map samples. The selected roster balances houses and actual physical starts; a numeric swap flag alone does not identify a physical side across houses. The page shows core as the legacy column; complete standard runs provide the broader ranking.

`full`: 144 cells: four generated-map families × Medium/Hard/Brutal × two houses × both starts =48; four harder kits on generated7301 × the same difficulty/house/start roster =48; four admitted authored families × that roster =48. The authored families are Sihaya-Chvrches, Four Quadrants, Tuono-Orac and Canyon. Admission uses detached all-AI physical-start/opening evidence; all canonical controls are re-recorded on the observer route, without the old idle-human handicap. Generated128 has a60-minute cap; harder starts45minutes; authored maps retain their audited45/60-minute caps. City and fog are planned only: the city starting-budget selector is not the mode flag, and the present city/fog seat boundary is not adequate. In 1.1.0, `full` also includes the six All against Atreides cells (150).

`lite` (1.11.0; supersedes 1.9.0 and 1.10.0): eight popular real combat maps selected from metaserver player telemetry (`Habbanya-Penny Revised` 1v1 Medium, `Moshpit with Garbages` 4P FFA Medium, `Ergsun-Fwiffo` 3P FFA Hard, `Ergsun-Prometh` 4P FFA Hard, `Alkozeltser 4` 6P FFA Hard, `Tuono-Orac` 1v1 Brutal, `Sardaukar Base` 5P FFA Brutal, plus `All against Atreides` 1v4 vs four AI Player Hard houses with QuantBot Brutal fighter; no generated random maps or SimCity maps), 45-minute draw cap (`2700` seconds), balanced 4 Harkonnen / 4 Atreides, vanilla, fog off, with `informed-v2`, `loss_on_last_building`, and `concrete_first` enabled. Plays all 8 games sequentially (`stop_on_win: false`, `scoring: "win_rate"`); between each game the same model/engine/effort runs post-game reflection over its visible logs, decision summary, QuantBot log, combat record, losses and native benchmark, carrying a bounded transferable strategy memory into the next map. Ranked by win rate across all 8 games.

`all-against-atreides` (1.5.0 to 1.11.0): the bundled `5P - 128x128 - All against Atreides` custom map, vanilla, with the frozen options `benchmarks/dune-bench/options/all-against-atreides.ini` (no fog of war, full map visibility). The model builds for Atreides (100,000 credits, tech 8) with QuantBot Brutal commanding its army against Harkonnen, Ordos, Fremen and Sardaukar as AI Player Hard (500 credits each, prebuilt bases). Up to 5 sequential rounds (`all-against-atreides-90m-r1..r5`) with a 90-minute draw cap (`5400` seconds), played with the informed seat (`informed-v1` in 1.5.0, `informed-v2` from 1.6.0): a manual and pages generated for the game, per-turn intelligence, an army order (`informed-v1`: whole-army attack/retreat/auto; `informed-v2`: attack only, with the army's combat record every turn and a wake on each ground wave QuantBot launches), a decision journal and same-turn correction of rejected orders (PROTOCOL.md). Between rounds, the same model/engine/effort inspects its prior-round game logs, decision summary, QuantBot log and loss timeline (`informed-v2`: also the combat page) and updates a bounded strategy memory injected into the next round. Stops early on first win (`skipped_after_win`). From 1.7.0 (`loss_on_last_building`) the seat loses as soon as its last building other than walls and parks is destroyed, even with units left, so its survival time ends there. From 1.8.0 (`concrete_first`) the seat's Construction Yards plan the slabs each planned building lacks ahead of it, so its buildings stand at full health. Graded lexicographically: Win (earlier round beats later round, faster win time breaks ties) > Draw (90:00) > Loss (longest survival time) > Reply failure (`0s`). Native benchmark: 1-shot QuantBot Brutal wins in ~32 minutes. Not comparable with 1.4.0 scores; 1.6.0 scores are not comparable with 1.5.0, nor 1.7.0 scores with 1.6.0, nor 1.8.0 scores with 1.7.0.

Observed standard-map calls span roughly17–280 per complete game across models; M4's median is33.5 and an earlier sample cost about USD0.25/game. Planning estimates, not caps or provider quotes: smoke2–12calls/USD0.01–0.15; core140–2,200/USD1–5; standard700–11,300/USD7–40; full2,500–41,000/USD27–135, all M4 dollar estimates scaled from the pre-release evidence. Long maps, correction and different models/harnesses can exceed these ranges. Actual accounted API charges remain measured or null; subscription token-price estimates are not cash charges. Native controls have no model charges.

## Result envelope

One `result.json`, validated against `result.schema.json`, with:

- `schema_version`, `run_id`, `created_at`, `suite` (`id`,`version`,`manifest_sha256`), `tier`, `status`, `run_before_release`, `self_reported`.
- `game`: `version`, `source_sha`, `binary_sha256`, `data_sha256`, platform/build description.
- `integrity`: `seat_route`, control fixture identity; ordinary-native and seat-`none` world digests, expected reference digest when available, match flag; provenance of the trusted source/build. A digest demonstrates matched execution, not cryptographic proof against a dishonest submitter. Unreviewed submissions are self-reported.
- `harness`: `name`, `version`, `repository`, `seat_route`, `engine`, `model_id`, `thinking_effort`, `description` (prompt/tools/memory/playbook), `learns_across_games`, `human_in_the_loop`, and exact configuration digest. `configuration.billing` is `subscription`, `pay_per_use` or `unreported`; it is never inferred from a coding-agent CLI name. Shipped reference harness is `agent-seat-reference`; leaderboard row identity is `(harness, model, effort)` within a declared route, never the model alone.
- `cells`: `cell_id`, outcome and primary time/call/reply/cost metrics from the first resolved game, matching native control, evidence paths/digests, and all attempts with their classification. Provider-reported model IDs are retained where available.
- `pending_cells` and `pending_attempts` preserve unfinished/censored cells and their actual calls/cost/evidence. Partial tiers and smoke are unranked with null win rates.
- Optional `filled_elsewhere`: cells of the tier this run skipped because earlier runs of the same harness/model/effort resolved them (`cell_id`, `run_id`, `outcome`); see gap filling below.
- `summary`: completed/resolved cells, wins/losses/time limits/reply-failed cells, all-attempt calls/costs (including censored unfinished cells), win rate and matched native yardstick. Smoke has no ranking score.

## Scoring and retry

First resolved attempt counts. Native elimination is a win/loss; in a cell with `loss_on_last_building`, the seat also loses as soon as its last building other than walls and parks is destroyed. A simulated deadline without elimination is a draw (stored as `time_limit`) and not a win. A reply failure of any kind (empty completion or malformed/invalid decision) gets exactly one correction/retry. A second failure resolves the cell as `reply_failure` and earns no win. Invalid individual native orders remain visible and do not themselves discard the game. Infrastructure cut-offs/provider overload are not strategic defeats: retain their evidence, report them as censored, and replay the identical cell. Never discard a resolved attempt or keep the best of several. Provider backoff may wait while simulation stays paused; there is no switch to another model. Every model cell has a QuantBot-builds-for-itself yardstick on identical settings/build/data and the same houseless observer route. Controls may be cached only by exact suite cell, binary/data/seat identity; historical human-seat controls do not substitute for current-build observer controls.

## Gap filling and the per-model ledger

The suite grows by adding cells in a new minor version; a cell whose definition (everything except `tiers` and `expected_control`) is unchanged is the same test in every version. `run.py --fill-gaps EARLIER/result.json ...` plays only the tier's cells those runs did not resolve and lists the rest in `filled_elsewhere`. The leaderboard combines all valid runs of one `(harness name, model, effort, seat route)` cell by cell: the earliest first resolved game of each cell counts, and each cell keeps its own game version and native control. A gap-fill run alone is never ranked; the combined ledger is ranked once it covers a whole tier. Each model row drills down to win / loss / draw per map.

## Harness boundary

A third-party harness is a program receiving the supplied visible turn state and returning orders. It may change prompting, tools, planning, memory, standing plans and learning between games; disclose these and game order. Human assistance must be declared and is a separate row. It may not change the binary, assets, suite, starting settings, native seat permissions, simulation pause/advance rules, or read hidden game/enemy state, process memory or private output files. Only owned building/production decisions belong to the builder; QuantBot retains army and harvester command. A third-party tool may inspect its received state and public documentation; exposing the private native transport/evidence to the decision process is forbidden. Fog-on cells require an audited visible-only observation path, not just a flag.

The reference runner reuses `scenarios/harness/agent-seat-loop.py`, `agent_seat.Game`, existing engine adapters and native validation. `--engine command --command ...` is the documented minimal external-harness entry point. Command stdin is one state object with `decision_context`; stdout is JSON containing matching `game_id`, `turn_id`, and `orders`, optionally notes/goals/standing plans and usage/model receipts. There is exactly one format correction, no substitute builder and no hidden scripted decision fallback.

The public core capsule retains5311's wake/decision schedule, reusing current shared native transport/plans/report/API helpers. Its `reply-format-1` patch correctly sends malformed/empty successful custom-command replies through the existing correction/reliability path; new public runs are labelled `5311+reply-format-1`, not byte-identical5311. Historical rows retain their actual original revision.

Submission: pull request to https://github.com/VR48/dunelegacy.com adding the validated result under repository-relative `website/bench-results/submissions/`, with accessible per-game evidence and harness description. The served URL prefix is `https://dunelegacy.com/bench-results/submissions/`, without `website/`. The page labels it self-reported unless independently re-run. No upload credentials are required by the runner.
