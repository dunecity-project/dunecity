#!/usr/bin/env bash
# Stable callers hold agent-workspace's shared heavy-work gate for this entire command.
set -euo pipefail
if [ "${1:-}" = release-ready ] || { [ "${1:-}" = --leased-headless-cache ] && [ "${2:-}" = release-ready ]; }; then
    LANE_WORKSPACE="${DUNECITY_REPRODUCTION_WORKSPACE:?Missing local reproduction workspace}"
else
    LANE_WORKSPACE="$GITHUB_WORKSPACE"
fi
cd "$LANE_WORKSPACE"
# Only reached after the approved workflow's atomic workspace/queue admission.
# A later compile/test failure must never masquerade as an unavailable runner.
if [ "${1:-}" = release-headless-qualification ] && [ "${RUNNER_ENVIRONMENT:-}" = self-hosted ]; then
    touch "$RUNNER_TEMP/qualification-admitted-$GITHUB_RUN_ID-$GITHUB_RUN_ATTEMPT"
fi
if [ "${1:-build}" = ios-staging ]; then
    : "${IOS_BUILD_NUMBER:?The workflow must provide its unique internal build number}"
    npm ci --ignore-scripts --prefix platform/web
    JOBS=4 bash scripts/build-ios.sh --internal-staging --build-number "$IOS_BUILD_NUMBER"
    exit 0
fi
if [ "${1:-build}" = feeds ]; then
    [ "${DUNECITY_RELEASE_BUILD:-OFF}" = ON ] || { echo 'Official feeds require explicit release identity' >&2; exit 1; }
    : "${RUNNER_TEMP:?Missing runner temporary directory}"
    : "${GITHUB_RUN_ID:?Missing run identity}"
    : "${GITHUB_RUN_ATTEMPT:?Missing attempt identity}"
    INPUT="$RUNNER_TEMP/dunecity-update-input-$GITHUB_RUN_ID-$GITHUB_RUN_ATTEMPT"
    OUTPUT="$RUNNER_TEMP/dunecity-update-feeds-$GITHUB_RUN_ID-$GITHUB_RUN_ATTEMPT"
    VERSION="${UPDATE_TAG#v}"
    KEY_DIR="$HOME/Library/Application Support/DuneCity Signing/updates"
    BASE="https://github.com/${UPDATE_REPO}/releases/download/${UPDATE_TAG}"
    for SPEC in "macos-arm64:DuneCity-${VERSION}-macOS.zip" "windows-x64:DuneCity-${VERSION}-Windows-x64.exe" "linux-x86_64:DuneCity-${VERSION}-Linux-x86_64.AppImage"; do
        IFS=: read -r PLATFORM FILE <<< "$SPEC"
        "$RUNNER_TEMP/dunecity-update-signing-python/bin/python" scripts/prepare-desktop-updates.py --version "$VERSION" --platform "$PLATFORM" \
            --archive "$INPUT/DuneCity-Update-input-$PLATFORM/$FILE" --base-url "$BASE" \
            --key-file "$KEY_DIR/update-ed25519.pem" --password-file "$KEY_DIR/update-key-password" \
            --output "$OUTPUT"
    done
    exit 0
fi
# Lease one outside-checkout cache for every preparation/game in this lane.
# The private re-entry argument prevents inherited environment from silently
# replacing the lane's lifecycle with an unowned caller-selected directory.
if [ "${1:-}" = --leased-headless-cache ]; then
    shift
    : "${DUNECITY_HEADLESS_MOD_CACHE:?Missing lane cache lease}"
else
    exec python3 tests/performance/probe_profile.py -- \
        bash "$0" --leased-headless-cache "$@"
fi
export HOMEBREW_NO_AUTO_UPDATE=1 HOMEBREW_NO_INSTALL_CLEANUP=1 HOMEBREW_NO_ENV_HINTS=1
export CCACHE_BASEDIR="$LANE_WORKSPACE"
STABLE="${DUNECITY_RELEASE_BUILD:-OFF}"
MODE="${1:-build}"
if [ "$MODE" = release-headless-qualification ] && {
    [ "$STABLE" != OFF ] || [ "${PACKAGE_BUILD:-false}" != false ];
}; then
    echo '::error::Headless qualification requires dev identity and PACKAGE_BUILD=false'
    exit 2
