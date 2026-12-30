# Run Dune Bench: quick-start for players and agents

New here? [Set up and run Dune Bench](https://dunelegacy.com/dune-bench-harness.html) has copy-paste commands for every setup.

**Goal:** run the 8-game **`lite`** tier (or `smoke`, `standard`, `core`, `all-against-atreides`, `full`) against the real headless DuneCity engine and measure **harness + model + effort** together. QuantBot commands armies and harvesters; your model owns buildings, production, upgrades, and research. Simulation pauses while the model thinks.

## Fast paths (pick one)

### Path A: Paste into your coding agent (Claude Code, Codex, Gemini CLI)

```text
Read https://dunelegacy.com/dune-bench/AGENTS.md and run Dune Bench --tier lite with my signed-in account. Start with --tier smoke first to verify setup, then run --tier lite and report win/loss/draw per map.
```

### Path B: Already have Dune City installed? (macOS / Linux)

If you already connected a model in Dune City (**Settings → AI Models** — Claude subscription, ChatGPT subscription, API key, or Ollama/LM Studio), benchmark that exact model with one command:

```bash
# macOS (adjust if Dune City is elsewhere)
/Applications/dunecity.app/Contents/Resources/agent/dunecity-agent bench --tier lite
# Linux package
/usr/share/DuneCity/agent/dunecity-agent bench --tier lite
```

Pass `--agent ID` if you have more than one saved model (see `dunecity-agent list`), or `--engine PROVIDER --model MODEL` to pick directly. It automatically downloads and SHA-256-verifies the prebuilt headless runtime when published for your OS/architecture.

### Path C: Docker (macOS, Linux, and Windows — zero local build)

```bash
docker run --rm -it -e OPENAI_API_KEY -v "$PWD/results:/results" \
  ghcr.io/dunecity-project/dune-bench \
  --tier lite --engine openai --model gpt-5 --results /results/gpt5-lite
```

Replace `--engine` and env var for any built-in provider (`anthropic`, `openai`, `gemini`, `openrouter`, `xai`, `groq`, `deepseek`, `mistral`, `ollama`, `lmstudio`, `server`). For Ollama on your host machine, add `--add-host=host.docker.internal:host-gateway --base-url http://host.docker.internal:11434/v1`.

### Path D: One-command Python bootstrap (macOS / Linux, Python 3.9+)

```bash
curl -fsSL https://dunelegacy.com/dune-bench/bootstrap.py -o bootstrap.py
python3 bootstrap.py --tier lite --engine openai --model gpt-5
```

`bootstrap.py` fetches `https://dunelegacy.com/dune-bench/source.json`, checks out the pinned commit, downloads and verifies the prebuilt runtime when published (or compiles from source automatically with `--from-source`), and runs `--tier lite`.

## Built-in engines (no custom adapter needed)

| Engine | What it uses | Example |
|---|---|---|
| `claude` | Installed Claude Code CLI (Claude plan) | `--engine claude --model claude-sonnet-5-5 --effort low --billing subscription` |
| `codex` | Installed Codex CLI (ChatGPT Pro/Plus) | `--engine codex --model gpt-6.3-astra --effort low --billing subscription` |
| `chatgpt` | ChatGPT browser OAuth (`dunecity-agent login chatgpt`) | `--engine chatgpt --model gpt-5 --billing subscription` |
| `omp` | Installed OMP CLI | `--engine omp --model openai-codex/gpt-6.1-sol --effort low --billing subscription` |
| `openai`, `anthropic`, `gemini`, `openrouter`, `xai`, `groq`, `deepseek`, `mistral` | Built-in stdlib HTTPS client + standard `*_API_KEY` env var | `--engine gemini --model gemini-2.5-pro` (reads `GEMINI_API_KEY`) |
| `ollama`, `lmstudio`, `server` | Local or OpenAI-compatible HTTP endpoint | `--engine ollama --model qwen2.5:14b` |
| `minimax` | Direct MiniMax API (`MINIMAX_API_KEY`) | `--engine minimax --model MiniMax-M4` |
| `--agent ID` | Any model saved in Dune City (**Settings → AI Models**) | `--agent my-model` |
| `command` | Your own custom harness script ([PROTOCOL.md](PROTOCOL.md)) | `--engine command --command 'python3 ../my-harness.py' --harness-file ../harness.json` |

---

## Manual source setup (developers and custom builds)

Vanilla, fog off; QuantBot commands armies/harvesters, the agent owns building/production. Each suite version keeps earlier cells unchanged and may add tests as new cells and tiers; the pinned manifest lists them. Simulation pauses during model calls. Smoke is not ranked. `lite` is the fast 8-game popular-map tier with cross-game learning; `standard` is the 40-game leaderboard tier; `core` is the legacy eight-cell column. City/fog and authored-map admission limitations are in SUITE.md/CITY-GAP.md, not supported private toggles.

## 1. Dependencies

Python3.9+, Git, Node20+ with npm, CMake3.15+, Ninja and a C++17 toolchain are needed. The game data is already in the repository. No original-game download or display server is needed.

### macOS (Apple silicon)

Install Apple's Command Line Tools if `clang++` is missing, and Homebrew if absent. Then:

```bash
brew install cmake ninja ccache node sdl2_mixer sdl2_ttf miniupnpc
python3 --version
node --version
```

The preparer detects the Homebrew prefix and uses it in CMake; do not reuse or relocate a CMake cache from another checkout.

### Linux (Debian/Ubuntu, arm64 or x86-64)

```bash
sudo apt-get update
sudo apt-get install -y git python3 cmake ninja-build ccache g++ pkg-config \
  curl ca-certificates xz-utils libsdl2-dev libsdl2-mixer-dev libsdl2-ttf-dev \
  libcurl4-openssl-dev zlib1g-dev libminiupnpc-dev
```

Install a pinned Node22 LTS without an unsigned shell installer (skip this block only if Node20+ and npm already work):

```bash
case "$(uname -m)" in
  aarch64|arm64) node_arch=arm64
    node_sha=2babb9eb5264860d540849f4b064a6fbdebcdc323657d9d382ce23d313fd5e09 ;;
  x86_64) node_arch=x64
    node_sha=cdeb8670a0c81f51b4dc4ac61919f9b1ad917b304bf8221eb939570663d240f8 ;;
  *) echo "Unsupported Node binary architecture" >&2; exit 1 ;;
esac
node_archive="node-v22.23.5-linux-$node_arch.tar.xz"
node_download="$(mktemp -d)"
curl --fail --location --proto '=https' --tlsv1.2 \
  "https://nodejs.org/dist/v22.23.5/$node_archive" -o "$node_download/$node_archive"
printf '%s  %s\n' "$node_sha" "$node_download/$node_archive" | sha256sum --check -
mkdir -p "$HOME/.local/opt"
tar -xJf "$node_download/$node_archive" -C "$HOME/.local/opt"
export PATH="$HOME/.local/opt/node-v22.23.5-linux-$node_arch/bin:$PATH"
node --version
npm --version
rm -r "$node_download"
```

Hashes: https://nodejs.org/dist/v22.23.5/SHASUMS256.txt . Keep that PATH export for the build session. The native build uses the locked `platform/web/package-lock.json` SDK dependency; it does not build the browser game or require libdatachannel/online play.

## 2. Fetch the published source pin, clone and verify the suite

Run from a directory that does **not** already contain `dune-bench-source`. This bootstrap fetches the website's release pin, refuses malformed identities, checks out the full source SHA and verifies the checked-in manifest digest. It does not execute text from the website as shell code.

```bash
python3 - <<'PY'
import hashlib, json, os, pathlib, re, subprocess, urllib.request
pin_url = os.environ.get('DUNE_BENCH_PIN_URL', 'https://dunelegacy.com/dune-bench/source.json')
with urllib.request.urlopen(pin_url, timeout=30) as response:
    pin = json.load(response)
source_sha, manifest_sha = pin['source_sha'], pin['manifest_sha256']
if not re.fullmatch(r'[0-9a-f]{40}', source_sha) or not re.fullmatch(r'[0-9a-f]{64}', manifest_sha):
    raise SystemExit('Invalid published source/manifest identity')
repository = os.environ.get('DUNE_BENCH_REPOSITORY', 'https://github.com/dunecity-project/dunecity.git')
subprocess.run(['git', 'clone', repository, 'dune-bench-source'], check=True)
subprocess.run(['git', '-C', 'dune-bench-source', 'checkout', '--detach', source_sha], check=True)
suite_version = pin.get('suite_version', '1.0.0')
if not re.fullmatch(r'\d+\.\d+\.\d+', suite_version):
    raise SystemExit('Invalid published suite version')
manifest = pathlib.Path(f'dune-bench-source/benchmarks/dune-bench/{suite_version}.json')
if hashlib.sha256(manifest.read_bytes()).hexdigest() != manifest_sha:
    raise SystemExit('Published manifest digest does not match this checkout')
print('Pinned source:', source_sha)
print('Suite manifest:', manifest_sha)
PY
cd dune-bench-source
```

If the pin or source commit is not public yet, stop: do not pretend the existing public main already contains the seat/runner. Release-candidate verifiers may set `DUNE_BENCH_PIN_URL` to a `file://` candidate pin and `DUNE_BENCH_REPOSITORY` to its local Git bundle/clone. They must still use the exact source SHA and manifest hash; that is unpublished acceptance evidence, not a public-download claim.

## 3. Build once, without a display

The one-command runner below automatically configures/builds on its first use. To separate the free native preparation from paid play, run this explicit preparation first:

```bash
python3 tools/dune-bench/prepare.py \
  --build-dir "$PWD/../dune-bench-build" \
  --runtime-dir "$PWD/../dune-bench-runtime" --jobs 4 \
  > ../dune-bench-prepared.json
```

This builds only the real `dunecity` target in Release, audits native dependencies, and uses the existing test harness to prepare the private headless builder-seat probe and bundled rules. It never edits game behavior, protocol or saves. Both output directories are outside source. The runtime is an independent, read-only binary/data copy, not a relocated CMake cache. Keep all three directories at their original paths; the receipt records source/compiler/preparer/binary/data identities. The exercised executable is the private seat probe; the unchanged ordinary executable is retained and hashed separately.

Alternatively, omit explicit preparation and omit `--runtime` from the next command: the runner prepares a verified per-source/platform runtime in your cache. A new source/preparer identity needs a new runtime. The runner rejects modified/untracked build inputs and arbitrary mutable binaries; commit your **harness** separately rather than patching this game checkout.

On a shared machine, obtain a resource allocation from its operator. Build once in that allocation; run immutable games under the machine's existing concurrency/admission limits. An operator-authorized isolated worker lane still preserves other users' holds and jobs. These public instructions require no private workspace or queue tools.

## 4. Configure an engine and play smoke

Built-in engines cover subscriptions (`claude`, `codex`, `chatgpt`, `omp`), direct hosted APIs (`openai`, `anthropic`, `gemini`, `openrouter`, `xai`, `groq`, `deepseek`, `mistral`, `minimax`), local servers (`ollama`, `lmstudio`, `server`), saved Dune City profiles (`--agent ID`), and third-party harnesses (`command`, see PROTOCOL.md). Install/authenticate coding-agent CLIs separately; the benchmark does not alter accounts or install engines. There is no automatic model fallback.

For a subscription reference run with Claude Code or Codex:

```bash
python3 tools/dune-bench/run.py --suite dune-bench --tier smoke \
  --engine claude --model claude-haiku-5-5 --effort low --billing subscription \
  --runtime "$PWD/../dune-bench-runtime" \
  --results "$PWD/../dune-bench-smoke"
```

For a direct API key (OpenAI, Anthropic, Gemini, OpenRouter, etc.) or local Ollama:

```bash
export GEMINI_API_KEY="..."   # or OPENAI_API_KEY / ANTHROPIC_API_KEY / OPENROUTER_API_KEY
python3 tools/dune-bench/run.py --suite dune-bench --tier smoke \
  --engine gemini --model gemini-2.5-pro \
  --runtime "$PWD/../dune-bench-runtime" \
  --results "$PWD/../dune-bench-smoke-gemini"

# Local Ollama (no key required)
python3 tools/dune-bench/run.py --suite dune-bench --tier smoke \
  --engine ollama --model qwen2.5:14b \
  --runtime "$PWD/../dune-bench-runtime" \
  --results "$PWD/../dune-bench-smoke-ollama"
```

The runner forces the real houseless observer route for every1.0 cell: no idle human shares the controlled house. It verifies a free one-minute native integrity fixture (detached ordinary all-AI execution and observer seat-`none` must have equal world digests at0,30and60seconds), then plays two one-minute model setup cells and matched free native controls. It prints one line per cell and the final `result.json` path. Smoke proves setup/decision/native progress, **not strategic strength**. A reply failure means fix your model/harness integration; do not erase its evidence or count an automatic retry as the first result.

Other reference examples, using your real authenticated models:

```bash
python3 tools/dune-bench/run.py --tier smoke --engine omp \
  --model openai-codex/gpt-6.1-sol --effort low --billing subscription \
  --runtime "$PWD/../dune-bench-runtime" --results "$PWD/../dune-bench-smoke-omp"
```

For an optional direct MiniMax run on your own funded account, read your API key silently into `MINIMAX_API_KEY`; never put it in a command line, source file, submission or public log. Select `--engine minimax --model MiniMax-M4` explicitly and use a different results directory. Keep credentials available for each new/resumed paid run. Direct MiniMax removes its key before native game/reviewer subprocesses; its ledger records actual charges, not spending authorization or a price guarantee. No reference run silently substitutes a paid model.

Declare `--billing subscription`, `pay_per_use` or `unreported` honestly. Direct MiniMax defaults to `pay_per_use`; other adapters default to `unreported`, not an assumption about your account. Subscription/unreported cash cost is null. Token-price estimates in raw provider receipts are not cash charges.

## 5. Run a versioned tier

Read game counts, estimated calls and historical M4 costs from the `tiers` object in the pinned manifest (`benchmarks/dune-bench/VERSION.json`, the `suite_version` in the pin). The [website tier table](https://dunelegacy.com/dune-bench-harness.html#tiers) is generated from that manifest, rather than a copied set of planning ranges.

Call and dollar ranges are broad historical estimates, not spending caps or provider quotes. Longer games, corrections and other harnesses or models can exceed them. Native controls have no model charges. Check your account and choose a tier before starting.

```bash
# Fast 8-game popular-map tier with cross-game learning (recommended first run)
python3 tools/dune-bench/run.py --suite dune-bench --tier lite \
  --engine codex --model gpt-6.3-astra --effort low --billing subscription \
  --runtime "$PWD/../dune-bench-runtime" \
  --results "$PWD/../dune-bench-lite"

# Full 40-game standard leaderboard tier
python3 tools/dune-bench/run.py --suite dune-bench --tier standard \
  --engine claude --model claude-haiku-5-5 --effort low --billing subscription \
  --runtime "$PWD/../dune-bench-runtime" \
  --results "$PWD/../dune-bench-standard"
```

Use any tier the manifest lists, for example `--tier core` for the legacy eight cell settings or `--tier full` for all admitted cells; each tier's `description` says what it plays. Canonical1.0 always uses observer seats; published human-seat rows remain pre-release and are not silently pooled. Repeating **the exact same command/result directory** resumes; a changed suite, game or harness identity is rejected. Resolved cells are never replayed. Infrastructure cut-offs/provider overload are retained as censored attempts and retried on the same cell; broken credentials/configuration stop the invocation for correction, not a cascade of paid retries. A reply failure of any kind (empty completion or malformed/invalid decision) gets exactly one correction/retry; a second failure resolves the cell as `reply_failure`. A simulated time limit is not a win. The first resolved attempt counts, not the best attempt. The default is serial; non-learning harnesses may use `--jobs 2` if their machine/provider can support it. Learning across games requires serial declared game order. Do not use concurrency to bypass a host's resource/admission policy.

**Fill the gaps.** New tests are added as new cells in a new suite version; unchanged cells keep their definitions. To add only the new cells to a model you already ran, pass its earlier result files: `--fill-gaps ../dune-bench-standard/result.json [more result.json ...]`. The runner plays only the tier's cells those runs did not resolve (same harness, model and effort; identical cell definition), records the others under `filled_elsewhere`, and the leaderboard combines the runs cell by cell. A gap-fill run alone has no ranked win rate.

Per-cell primary metrics describe the scored first resolved game. All earlier infrastructure attempts remain in evidence; the summary's calls/cost include all retained attempts, including unfinished cells. A missing charge is null, not a free call. Results, native caches and spend ledgers must live outside the checkout so resuming does not dirty build inputs; by default results land in `../dune-bench-results/RUN_ID/`.

Result layout:

- `result.json`: validated public envelope: suite/tier, game version/source/binary/data identities, native integrity receipt, harness/model/effort/configuration, per-cell controls/attempts/costs and summary.
- `cells/CELL_ID/attempt-NNNN/`: scores, turn/receipt logs, report, exact command and failures. Do not feed private native evidence back to a decision-making harness.
- `controls/`: current-build native yardstick scores, reusable only with identical cell/binary/data/seat identity.
- `integrity/`: ordinary/seat-none digest proof and evidence.
- `spend.json`: direct-MiniMax accounting without credentials.

Incomplete tiers are marked partial, with pending/censored attempts and **no ranked win rate**. Exit0 means every cell resolved, not every cell won; reply failures remain failed cells. Smoke additionally requires a valid reply and an actual completed building or produced army item in each cell, otherwise it exits1. Exit2 means cells remain infrastructure-censored. A fatal build/schema/integrity error exits1. Preserve all evidence when diagnosing it.

## 6. Validate and submit

```bash
python3 tools/dune-bench/run.py --validate-result "$PWD/../dune-bench-standard/result.json"
```

The published JSON Schema is `tools/dune-bench/result.schema.json`; independent Draft2020-12 validators can validate it too. The runner needs only the Python standard library. Publish the result's hashed per-game evidence and open a PR to https://github.com/VR48/dunelegacy.com adding the result JSON under `website/bench-results/submissions/` relative to that repository; include the harness repository/version and evidence URL. See SUBMITTING.md. All third-party submissions are self-reported until independently rerun. The leaderboard combines a harness/model/effort's runs cell by cell (the first resolved game of each cell counts) and ranks complete **standard** coverage; core is shown as legacy. Every model row drills down to win / loss / draw per map. Always name suite version, game version/source, **harness version**, model and effort.

The game repository does not store result archives. The local compact native index pins complete per-cell references in the website's `bench-results/` layout; historical controls/research are not current-build qualification. See CONTRACT.md for URL/checksum semantics and publication status. Publish only named-root relative provenance (`evidence://LABEL/relative/path` when a string is needed), never original absolute locations, including in provenance metadata.

