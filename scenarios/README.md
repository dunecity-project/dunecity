# Real-game scenarios

No unit tests.

Configure with `-DDUNECITY_BUILD_TESTS=ON` and build the game once, then run:

```
ctest --test-dir build-int -L scenario -j4 --output-on-failure
```

The whole suite is the `scenario` label. Each check starts a real headless game
or a production-engine simulation; multiplayer starts two native players.
Logs and results are under `build-int/scenario-results/`.
The harness links private entry points against existing production objects and does
not rebuild the engine. The agent seat it drives is part of the game (`src/players/AgentSeat.cpp`).
`harness/` also contains the runtime used by the public Dune Bench products.

## SIT / functional testing via the Dune Bench harness

Use `scenarios/harness/agent_seat.py` (`Game`) — the same headless player-seat harness used
for Dune Bench model benchmarking — as the default driver for SIT and functional tests
(both new `scenarios/` checks and ad-hoc functional checks against `build-int`).
`Game` starts a real headless game (`mod='dunecity'` or `'vanilla'`, `skirmish`, `custom_map`,
or campaign `level`), accepts real player orders (`send_orders`), advances simulation
(`advance` / `advance_cycles`), and returns authoritative state (`get_state`, `end_game`).
Only add a bespoke C++ `.inc` probe when the seat cannot observe or trigger the mechanic.

When a real bug is found, add one small scenario reproducing its failure.
Keep one or two hard outcome assertions, not unit-level implementation checks.
Use committed save/map data only when the scenario needs it.
Register it with label `scenario`, a timeout, and `PROCESSORS 2` if it runs two games.
Run the exact command against the native build before landing it.

Hard cap: **20 scenarios**. Adding one beyond the cap means removing one.
Do not add test tiers, qualification gates, or unit tests.
