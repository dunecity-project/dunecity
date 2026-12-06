# Real-game scenarios

No unit tests.

Configure with `-DDUNECITY_BUILD_TESTS=ON` and build the game once, then run:

```
ctest --test-dir build-int -L scenario -j4 --output-on-failure
```

The whole suite is the `scenario` label. Each check starts a real headless game
or a production-engine simulation; multiplayer starts two native players.
Logs and results are under `build-int/scenario-results/`.
The harness links private entry points against existing production objects;
it does not add hooks to the shipped game or rebuild the engine.
`harness/` also contains the runtime used by the public Dune Bench products.

When a real bug is found, add one small scenario reproducing its failure.
Keep one or two hard outcome assertions, not unit-level implementation checks.
Use committed save/map data only when the scenario needs it.
Register it with label `scenario`, a timeout, and `PROCESSORS 2` if it runs two games.
Run the exact command against the native build before landing it.

Hard cap: **20 scenarios**. Adding one beyond the cap means removing one.
Do not add test tiers, qualification gates, or unit tests.
