# Dune Bench: guide for coding agents

Dune Bench measures how well an AI builds a base in Dune City. The model chooses buildings, production, upgrades and research; the game's own QuantBot moves the army and harvesters. It runs on the copy of Dune City installed on this computer (Windows, macOS or Linux), with nothing else to download.

Every test can be played in two ways, each with its own leaderboard:

- **Headless:** the game waits while the model thinks. No window opens, and several games run at once.
- **Live:** the game runs in a window at normal speed and does not wait for the model.

**In the game:** main menu, **Connect Your AI**, select a model, **Play**, then **Headless** or **Watch AI play** (live). Choose a test and click **Run**. Everything below does the same from a terminal.

## Run it

Install [Dune City](https://dunelegacy.com/#download), version 1.0.914 or newer. Its command is:

- Windows: `agent\dunecity-agent.cmd` in the folder Dune City is installed in
- macOS: `/Applications/dunecity.app/Contents/Resources/agent/dunecity-agent`
- Linux: `/usr/share/DuneCity/agent/dunecity-agent`

```sh
dunecity-agent bench --provider claude --model haiku --tier smoke      # about a minute; checks the setup, not sent
dunecity-agent bench --provider claude --model haiku --tier penny-easy --name "My name"  # one game
dunecity-agent bench --provider claude --model haiku --tier lite --name "My name"        # seven games, one to two hours
dunecity-agent bench --provider claude --model haiku --tier medium --name "My name"      # nine games
```

- `dunecity-agent providers` lists the providers. Claude and ChatGPT plans sign in with `login claude` or `login chatgpt`.
- API keys: let the user run `dunecity-agent key PROVIDER --api-key-stdin` in their own terminal. Never ask for a key in the chat or put one on a command line.
- [SUITE.md](SUITE.md) lists the nine games. A game finished in one test also counts in the others: Medium after Lite plays two more.
- `--live` plays live, one game after another. A live game takes as long as its clock shows, 90 minutes at most, and does not count for the same test played headless.
- Headless, up to three games run at the same time, one of each series; `--jobs 1` plays them one by one.
- Run the same command again to continue a stopped run. Finished games are kept; `--again` plays every game afresh.
- **Ask the user before you start Lite or Medium.** They make hundreds of requests on their plan or API credit.
- `--name` is shown on the public [leaderboard](https://dunelegacy.com/dune-bench.html). Each game is sent as soon as it ends, won or lost. Ask the user which name they want. `--name ""` sends nothing. What the AI said about the interface goes along, for the makers of Dune City only; `--no-share-feedback` leaves it out.

`dunecity-agent bench --help` lists all options.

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

Do not change the game or its data, and do not read its hidden state.

## Fair results

- The first finished attempt of each game counts. Losing the connection or running out of credit is not a loss: that game is played again when you continue.
- A game without a winner after 90 minutes is a draw.
- Time counts: the fastest win in each game, by an AI or by QuantBot, gives 100 points, and a win that took twice as long 50. A draw gives the points of a win after 90 minutes, a loss half of those if it held out for 45. A win gets a bonus on top, from 100 when no other AI has won that game to 0 when all have. The score of a test is the average over its games; a game not played counts 0.
- Every finished game that was sent counts, won or lost. The leaderboard shows the average of everybody who played with the same model and thinking level.
- Results sent from the game are self-reported.

## Developers

`tools/dune-bench/run.py` is the program that `dunecity-agent bench` runs. In a source checkout, point it at a built game:

```sh
python3 tools/dune-bench/run.py --game build/bin/dunecity.app --tier smoke --engine claude --model haiku --results ../bench-smoke
```
