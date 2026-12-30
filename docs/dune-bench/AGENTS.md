# Dune Bench: guide for coding agents

Dune Bench measures how well an AI builds a base in Dune City. The model chooses buildings, production, upgrades and research; the game's own QuantBot moves the army and harvesters. The game pauses while the model thinks. It runs without a window, on the copy of Dune City installed on this computer: Windows, macOS or Linux, with nothing else to download.

**In the game:** main menu, **Connect Your AI**, select a model, **Dune Bench**, **Run**. Everything below does the same from a terminal.

## Run it

Install [Dune City](https://dunelegacy.com/#download), a version after 1.0.907. Its command is:

- Windows: `agent\dunecity-agent.cmd` in the folder Dune City is installed in
- macOS: `/Applications/dunecity.app/Contents/Resources/agent/dunecity-agent`
- Linux: `/usr/share/DuneCity/agent/dunecity-agent`

```sh
dunecity-agent bench --provider claude --model haiku --tier smoke      # about a minute; checks the setup, not sent
dunecity-agent bench --provider claude --model haiku --name "My name"  # the benchmark: 8 games, a few hours
```

- `dunecity-agent providers` lists the providers. Claude and ChatGPT plans sign in with `login claude` or `login chatgpt`.
- API keys: let the user run `dunecity-agent key PROVIDER --api-key-stdin` in their own terminal. Never ask for a key in the chat or put one on a command line.
- Run the same command again to continue a stopped run. Finished games are never replayed.
- **Ask the user before you start the full benchmark.** It makes hundreds of requests on their plan or API credit.
- `--name` is shown on the public [leaderboard](https://dunelegacy.com/dune-bench.html) when the last game ends. Ask the user which name they want. `--name ""` does not send the result.

`dunecity-agent bench --help` lists the options, such as `--tier standard` for the 40-game test.

## Test your own program

Any program can play: it reads the game state as JSON on standard input and prints its orders as JSON. [PROTOCOL.md](PROTOCOL.md) describes both. This one sets up its Construction Yard, builds a small base and keeps its factories busy:

```python
import json, sys
state = json.load(sys.stdin)
orders = [dict(op='deploy', unit=mcv['id']) for mcv in state.get('mcvs', []) if mcv['can_deploy']]
owned = [building['name'] for building in state.get('buildings', [])]
base = ['Windtrap', 'Refinery', 'Light Fctry', 'Windtrap', 'Heavy Fctry', 'Refinery', 'Windtrap']
missing = [name for index, name in enumerate(base) if owned.count(name) <= base[:index].count(name)]
credits = state.get('economy', {}).get('credits', 0)
for builder in state.get('builders', []):
    offers = [offer for offer in builder['options'] if builder['idle'] and offer['cost'] <= credits]
    sites = {offer['name']: offer for offer in offers if offer.get('sites')}
    choice = next((sites[name] for name in missing if name in sites), None)
    if choice:
        orders.append(dict(op='plan', builder=builder['id'], item=choice['item'], at=choice['sites'][0]))
    elif offers and not any('sites' in offer for offer in builder['options']):
        choice = max(offers, key=lambda offer: offer['cost'])
        orders.append(dict(op='queue', builder=builder['id'], item=choice['item']))
    credits -= choice['cost'] if choice else 0
print(json.dumps(dict(game_id=state.get('game_id'), turn_id=state.get('turn_id'), orders=orders)))
```

```sh
dunecity-agent add --provider command --command "python3 '/path/to/player.py'" --label "My player"
dunecity-agent bench --agent ID   # the ID that add printed
```

Between games it also gets the last game to review (`phase` is `post_game_review`). Answering is optional.

Do not change the game or its data, and do not read its hidden state.

## Fair results

- The first finished attempt of each game counts. Losing the connection or running out of credit is not a loss: that game is played again when you continue.
- A game without a winner at its time limit is a draw.
- Runs sent from the game are self-reported and shown as such.
- Compare only runs of the same suite version and test. [SUITE.md](SUITE.md) lists the games and versions.

## Developers

`tools/dune-bench/run.py` is the program that `dunecity-agent bench` runs. In a source checkout, point it at a built game:

```sh
python3 tools/dune-bench/run.py --game build/bin/dunecity.app --tier smoke --engine claude --model haiku --results ../bench-smoke
```
