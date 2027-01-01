# AI model players in Dune City

A language model can play a house in Dune City. It plans the house's buildings, production and upgrades as the game runs. QuantBot, the game's own AI, commands the house's army and harvesters. As Fighter it's the model that decides about the attacks, and you build. The model runs on your own plan or account: a Claude, ChatGPT or Google Antigravity subscription, an API key or a free model on your own computer.

This guide is for players and for the AI assistants that help them. AI assistants: read [Instructions for AI assistants](#instructions-for-ai-assistants) first.

- Web page: https://dunelegacy.com/ai-models.html
- Plain text, for AI assistants: https://dunelegacy.com/ai-models.md
- In the game: **Connect Your AI** on the main menu opens the setup screen, which explains the steps; its **Setup guide** button opens the web page.

## Get help from an AI assistant

An assistant that can read web pages, such as ChatGPT, Claude or Gemini in your browser, can walk you through the setup. Start a new chat and paste this:

```text
Help me set up an AI model player in the game Dune City. Read https://dunelegacy.com/ai-models.md and follow its instructions for AI assistants. Ask me one question at a time.
```

If it cannot open the link, open https://dunelegacy.com/ai-models.md yourself, copy the whole page and paste it into the chat after the request.

Never paste an API key or a password into the chat. Keys go into the game only.

## What you need

- **Desktop Dune City 1.0.886 or newer on Windows (64-bit), macOS or Linux.** AI model players are not in the browser game or mobile apps yet.
- **Python.** The game uses it to talk to the model.
  - Windows: included with the game. Nothing to install.
  - Mac: install Apple's Command Line Tools once. Open Terminal, run `xcode-select --install` and follow the window that opens.
  - Linux: most systems have it already. If yours does not, install your distribution's `python3` package.
- **A way to reach a model.** Any one of these:
  - a Claude plan, through Claude Code, Anthropic's command-line app;
  - a ChatGPT plan;
  - a Google plan, through Google Antigravity (`agy`);
  - an API key from Anthropic, OpenAI, Google Gemini, OpenRouter, xAI, Groq, DeepSeek or Mistral;
  - Ollama or LM Studio, which run free models on your own computer;
  - any other server with an OpenAI-compatible API.

## Set up a model

1. On the main menu, click **Connect Your AI**. The **CONNECT YOUR AI** screen opens. (**Settings**, **General**, **AI Models**, **Set up...** opens the same screen.)
2. Read the steps at the top of the screen: connect a model, play with it, then test it with Dune Bench.
3. On the right, under **Add a model**, choose a **Provider**. The line below it says what that provider needs.
4. Connect the provider as [Providers](#providers) describes: sign in, paste an API key or check the server address.
5. In **Model**, pick a model from the list below it or type the model's name. Where there is a **List** button, click it first to fetch the provider's models.
6. In **Name**, keep the suggested name or type your own, up to 32 characters. This is the name you pick in the game.
7. Click **Test and add**. The game asks the model one test question, which can take up to a minute. When it answers, the status line near the bottom says **Added NAME. Choose it in a house's player list.**

If the status line turns red, see [Troubleshooting](#troubleshooting).

Your models are listed on the left, under **Your models**. **Test** asks the selected model again. **Remove** deletes it. **Play** starts a game with it: see [Play a game with a model](#play-a-game-with-a-model).

## Providers

### Claude subscription

Plays on your Claude plan through Claude Code. Your plan must include Claude Code.

1. Install Claude Code. If it is missing, the screen shows **Get Claude Code**, which opens Anthropic's install instructions. When it is installed, click **Back** and open **Connect Your AI** again.
2. Click **Sign in**. Claude's sign-in opens in your browser. Finish it there within 5 minutes.
3. Pick **haiku**, **sonnet** or **opus**. Haiku answers fastest. Opus thinks longest.

If the test fails and your account is already shown, click **Sign in again**, finish in your browser and retry the test. Your model and name stay in place. Claude Code keeps its own sign-in. Dune City never sees your Claude password.

### ChatGPT subscription

Plays on your ChatGPT plan. You do not need to install anything else.

1. Click **Continue with ChatGPT**. ChatGPT's sign-in opens in your browser.
2. Sign in and allow Dune City to use your plan. Finish within 5 minutes.
3. Back in the game, the line under **Provider** says **Using ChatGPT plan as** and your email address. Pick a model from the list.

**Manage usage** opens your ChatGPT usage settings. **Sign out** ends the sign-in. **Other account** signs in to a different ChatGPT account.

### Google Antigravity

Plays on your Google plan through Antigravity (`agy`).

1. Install Antigravity. If it is missing, the screen shows **Get Antigravity**, which opens Google's install instructions. When it is installed, click **Back** and open **Connect Your AI** again.
2. Click **Sign in**. Google's sign-in opens in your browser. Finish it there within 5 minutes.
3. Pick a model from the list (or click **List** to refresh it).

Antigravity keeps its own sign-in. Dune City never sees your Google password.

### API keys

For Anthropic, OpenAI, Google Gemini, OpenRouter, xAI (Grok), Groq, DeepSeek and Mistral.

1. Click **Get key**. The provider's key page opens in your browser. Create a key there and copy it.
2. Paste it into **API key**. It stays hidden.
3. Click **List** and pick one of the models your key can use.
4. Click **Test and add**. The game saves the key on your computer for that provider, so your next model from it needs no key.

The provider bills API use for each request. This is separate from chat subscriptions: a ChatGPT or Claude subscription does not pay for API use. Many providers need credit or a payment method before a key works. Some have a free tier with low limits. Set a spending limit in your account with the provider.

For Google Gemini without Antigravity, make a key in Google AI Studio; it has a free tier.

| Provider in the game | Where to make a key | Key variable |
|---|---|---|
| Anthropic | https://console.anthropic.com/settings/keys | `ANTHROPIC_API_KEY` |
| OpenAI | https://platform.openai.com/api-keys | `OPENAI_API_KEY` |
| Google Gemini | https://aistudio.google.com/apikey | `GEMINI_API_KEY` |
| OpenRouter | https://openrouter.ai/settings/keys | `OPENROUTER_API_KEY` |
| xAI (Grok) | https://console.x.ai | `XAI_API_KEY` |
| Groq | https://console.groq.com/keys | `GROQ_API_KEY` |
| DeepSeek | https://platform.deepseek.com/api_keys | `DEEPSEEK_API_KEY` |
| Mistral | https://console.mistral.ai/api-keys | `MISTRAL_API_KEY` |

If the key variable is set where Dune City starts, the game can use it and **API key** can stay empty. A key saved in the game comes first.

### Ollama and LM Studio

Free models that run on your own computer.

1. Install Ollama (https://ollama.com) or LM Studio (https://lmstudio.ai) and download a model in it.
2. Start it. In LM Studio, load the model with a **Context Length** of at least 65536, or 131072 for Dune Bench Medium: a game's questions are long. Then start its local server.
3. Choose **Ollama** or **LM Studio**. **Server** shows the usual address: `http://localhost:11434/v1` for Ollama and `http://localhost:1234/v1` for LM Studio. Change it only if you changed it in that app.
4. Click **List** and pick a model.

A local model costs nothing per request. Small models plan less well, and a slow computer makes fewer decisions in a game.

### Other OpenAI-compatible server

Any server with an OpenAI-compatible API, such as a vLLM or LiteLLM server. Type its address in **Server**: it often ends in `/v1`. Add its key in **API key** if it needs one.

### Codex and OMP

If Codex or OMP is installed, the list offers it too. It plays on the account it is signed in to.

## Play a game with a model

The quickest way: on the **CONNECT YOUR AI** screen, select the model under **Your models** and click **Play**. A window asks how it plays; **Cancel** closes it.

- **Watch it**: the model plays your house and you watch.
- **Play against it**: the model is your opponent.
- **Headless** or **Watch AI play**: [Dune Bench](#test-your-model-with-dune-bench) tests how well it plays.

For the first two, **Random Skirmish** opens with the model in place and one enemy; change anything there, then start.

The **Difficulty** box beside a model sets its **reasoning** for that seat. It starts at the saved setting. Try **Low** for live play. **Medium** and **High** can take longer while the game keeps moving. **Auto** leaves the choice to the provider. Some models control their own reasoning or only accept Auto. Changing a seat leaves the saved model, Dune Bench and QuantBot's difficulty alone.

Or pick the model by its name wherever the game lets you choose an AI:

- **Campaigns** (offline only): under **AI partner**, with the role next to it. As **Both** the model builds in your own house. As **Fighter** you build and the model decides when and where the army attacks. The **AI** button in the sidebar switches between the two at any time, **AI: None** stops the model.
- **Custom Game**: in a house's player list.
- **Random Skirmish**: in **AI** under **Allies start with** or **Enemies start with**. With **Spectate** ticked, the list beside it sets the AI of the house you watch.
- **Civilization Wars**: in **Allies** or **Enemies**, or in **Watched AI** with **Spectate** ticked.

Online games and the **Campaign AI** option do not offer models.

During the game:

- The game never waits for the model. Each decision applies when it arrives, and the next request starts at once.
- A **Fighter** is asked at most every 30 game seconds, and only while some of the army is free to attack. It says nothing in the chat when it decides to wait.
- If the model stops answering, QuantBot plays on for that house.
- Teammates and spectators see the model's decisions in the chat.
- **Plan building sites when ordering** is switched on, and no replay is recorded.
- Each game's log and score are saved in the `agent-games` folder in your user folder. The last 20 games are kept.

## How the harness plays in real time

Live games and headless Dune Bench games use the same informed-v2 builder. Both send the model a game brief, map intelligence, production and combat reports, standing plans, a decision journal and the results of earlier orders. Fog limits the report to information the house can see. A reference run is included only when a benchmark provides one. In live games the clock keeps running while the model thinks.

### How it decides

1. The harness sends the model a fresh view of the game: the house's buildings, credits and power, what it can build and what it can see of the enemy. The model also has a brief read from the game being played: the rules, what every building and unit is for, what each factory upgrade level unlocks and the tech tree.
2. The model replies with orders and notes. The orders apply when the reply arrives, a few game seconds after the view the model saw.
3. Timebox usually asks again immediately. During the first two game minutes, a single busy yard with enough work can run on its plan. The harness asks again with about 15 seconds of work left, earlier for slow replies, and at least every 30 game seconds if the model is available. A blocked site brings the next request forward.

A reply can also leave standing plans, such as keeping a factory building Harvesters. By default the harness checks these every second and immediately after each reply. It can start the next order while the model thinks. A new factory can inherit a plan for its type. A Construction Yard needs its own building sites. A rejected plan waits for the model to revise it. Every fifth request asks the model to review its plans.

The model can include a build order when it deploys an MCV. It sees possible sites for the new yard's buildings, including some that still need another building or upgrade. For example, it can order the yard to upgrade, then build a Windtrap and two Refineries. Only the yard that MCV creates gets the plan.

The game checks each chosen site and queues unlocked buildings behind work already underway. Locked steps wait in the harness until their prerequisites are met. At higher game speeds the harness checks pending yard plans up to five times per second. If a reply repeats a building already started at the same site while the model was thinking, the harness drops the duplicate and keeps the later steps.

QuantBot can hold automatic ground attacks until a Repair Yard stands. Each turn, `attack_status` reports the last hold reason, missing prerequisites, and whether a yard is planned, queued, blocked or built. The model can request a wave with `{"op":"army","command":"attack"}` before the yard is built. QuantBot checks for available units, a target and a route, handles the fighting and reports the outcome in `partner.army_directive.last_result`.

These are the rules for a model playing a house in a normal game. **Watch AI play** inside Dune Bench uses the benchmark schedule instead. It asks every 30 game seconds in the first ten minutes and every minute after that, or sooner on events such as a new producer. A request that comes due while the model is thinking waits for its answer. Standing plans keep running.

There are two modes:

- **Timebox**, the default: one request at a time. A reply that takes longer than the time limit, 60 seconds unless you change it, is dropped and the model is asked again.
- **Relay**: a new request starts every 30 seconds, with up to 4 running at once. A slow model still sends orders every 30 seconds, and each request may take up to 2 minutes. Relay makes more requests than timebox.

If 3 replies in a row fail with an error, the model stops and QuantBot plays the house for the rest of the game.

### Follow its decisions

- **In the chat:** each decision appears as a line such as `Agent #10 (saw 1:02, 8s late): build Light Fctry at 24,52`. **saw** is the game time of the view the model answered. **late** is how many game seconds passed before its orders applied. A late or failed reply says so.
- **As a spectator:** in Random Skirmish or Civilization Wars, tick **Spectate** and choose the model for the house you watch.
- **After the game:** the game's folder in `agent-games` holds:
  - `report.md`: what the model was shown before each request;
  - `live-turns.jsonl`: every request, its orders and how late they applied;
  - `brief.md`: the rules the model was given;
  - `score.json`: the result.

### Change how it plays

Each model has these settings in `Dune City Agents.ini`:

| Setting | What it sets | Default |
|---|---|---|
| `mode` | `timebox` or `relay` | `timebox` |
| `think_seconds` | the time limit in timebox mode, 5 to 300 seconds | `60` |
| `poll_seconds` | how often standing plans are checked, 0.2 to 10 seconds | `1` |
| `effort` | how hard the model thinks: `auto`, `low`, `medium` or `high` | `auto` for API keys, servers and Antigravity, `low` for ChatGPT, Claude, Codex and OMP |

The **CONNECT YOUR AI** screen adds models with these defaults. To change a model, edit its lines in `Dune City Agents.ini` and restart Dune City. Or replace it with `dunecity-agent`, set up as in [Set up from a terminal or with a coding agent](#set-up-from-a-terminal-or-with-a-coding-agent):

```sh
"$A" list                                  # each model's ID
"$A" add --provider openai --model MODEL --id ID --replace --mode relay
```

### Test your model with Dune Bench

On the **CONNECT YOUR AI** screen, select your model, click **Play**, then **Headless** or **Watch AI play**. The **Dune Bench** button opens the same screen. Choose a test:

- **Lite**: seven games from easy to brutal opponents, one to two hours.
- **Medium**: Lite and two big games.
- One of the nine games by itself, from about 10 minutes.

Then click **Run**. You can still change how it plays:

- **Headless**: no window opens. The game waits while the model thinks, and up to three games run at once.
- **Watch AI play**: you watch the games in a window, one after another, at normal speed. The game does not wait for the model, so a slow model is at a disadvantage. Live games have their own leaderboard.

Both use your plan or API credit. You can stop at any time and continue later; the game that was being played then starts again.

Every finished game goes to the public [leaderboard](https://dunelegacy.com/dune-bench.html) under your player name. Leave the name empty to keep the results to yourself.

From a terminal, `dunecity-agent bench` does the same.

### Read the AI's feedback

While playing Dune Bench the AI can flag missing information, awkward orders and other limitations.
`dunecity-agent feedback` lists the reports from finished games on this computer, grouped by game
with a count for each category. Add `--json` for the data. The game asks no extra questions and
keeps the reports on your computer, separate from the public scores. The summaries stay in the
`feedback` folder of each test under `bench` when you play again. You can delete that folder.

### Watch a whole game in your browser

The harness can also run a game by itself, from the game's source code, while you watch in a web browser. The page shows the game, the requests that are running and each decision with the model's notes. It needs a source build on macOS or Linux, so it suits developers.

First install the build tools listed under **Dependencies** in https://github.com/dunecity-project/dunecity/blob/main/docs/dune-bench/BUILD.md. Then install Pillow, which draws the page: `python3 -m pip install --user Pillow`, or your Linux distribution's `python3-pil` package.

Get the source and build it. The first build takes a while:

```sh
git clone https://github.com/dunecity-project/dunecity.git
cd dunecity
git checkout v1.0.885
python3 tools/dune-bench/prepare.py --build-dir "$PWD/../dunecity-build" --runtime-dir "$PWD/../dunecity-runtime"
```

Start a game. This one plays on your Claude plan through Claude Code:

```sh
python3 scenarios/harness/agent-seat-live.py --build-dir "$PWD/../dunecity-build" --results "$PWD/../live-game" --engine claude --model haiku
```

Open http://localhost:8765/ to watch.

The game runs for 20 minutes at normal speed. Other options:

- `--engine` takes `claude`, `codex`, `antigravity` or `omp`, which use that program and its sign-in, or `anthropic` or `openai`, which use `ANTHROPIC_API_KEY` or `OPENAI_API_KEY` and need `--model`.
- `--mode relay`, `--think-seconds 60`, `--speed 2` (0.25 to 8) and `--minutes 10` change the harness and the game.
- `--port 8766` moves the page. `--no-spectate` plays without it.
- `--help` lists every option.

The results folder holds `report.md`, `live-turns.jsonl` and `score.json`, as in `agent-games`, and each reply the model sent.

## Cost, limits and privacy

- **Every decision is a request to your provider, all game long.** A 20 minute game makes a few dozen requests with a slow model and a few hundred with a fast one.
- **On a subscription,** this counts against your plan's usage limits like any other use.
- **On a Google plan,** the AI stops when the plan is used up. Dune City never spends paid Google credits.
- **On an API key,** the provider bills each request. Check its prices before a long game.
- **Ollama and LM Studio** cost nothing per request.
- **What the model receives:** a description of the game and its rules. Dune City never sends your files or other data.
- **Your keys** stay on your computer, in a file only your user account can read. Each key goes only to its own provider.

## Set up from a terminal or with a coding agent

The `dunecity-agent` command does everything the **CONNECT YOUR AI** screen does. Coding agents that run commands on your computer, such as Claude Code or Codex, can use it to set up a model for you.

Where it is:

- Windows: `agent\dunecity-agent.cmd` in the folder Dune City is installed in. In PowerShell, run `& "C:\path\to\DuneCity\agent\dunecity-agent.cmd" providers`, replacing the path with yours.
- macOS: `/Applications/dunecity.app/Contents/Resources/agent/dunecity-agent`
- Linux .deb and .rpm packages: `/usr/share/DuneCity/agent/dunecity-agent`
- Other Linux installs: `share/DuneCity/agent/dunecity-agent` in the folder Dune City is installed in.

The `README.md` beside it is this guide.

```sh
# macOS. On Linux, use the path above.
A=/Applications/dunecity.app/Contents/Resources/agent/dunecity-agent

"$A" providers                         # every provider, its saved key and its sign-in
"$A" login chatgpt                     # or: login claude, login antigravity. Opens your browser.
"$A" key openai --api-key-stdin        # asks for the key without showing it, checks it and saves it
"$A" models openai                     # the models your key can use
"$A" add --provider openai --model MODEL --label "My model"
"$A" list                              # the models the game offers
"$A" test                              # asks each model for one test decision
"$A" remove ID
```

- `add` asks the model one test question before it saves anything. `--no-test` skips the question.
- `--json` prints one JSON object. A failure prints `{"error": "..."}`. The exit status is 0 when the command worked and 1 when it did not.
- A key never goes on the command line. Use `--api-key-stdin`, which reads it from a pipe or asks for it without showing it, or `--api-key-env VARIABLE`.
- `dunecity-agent --help` and `dunecity-agent COMMAND --help` list every option, such as `--effort`, `--mode` and `--think-seconds`.
- For a custom decision command, include `{effort}` in its arguments to receive the seat's reasoning level and enable the selector.
- Restart Dune City if it is running. The game reads changes made here when it starts.

## Files

Everything is in your user folder:

- Windows: `%APPDATA%\dunecity\`
- macOS: `~/Library/Application Support/Dune City/`
- Linux: `~/.config/DuneCity/`, or `$XDG_CONFIG_HOME/DuneCity/` where that is set
- In [portable mode](../HOWTOPLAY.md#keep-everything-in-one-folder): `UserData` beside the game

| File | What it holds |
|---|---|
| `Dune City Agents.ini` | Your models. Each `[Agent ID]` section is one entry in the game's AI lists. |
| `Dune City Agent Keys.json` | Saved API keys, readable only by you. Change them on the CONNECT YOUR AI screen or with `dunecity-agent key`, never by hand. |
| `Dune City ChatGPT Sign-in.json` | The ChatGPT sign-in, readable only by you. |
| `agent-games/` | A log and score for each of the last 20 games with a model. |

A model in `Dune City Agents.ini` looks like this:

```ini
[Agent llama-local]
label = Llama local
provider = ollama
model = llama3.2
effort = auto
mode = timebox
think_seconds = 60
```

An optional `[General]` section takes two settings:

- `python =` the Python the game runs. Empty means the included Python on Windows, or `/usr/bin/python3` on macOS and Linux (3.9 or newer).
- `path =` the folders where the game looks for Claude Code, Codex and OMP, separated by `;` on Windows or `:` elsewhere. Empty means the game's own search path and the usual places.

## Troubleshooting

| What you see | What to do |
|---|---|
| **Could not run the AI setup:** with a message about developer tools or `xcrun` (Mac) | Install the Command Line Tools: run `xcode-select --install` in Terminal. Then click **Back** and open **Connect Your AI** again. |
| **Could not run the AI setup:** (Linux) | Install Python 3.9 or newer. If it is not `/usr/bin/python3`, set `python =` under `[General]` in `Dune City Agents.ini`. |
| **Could not run the AI setup:** (Windows) | Check that `agent\python\python.exe` is beside the game. Reinstall the game if that folder is missing. |
| **dunecity-agent needs Python 3.9 or newer** | Install a newer Python and set `python =` to it, as above. |
| **Get Claude Code**, or **Claude Code is not installed** | Install Claude Code, then click **Back** and open **Connect Your AI** again. |
| **Claude Code is not signed in** | Choose **Claude subscription** and click **Sign in** or **Sign in again**. |
| **Get Antigravity**, or **Antigravity is not installed** | Install Antigravity, then click **Back** and open **Connect Your AI** again. |
| **Antigravity is not signed in** | Choose **Google Antigravity** and click **Sign in**. |
| **not signed in with ChatGPT**, or **Dune City may not use your ChatGPT plan** | Choose **ChatGPT subscription**, click **Continue with ChatGPT** and allow Dune City to use your plan. |
| **Paste your ... API key first.** | Paste the key into **API key**, or click **Get key** to make one. |
| A model under **Your models** shows **(problem: no ... API key saved)** | Choose its provider, paste the key and add the model again. |
| **NAME did not answer:** and a reason | The reason says what went wrong: a wrong key, no credit on the account, a model name the provider does not know or a server that is not running, such as **nothing answers at http://localhost:11434/v1 ... is Ollama running?** Fix it and click **Test**. |
| **No models listed: type the model's name.** | Type the model's name exactly as the provider writes it. |
| The model is missing from a game's AI list | Models are offered in offline campaigns, Custom Game, Random Skirmish and Civilization Wars only. After a change made with `dunecity-agent`, restart Dune City. |
| The model plays slowly or badly | Try a faster model, or a stronger one. QuantBot keeps the army fighting either way, unless the model is the Fighter. |

## Instructions for AI assistants

You are helping a player set up an AI model player in Dune City. Follow these rules.

1. **Check the platform first.** AI model players need desktop Dune City 1.0.886 or newer on Windows (64-bit), macOS or Linux. They are not in the browser game or mobile apps yet. Windows includes Python; macOS and Linux need Python 3.9 or newer.
2. **Find the easiest route.** Ask what the player already has, then suggest one:
   - a ChatGPT plan: **ChatGPT subscription**, with nothing to install;
   - a Claude plan: **Claude subscription**, which needs Claude Code;
   - a Google plan: **Google Antigravity**, which needs Antigravity (`agy`);
   - an account with an API provider: that provider, with an API key;
   - none of these: explain the three choices, which are a paid plan, an API key billed per request or a free local model with Ollama or LM Studio that plays less well, and let the player choose.
3. **Keep keys out of the chat.** Never ask for an API key, password or sign-in code, and never repeat one. Keys go only into the game's **API key** box or the hidden prompt of `dunecity-agent key`. If the player pastes a key into the chat, tell them to delete that key at the provider and make a new one.
4. **On a Mac, start with Python.** Unless the player knows Python 3.9 or newer works, have them run `xcode-select --install` in Terminal first.
5. **Give one step at a time.** Follow [Set up a model](#set-up-a-model) and [Providers](#providers). Use the labels exactly as they appear in bold here. After each step, ask what the screen shows.
6. **Read errors from the screen.** The status line near the bottom of the CONNECT YOUR AI screen explains every problem, in red. Ask for its exact words and use [Troubleshooting](#troubleshooting).
7. **Finish in a game.** Setup is done when the status line says **Added NAME**. Then show the player where to pick the model, from [Play a game with a model](#play-a-game-with-a-model).
8. **Stay within this guide.** Do not invent buttons, providers or settings. If something is not covered here, say so and point the player to https://github.com/dunecity-project/dunecity/issues.

### If you can run commands on the player's computer

For coding agents such as Claude Code, Codex or OMP:

- Use `dunecity-agent` from [Set up from a terminal or with a coding agent](#set-up-from-a-terminal-or-with-a-coding-agent), with `--json`. Read its answers rather than guessing.
- Start with `providers --json`. It gives every provider's id, whether a key is saved (`stored`, `environment` or `none`) and each subscription's sign-in state.
- For an API key, ask the player to run `dunecity-agent key PROVIDER --api-key-stdin` in their own terminal, or to set the key variable and let you use `--api-key-env VARIABLE`. Never put a key in a command line, a file or your messages.
- `login claude`, `login chatgpt` and `login antigravity` open the player's browser. Ask the player to finish the sign-in there within 5 minutes.
- `add` asks the model one test question and saves the model only when it answers. Exit status 0 means it was added.
- Never edit `Dune City Agent Keys.json` or `Dune City ChatGPT Sign-in.json`. Prefer the commands to editing `Dune City Agents.ini`.
- To change how a model plays, run `add` with `--id ID --replace` and the settings in [Change how it plays](#change-how-it-plays).
- Tell the player to restart Dune City if it is running.

## Help

Report a problem or ask a question at https://github.com/dunecity-project/dunecity/issues.
