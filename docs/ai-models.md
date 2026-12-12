# AI model players in Dune City

A language model can play a house in Dune City. It plans the house's buildings, production and research as the game runs. QuantBot, the game's own AI, commands the house's army and harvesters. The model runs on your own plan or account: a Claude or ChatGPT subscription, an API key or a free model on your own computer.

This guide is for players and for the AI assistants that help them. AI assistants: read [Instructions for AI assistants](#instructions-for-ai-assistants) first.

- Web page: https://dunelegacy.com/ai-models.html
- Plain text, for AI assistants: https://dunelegacy.com/ai-models.md
- In the game: **Setup guide** on the **AI MODELS** screen opens the web page.

## Get help from an AI assistant

An assistant that can read web pages, such as ChatGPT, Claude or Gemini in your browser, can walk you through the setup. Start a new chat and paste this:

```text
Help me set up an AI model player in the game Dune City. Read https://dunelegacy.com/ai-models.md and follow its instructions for AI assistants. Ask me one question at a time.
```

If it cannot open the link, open https://dunelegacy.com/ai-models.md yourself, copy the whole page and paste it into the chat after the request.

Never paste an API key or a password into the chat. Keys go into the game only.

## What you need

- **Dune City 1.0.885 or newer on macOS or Linux.** AI model players are not in the Windows version, the browser game or the mobile apps yet.
- **Python 3.9 or newer.** The game uses it to talk to the model.
  - Mac: install Apple's Command Line Tools once. Open Terminal, run `xcode-select --install` and follow the window that opens.
  - Linux: most systems have it already. If yours does not, install your distribution's `python3` package.
- **A way to reach a model.** Any one of these:
  - a Claude plan, through Claude Code, Anthropic's command-line app;
  - a ChatGPT plan;
  - an API key from Anthropic, OpenAI, Google Gemini, OpenRouter, xAI, Groq, DeepSeek or Mistral;
  - Ollama or LM Studio, which run free models on your own computer;
  - any other server with an OpenAI-compatible API.

## Set up a model

1. On the main menu, click **Settings**.
2. On the **General** tab, find **AI Models** and click **Set up...**. The **AI MODELS** screen opens.
3. On the right, under **Add a model**, choose a **Provider**. The line below it says what that provider needs.
4. Connect the provider as [Providers](#providers) describes: sign in, paste an API key or check the server address.
5. In **Model**, pick a model from the list below it or type the model's name. Where there is a **List** button, click it first to fetch the provider's models.
6. In **Name**, keep the suggested name or type your own, up to 32 characters. This is the name you pick in the game.
7. Click **Test and add**. The game asks the model one test question, which can take up to a minute. When it answers, the status line near the bottom says **Added NAME. Choose it in a house's player list.**

If the status line turns red, see [Troubleshooting](#troubleshooting).

Your models are listed on the left, under **Your models**. **Test** asks the selected model again. **Remove** deletes it.

## Providers

### Claude subscription

Plays on your Claude plan through Claude Code. Your plan must include Claude Code.

1. Install Claude Code. If it is missing, the screen shows **Get Claude Code**, which opens Anthropic's install instructions. When it is installed, click **Back** and open **Set up...** again.
2. Click **Sign in**. Claude's sign-in opens in your browser. Finish it there within 5 minutes.
3. Pick **haiku**, **sonnet** or **opus**. Haiku answers fastest. Opus thinks longest.

Claude Code keeps its own sign-in. Dune City never sees your Claude password.

### ChatGPT subscription

Plays on your ChatGPT plan. You do not need to install anything else.

1. Click **Continue with ChatGPT**. ChatGPT's sign-in opens in your browser.
2. Sign in and allow Dune City to use your plan. Finish within 5 minutes.
3. Back in the game, the line under **Provider** says **Using ChatGPT plan as** and your email address. Pick a model from the list.

**Manage usage** opens your ChatGPT usage settings. **Sign out** ends the sign-in. **Other account** signs in to a different ChatGPT account.

### API keys

For Anthropic, OpenAI, Google Gemini, OpenRouter, xAI (Grok), Groq, DeepSeek and Mistral.

1. Click **Get key**. The provider's key page opens in your browser. Create a key there and copy it.
2. Paste it into **API key**. It stays hidden.
3. Click **List** and pick one of the models your key can use.
4. Click **Test and add**. The game saves the key on your computer for that provider, so your next model from it needs no key.

The provider bills API use for each request. This is separate from chat subscriptions: a ChatGPT or Claude subscription does not pay for API use. Many providers need credit or a payment method before a key works. Some have a free tier with low limits. Set a spending limit in your account with the provider.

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
2. Start it. In LM Studio, also start its local server.
3. Choose **Ollama** or **LM Studio**. **Server** shows the usual address: `http://localhost:11434/v1` for Ollama and `http://localhost:1234/v1` for LM Studio. Change it only if you changed it in that app.
4. Click **List** and pick a model.

A local model costs nothing per request. Small models plan less well, and a slow computer makes fewer decisions in a game.

### Other OpenAI-compatible server

Any server with an OpenAI-compatible API, such as a vLLM or LiteLLM server. Type its address in **Server**: it often ends in `/v1`. Add its key in **API key** if it needs one.

### Codex and OMP

If Codex or OMP is installed, the list offers it too. It plays on the account it is signed in to.

## Play a game with a model

Pick the model by its name wherever the game lets you choose an AI:

- **Custom Game**: in a house's player list.
- **Random Skirmish**: in **AI** under **Allies start with** or **Enemies start with**. With **Spectate** ticked, the list beside it sets the AI of the house you watch.
- **Civilization Wars**: in **Allies** or **Enemies**, or in **Watched AI** with **Spectate** ticked.

Online games and the **Campaign AI** option do not offer models.

During the game:

- The game never waits for the model. Each decision applies when it arrives, and the next request starts at once.
- If the model stops answering, QuantBot plays on for that house.
- Teammates and spectators see the model's decisions in the chat.
- **Plan building sites when ordering** is switched on, and no replay is recorded.
- Each game's log and score are saved in the `agent-games` folder in your user folder. The last 20 games are kept.

## Cost, limits and privacy

- **Every decision is a request to your provider, all game long.** A 20 minute game makes a few dozen requests with a slow model and a few hundred with a fast one.
- **On a subscription,** this counts against your plan's usage limits like any other use.
- **On an API key,** the provider bills each request. Check its prices before a long game.
- **Ollama and LM Studio** cost nothing per request.
- **What the model receives:** a description of the game and its rules. Dune City never sends your files or other data.
- **Your keys** stay on your computer, in a file only your user account can read. Each key goes only to its own provider.

## Set up from a terminal or with a coding agent

The `dunecity-agent` command does everything the **AI MODELS** screen does. Coding agents that run commands on your computer, such as Claude Code or Codex, can use it to set up a model for you.

Where it is:

- macOS: `/Applications/dunecity.app/Contents/Resources/agent/dunecity-agent`
- Linux .deb and .rpm packages: `/usr/share/DuneCity/agent/dunecity-agent`
- Other Linux installs: `share/DuneCity/agent/dunecity-agent` in the folder Dune City is installed in.

The `README.md` beside it is this guide.

```sh
# macOS. On Linux, use the path above.
A=/Applications/dunecity.app/Contents/Resources/agent/dunecity-agent

"$A" providers                         # every provider, its saved key and its sign-in
"$A" login chatgpt                     # or: login claude. Opens your browser.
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
- Restart Dune City if it is running. The game reads changes made here when it starts.

## Files

Everything is in your user folder:

- macOS: `~/Library/Application Support/Dune City/`
- Linux: `~/.config/DuneCity/`, or `$XDG_CONFIG_HOME/DuneCity/` where that is set

| File | What it holds |
|---|---|
| `Dune City Agents.ini` | Your models. Each `[Agent ID]` section is one entry in the game's AI lists. |
| `Dune City Agent Keys.json` | Saved API keys, readable only by you. Change them on the AI MODELS screen or with `dunecity-agent key`, never by hand. |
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

- `python =` the Python 3.9 or newer the game runs. Empty means `/usr/bin/python3`.
- `path =` the folders, separated by `:`, where the game looks for Claude Code, Codex and OMP. Empty means the game's own search path and the usual places.

## Troubleshooting

| What you see | What to do |
|---|---|
| **Could not run the AI setup:** with a message about developer tools or `xcrun` (Mac) | Install the Command Line Tools: run `xcode-select --install` in Terminal. Then click **Back** and open **Set up...** again. |
| **Could not run the AI setup:** (Linux) | Install Python 3.9 or newer. If it is not `/usr/bin/python3`, set `python =` under `[General]` in `Dune City Agents.ini`. |
| **dunecity-agent needs Python 3.9 or newer** | Install a newer Python and set `python =` to it, as above. |
| **Get Claude Code**, or **Claude Code is not installed** | Install Claude Code, then click **Back** and open **Set up...** again. |
| **Claude Code is not signed in** | Choose **Claude subscription** and click **Sign in**. |
| **not signed in with ChatGPT**, or **Dune City may not use your ChatGPT plan** | Choose **ChatGPT subscription**, click **Continue with ChatGPT** and allow Dune City to use your plan. |
| **Paste your ... API key first.** | Paste the key into **API key**, or click **Get key** to make one. |
| A model under **Your models** shows **(problem: no ... API key saved)** | Choose its provider, paste the key and add the model again. |
| **NAME did not answer:** and a reason | The reason says what went wrong: a wrong key, no credit on the account, a model name the provider does not know or a server that is not running, such as **nothing answers at http://localhost:11434/v1 ... is Ollama running?** Fix it and click **Test**. |
| **No models listed: type the model's name.** | Type the model's name exactly as the provider writes it. |
| The model is missing from a game's AI list | Models are offered in Custom Game, Random Skirmish and Civilization Wars only. After a change made with `dunecity-agent`, restart Dune City. |
| The model plays slowly or badly | Try a faster model, or a stronger one. QuantBot keeps the army fighting either way. |

## Instructions for AI assistants

You are helping a player set up an AI model player in Dune City. Follow these rules.

1. **Check the platform first.** Ask which computer the player uses. AI model players need Dune City 1.0.885 or newer on macOS or Linux. On Windows, in the browser game or on a phone or tablet, tell the player they are not available there yet, and stop.
2. **Find the easiest route.** Ask what the player already has, then suggest one:
   - a ChatGPT plan: **ChatGPT subscription**, with nothing to install;
   - a Claude plan: **Claude subscription**, which needs Claude Code;
   - an account with an API provider: that provider, with an API key;
   - none of these: explain the three choices, which are a paid plan, an API key billed per request or a free local model with Ollama or LM Studio that plays less well, and let the player choose.
3. **Keep keys out of the chat.** Never ask for an API key, password or sign-in code, and never repeat one. Keys go only into the game's **API key** box or the hidden prompt of `dunecity-agent key`. If the player pastes a key into the chat, tell them to delete that key at the provider and make a new one.
4. **On a Mac, start with Python.** Unless the player knows Python 3.9 or newer works, have them run `xcode-select --install` in Terminal first.
5. **Give one step at a time.** Follow [Set up a model](#set-up-a-model) and [Providers](#providers). Use the labels exactly as they appear in bold here. After each step, ask what the screen shows.
6. **Read errors from the screen.** The status line near the bottom of the AI MODELS screen explains every problem, in red. Ask for its exact words and use [Troubleshooting](#troubleshooting).
7. **Finish in a game.** Setup is done when the status line says **Added NAME**. Then show the player where to pick the model, from [Play a game with a model](#play-a-game-with-a-model).
8. **Stay within this guide.** Do not invent buttons, providers or settings. If something is not covered here, say so and point the player to https://github.com/dunecity-project/dunecity/issues.

### If you can run commands on the player's computer

For coding agents such as Claude Code, Codex or OMP:

- Use `dunecity-agent` from [Set up from a terminal or with a coding agent](#set-up-from-a-terminal-or-with-a-coding-agent), with `--json`. Read its answers rather than guessing.
- Start with `providers --json`. It gives every provider's id, whether a key is saved (`stored`, `environment` or `none`) and each subscription's sign-in state.
- For an API key, ask the player to run `dunecity-agent key PROVIDER --api-key-stdin` in their own terminal, or to set the key variable and let you use `--api-key-env VARIABLE`. Never put a key in a command line, a file or your messages.
- `login claude` and `login chatgpt` open the player's browser. Ask the player to finish the sign-in there within 5 minutes.
- `add` asks the model one test question and saves the model only when it answers. Exit status 0 means it was added.
- Never edit `Dune City Agent Keys.json` or `Dune City ChatGPT Sign-in.json`. Prefer the commands to editing `Dune City Agents.ini`.
- Tell the player to restart Dune City if it is running.

## Help

Report a problem or ask a question at https://github.com/dunecity-project/dunecity/issues.
