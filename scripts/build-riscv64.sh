#!/usr/bin/env bash
# Cross-build the experimental Linux riscv64 package (VisionFive 2 class boards).
#
#   scripts/build-riscv64.sh OUTPUT_DIR
#
# Needs Docker and npm on the host. The build runs in an Ubuntu 22.04 container
# (glibc 2.35 baseline) with the GNU riscv64 cross toolchain, links every
# dependency statically except the board's own SDL2, runs the binary's runtime
# checks under qemu-user and writes DuneCity-VERSION-Linux-riscv64.tar.gz.
#
# DUNECITY_RISCV64_WORK names the Docker volume (or host directory) that keeps
# the vcpkg checkout, dependency archives, ccache and build tree between runs.
set -euo pipefail

TRIPLET=riscv64-linux-system-sdl

if [ "${1:-}" != --in-container ]; then
    [ $# -eq 1 ] || { echo "usage: $0 OUTPUT_DIR" >&2; exit 2; }
    ROOT=$(cd "$(dirname "$0")/.." && pwd)
    mkdir -p "$1"
    OUT=$(cd "$1" && pwd)
    # The p2pkit SDK headers are a configure-time dependency on every platform.
    if [ ! -f "$ROOT/platform/web/node_modules/p2pkit/emscripten/include/p2pkit-wasm/packet.h" ]; then
        npm ci --ignore-scripts --omit=dev --omit=optional --no-audit --no-fund --prefix "$ROOT/platform/web"
    fi
    exec docker run --rm \
        -v "$ROOT":/src:ro \
        -v "${DUNECITY_RISCV64_WORK:-dunecity-riscv64-work}":/work \
        -v "$OUT":/out \
        -e DUNECITY_RELEASE_BUILD="${DUNECITY_RELEASE_BUILD:-OFF}" \
        ubuntu:22.04 bash /src/scripts/build-riscv64.sh --in-container
fi

export DEBIAN_FRONTEND=noninteractive
apt-get update -qq
apt-get install -y -qq --no-install-recommends \
    ca-certificates git curl zip unzip tar make pkg-config perl python3 python3-pip \
    gcc g++ g++-riscv64-linux-gnu autoconf autoconf-archive automake libtool \
    linux-libc-dev ccache qemu-user binutils >/dev/null
# Ubuntu 22.04 ships CMake 3.22; vcpkg needs a newer one.
python3 -m pip install -q 'cmake>=3.31,<5' ninja

VERSION=$(sed -n 's/^project(DuneCity VERSION \([0-9.]*\).*/\1/p' /src/CMakeLists.txt)
BASELINE=$(python3 -c "import json; print(json.load(open('/src/vcpkg.json'))['builtin-baseline'])")

# The game's own manifest, minus what this target does not use: the test
# framework, Discord (no riscv64 client exists) and SDL2's desktop backends
# (SDL2 is only linked against here; the board supplies the real one).
mkdir -p /work/manifest
python3 - <<'PY'
import json
manifest = json.load(open('/src/vcpkg.json'))
name = lambda d: d if isinstance(d, str) else d['name']
manifest['dependencies'] = [d for d in manifest['dependencies']
                            if name(d) not in ('catch2', 'discord-rpc', 'sdl2')]
manifest['dependencies'].append({'name': 'sdl2', 'default-features': False})
text = json.dumps(manifest, indent=2) + '\n'
try:
    unchanged = open('/work/manifest/vcpkg.json').read() == text
except FileNotFoundError:
    unchanged = False
if not unchanged:
    open('/work/manifest/vcpkg.json', 'w').write(text)
PY

export VCPKG_ROOT=/work/vcpkg
# vcpkg's own CMake and Ninja downloads are x86-64 only; use the ones above.
export VCPKG_FORCE_SYSTEM_BINARIES=1
export VCPKG_DEFAULT_BINARY_CACHE=/work/vcpkg-archives
export CCACHE_DIR=/work/ccache CCACHE_BASEDIR=/work CCACHE_COMPILERCHECK=content
mkdir -p "$VCPKG_DEFAULT_BINARY_CACHE"
git config --global --add safe.directory '*'
[ -d "$VCPKG_ROOT/.git" ] || git clone -q --filter=blob:none https://github.com/microsoft/vcpkg "$VCPKG_ROOT"
if [ "$(git -C "$VCPKG_ROOT" rev-parse HEAD)" != "$BASELINE" ]; then
    git -C "$VCPKG_ROOT" fetch -q origin
    git -C "$VCPKG_ROOT" checkout -q "$BASELINE"
    rm -f "$VCPKG_ROOT/vcpkg"
fi
[ -x "$VCPKG_ROOT/vcpkg" ] || "$VCPKG_ROOT/bootstrap-vcpkg.sh" -disableMetrics

# The riscv64 linker (binutils 2.38) puts symbols that carry dynamic
# relocations into the executable's dynamic symbol table, including those of
# the statically linked C++ runtime. The board's GLES driver loads the
# system's libstdc++.so.6, which then binds to the game's copies (the shared
# empty string, exception vtables) and aborts with "free(): invalid size"
# while the video mode is set (issue #150). --exclude-libs,ALL keeps every
# static library's symbols private to the game.
cmake -S /src -B /work/build -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" \
    -DVCPKG_CHAINLOAD_TOOLCHAIN_FILE=/src/cmake/toolchains/riscv64-linux-gnu.cmake \
    -DVCPKG_MANIFEST_DIR=/work/manifest \
    -DVCPKG_OVERLAY_TRIPLETS=/src/cmake/vcpkg-triplets \
    -DVCPKG_TARGET_TRIPLET=$TRIPLET \
    -DVCPKG_INSTALLED_DIR=/work/vcpkg_installed \
    -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
    -DCMAKE_EXE_LINKER_FLAGS="-static-libstdc++ -static-libgcc -Wl,--exclude-libs,ALL" \
    -DCMAKE_CXX_STANDARD_LIBRARIES="-Wl,--push-state,-Bstatic,-latomic,--pop-state" \
    -DDUNECITY_ENABLE_PCH=OFF \
    -DDUNECITY_RELEASE_BUILD="$DUNECITY_RELEASE_BUILD" \
    -DDUNECITY_BUILD_TESTS=OFF
cmake --build /work/build

rm -rf /work/stage
mkdir -p /work/stage
cmake --install /work/build --prefix /work/stage/dunecity --strip
# The install rule bundles vcpkg's shared libraries next to the binary, ahead
# of the system's. Here that is the link-only SDL2 with no display backends.
# The fetched WebRTC library also installs its headers.
rm -rf /work/stage/dunecity/lib /work/stage/dunecity/include
install -m 755 /src/platform/riscv64/DuneCity.sh /work/stage/DuneCity.sh
install -m 644 /src/platform/riscv64/README.txt /work/stage/dunecity/README-riscv64.txt

# The package promises that only SDL2 and the C library come from the board.
BINARY=/work/stage/dunecity/bin/dunecity
NEEDED=$(riscv64-linux-gnu-readelf -d "$BINARY" | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p' | sort | tr '\n' ' ')
echo "Shared libraries needed: $NEEDED"
for LIBRARY in $NEEDED; do
    case "$LIBRARY" in
        libSDL2-2.0.so.0|libc.so.6|libm.so.6|libdl.so.2|libpthread.so.0|librt.so.1|ld-linux-riscv64-lp64d.so.1) ;;
        *) echo "Unexpected shared library dependency: $LIBRARY" >&2; exit 1 ;;
    esac
