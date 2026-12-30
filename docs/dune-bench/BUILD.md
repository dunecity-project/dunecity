# Building the Dune Bench native runtime

**Not needed to run Dune Bench**, which plays on the installed game ([AGENTS.md](AGENTS.md)). This separate
source build is for the [versus](VERSUS.md) and [city](CITY.md) experiments and for recording native references.

Dune Bench uses the existing game target and private builder-seat probe. It does
not fork the game, change its protocol or saves, or add benchmark rules. Use a
full, published Git commit containing the suite; a private staging SHA is not a
public download. Runtime receipts identify the actual source separately from the
suite version.

All v1 cells use the game's real detached observer: no local house and no
registered human controller. The native/client observer option remains OFF by
default outside this public runner. The public preparation and evaluation paths
select it explicitly; they never fall back to an idle-human seat.

## Dependencies

Python 3.9 or later, Git, Node.js 20 or later (with npm), CMake, Ninja, a C++17
compiler, SDL2, SDL2_mixer, SDL2_ttf, libcurl, zlib and miniupnpc are required.
`ccache` is used when installed. Native ENet and fixed-point math are already in
the repository. This preparation does not build Catch2/unit-test executables,
libdatachannel, browser packages or graphical probes.

macOS, Apple silicon, Command Line Tools and Homebrew:

```sh
brew install cmake ninja ccache node sdl2_mixer sdl2_ttf miniupnpc
```

Debian/Ubuntu recipe (see verification status below):

```sh
set -eu
sudo apt-get update
sudo apt-get install -y git python3 cmake ninja-build ccache g++ pkg-config \
  curl ca-certificates xz-utils libsdl2-dev libsdl2-mixer-dev libsdl2-ttf-dev \
  libcurl4-openssl-dev zlib1g-dev libminiupnpc-dev
# Install the same current Node 22 LTS binary on arm64 or x86-64, without sudo.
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

The binary hashes are from the official
[Node 22.23.5 SHA-256 manifest](https://nodejs.org/dist/v22.23.5/SHASUMS256.txt).
Keep the exported Node path in the shell used for preparation. No existing worker
cache, SDK symlink, unsigned shell installer or new AWS worker is required.

Do not install a system ENet or copy another checkout's CMake cache. Disabling
native direct online play is the existing headless CI configuration; it does not
change a local match's simulation or the builder's authority.

## Clean-clone preparation

Start from a clean checkout at the desired full SHA. Both output directories must
be outside that checkout and disjoint from it and each other. Keep the checkout,
configured build and runtime at their original absolute locations. Use a new
runtime directory for a new source/preparation identity; existing runtimes are
never overwritten. Source-local builds are deliberately refused.

```sh
set -eu
git clone https://github.com/dunecity-project/dunecity.git dune-bench-source
cd dune-bench-source
git checkout FULL_SOURCE_SHA
python3 tools/dune-bench/prepare.py \
  --root "$PWD" --build-dir "$PWD/../dune-bench-build" \
  --runtime-dir "$PWD/../dune-bench-runtime" --jobs 4 \
  > ../dune-bench-prepared.json
```

On managed DuneCity hosts, inspect `agent-workspace status` and the operator's
current resource/readiness reports first. Run the
preparation inside the existing project build-admission wrapper, once, using its
real owner. Do not bypass active claims, resource floors or production holds:

```sh
agent-workspace run --project dunecity --owner OWNER --tests --wait -- \
  python3 "$PWD/tools/dune-bench/prepare.py" \
    --root "$PWD" --build-dir "$PWD/../dune-bench-build" \
    --runtime-dir "$PWD/../dune-bench-runtime" --jobs 4 > ../dune-bench-prepared.json
```

The installed ordinary wrapper validates the registered staging checkout before
admitting even a private-clone command. A private clone does not bypass somebody
else's edit claim; request the integration owner's admitted window if refused.
Preparation holds the heavy-work lane. Subsequent pinned games use only immutable
runtime files and fresh external per-game profiles, outside the source mutex.
Keep the host's native-game concurrency/admission policy in effect.

The module performs these existing build operations:

```sh
(cd platform/web && npm ci --no-audit --no-fund)
cmake -S SOURCE -B BUILD -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DDUNECITY_BUILD_TESTS=OFF \
  -DDUNECITY_DIRECT_P2P=OFF -DDUNECITY_SANITIZE=OFF \
  -DDUNECITY_RELEASE_BUILD=OFF
