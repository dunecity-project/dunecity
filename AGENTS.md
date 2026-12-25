# DuneCity: rules for agents

One page. If a rule is not here or in a code comment, it does not exist.

## How work flows

1. One task, one thread, one source-only worktree: `~/Documents/projects/_worktrees/dunecity/<task>`,
   branched from `integrate/feature-batch`. No build tree of your own. No coordinator, no relay agents.
2. Commit. From staging (`~/Documents/projects/dunecity-feature-batch`) run `python3 scripts/land.py SHA`.
   It merges, builds `build-int`, runs the scenarios and undoes the landing if anything fails.
   A landing that passes is pushed to `main` and `integrate/feature-batch` together: they always
   name the same commit. Delete the task's branch and worktree afterwards.
3. The Air auto-install service picks up every landed commit and installs it on Stefan's Air. It never
   stops a running game. Tell Stefan what to try.
4. Pull requests target `main`. Read the diff, then land it: fetch `pull/N/head`, merge it into your task
   branch with a merge commit (GitHub then marks it merged) and land that. If one was merged on GitHub
   instead, run `python3 scripts/land.py origin/main`.
5. A release is `python3 scripts/ship-release.py --version X.Y.Z` (see `docs/release-operations.md`).
   Only when Stefan asks.

## Tests: scenarios only

- `scenarios/` is the whole test layer: real games run headless, each with one or two hard assertions.
  Hard cap 20. Adding one beyond the cap means removing one.
- No unit tests. Put invariants in the game code as guard clauses and asserts; a tripped assert fails
  whichever scenario hits it.
- Found a real bug? Add one scenario that fails without the fix (a guard rail), then fix it.
- New feature? Write its scenario first if a game can show it. Otherwise Stefan playtests it on the Air.
- For SIT / functional tests, drive real headless games through the Dune Bench harness
  (`scenarios/harness/agent_seat.py`, `Game`: `send_orders`, `advance`, `get_state`, `end_game`)
  instead of writing bespoke C++ probes; only use a C++ `.inc` probe when the seat cannot observe or trigger the mechanic.
- AI and balance experiments are research. Run them outside this repo's release path and never as a gate.

## Build on the Mac mini

```bash
brew install cmake ninja sdl2_mixer sdl2_ttf miniupnpc
agent-workspace stage --project dunecity --owner FRAMEWORK:SESSION:AGENT --wait build   # the one shared build
```

A fresh tree elsewhere: `cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=/opt/homebrew`
(the prefix path is required for miniupnpc). Run `python3 scripts/check-build-deps.py build` after an
incremental build; stale objects once shipped a crash (1.0.588). Other platforms: `BUILD.md`.

## Hard constraints of the game

- The simulation is deterministic and multiplayer runs in lockstep. Never let rendering, wall-clock time,
  thread timing or unordered iteration reach game state.
- Saves from older public releases must load. Changing the save format means bumping its version and
  keeping the old reader.
- Zones are 2x2 tiles. Roads are a tile flag, not structures. Power is one global pool per house.
- New features ship switched on in the game's own rules, never as a separate mod. Experimental AI
  behaviour sits behind an on/off switch.
- Version numbers change only through `scripts/bump-version.sh`; tags are `vX.Y.Z` and must match it.
- `land.py` pushes `main`; do not push it any other way. Do not tag or publish unless Stefan asked. Never commit saves, logs or analysis notes.

## Where things are

- Player config and log: `~/Library/Application Support/Dune City/` (`Dune City.ini`, `Dune City.log`).
- Machine rules (worktrees, the build lock, secrets): `~/.config/agent-workspace/POLICY.md`.
- Dune Bench: `tools/dune-bench/`, `docs/dune-bench/`. Android is Vuk's, outside this flow.
- Code comments that cite `docs/<name>.md` point at research notes removed on 2026-12-06. Read one with
  `git show pre-cut:docs/<name>.md`. Do not restore them; put what matters in the comment itself.
