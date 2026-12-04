# Dune Bench

Dune Bench tests an **AI harness and model together** as the economy/build planner in a real, paused, headless DuneCity skirmish. QuantBot commands both armies and all harvesters. This is not full real-time mouse/keyboard play.

Start with [AGENTS.md](AGENTS.md): one guide for a person or coding agent to clone, build, play smoke, run a tier and submit its result. There are no external game-data downloads: the public repository contains the assets used by the headless runner.

| Tier | Cells | Purpose |
|---|---:|---|
| smoke | 2 | One-minute setup checks; never ranked |
| core | 8 | Unchanged legacy ready-base ladder |
| standard | 32 | **Default leaderboard tier**; maps and harder starting kits |
| full | 96 | All admitted generated maps/kits, Medium/Hard/Brutal |

Version1.0 is **vanilla, fog off**. No authored map is quietly treated as fair: admission evidence and position/controlled-side diagnostics are in [SUITE.md](SUITE.md). City and fog are explicitly deferred; [CITY-GAP.md](CITY-GAP.md) is the next-work brief, not implemented support.

Every model cell has a native QuantBot-builds-for-itself yardstick on the same cell and exact current binary/data. The runner verifies native/seat-none digest equality, records provenance, keeps censored attempts and never replays a resolved cell. Digests are not remote attestation: external submissions remain self-reported until independently rerun.

A row identifies **harness name/version, model and thinking effort**, plus suite version and game source/build. Improving prompts, tools, memory, planning or cross-game learning is welcome when disclosed. Human assistance must be declared. Changing game data, permissions, cells, visibility or simulation timing is not allowed.

- [Protocol and external harness interface](PROTOCOL.md)
- [Cells, fairness evidence, costs and versioning](SUITE.md)
- [Result submission](SUBMITTING.md)
- [Public integration contract](CONTRACT.md)
- [Build details and verification status](BUILD.md)

Core uses the frozen5311 decision schedule; newer cells use cadence-v2. Both public reference paths include the small `reply-format-1` correctness patch: malformed/empty successful command output gets one correction and then costs the cell. Historical5311 results remain labelled with their actual unpatched revision and `run_before_release=true`; they are not represented as new standard/full runs.