# macOS additionally: -DCMAKE_PREFIX_PATH="$(brew --prefix)"
# Linux additionally: -DCMAKE_INSTALL_PREFIX=BUILD/uninstalled
# With ccache installed, both CMAKE_{C,CXX}_COMPILER_LAUNCHER use its absolute path.
nice -n 10 cmake --build BUILD --target dunecity --parallel 4
python3 scripts/check-build-deps.py BUILD
AGENT_SEAT_OBSERVER=1 python3 scenarios/harness/run-campaign-balance.py --build-dir BUILD \
  --output-dir FRESH_PREPARATION_OUTPUT --agent-seat none \
  --headless-assets --build-only --no-ai-telemetry
```

`npm ci` installs the repository's locked p2pkit SDK, which the existing native
configure also requires. Only `dunecity` and its dependencies are built. The last
command reuses the current harness's native compiler/link commands, generates the
existing private observational/seat hooks and seals its native-authored mod cache.
`--build-only` seeds assets but does not play a match. No `tests/ai` or CMake files
are edited. The shipped ordinary game executable is retained unchanged alongside
the private probe.

## Python API and receipt

Import `tools/dune-bench/prepare.py` with `importlib.util`, then call:

```python
runtime = prepare(root=source, build_dir=build, runtime_dir=runtime_path, jobs=4)
```

The JSON-compatible return value is also atomically published as
`RUNTIME/runtime.json`. CLI stdout is that JSON; commands and diagnostics go to
stderr and `BUILD/dune-bench-prepare.log`.

Use `runtime["build_dir"]` and `runtime["probe"]` with the existing
`scenarios/harness/agent_seat.py`/`agent-seat-loop.py`; always pass `--prebuilt-probe` so games
never build. `build_dir` is a minimal copied runtime layout, **not** a relocated
configured CMake tree. `native_build_dir` identifies the original incremental
build. `source_root` identifies the clean source checkout used by the harness.
`mod_cache` is already seeded and includes the current helper's reader-pin
coordination. The probe and ordinary executable share copied bundle resources on
macOS. Linux also has executable-relative `share/DuneCity` data so an unrelated
system installation cannot override the prepared assets.

The receipt includes source SHA, game version, compiler paths/versions/hashes,
platform, exact configure/build commands, dependency and preparation-source
hashes, source-input digest, and every runtime payload file's hash. In particular:
`seat_route` is always `observer`. The observer runtime/evaluation `recipe` is
separate from the unchanged native compile `build_recipe`. An owned configured
tree may reuse audited game objects after rebuilding from the new pinned source;
an older human runtime or integrity receipt is never reused as observer proof.

- `binary_sha256` is the **executed private seat probe** hash.
- `game_binary_sha256` hashes the unchanged ordinary `dunecity` executable.
- `data_sha256` identifies the copied data/rules/assets and native mod cache.

Copies are independent files, never hardlinks to writable profiles. Payloads are
read-only. Existing harness `flock` files are writable coordination only, not rule
or binary inputs. Every game must use its own writable profile/output directory
outside the runtime.
Native preparation/control subprocesses never receive `MINIMAX_API_KEY`.
Unset custom C/C++/linker flags and toolchain overrides; the recipe uses the
repository's existing native Release flags.

The preparer rejects modified/deleted/untracked build inputs, including ignored
additions that CMake could copy. Documentation under `docs/` and root Markdown
notes do not affect native-build admission; packaged data/config/mod metadata are
still inputs. Source SHA always comes from Git; there is no SHA/binary/probe
override option. A conflicting SHA environment override is rejected. Existing
unowned builds, relocated/incompatible CMake caches and modified runtime payloads
are refused, not silently trusted. Reuse requires matching source and preparation
identity plus all runtime payload hashes. This is reproducibility evidence, not a
cryptographic attestation against a dishonest submitter controlling their machine.

## Free native integrity fixture

After preparation has released the build mutex, call:

```python
control = verify_control(runtime, source, fresh_control_output)
```

Or include `--verify-control FRESH_OUTPUT` on an unmanaged CLI invocation. On a
managed host prefer the separate function call so the two one-minute games do
not keep the build mutex. The seat arm uses `Game(..., preset="none",
observer=True)`; the ordinary arm removes `--agent-seat` and every
`AGENT_SEAT_*` environment variable, sets `BALANCE_LOCAL_SPECTATOR=1` and runs the
ordinary native scenario with the identical probe, roster, rules and assets.
It does not use `AGENT_SEAT_PLAIN_CONTROL` or an idle-human roster.

Both arms use vanilla, symmetric generated 64×64 map seed7301, Medium base, no
army/city, 3,000 credits, tech9, Hard native controllers, Atreides game seed43 and
a one-minute deadline. Deep world digests must match at cycles0/1875/3750
(start/30s/60s). The evaluator also requires the actual native observer marker
with one QuantBot commander and zero registered humans, and the ordinary native
observer/all-AI roster. Native capabilities are recorded; canonical QuantBot
`AiPlanBuilding` must be OFF. `plan_building_sites` is recorded without silently
changing it: the verified native defaults are TRUE for this flag and FALSE for
QuantBot AI planning, including both none and builder seats.

The public integrity result contains `seat_route: "observer"`, `verified`,
`fixture`, both final digests, `expected_digest` (null until a source-specific
reference is independently established), `match`, hashed result-relative
`evidence` and `limitations`. Per-checkpoint digests, native capabilities,
zero-human proof and exact source/probe/data identities are preserved in
`control.json`. Old human-seat digests are not observer references.

Integrity is resumable: a successful `OUTPUT/control.json` is reused only after
checking the observer recipe/route, current runtime source/binary/data identity
and every recorded evidence hash. Interrupted or invalid receipts and their game
artifacts are preserved; the next attempt uses a fresh subdirectory. Cancellation
signals the worker so `Game.close()` cleans its owned native process group.

## Reference provenance and public-tag qualification

**Earlier free native preparation and integrity observations are retained below.**
On 2026-12-05, clean clones of source
`3f716306e9c97b6a8b5f30d22cec8036718fc2c3` followed AGENTS.md's bootstrap and
preparation commands using immutable local pin/repository overrides.

| Platform | Native preparation | Observer/ordinary integrity |
|---|---:|---|
| macOS arm64, Darwin25.6, Apple Clang21 | 95.3s | Passed at cycles0/1875/3750 |
| Linux arm64 | 190s | Passed at cycles0/1875/3750 |

Both platforms observed the same final world digest `6bea0ec7c5529f3a`.
The actual native roster proved the requested sole QuantBot, zero registered
humans and a real observer. Captured capabilities retained planning sites ON
and QuantBot AI planning OFF. Binary/data hashes and the checkpoint evidence
are retained in `evidence://macos-acceptance/observer-3f716306/` and
`evidence://linux-acceptance/observer-3f716306/`; these are evidence-root labels,
not public-download claims.

