# Releasing DuneCity

Run from the clean staging checkout on `integrate/feature-batch`:

```sh
python3 scripts/land.py REV
python3 scripts/ship-release.py --version X.Y.Z --execute
```

`land.py` merges or cherry-picks through `agent-workspace`, builds `build-int`,
and runs every CTest check labelled `scenario`. Failure restores the starting
commit only while HEAD still belongs to that landing. Success atomically records
its SHA in `~/.local/state/dunecity-pipeline/last-good.json`, then pushes that commit
to `main` and `integrate/feature-batch` together, so GitHub builds every platform
before a release is tagged. When main moved on GitHub, `land.py origin/main` takes it in.
Landings queue: one that starts while another runs waits until that one has pushed or failed.
Use `--owner OWNER` to identify the landing and `--dry-run` to print its plan.

`ship-release.py` defaults to a dry run. It refuses dirty staging or a HEAD that
is not the last good SHA. First write and land `releases/desktop/X.Y.Z.md`.
Run `scripts/update-map-popularity.py` with it: that refreshes the map ratings new, offline
and browser players start with (desktop copies fetch the current ones once a day).
Shipping bumps the three version files if needed, commits them, creates `vX.Y.Z`,
and pushes main, staging and the tag together. It refuses a commit whose Linux,
Windows or browser build already failed on GitHub. It observes CI and both distribution
workflows, then checks the published downloads and live website. Last it runs `ship-ios.py`.
If it stops after the tag, run the same command again: it repeats only the jobs that failed
and goes on from there.

## iPhone and iPad

`scripts/ship-ios.py --version X.Y.Z --execute` builds the tagged commit on the Mini, tests it on
the iPhone wired to it (`scripts/test-ios-phone.py`), uploads it to TestFlight, fills in "What to Test"
from the release notes, adds the Public group and submits it for Apple's beta review. A failed phone
test uploads nothing. A failure here leaves the other platforms released; run the command again.
Each build takes the tag out of Git under the build lock and then puts staging back, so other tasks can land meanwhile.

The phone must be wired, unlocked and set never to lock (Settings, Display & Brightness, Auto-Lock).
The test starts the game, sends it to the background and back, closes and reopens it, plays a match
and quits through the same shutdown as the menu's Quit button (`--Open=skirmish --QuitAfter=25`), which
must leave no process behind: quitting once left a blank app.

## What CI publishes

- Windows: MSVC build, bundled runtimes and NSIS installer.
- macOS: arm64 app, Developer ID signature, Apple notarisation and stapling;
  signed ZIP and DMG. Failed-job retries can reuse the same completed signing.
- Linux: portable archive and AppImage, built against the pinned Linux baseline.
- Browser: frozen Emscripten package. `web.yml` copies it into
  `VR48/dunelegacy.com`; that repository deploys the website.
- Signed desktop update feeds, archive SHA-256 hashes and a publication manifest
  accompany the GitHub release. SourceForge mirrors those exact desktop bytes
  and changes the platform defaults only after upload. It never fails a
  release: when SourceForge's upload server is down, the mirror run warns and
  a daily scheduled run of `sourceforge.yml` copies the latest release once
  it is back.
- Android candidates and internal-only iOS exports remain separate builds. CI never uploads
  to TestFlight; `ship-ios.py` on the Mini does. CI has no game test jobs.

Hosted Mac builds of staging sometimes get no runner within GitHub's 15 minutes and are
dropped. `retry-mac.yml` reruns those, up to four attempts; a real build failure is never rerun.

## Credentials and machines

macOS signing and feed signing run on the shared Mac mini through
`agent-workspace`. The certificate is in
`~/Library/Keychains/DuneCity-Signing.keychain-db`; its password file is under
`~/Library/Application Support/DuneCity Signing/34X7AYJZ93/`.
The notary profile is `DuneCityNotarization`. Feed keys and their password file
are under `~/Library/Application Support/DuneCity Signing/updates/`.
Never print or copy these credentials into the repository.

GitHub supplies its workflow token. Repository secrets provide the website
SSH deploy key and SourceForge API/SSH credentials; `SOURCEFORGE_USER` is a
repository variable. The website's own deployment credentials stay in its repo.

## Recovery

Cancel an unpublished run with `gh run cancel RUN_ID`. Retry failed build jobs
with `python3 scripts/release-automation.py resume build --run-id RUN_ID`.
Published tags and release files are immutable: fix code by landing it and
shipping a new version; never replace binaries under an existing tag.
For an urgent rollback, mark the previous GitHub release Latest with
`gh release edit vPREVIOUS --latest`, then run `release-automation.py resume`
for `browser` and `sourceforge`, each with `--tag vPREVIOUS`. This restores the
website and mirror defaults to that existing release, without rebuilding it.

## Fast Mac / Dune Bench drift

To ship Dune Bench harness or macOS changes without a full cross-platform release:

```sh
python3 scripts/ship-fast.py --bench --dry-run
python3 scripts/ship-fast.py --mac --version X.Y.Z --dry-run
python3 scripts/ship-fast.py --bench --mac --version X.Y.Z --execute
```

`--bench` pushes staging HEAD, then runs the website's `scripts/import-dune-bench.py`, which brings over
the newest suite's games and the agent guide. It stops without changing the website when
`benchmarks/dune-bench/publish-controls.py --site` has not put that suite's reference games there yet.
The website has to know a new suite before the game release that ships it, or players' results are refused.
`--mac` builds, signs, notarizes, and publishes `vX.Y.Z-mac` (`--latest=false`) on the
Mac mini and updates only the macOS download links on `dunelegacy.com`, leaving Windows,
Linux, Browser, SourceForge, and GitHub `Latest` on the previous full release.