fi
if [ "$MODE" = release-ready ]; then
    if [ "$STABLE" != OFF ] || [ "${PACKAGE_BUILD:-false}" != true ] || [ "${GITHUB_ACTIONS:-false}" = true ]; then
        echo '::error::Release-ready reproduction requires local unsigned package inputs'; exit 2
    fi
    RUN_KEY="${DUNECITY_REPRODUCTION_ID:?Missing local reproduction identity}"
    export DUNECITY_POINTER_REPRODUCTION_ID="$RUN_KEY"
    export DUNECITY_REPRODUCTION_MODE=release-ready
    INTEGRATION_STATUS=0
else
    RUN_KEY="${GITHUB_RUN_ID}-${GITHUB_RUN_ATTEMPT}"
fi
export CMAKE_BUILD_PARALLEL_LEVEL=2
if [ "$STABLE" = ON ] || [ "${RUNNER_ENVIRONMENT:-}" = self-hosted ]; then
    export CMAKE_BUILD_PARALLEL_LEVEL=4
fi
# Keep phase durations visible even when a command fails. The qualification
# diagnostics already retain Testing/Temporary; do not call the entire lane
# "tests" when it also installs dependencies and compiles the game.
TIMING_FILE="$LANE_WORKSPACE/build/Testing/Temporary/macos-lane-timings.tsv"
mkdir -p "$(dirname "$TIMING_FILE")"
printf 'phase\tseconds\texit_code\n' > "$TIMING_FILE"
export DUNECITY_MAC_TIMING_FILE="$TIMING_FILE"
if [ -n "${DUNECITY_MAC_ADMISSION_STARTED:-}" ]; then
    printf 'admission\t%s\t0\n' "$(( $(date +%s) - DUNECITY_MAC_ADMISSION_STARTED ))" >> "$TIMING_FILE"
fi
run_phase() {
    local phase="$1" started elapsed status=0
    shift
    started=$(date +%s)
    echo "::group::Mac lane: $phase"
    "$@" || status=$?
    elapsed=$(( $(date +%s) - started ))
    echo "::endgroup::"
    printf '%s\t%s\t%s\n' "$phase" "$elapsed" "$status" >> "$TIMING_FILE"
    echo "Mac lane phase $phase: ${elapsed}s, exit $status"
    if [ -n "${GITHUB_STEP_SUMMARY:-}" ]; then
        printf '| %s | %ss | %s |\n' "$phase" "$elapsed" "$status" >> "$GITHUB_STEP_SUMMARY"
    fi
    return "$status"
}
if [ -n "${GITHUB_STEP_SUMMARY:-}" ]; then
    printf '\n### Mac lane timings\n\nBuild workers: %s; runner: %s.\n\n| Phase | Elapsed | Exit code |\n| --- | ---: | ---: |\n' \
        "$CMAKE_BUILD_PARALLEL_LEVEL" "${RUNNER_ENVIRONMENT:-unknown}" >> "$GITHUB_STEP_SUMMARY"
fi
POINTER_OUT="$RUNNER_TEMP/dunecity-pointer-mapping-${RUN_KEY}"
SIGNED_OUT="$RUNNER_TEMP/dunecity-mac-signed-${RUN_KEY}"
mkdir -p "$POINTER_OUT"
printf '{"status":"not-run","reason":"packaged pointer gate has not started"}\n' > "$POINTER_OUT/gate-status.json"
if [ "${DUNECITY_MAC_RESUMED:-false}" = true ]; then
    [ "$STABLE" = ON ] || { echo '::error::Signed resume requires official identity'; exit 2; }
    python3 scripts/release-automation.py complete-macos-resume \
        --directory "$RUNNER_TEMP/dunecity-mac-resume-$RUN_KEY" --output build --pointer-output "$POINTER_OUT"
    exit 0
fi
echo "Host: $(hostname); macOS $(sw_vers -productVersion); Xcode $(xcode-select -p)"
echo "Free disk: $(df -h / | awk 'NR==2 {print $4}')"
command -v brew >/dev/null || { echo '::error::Mac runner requires Homebrew'; exit 1; }
WANT=(autoconf autoconf-archive automake cmake libtool pkg-config nasm ninja)
INSTALLED=$(brew list --formula -1)
MISSING=()
for formula in "${WANT[@]}"; do
    grep -qx "$formula" <<<"$INSTALLED" || MISSING+=("$formula")
