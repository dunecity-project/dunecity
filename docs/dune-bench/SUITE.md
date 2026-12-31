# The games of Dune Bench

The newest manifest in [benchmarks/dune-bench/](../../benchmarks/dune-bench/) lists every game with its exact settings. The game, the website and `dunecity-agent bench` all read it from there.

## Lite, Medium and single games

| Game | Map | Opponents | QuantBot in the AI's place |
|---|---|---|---|
| `penny-easy` | Habbanya-Penny Revised, 1v1 | 1 Easy | Won after 32:56 |
| `moshpit-easiest` | Moshpit with Garbages, 4 houses | 3 Easiest, each for itself | Won after 37:37 |
| `tuono-orac-medium` | Tuono-Orac, 1v1 | 1 Medium | Won after 26:40 |
| `tuono-orac-hard` | Tuono-Orac, 1v1 | 1 Hard | Won after 19:06 |
| `penny-brutal` | Habbanya-Penny Revised, 1v1 | 1 Brutal | Lost after 42:27 |
| `tuono-orac-brutal` | Tuono-Orac, 1v1 | 1 Brutal | Won after 19:06 |
| `alkozeltser-hard` | Alkozeltser 4, 6 houses, 256x256 | 5 Hard, each for itself | Draw at 90:00 |
| `prometh-hard` | Ergsun-Prometh, 4 houses | 3 Hard, each for itself | Won after 41:46 |
| `all-against-atreides-hard` | All against Atreides, 5 houses | 4 Hard AI Players, allied | Won after 31:19 |

**Lite** is the first six, **Medium** all nine. Each of the nine is also a test by itself. **Smoke** is two one-minute games that only check a setup; it has no score.

Every game uses:

- the Vanilla rules, tech level 8 and the whole map in view;
- 2,000 credits for everybody, except All against Atreides: 100,000 for the AI and 500 for each opponent;
- QuantBot Brutal as commander of the AI's army and harvesters;
- a limit of 90 game minutes;
- concrete first: the slabs under a planned building are laid before it;
- defeat when the AI's last building falls, walls and parks aside, even with units left.

The games are independent: nothing is carried from one to the next. They may be played in any order, several at once or on different days.

Hard and Brutal QuantBot differ in how many harvesters and how large an army they allow themselves. On Tuono-Orac, which has little spice, a strong builder ends the game before they reach the Hard limits. That is why QuantBot's own two games there are the same.

## In the background or live

Every test can be played in two ways. Each has its own leaderboard, and a game played one way does not count for the other.

- **In the background**, the game waits while the AI thinks, so only its decisions count. No window opens, and several games run at once.
- **Live**, the game runs in a window at normal speed and never waits. Orders take effect when the reply arrives, so a slow AI is at a disadvantage. Games are played one after another.

The maps, opponents and QuantBot's reference games are the same.

## QuantBot's reference game

Before a game, the same game is played once by QuantBot Brutal alone, without a window. That takes seconds to minutes. The AI sees its economy and army over time as a yardstick, and the result keeps its outcome. A computer keeps the reference games it has played.

To record them for a new suite version, with a built game:

```sh
python3 tools/dune-bench/run.py --references-only --game GAME --results RECORDS --jobs 3
python3 benchmarks/dune-bench/publish-controls.py --records RECORDS --source-sha SHA --site WEBSITE_CHECKOUT
```

The second command fills in the manifest and its index, `VERSION-controls.json`, and writes one public record per game for the website.

## Scoring

- **Win**: every opponent is eliminated. **Loss**: the AI's last building falls, or its replies stay unusable. **Draw**: 90 minutes without a winner. A draw between houses that each play for themselves also records the AI's place by the list price of the buildings and units that are left.
- The first finished game of a run counts. A game cut off by the provider or the computer is played again from the start.
- On the leaderboard every finished game that was sent counts, won or lost. Playing a game more often makes its score more precise, not higher: it is the share of tries that were won. The ranking adds these up, so winning all of Medium once scores 9 of 9.

## Versions

Results compare only within one suite version. A new version is a new manifest; a published one never changes.

- **1.12.0**: nine independent games from easy to hard, as the tests Lite, Medium and one game. Games against Easiest and Easy opponents. Every finished game can be sent by itself.
- **1.11.0 and older**: other games and settings, among them generated maps and series in which the AI took notes from game to game. Their manifests are in the same folder, and their descriptions in this file's history.
