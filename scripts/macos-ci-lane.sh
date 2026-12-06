#!/usr/bin/env bash
# Stable callers hold agent-workspace's shared heavy-work gate for this entire command.
set -euo pipefail
LANE_WORKSPACE="$GITHUB_WORKSPACE"
cd "$LANE_WORKSPACE"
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
export HOMEBREW_NO_AUTO_UPDATE=1 HOMEBREW_NO_INSTALL_CLEANUP=1 HOMEBREW_NO_ENV_HINTS=1
export CCACHE_BASEDIR="$LANE_WORKSPACE"
STABLE="${DUNECITY_RELEASE_BUILD:-OFF}"
RUN_KEY="${GITHUB_RUN_ID}-${GITHUB_RUN_ATTEMPT}"
export CMAKE_BUILD_PARALLEL_LEVEL=2
if [ "$STABLE" = ON ] || [ "${RUNNER_ENVIRONMENT:-}" = self-hosted ]; then
    export CMAKE_BUILD_PARALLEL_LEVEL=4
fi
TIMING_FILE="$LANE_WORKSPACE/build/macos-lane-timings.tsv"
mkdir -p "$(dirname "$TIMING_FILE")"
printf 'phase\tseconds\texit_code\n' > "$TIMING_FILE"
export DUNECITY_MAC_TIMING_FILE="$TIMING_FILE"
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
SIGNED_OUT="$RUNNER_TEMP/dunecity-mac-signed-${RUN_KEY}"
mkdir -p "$SIGNED_OUT"
if [ "${DUNECITY_MAC_RESUMED:-false}" = true ]; then
    [ "$STABLE" = ON ] || { echo '::error::Signed resume requires official identity'; exit 2; }
    python3 scripts/release-automation.py complete-macos-resume \
        --directory "$RUNNER_TEMP/dunecity-mac-resume-$RUN_KEY" --output build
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
    -DVCPKG_TARGET_TRIPLET=arm64-osx -DDUNECITY_BUILD_TESTS=OFF
run_phase compile cmake --build build --config Release --parallel "$CMAKE_BUILD_PARALLEL_LEVEL"
if [ "${PACKAGE_BUILD:-false}" != true ]; then exit 0; fi
VERSION=$(sed -n 's/^project(DuneCity VERSION \([0-9]*\.[0-9]*\.[0-9]*\).*/\1/p' CMakeLists.txt)
rm -f build/*-macOS.dmg build/*-macOS.zip build/macos-signing.json \
    build/macos-dmg-deferred.json build/macos-dmg-deferred.json.tmp
DEFER_DMG="${DUNECITY_MAC_DEFER_DMG:-false}"
if [ "$DEFER_DMG" = true ] && {
    [ "$STABLE" != OFF ] || [ "${RUNNER_ENVIRONMENT:-}" != github-hosted ];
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
    codesign -dv --verbose=4 "$RUNNER_TEMP/dunecity-mac-signed-check/dunecity.app" 2> "$SIGNED_OUT/signing-identity.txt"
    grep -Fx 'Authority=Developer ID Application: Stefan van der Wel (34X7AYJZ93)' "$SIGNED_OUT/signing-identity.txt"
    grep -Fx 'TeamIdentifier=34X7AYJZ93' "$SIGNED_OUT/signing-identity.txt"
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
if [ "$DEFER_DMG" = true ]; then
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
    run_phase dmg-verification bash scripts/verify-macos-dmg.sh build/DuneCity-*-macOS.dmg
fi