Do not relabel those observations as a later build. The compact control index and
its complete external records identify the native source actually recorded.
Public-tag acceptance is a separate clean HTTPS clone on Linux and macOS,
headless preparation, smoke/core native controls compared with the recorded
outcome/end-cycle/digest, and an end-to-end two-game Haiku low-effort subscription
smoke. Qualification receipts name the actual tag/source, runtime hashes and
model/harness configuration; historical human-seat rows cannot substitute.

On managed hosts, `scenarios/harness/dune-bench-controls.py` is the registered queue adapter
for native references. Its `--prepare-only` unit exports a real sealed runtime and
its exact admission paths before collector/observer games. The operator registers
that probe under existing shared limits, then the same source's `--tier all`
records146 controls plus the ordinary/observer fixture. Queue-owned ordinary
preparation parity is separate from those controls. Full evidence is transported
as checksummed flat records and validated by read-only finalization.

From the configured managed checkout, with `AGENT_OWNER` set to the real
framework/session/agent identity:

```sh
OWNER=${AGENT_OWNER:?Set AGENT_OWNER to your real framework:session:agent identity}
SOURCE_SHA=$(git rev-parse HEAD)
agent-workspace run --project dunecity --owner "$OWNER" --tests --wait -- \
  dunecity-queue submit --cwd "$PWD" --rev "$SOURCE_SHA" --machines mini \
    --purpose verification --priority 120 --tag dune-bench-prepare -- \
    python3 scenarios/harness/dune-bench-controls.py --source-sha "$SOURCE_SHA" \
      --prepare-only --results "$PWD/../dune-bench-native-preparation"
# After the keeper authorizes the exported exact probe and shared policy/lock:
agent-workspace run --project dunecity --owner "$OWNER" --tests --wait -- \
  dunecity-queue submit --cwd "$PWD" --rev "$SOURCE_SHA" --machines mini \
    --purpose verification --priority 120 --tag dune-bench-controls -- \
    python3 scenarios/harness/dune-bench-controls.py --source-sha "$SOURCE_SHA" \
      --tier all --results "$PWD/../dune-bench-native-controls"
```

Consume `dunecity-queue wait JOB` and `dunecity-queue status --verbose`; CTest jobs
instead use their actual `report JOB --follow`. Acceptance alone is not a pass.
Preserve worker holds, runtime identities, shared locks and all owner/global caps.