done
echo "Newest glibc symbol version: $(riscv64-linux-gnu-objdump -T "$BINARY" | grep -o 'GLIBC_[0-9.]*' | sort -uV | tail -1)"

# None of the static libraries may be visible to the board's libraries.
# One symbol each from libstdc++, libsupc++, zlib and OpenSSL.
EXPORTED=$(riscv64-linux-gnu-readelf -W --dyn-syms "$BINARY" | awk '$7 != "UND" {print $8}' \
    | grep -x -E '_ZNSs4_Rep20_S_empty_rep_storageE|_ZTVSt11logic_error|__cxa_throw|deflate|EVP_PKEY_free' || true)
if [ -n "$EXPORTED" ]; then
    echo "Static library symbols exported from the binary:" $EXPORTED >&2
    exit 1
fi

# Run the real binary under user-mode emulation against the SDL2 it was linked
# with. A failed check fails the build.
run() {
    echo "+ dunecity $*"
    (cd /work/stage/dunecity && HOME=/work/stage-home SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
        qemu-riscv64 -L /usr/riscv64-linux-gnu -E LD_LIBRARY_PATH=/work/vcpkg_installed/$TRIPLET/lib \
        bin/dunecity "$@")
}
rm -rf /work/stage-home && mkdir -p /work/stage-home
run --check-video-runtime
run --check-audio-runtime
run --check-relay-support

ARCHIVE="DuneCity-${VERSION}-Linux-riscv64.tar.gz"
tar -C /work/stage --owner=0 --group=0 -czf "/out/$ARCHIVE" DuneCity.sh dunecity
(cd /out && sha256sum "$ARCHIVE" > "$ARCHIVE.sha256")
echo "Wrote $ARCHIVE"
