# Affected-test planning (shadow only)

`scripts/affected-tests.py` proposes work; it does **not** execute tests, submit jobs,
change the combined gate, authenticate receipts, or grant permission to skip.
Every existing check still runs. Release, package/signing, network and live-channel
requirements are unchanged. FULL means the mandatory candidate/platform scopes,
not the separately labelled research suite.

The starting policy is the 5 December 2026 audit, section 3.1, informed by
[Making CI faster and 95% cheaper](https://vincent.build/openclaw-ci-cost-reduction/).
Its percentages are not a DuneCity savings prediction.

## Commands and inputs

Use immutable base/head SHAs, never a moving branch or an assumed merge base:

```sh
python3 scripts/affected-tests.py plan --base BASE_SHA --head HEAD_SHA \
  --inventory /path/to/exact-head/plan.json > affected-plan.json
python3 scripts/affected-tests.py shadow /path/to/completed-gate --base BASE_SHA
python3 scripts/affected-tests.py shadow /path/to/completed-gate/collected-receipt.json \
  --base BASE_SHA --format json > shadow-report.json
```

`--repo PATH` and `--rules PATH` are global options (before `plan`/`shadow`).
`plan --release` always selects FULL, including a documentation-only release SHA.
`plan --force-full` is the explicit rollback control. These are proposals, not gate
execution switches. Failed planning exits 2 and says to keep the full gate; a
shadow miss exits 1. Successful comparison exits 0, **not** release qualification.

Git supplies a NUL-delimited, rename-aware endpoint diff, retaining additions,
deletions and both rename paths. Rules are case-sensitive `fnmatchcase` patterns
on repository-relative POSIX paths: `*` includes `/`; all matching owners union.
The rules digest, resolved SHAs, path owners and reason codes are recorded. There
are no timestamps, model calls, learned scores or network dependencies in a plan.
The same SHAs, rules and optional inventory produce the same proposal.

The optional inventory is actual CTest JSON with commands/properties, not parsed
CMake source. Release-ready `plan.json` includes `sourceCommit`; a mismatched
source forces FULL. Without it the output contains scopes/groups/labels, not an
assertion of a complete case inventory. With it, changed command owners, fixture
setup/cleanup and declared CTest dependencies are included. Duplicate cases,
missing fixture/dependency owners and mandatory-to-research dependencies force
FULL. An unrecognised reported case is retained, never silently skipped.
Historical unbound CTest listings are interpreted only alongside their receipt's
source; this is diagnostic comparison, not an authenticated producer proof.

## Reviewed rule data

All path ownership lives in **one file**, `scripts/affected-tests.rules.json`.
The planner uses the existing qualification helper to distinguish actual AWS game
registrations from Mini quick checks; no second scheduling convention is installed.

| Input class | Proposed per-change work |
| --- | --- |
| Allowlisted prose/images, README/instructions | Fixed smoke: `qualification_registry_contract`, `headless_parallel_admission`, `source_identity_regression`; documentation review. Never zero. Unknown executable/file types under docs are not prose. |
| Desktop/release notes | Same smoke, existing display-version/release-copy checks and release-note/website validation; no simulations. |
| Known QuantBot/player code and defaults | All AWS headless gameplay, all Mini quick, calibrated `perf_regression`, and all four mandatory QuantBot compatibility games. No aggressive game-by-game narrowing. |
| Agent-seat tests, harnesses and injected seat sources | Real cold preparation plus builder/versus/both observers on the Mac producer, AWS consumers, and Mini quick; not merely Python-unit coverage. |
| Editor/export/scenario family | Ordinary and pinned-revision export, input preservation, save compatibility/roundtrip, map startup, native editor/menu and package/pointer owners. |
| Menu/GUI and pointer fixtures | Actual native package/pointer producer and consumer, menu owners and cold-seat scope. Shared fixture/seal/process helpers conservatively widen to FULL. |
| Known map fixtures | Complete declared map/startup/export consumer groups, not just the changed filename. Other shipped config/assets/mods/saves have unknown readers and widen to FULL. |
| Web runtime | Web package/security and wire/browser compatibility. Website/service/deploy-only inputs select their own checks plus smoke, not game simulation. This is a game-repo planner, not a replacement for the website's own path-filtered CI. |
| CMake/registration/selector, toolchain, workflow, runner, source authentication | FULL, including real configure, semantic actionlint and applicable compiled-platform checks. |
| Shared engine, network/protocol/save, file/INI loaders, shared runtime harness | FULL. Protocol/save constant changes also have a content guard on compiled/build inputs. |
| Unmatched path, unknown deleted/renamed consumers, unsupported Git change, incomplete inventory | FULL with the exact widening reason. Both old and new owners matter. |

Changed tests select their actual command owner where the inventory establishes
it. Unknown native/injected test consumers widen instead of guessing a sibling.
Compiler/Ninja dependency-graph narrowing and cross-SHA pass reuse are **not**
implemented. Shared/unmapped compiled inputs remain FULL; the explicit AI and
editor/menu boundaries are hypotheses under shadow observation, not proven
complete compiler closure. `docs/dune-bench/**` is a known consumed contract and
is deliberately not treated as harmless prose.

### Adding an owner

1. Establish every actual consumer, including raw disk-read assets, generated
   inputs, platforms, fixtures and compiled consumers. Uncertainty stays FULL.
2. Add an ordinary path-pattern row to the rules file, naming existing scopes and
   case groups. Use `reason: explicit-owner` for reviewed runtime/fixture owners.
   Additions are unions; no rule may suppress another owner's FULL fallback.
3. Add one behavioral example asserting the required real consumer and an
   unrelated expensive scope that stays skipped. Add a captured regression diff
   when available. Do not assert rule-file spelling or mirror the implementation.
4. Run only this planner's tests through the queue at priority 10. Selector/rule
   changes themselves select FULL in future gate proposals. Continue full gates.

Example narrow proof command, from a committed leased snapshot:
Set `CONFIGURED_STAGING` to the configured checkout shown by `agent-workspace status`.

```sh
agent-workspace run --project dunecity --owner OWNER --tests --wait -- \
  dunecity-queue submit --local --purpose verification --priority 10 --slots 1 \
  --cwd "$CONFIGURED_STAGING" --tag affected-tests-SHA -- \
  python3 SNAPSHOT/scripts/tests/test_affected_tests.py
```

The managed local lane requires the configured staging `--cwd` and does not accept
`--rev`. The command references the separately committed leased snapshot: record
its full code SHA and keep its code untouched until the terminal result. This
does not execute or modify staging code. Distributed CTest submissions instead
use `--rev`; no new CTest registration is added just to run these Python units.

Follow the accepted job with `dunecity-queue wait JOB` and retain its verbose
result. No CMake/test registration, existing assertion, gate or queue daemon is
changed by this feature.

Observed scoped proof: code `efc59f7f07ec7c1a9bfd2855af3c14ab1aa66efe`,
queue job `20261205T191015-affected-tests-efc59f7f07-937005`, priority 10,
one Mini slot. `wait` completed; the retained job log reports **10 tests, OK**
in 0.247 seconds, including all 14 captured history examples. Review edge
coverage retains inventory-missing cases even in an unaffected scope and reports
failed skipped producer scopes with or without named failure lists. These two
potential false-clean paths were fixed; the retained-receipt table is unchanged.
No gameplay, package build or historical broken binary was executed for this change.

## Executable historical backtests

`scripts/tests/affected-tests-history.json` captures exact NUL name/status diffs,
full parent/head SHAs and independent expected consumers. The test replays those
diffs through the planner; when Git history is present it also reconstructs and
compares each capture to `git diff`. This works in source exports without `.git`.
These are selection backtests: **the old broken game binaries were not rerun**.

Introducing changes were located using path history and `git log -S` for the
actual CTest registrations, not by calling a fix an introduction:

| Historical red | Introducing revisions / replayed fixes | Required selection |
| --- | --- | --- |
| 882 `qualification_registry_contract` | Builder `68d632b3c`, observers `a4088ed82`, versus `764964d1e`; fix `cb4d65100` against `34853f0d3` | Registry guard, real configure/FULL; gameplay consumers remain mandatory. |
| 882 `headless_parallel_admission` | Exclusive editor registration `d189a30ec`; fix `b9091dd32` against `cb4d65100` | Admission guard; changed runner/metadata widens. |
| 882 `save_scenario_export`, `save_pinned_workshop_revision` | Protected installed-map writes `6adccf5b7`; `b9091dd32`, then alias fix `3614b7ee5` against their parents | Both distinct export identities plus `save_scenario_input_preservation`. |
| Mac pointer-fixture export | Fixture variant `d189a30ec`; fix `ff75297eb` against `3614b7ee5` | Real Mac package/pointer scope, not a source-only fixture green. |
| 882 native cold `agent_builder_seat` | Builder/observer/versus introductions above, still present at `ff75297eb`; fix `9a55c24f2` against that parent | Cold Mac scope and all real seat consumers. |
| 883 whole-test cold timeout | `9a55c24f2` moved preparation inside the unchanged whole-test clock; fixture fix `4f41aa41b` against failed-wave `4da46f41b` | Cold setup fixture, builder/versus/observers and FULL metadata boundary. |

The three executable negative controls are:

| Real commit | Kept | Skipped |
| --- | --- | --- |
| Docs `2f16ca219` | Three fixed smoke cases, documentation review | Simulation, perf, Mac package/cold, sanitizer and unrelated platform scopes. |
| Notes `f045e829d` | Smoke, release-copy/version and website validation | Simulation, perf, Mac package/cold and sanitizer. |
| AI `4b5a82515` | All AWS gameplay, Mini quick/perf, four mandatory QuantBot games; declared injected AI fixture owner | Separate Mac package/cold execution, web package and unrelated platform scopes. AWS seat gameplay is still included. |

Other behavior tests cover NUL filenames, adds/deletes/renames, unknown inputs,
fixture/dependency closure, stale inventories, mandatory/research separation,
release/rollback FULL, and a deliberately failing retained JUnit case that must be
reported as a miss (including producer failure before JUnit export).

## Retained-receipt shadow results

Evidence: `outputs/test-burden-20261205/test-selection-shadow/*.json` outside source.
Bases are explicit comparisons, not claims that older green evidence authenticates
a newer SHA. Counts are **executions**, including intentionally repeated cold
platform checks. Summed JUnit case-minutes are **not** elapsed release minutes,
CPU time or billed runner-minutes; omitted package/setup work is not estimated.

| Receipt | Compared base | Actually ran | Would run | Would skip | Available JUnit case-minutes avoided | Actual failed cases | Misses |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 883 `4da46f41be/receipt.json` | 882 `9a55c24f2` | 369 | 369 | 0 | 0.00 | 1 | 0 |
| 883 `a25af13e70-cold-mini/receipt.json` | `4da46f41be` | 5 | 5 | 0 | 0.00 | 0 | 0 |
| 883 `b7b039e9f6/receipt.json` | `a25af13e70` | 375 | 5 | 370 | 339.97 | 0 | 0 |
| 883 `b7b039e9f6/collected-receipt.json` | `a25af13e70` | 375 | 5 | 370 | 339.97 | 0 | 0 |
| 882 `qualification/macos-headless-qualification.json` | 881 `a44788bd0c` | 368 | 368 | 0 | 0.00 | 0 | 0 |

There were **three** matching 883 directories and **four** top-level receipt
JSONs at observation. The raw and collected latest receipts describe the **same
wave**, not two independent validations; never add their savings or count them
twice toward rollout. The cold-recovery directory covers only five cases, not a
new full gate. The latest notes-only comparison retains the three smoke and two
display-version cases; it proposes no game replay. Using the whole 882-to-883
candidate diff instead would widen to FULL. At an actual release SHA, `--release`
always selects FULL regardless of this documentation-only comparison.

No observed real red was missed, so no miss-driven rule widening was needed.
The failed 883 builder execution remains selected by FULL; all earlier named reds
are selected by the executable historical examples. This very small, mostly-FULL
cohort does **not** establish regression recall or authorise skipping. A receipt's
case outcomes also do not prove producer trust, strict cold-cache witnessing,
package completeness or publication readiness.

## Exact conditions before any future per-change skipping

A separate reviewed activation change is required; this feature cannot enable it.
All of these conditions must hold:

1. At least **100 distinct completed staged-change comparisons over 14 days**,
   including at least **30 genuinely narrowed** proposals. Include at least ten
   docs/notes, ten known AI and ten editor/fixture/platform changes, plus real
   deletion/rename/unknown-input examples. Duplicate receipt documents, repeated
   same-input reruns and all-FULL-only cohorts do not satisfy those counts.
2. **Zero misses**, including failed producer scopes without JUnit. Every planned
   full-run outcome must be present; incomplete/skipped/stale evidence cannot
   count as a clean observation. Any miss widens its owner and restarts the
   100-change clean window after the repair.
3. The historical cases above still pass selection backtests, and actual seeded
   failures demonstrate selected consumers really fail for changed runtime-read
   fixtures, defaults, deletions and renames. Planner selection alone is not this
   mutation/behavior proof; those broken historical binaries were not run here.
4. Exact-source platform inventories and complete fixture/dependency ownership
   exist for each narrowed family. Any proposed compiled-header narrowing needs
   actual compiler/Ninja consumer closure; missing platform evidence remains FULL
   for that platform. Before/after ownership is mandatory for removals/renames.
5. The enforcing tool rejects unsupported schemas, changed rule/inventory digests,
   missing owners and planning failures by running FULL, not trusting a prompt.
   Audit reason logs and misses remain visible. CMake/toolchain/workflow/runner,
   shared engine, protocol/save and unknown-consumer boundaries still force FULL.
6. **Release SHAs and named-revision scheduled safety nets always run FULL**;
   research stays separate. Official identity, signing, actual packaged runtime,
   native network/browser interop, trusted qualification authentication and live
   distribution gates remain mandatory. Cross-SHA receipt reuse needs its own
   reviewed equivalence/trust mechanism, not an affected-test label.

Until then, the only operational change is an inspectable counterfactual report.
