# Dune Bench

Dune Bench tests an **AI harness and model together** as the economy/build planner in a real, paused, headless DuneCity skirmish. QuantBot commands both armies and all harvesters. This is not full real-time mouse/keyboard play.

Start with [AGENTS.md](AGENTS.md): one guide for a person or coding agent to clone, build, play smoke, run a tier and submit its result. There are no external game-data downloads: the public repository contains the assets used by the headless runner.

| Tier | Cells | Purpose |
|---|---:|---|
| smoke | 2 | One-minute setup checks; never ranked |
| core | 8 | Legacy ready-base cell settings, on the observer route |
| lite | 8 | Popular 1v1, multi-house FFA, and siege maps (2 Medium, 3 Hard, 2 Brutal + All against Atreides 1v4) with informed-v2 seat and cross-game learning between each game |
| standard | 40 | **Default leaderboard tier**; generated/authored maps and harder starting kits |
| full | 144 | All admitted map families/kits, Medium/Hard/Brutal |
| all-against-atreides | 5 | 5-round informed adaptive 1v4 survival series |

Version1.0 is **vanilla, fog off, houseless observer seats**. Sihaya-Chvrches, Four Quadrants, Tuono-Orac and Canyon passed the frozen 1.0 admission sample. Its limits and the wider 54-map research audit are in [SUITE.md](SUITE.md); that audit informs 1.1, not a silent 1.0 roster change. City and fog are explicitly deferred; [CITY-GAP.md](CITY-GAP.md) is the next-work brief, not implemented support.

Every model cell has a native QuantBot-builds-for-itself yardstick on the same cell, observer route and exact current binary/data. The runner verifies detached ordinary all-AI/observer-seat-none digest equality, records provenance, keeps censored attempts and never replays a resolved cell. Digests are not remote attestation: external submissions remain self-reported until independently rerun.

The game carries only the suite and compact native-reference index. Full controls, research and historical envelopes belong under `website/bench-results/` in the website repository; see [the URL and checksum contract](CONTRACT.md#result-ownership-and-url-contract). Each indexed record names its actual native source/build. An index or reserved URL alone is not a public-download or cross-platform qualification claim.


A row identifies **harness name/version, model and thinking effort**, plus suite version and game source/build. Improving prompts, tools, memory, planning or cross-game learning is welcome when disclosed. Human assistance must be declared. Changing game data, permissions, cells, visibility or simulation timing is not allowed.

- [Protocol and external harness interface](PROTOCOL.md)
- [Cells, fairness evidence, costs and versioning](SUITE.md)
- [Result submission](SUBMITTING.md)
- [Public integration contract](CONTRACT.md)
- [Build details and verification status](BUILD.md)

Core uses the frozen5311 decision schedule; newer cells use cadence-v2; `all-against-atreides` (from 1.6.0) and `lite` (from 1.9.0) use `informed-v2` (cadence-v2 plus the informed seat, see PROTOCOL.md), with `loss_on_last_building` and `concrete_first` enabled. All public reference paths include `reply-format-1`: a reply failure of any kind (empty completion or malformed/invalid decision) gets exactly one correction/retry; a second failure resolves the cell as `reply_failure`. Historical human-seat results retain their actual unpatched revision, `seat_route: human` and `run_before_release=true`; do not silently pool them with canonical observer runs or represent partial standard/full conversions as complete rankings.
