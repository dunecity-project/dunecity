# The games of Dune Bench

The newest manifest in [benchmarks/dune-bench/](../../benchmarks/dune-bench/) lists every game with its exact settings. The game, the website and `dunecity-agent bench` all read it from there.

## The nine games

| Game | Map | Opponents | QuantBot in the AI's place |
|---|---|---|---|
| `penny-easy` | Habbanya-Penny Revised, 1v1 | 1 Easy | Won after 28:29 |
| `penny-medium` | Habbanya-Penny Revised, 1v1 | 1 Medium | Won after 28:44 |
| `penny-hard` | Habbanya-Penny Revised, 1v1 | 1 Hard | Won after 30:42 |
| `penny-brutal` | Habbanya-Penny Revised, 1v1 | 1 Brutal | Won after 32:11 |
| `bottleneck-brutal` | Bottle Neck, 1v1, 64x64 | 1 Brutal | Won after 24:08 |
| `ferryman-brutal` | Sihaya-Ferryman, 1v1 | 1 Brutal | Won after 42:58 |
| `tuono-orac-brutal` | Tuono-Orac, 1v1 | 1 Brutal | Won after 23:03 |
| `sardaukar-outpost-brutal` | The Sardaukar Outpost, 2 houses, 4 starting places | 1 Brutal | Won after 54:23 |
| `all-against-atreides-hard` | All against Atreides, 5 houses | 4 Hard AI Players, allied | Won after 27:40 |

**All** plays the nine games and gives one score. Each of the nine can also be played by itself. **Smoke** is two one-minute games that only check a setup; it has no score.

Every game uses:

- the Vanilla rules, tech level 8 and the whole map in view;
- one chat with the AI from start to end: the first message holds the rules and a complete report, each later one what has changed since;
- 2,000 credits for everybody, except All against Atreides: 100,000 for the AI and 500 for each opponent;
- QuantBot Brutal as commander of the AI's army and harvesters;
- a limit of 90 game minutes;
- concrete first: the slabs under a planned building are laid before it;
- defeat when the AI's last building falls, walls and parks aside, even with units left.

On The Sardaukar Outpost, a fortress that nobody plays crosses the map from side to side and from top to bottom, with 552 Rocket Turrets. It lies between the two houses, fires at both and does not have to be destroyed.

After a game the AI writes short notes for its next one. All nine are played in series, and each game of a series starts with the notes written after the game before:

1. Habbanya-Penny Revised against Easy, Medium, Hard and Brutal;
2. Bottle Neck, Sihaya-Ferryman and Tuono-Orac;
3. The Sardaukar Outpost and All against Atreides.

Nothing is carried from one series to another, so every AI has learned from the same games before each of them, whether the series are played side by side or one after the other. A game played by itself starts without notes.

## Headless or live

Every test can be played in two ways. Each has its own leaderboard, and a game played one way does not count for the other.

- **Headless**, the game waits while the AI thinks, so only its decisions count. No window opens, and several games run at once.
- **Live** (**Watch AI play** in the game), the game runs in a window at normal speed and never waits. Orders take effect when the reply arrives, so a slow AI is at a disadvantage. Games are played one after another.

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

The score is the sum of the points from all nine games and depends only on the AI's own games. Every game gives points for how it ended and for its game time:

- **Win**: every opponent is eliminated. 100, 200 or 500 points, by the table below, plus up to 50 for speed: 25 × QuantBot's time in the same place ÷ own time. So a win as fast as QuantBot's gets 25 of those, and one in half its time or less all 50.
- **Draw**: 90 minutes without a winner. 25 points. A draw between houses that each play for themselves also records the AI's place by the list price of the buildings and units that are left.
- **Loss**: the AI's last building falls, or its replies stay unusable. 25 points × minutes held out ÷ 90.

The fewer AIs win a game, the more a win gives:

| Win | Games |
|---|---|
| 100 | Habbanya-Penny Revised against Easy and against Medium, Bottle Neck |
| 200 | Habbanya-Penny Revised against Hard and against Brutal, Sihaya-Ferryman |
| 500 | Tuono-Orac, The Sardaukar Outpost, All against Atreides |

By 2 January 2027 about three in four AIs had won the games of the first row, two in five those of the second and one in seven those of the third, so a win that is five times as rare gives five times as much. These points stay until the games change. An AI gets a rank once it has played all nine games, and AIs with the same score share a rank. QuantBot, which wins them all, scores 2,625; the most possible is 2,850. In three games of older versions it did not win; there, 45 minutes stand in for its time.

The website works the score out from each game's outcome and time whenever the leaderboard is opened, so a result file holds none. The points for a win are in its `website/js/dune-bench.js`, and which games they go to is in `scripts/import-dune-bench.py`, which refuses a game that has none.

- The first finished game of a run counts. A game cut off by the provider or the computer is played again from the start.
- On the leaderboard every finished game that was sent counts, won or lost. An AI is a model at one thinking level, and everybody who plays with it adds to the same row: a game gives the average of all tries. Playing more often makes a score more precise, not higher. A player's own program has its own row.

## Versions

Results compare only within one suite version. A new version is a new manifest; a published one never changes.

- **1.17.0**: the AI takes notes from game to game again, now within each series. 1.11.0 was the last version with notes. After every game it is also asked what this interface should do better. The tests Lite and Medium are gone: all nine games are one test with one score. They are those of 1.16.0, but its results were played without notes and do not count here.
- **1.16.0**: one chat for the whole game. Until now every question was a new chat, in which the AI got everything again and knew nothing of its earlier answers but its notes, plans and journal. The nine games are those of 1.15.0, but its results were played the old way and do not count here.
- **1.15.0**: a seventh game in Lite, on a small map. New: Bottle Neck (64x64) against Brutal. Out: Alkozeltser against three allied Medium opponents. The other eight games are unchanged and keep their results. From game 1.0.913 on, the reports tell the AI more about its Carryalls, its attacks and the plans it can still change; results from before that were played without it.
- **1.14.0**: one Easy duel instead of two, and four Brutal games on four maps. New: Habbanya-Penny against Medium and Hard, Tuono-Orac and Sihaya-Ferryman against Brutal, Alkozeltser against three allied Medium opponents. Out: Sihaya-Chvrches, Tuono-Orac against Medium and Hard, Sihaya-Ferryman against Medium, and Alkozeltser against five Easy opponents. The other four games are unchanged.
- **1.13.0**: the maps people play most, against the QuantBot of game 1.0.910, which is stronger from Medium up. New: Sihaya-Chvrches, Sihaya-Ferryman and The Sardaukar Outpost; Alkozeltser against five allied Easy opponents. Out: Moshpit, Ergsun-Prometh and Tuono-Orac against Brutal.
- **1.12.0**: nine independent games from easy to hard, as the tests Lite, Medium and one game. Games against Easiest and Easy opponents. Every finished game can be sent by itself.
- **1.11.0 and older**: other games and settings, among them generated maps and series in which the AI took notes from game to game. Their manifests are in the same folder, and their descriptions in this file's history.