done
if [ ${#MISSING[@]} -gt 0 ]; then run_phase build-tools brew install "${MISSING[@]}"; fi
run_phase web-dependencies npm ci --ignore-scripts --prefix platform/web
# The checkout, toolchain and dependency cache are the same as the workflow's
# run-vcpkg step. Do not reuse a CMake tree from another checkout/platform.
run_phase configure-and-dependencies cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DDUNECITY_RELEASE_BUILD="$STABLE" \
    -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
    -DCMAKE_TOOLCHAIN_FILE="$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" \
    -DVCPKG_TARGET_TRIPLET=arm64-osx -DDUNECITY_BUILD_TESTS=ON
AWS_STATE="${RUNNER_TEMP:-/tmp}/qualification-aws-${GITHUB_RUN_ID:-0}-${GITHUB_RUN_ATTEMPT:-0}.json"
# Only a workflow that follows the AWS job after this lane (qualify-release.yml on main sets
# the flag) may send the games there; otherwise the Mini plays them as before.
AWS_GAMES=false
if [ "$MODE" = release-headless-qualification ] && [ "${RUNNER_ENVIRONMENT:-}" = self-hosted ] \
    && [ "${DUNECITY_QUALIFY_GAMES_ON_AWS:-}" = 1 ]; then
    AWS_GAMES=true
fi
REUSE_GATE=false
if [ "$MODE" = release-headless-qualification ] && [ -n "${DUNECITY_QUALIFICATION_GATE_ROOT:-}" ]; then
    if [ "${RUNNER_ENVIRONMENT:-}" != self-hosted ]; then
        echo '::error::Native gate reuse requires the trusted Mini queue authority'
        exit 2
    fi
    REUSE_GATE=true
fi
if [ "$MODE" = release-headless-qualification ]; then
    # Tests register at configure time (no build-time discovery), so the plan is final here.
    # PHP-backed network coverage remains mandatory in the stable Mini lane.
    # Both backends use the same qualification inventory and receipt recipe.
    ctest --test-dir build --show-only=json-v1 -L headless -L nightly -LE network > build/macos-headless-plan.json
    if [ "$AWS_GAMES" = true ] && [ "$REUSE_GATE" = false ]; then
        # Test games go to the AWS workers now and run while the Mini compiles; the Mini keeps
        # the quick tests that start no game (scripts/qualification-aws.py).
        MAC_TESTS=$(python3 scripts/qualification-aws.py split --build build --sha "$DUNECITY_CANDIDATE_SOURCE" \
            --state "$AWS_STATE")
        run_phase aws-submit python3 scripts/qualification-aws.py submit --state "$AWS_STATE"
    fi
fi
# Snapshot installed static SDL bytes and their SPDX/ABI recipes before the game
# link. The later diagnostic export refuses any source/toolchain/SDK drift.
if [ "${PACKAGE_BUILD:-false}" = true ] && [ "$MODE" != release-headless-qualification ]; then
    python3 tests/menu/pointer_artifact.py snapshot --build-dir build --output build/pointer-producer-inputs.json \
        --status-output "$POINTER_OUT/gate-status.json"
fi
run_phase compile cmake --build build --config Release --parallel "$CMAKE_BUILD_PARALLEL_LEVEL"
run_phase dependency-audit python3 scripts/check-build-deps.py build
if [ "$MODE" = release-headless-qualification ]; then
    if [ "$REUSE_GATE" = true ]; then
        run_phase authenticate-native-gate python3 scripts/qualification-reuse.py --build build \
            --state "$AWS_STATE" --sha "$DUNECITY_CANDIDATE_SOURCE" \
            --gate-directory "$DUNECITY_QUALIFICATION_GATE_ROOT/$DUNECITY_CANDIDATE_SOURCE"
        build/bin/dunecity.app/Contents/MacOS/dunecity --check-relay-support
        exit 0
    fi
    ctest_status=0
    if [ "$AWS_GAMES" = true ]; then
        echo "Headless qualification: quick tests on the Mini, test games on AWS"
        run_phase headless-quick ctest --test-dir build --output-on-failure --no-tests=error --parallel 4 \
            -L headless -L nightly -LE network -R "$MAC_TESTS" \
            --output-junit "$GITHUB_WORKSPACE/build/macos-headless-mac-results.xml" || ctest_status=$?
        if [ "$ctest_status" -ne 0 ] && [ "$ctest_status" -ne 8 ]; then exit "$ctest_status"; fi
        build/bin/dunecity.app/Contents/MacOS/dunecity --check-relay-support
        # The workflow follows the AWS job outside the Mini gate, then merges and checks
        # every result (qualification-aws.py finish).
        exit 0
    fi
    # The hosted fallback cannot reach the AWS queue and plays every test game itself.
    # Single-game probes reserve two CTest slots: the Mini overlaps two, a hosted Mac plays one.
    TEST_SLOTS=2
    if [ "${RUNNER_ENVIRONMENT:-github-hosted}" = self-hosted ]; then TEST_SLOTS=4; fi
    echo "Headless qualification: ${RUNNER_ENVIRONMENT:-github-hosted}, $TEST_SLOTS CTest slots"
    run_phase headless-nightly ctest --test-dir build --output-on-failure --no-tests=error --parallel "$TEST_SLOTS" \
        -L headless -L nightly -LE network --output-junit "$GITHUB_WORKSPACE/build/macos-headless-results.xml" || ctest_status=$?
    # CTest 8 means test failures; only exact committed decisions can accept them.
    # Launch/configuration failures and incomplete/skipped XML still fail closed.
    if [ "$ctest_status" -ne 0 ] && [ "$ctest_status" -ne 8 ]; then exit "$ctest_status"; fi
    python3 scripts/release-automation.py check-headless --directory build --ctest-status "$ctest_status"
    build/bin/dunecity.app/Contents/MacOS/dunecity --check-relay-support
    exit 0
fi
if [ "$MODE" = release-ready ]; then
    run_phase integration ctest --test-dir build --output-on-failure --no-tests=error \
        --parallel "$CMAKE_BUILD_PARALLEL_LEVEL" -L integration -LE gui \
        --output-junit "$LANE_WORKSPACE/build/macos-integration-results.xml" || INTEGRATION_STATUS=$?
else
    run_phase integration ctest --test-dir build --output-on-failure --no-tests=error \
        --parallel "$CMAKE_BUILD_PARALLEL_LEVEL" -L integration -LE gui
fi
if [ "$STABLE" = ON ]; then
    command -v php >/dev/null || [ -x /opt/homebrew/bin/php ] || {
        echo '::error::Stable Mini lane requires PHP for the headless network tests'; exit 1; }
    run_phase network-tests ctest --test-dir build --output-on-failure --no-tests=error -L headless -L network \
        --output-junit "$POINTER_OUT/macos-network-results.xml"
    if grep -q '<skipped' "$POINTER_OUT/macos-network-results.xml"; then
        echo '::error::A headless network test was skipped on the Mini'; exit 1
    fi
fi
if [ "${TEST_TIER:-integration}" = nightly ]; then
    # Headless nightly is owned by qualify-release.yml; this lane owns GUI nightly.
    # perf_regression's budgets are calibrated on the Mini, which runs it below; on
    # hosted runners it failed on machine speed (16 and 17 November nightlies).
    run_phase nightly-gui-tests ctest --test-dir build --output-on-failure --no-tests=error --parallel 2 -L nightly -L gui \
        -E '^perf_regression$'
fi
build/bin/dunecity.app/Contents/MacOS/dunecity --check-relay-support
if [ "$STABLE" = ON ] || [ "${MACOS_SKIN_PROBE:-false}" = true ]; then
    # Calibrated GUI performance stays on Mini; bulk headless nightly runs hosted.
    run_phase performance-tests ctest --test-dir build --output-on-failure --no-tests=error -R '^perf_regression$'
    run_phase skin-tests python3 tests/skins/run-skin-probe.py --build-dir build \
        --output-dir "$RUNNER_TEMP/dunecity-skin-probe-$GITHUB_RUN_ID-$GITHUB_RUN_ATTEMPT"
    python3 scripts/check-build-deps.py build
fi
if [ "${PACKAGE_BUILD:-false}" != true ]; then exit 0; fi
VERSION=$(sed -n 's/^project(DuneCity VERSION \([0-9]*\.[0-9]*\.[0-9]*\).*/\1/p' CMakeLists.txt)
rm -f build/*-macOS.dmg build/*-macOS.zip build/macos-signing.json \
    build/macos-dmg-deferred.json build/macos-dmg-deferred.json.tmp
DEFER_DMG="${DUNECITY_MAC_DEFER_DMG:-false}"
if [ "$DEFER_DMG" = true ] && {
    [ "$STABLE" != OFF ] || { [ "${RUNNER_ENVIRONMENT:-}" != github-hosted ] && [ "$MODE" != release-ready ]; };
}; then
    echo '::error::DMG deferral requires dev identity on an unsigned hosted runner'
    exit 2
fi
cmake --install build --prefix "$RUNNER_TEMP/dunecity-mac-install" --config Release
if [ "$STABLE" = ON ]; then
    MAC_SIGNING_IDENTITY='Developer ID Application: Stefan van der Wel (34X7AYJZ93)'
    python3 scripts/unlock-macos-signing.py
    python3 scripts/package-signed-macos.py \
        --app "$RUNNER_TEMP/dunecity-mac-install/dunecity.app" --output "$SIGNED_OUT" \
        --identity "$MAC_SIGNING_IDENTITY" \
        --signing-keychain "$HOME/Library/Keychains/DuneCity-Signing.keychain-db" \
        --notary-profile DuneCityNotarization \
        --notary-keychain "$HOME/Library/Keychains/DuneCity-Signing.keychain-db"
    cp "$SIGNED_OUT/"*.dmg "$SIGNED_OUT/"*.zip build/
    # Read back the identity from the exact final ZIP, not the unsigned install tree.
    ditto -x -k "build/DuneCity-${VERSION}-macOS.zip" "$RUNNER_TEMP/dunecity-mac-signed-check"
    codesign --verify --deep --strict "$RUNNER_TEMP/dunecity-mac-signed-check/dunecity.app"
    codesign -dv --verbose=4 "$RUNNER_TEMP/dunecity-mac-signed-check/dunecity.app" 2> "$POINTER_OUT/signing-identity.txt"
    grep -Fx 'Authority=Developer ID Application: Stefan van der Wel (34X7AYJZ93)' "$POINTER_OUT/signing-identity.txt"
    grep -Fx 'TeamIdentifier=34X7AYJZ93' "$POINTER_OUT/signing-identity.txt"
    xcrun stapler validate "$RUNNER_TEMP/dunecity-mac-signed-check/dunecity.app"
    python3 - <<'PY'
import hashlib, json, os, pathlib, subprocess
def digest(path):
    h = hashlib.sha256()
    with path.open('rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            h.update(block)
    return h.hexdigest()
paths = list(pathlib.Path('build').glob('*-macOS.zip')) + list(pathlib.Path('build').glob('*-macOS.dmg'))
pathlib.Path('build/macos-signing.json').write_text(json.dumps({
    'sourceCommit': subprocess.check_output(['git', 'rev-parse', 'HEAD'], text=True).strip(),
    'identity': 'Developer ID Application: Stefan van der Wel (34X7AYJZ93)',
    'runId': os.environ['GITHUB_RUN_ID'],
    'sha256': {p.name: digest(p) for p in paths},
    'runAttempt': int(os.environ['GITHUB_RUN_ATTEMPT']),
}, indent=2) + '\n')
PY
else
    # Hosted staging is unsigned/ad-hoc; it never opens the Mini's signing keychain.
    if [ "$DEFER_DMG" != true ]; then (cd build && cpack -G DragNDrop -C Release); fi
    ditto -c -k --sequesterRsrc --keepParent "$RUNNER_TEMP/dunecity-mac-install/dunecity.app" \
        "build/DuneCity-${VERSION}-macOS.zip"
fi
# Full pointer logic is compiled only in this normal producer's existing cached
# frontend/build/SDK context. Nothing diagnostic enters the app or public assets.
POINTER_APP="$RUNNER_TEMP/dunecity-mac-install/dunecity.app"
if [ "$STABLE" = ON ]; then POINTER_APP="$RUNNER_TEMP/dunecity-mac-signed-check/dunecity.app"; fi
POINTER_ARGS=(--pointer-mapping --build-dir build --runtime-app "$POINTER_APP"
    --producer-inputs build/pointer-producer-inputs.json --package-zip "build/DuneCity-${VERSION}-macOS.zip"
    --export-pointer-artifact "build/pointer-diagnostic-${RUN_KEY}" --output-dir "$POINTER_OUT")
if [ "$STABLE" != ON ]; then
    python3 tests/menu/run-menu-probe.py "${POINTER_ARGS[@]}" --prepare-only
fi
if [ "$STABLE" = ON ]; then
    run_phase signed-dmg-verification bash scripts/verify-macos-dmg.sh "build/DuneCity-${VERSION}-macOS.dmg"
    # Prepare/export before checking console availability, so even an unavailable
    # desktop preserves the exact producer-built SDK/SDL fixture for recovery.
    run_phase pointer-preparation python3 tests/menu/run-menu-probe.py "${POINTER_ARGS[@]}" --prepare-only
    touch build/macos-pointer-pending
    # Keep environment coverage distinct from a game assertion. Own-window NSEvents
    # do not require global event-posting permission, but record that permission.
    export POINTER_OUT
    python3 - <<'PY'
import ctypes, json, os, pathlib, subprocess
out = pathlib.Path(os.environ['POINTER_OUT'])
try:
    cg = ctypes.CDLL('/System/Library/Frameworks/CoreGraphics.framework/CoreGraphics')
    display = cg.CGMainDisplayID()
    cg.CGDisplayPixelsWide.restype = cg.CGDisplayPixelsHigh.restype = ctypes.c_size_t
    geometry = [cg.CGDisplayPixelsWide(display), cg.CGDisplayPixelsHigh(display)]
    console_uid = pathlib.Path('/dev/console').stat().st_uid
    ready = console_uid == os.getuid() and min(geometry) > 0
    permission = bool(cg.CGPreflightPostEventAccess()) if hasattr(cg, 'CGPreflightPostEventAccess') else None
    evidence = dict(status='ready' if ready else 'blocked-environment', consoleUid=console_uid,
                    runnerUid=os.getuid(), displayPixels=geometry, globalEventPostingAllowed=permission)
except Exception as error:
    ready = False
    evidence = dict(status='blocked-environment', reason=str(error))
(out / 'environment.json').write_text(json.dumps(evidence, indent=2) + '\n')
if not ready:
    (out / 'gate-status.json').write_text(json.dumps(evidence, indent=2) + '\n')
    raise SystemExit('Packaged GUI coverage BLOCKED: no owned console desktop/display; see environment.json')
PY
    set +e
    run_phase pointer-gate env DUNECITY_NATIVE_POINTER_TEST=1 python3 tests/menu/run-menu-probe.py "${POINTER_ARGS[@]}" > "$POINTER_OUT/wrapper.log" 2>&1
    STATUS=$?
    set -e
    cat "$POINTER_OUT/wrapper.log"
    export STATUS
    python3 - <<'PY'
import json, os, pathlib
out = pathlib.Path(os.environ['POINTER_OUT'])
status = int(os.environ['STATUS'])
receipt = json.loads((out / 'gate-status.json').read_text())
state = receipt['status']
passed = status == 0 and state == 'passed' and receipt.get('releaseGateSatisfied') is True
print('Packaged pointer gate: ' + state)
if status == 0 and not passed:
    raise SystemExit('Pointer wrapper returned zero without the full native gate receipt')
PY
    if [ "$STATUS" -ne 0 ]; then
        for log in "$POINTER_OUT"/run-*.log; do [ ! -f "$log" ] || cat "$log"; done
        exit "$STATUS"
    fi
    rm -f build/macos-pointer-pending
fi
if [ "$DEFER_DMG" = true ]; then
    # Publish only after the real ZIP and producer-bound pointer export succeeded.
    # A partial write or failed retry must never authorize downstream DMG reuse.
    python3 - "$VERSION" <<'PY'
import hashlib, json, pathlib, re, subprocess, sys
version = sys.argv[1]
source = subprocess.check_output(['git', 'rev-parse', 'HEAD'], text=True).strip()
if not re.fullmatch(r'[0-9]+\.[0-9]+\.[0-9]+', version) or not re.fullmatch(r'[0-9a-f]{40}', source):
    raise SystemExit('Deferred DMG requires a numeric version and full source commit')
archive = pathlib.Path('build') / f'DuneCity-{version}-macOS.zip'
if not archive.is_file() or archive.stat().st_size == 0:
    raise SystemExit('Deferred DMG requires the real packaged app ZIP')
digest = hashlib.sha256()
with archive.open('rb') as stream:
    for block in iter(lambda: stream.read(1024 * 1024), b''):
        digest.update(block)
marker = pathlib.Path('build/macos-dmg-deferred.json')
pending = marker.with_suffix('.json.tmp')
pending.write_text(json.dumps(dict(schema=1, sourceCommit=source, version=version,
                                  zip=archive.name, sha256=digest.hexdigest()), indent=2) + '\n')
pending.replace(marker)
PY
else
    if [ "$STABLE" != ON ]; then bash scripts/verify-macos-dmg.sh build/DuneCity-*-macOS.dmg; fi
fi
if [ "$MODE" = release-ready ]; then exit "$INTEGRATION_STATUS"; fi
