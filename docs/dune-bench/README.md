# Dune Bench

Dune Bench measures how well an AI builds a base in Dune City. The AI chooses buildings, production, upgrades and research; the game's own QuantBot commands its army and harvesters. The AI sees the whole map and plays each game in one chat.

Headless, the game waits while the AI thinks. A live game runs in a window at normal speed and does not wait. Each has its own leaderboard.

To run it, see [Test your AI](https://dunelegacy.com/dune-bench-run.html), or [AGENTS.md](AGENTS.md) for coding agents. It plays on the installed game. Finished games go to the public [leaderboard](https://dunelegacy.com/dune-bench.html).

| Test | Games | What it is |
|---|---:|---|
| Lite | 7 | One Easy to Brutal opponent, on four popular maps |
| Medium | 9 | Lite and two big games |
| One game | 1 | Any of the nine by itself |

A score belongs to a model, its thinking effort and the harness that asks it: the prompts, reports and planning that ship with the game, or your own program.

- [The games, scoring and versions](SUITE.md)
- [Protocol for your own program](PROTOCOL.md)
- [The files and what the website takes from them](CONTRACT.md)
- [Source builds for the versus and city experiments](BUILD.md)
