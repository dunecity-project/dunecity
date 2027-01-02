# Files and what the website takes from them

## The suite

`benchmarks/dune-bench/VERSION.json` is one immutable suite: `tools/dune-bench/suite.schema.json` describes it. The newest version is the current one. The game build packs it with the runner, and the in-game screen, `dunecity-agent bench` and the website all read their tests from it.

- `player_tests`: what players can choose, the default first. A test that has a game's name is that game by itself.
- `tiers`: the tests with their number of games and estimated requests.
- `cells`: every game with its map, houses, opponents, credits, seed, time limit and seat settings. `expected_control` is QuantBot's own result there.
- `control_reference`: the index of QuantBot's reference games, `VERSION-controls.json`, with its hash and public address.

A changed game is a new suite version. A published manifest never changes.

## The result

`run.py` writes one `result.json` per test and keeps it up to date after every game; `tools/dune-bench/result.schema.json` describes it. For each finished game it has the outcome (`won`, `lost`, `time_limit` for a draw, `reply_failure`), the game time, the number of requests, the cost if known, QuantBot's result on the same computer, the place in a draw between separate houses, and every attempt.

- The first finished attempt of a game counts. An attempt that was cut off, by the provider, the computer or the player, stays in the list as `infrastructure_failure` and the game is played again.
- `live` is true when the games ran live: at normal speed, without waiting for the AI.
- A game that another test of the same player, model, thinking effort, harness and game version already finished is taken over instead of played again. Headless games and live games are never exchanged.
- `status` is `partial` until every game of the test is finished.

## The leaderboard

`dunecity-agent bench` posts `{"name": ..., "result": ...}` to `https://dunelegacy.com/metaserver/dune-bench.php` after every finished game. The website, https://github.com/VR48/dunelegacy.com, then:

- accepts only the current suite version, by the manifest's SHA-256;
- lists every finished game once, however often it is sent, under the newest player name;
- lists live games on a leaderboard of their own;
- shows one row per model and thinking level, with the average of everybody's tries, and one per player's own program;
- gives each try points for its outcome and time next to QuantBot's in the same place, and ranks every AI that has played all nine games by their average, in which hard games count double or triple ([Scoring](SUITE.md#scoring));
- refuses a win in less than two minutes;
- keeps the player name, model, thinking effort, whether it is a player's own program, whether it was live, the game version, and each game's outcome, time, place, requests, cost and start. Nothing else is stored;
- refuses a result in which every game is a reply failure.

Results are self-reported: nothing proves that they were played as described.

The website imports a new suite with `scripts/import-dune-bench.py`. Merge that before the game release that ships the suite, or its players' results are refused. QuantBot's reference games are public under `https://dunelegacy.com/bench-results/controls/dune-bench/VERSION/`.

## Your own program

An own program (`--engine command`) gets the state of the visible seat and returns orders; [PROTOCOL.md](PROTOCOL.md) has both. It may use any prompting, tools, planning or memory. It may not change the game, its data, the suite or the pause rules, and it may not read hidden game state, process memory or the private output files.
