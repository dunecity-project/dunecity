#!/usr/bin/env python3
"""Prepare the existing native builder-seat harness, without changing game sources.

Public API: prepare(root, build_dir, runtime_dir, jobs=4) -> JSON-compatible dict.
Preparation requires an immutable Git checkout. Games use the returned runtime
build_dir and probe with --prebuilt-probe; they never compile inside that runtime.
"""
from __future__ import annotations

import argparse
from contextlib import contextmanager, redirect_stdout
import fcntl
import hashlib
import importlib.util
import io
import json
import os
from pathlib import Path
import platform
import re
import shutil
import signal
import stat
import subprocess
import sys
import tarfile
import tempfile
import urllib.request
from datetime import datetime, timezone

DEFAULT_PIN_URL = "https://dunelegacy.com/dune-bench/source.json"


def native_roster(line):
    marker = 'AGENT_SEAT_ROSTER:'
    if marker not in line:
        return None
    return dict(re.findall(r'([a-z_]+)=([^\s]+)', line.split(marker, 1)[1]))


def observer_roster(rows, *, house, player_class, preset, game_id):
    """Require the marker guarded natively by one matching QuantBot and no humans."""
    iterator = iter(rows)
    row = next(iterator, None)
    expected = dict(house=str(house), **{'class': player_class}, preset=preset,
                    registered_humans='0', observing='1', plan_building_sites='1',
                    plain_control='0', game_id=game_id, match_id=game_id)
    if row is None or next(iterator, None) is not None or any(
            row.get(key) != value for key, value in expected.items()):
        raise ValueError('Native observer must prove the requested sole QuantBot, zero humans and canonical permissions')
    return row


FORMAT = 1
BUILD_RECIPE = "dune-bench-native-release-v1"
RECIPE = "dune-bench-native-observer-release-v1"
SEAT_ROUTE = "observer"
FIXTURE = "size=64,base=medium,army=0,city=0,seed=7301,tech=9,credits=3000,symmetric=1"
CONTROL_FIXTURE_ID = "observer-vanilla-64-7301-symmetric-medium-hard-atreides-seed43-60s-v1"
RUNTIME_ID_FIELDS = ("recipe", "seat_route", "source_sha", "binary_sha256", "data_sha256")


def _hash(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def _digest(value) -> str:
    return hashlib.sha256(json.dumps(value, sort_keys=True, separators=(",", ":")).encode()).hexdigest()


def _atomic_json(path: Path, value) -> None:
    descriptor, temporary = tempfile.mkstemp(prefix="." + path.name + "-", dir=path.parent)
    try:
        with os.fdopen(descriptor, "w") as stream:
            json.dump(value, stream, indent=2, sort_keys=True)
            stream.write("\n")
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(temporary, path)
    finally:
        Path(temporary).unlink(missing_ok=True)


def _git(root: Path, *args) -> bytes:
    return subprocess.check_output(["git", "-C", str(root), *args], stderr=subprocess.PIPE)


def _documentation(name: str) -> bool:
    path = Path(name)
    return name.startswith("docs/") or (len(path.parts) == 1 and path.suffix.lower() == ".md")


def _source_identity(root: Path) -> dict:
    if Path(os.fsdecode(_git(root, "rev-parse", "--show-toplevel")).strip()).resolve() != root:
        raise ValueError("root must be the Git checkout root")
    source_sha = _git(root, "rev-parse", "--verify", "HEAD^{commit}").decode().strip()
    if not re.fullmatch(r"[0-9a-f]{40}", source_sha):
        raise ValueError("A real full Git source SHA is required")
    for name in ("DUNE_BENCH_SOURCE_SHA", "DUNECITY_SOURCE_SHA", "SOURCE_SHA", "GITHUB_SHA"):
        if os.environ.get(name) and os.environ[name] != source_sha:
            raise ValueError(f"{name} differs from Git HEAD; source SHA overrides are not accepted")
    changed = [os.fsdecode(name) for name in
               _git(root, "diff", "--name-only", "--no-renames", "-z", "HEAD", "--").split(b"\0")
               if name and not _documentation(os.fsdecode(name))]
    if changed:
        raise ValueError("Dirty build inputs (including index): " + ", ".join(changed[:10]))
    # Do not rely on Git's stat cache, assume-unchanged flags or a clean index.
    # Verify every build input against the committed blob while hashing its bytes.
    files = {}
    for entry in _git(root, "ls-tree", "-rz", "--full-tree", source_sha).split(b"\0"):
        if not entry:
            continue
        metadata, encoded_name = entry.split(b"\t", 1)
        mode, kind, blob = metadata.decode().split()
        name = os.fsdecode(encoded_name)
        if _documentation(name):
            continue
        if kind != "blob":
            raise ValueError(f"Unsupported non-blob source input: {name}")
        path = root / name
        info = path.lstat()
        git_hash = hashlib.sha1()
        digest = hashlib.sha256()
        if mode == "120000":
            if not path.is_symlink() or not path.resolve(strict=True).is_relative_to(root):
                raise ValueError(f"Missing or escaping source symlink: {name}")
            data = os.fsencode(os.readlink(path))
            git_hash.update(b"blob " + str(len(data)).encode() + b"\0" + data)
            digest.update(data)
        else:
            if not stat.S_ISREG(info.st_mode) or bool(info.st_mode & 0o111) != (mode == "100755"):
                raise ValueError(f"Source type or executable mode changed: {name}")
            git_hash.update(b"blob " + str(info.st_size).encode() + b"\0")
            with path.open("rb") as stream:
                for chunk in iter(lambda: stream.read(1024 * 1024), b""):
                    git_hash.update(chunk)
                    digest.update(chunk)
        if git_hash.hexdigest() != blob:
            # Files with .gitattributes eol=crlf (such as Windows .cmd scripts) are stored as LF blobs
            # and checked out with CRLF. Accept an exact CRLF-to-LF blob match.
            lf = path.read_bytes().replace(b"\r\n", b"\n") if mode != "120000" else None
            if lf is None or hashlib.sha1(b"blob " + str(len(lf)).encode() + b"\0" + lf).hexdigest() != blob:
                raise ValueError(f"Dirty build input: {name}")
        files[name] = {"mode": mode, "sha256": digest.hexdigest()}
    # Include ignored additions too: CMake copies whole data/mod directories.
    extras = _git(root, "ls-files", "--others", "-z",
                  "--exclude=platform/web/node_modules/", "--exclude=**/__pycache__/",
                  "--exclude=*.pyc", "--exclude=*.pyo").split(b"\0")
    dirty = [os.fsdecode(name) for name in extras if name and not _documentation(os.fsdecode(name))]
    if dirty:
        raise ValueError("Untracked build inputs: " + ", ".join(dirty[:10]))
    return {"source_sha": source_sha, "build_inputs_sha256": _digest(files)}


def _coordination_lock(name: str) -> bool:
    return name == "build/.cache-reader.lock" or re.fullmatch(r"build/headless-mod-cache/[0-9a-f]{64}\.lock", name) is not None


def _inventory(directory: Path, *, locks=False) -> dict:
    if directory.is_symlink() or not directory.is_dir():
        raise ValueError(f"Missing or linked runtime/dependency directory: {directory}")
    result = {}
    for base, directories, names in os.walk(directory, followlinks=False):
        for name in sorted(directories + names):
            path = Path(base) / name
            info = path.lstat()
            if stat.S_ISLNK(info.st_mode):
                raise ValueError(f"Linked runtime or dependency input: {path}")
            if stat.S_ISREG(info.st_mode):
                relative = path.relative_to(directory).as_posix()
                if locks or not _coordination_lock(relative):
                    result[relative] = {"sha256": _hash(path), "executable": bool(info.st_mode & 0o111)}
            elif not stat.S_ISDIR(info.st_mode):
                raise ValueError(f"Non-regular runtime input: {path}")
    return result


def _module(path: Path, name: str):
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:
        raise ImportError(str(path))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def _environment(root: Path) -> dict:
    # Neither benchmark runs nor rule-seeding may inherit experiments or a user's profile.
    env = {name: value for name, value in os.environ.items()
           if not name.startswith(("BALANCE_", "AGENT_SEAT_", "DUNECITY_", "DUNE_BENCH_"))}
    env.pop("MINIMAX_API_KEY", None)
    # npm 12 refuses git dependencies by default; the locked p2pkit SDK is one.
    env.update(PYTHONDONTWRITEBYTECODE="1", CCACHE_BASEDIR=str(root), CCACHE_COMPILERCHECK="content",
               SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy", SDL_RENDER_DRIVER="software",
               npm_config_allow_git="all")
    return env


def _run(command, *, cwd: Path, env: dict, log: Path) -> str:
    print("+ " + " ".join(map(str, command)), file=sys.stderr, flush=True)
    done = subprocess.run(list(map(str, command)), cwd=cwd, env=env, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, text=True, errors="replace")
    with log.open("a") as stream:
        stream.write("+ " + " ".join(map(str, command)) + "\n" + done.stdout)
    if done.returncode:
        raise RuntimeError(f"Preparation command exited {done.returncode}; diagnostics: {log}\n{done.stdout[-6000:]}")
    return done.stdout


def _cache(build: Path, root: Path) -> dict:
    result = {}
    for line in (build / "CMakeCache.txt").read_text().splitlines():
        if line and not line.startswith(("#", "//")) and "=" in line and ":" in line.split("=", 1)[0]:
            key, value = line.split("=", 1)
            result[key.split(":", 1)[0]] = value
    expected = {"CMAKE_HOME_DIRECTORY": str(root), "CMAKE_CACHEFILE_DIR": str(build),
                "CMAKE_GENERATOR": "Ninja", "CMAKE_BUILD_TYPE": "Release",
                "DUNECITY_BUILD_TESTS": "OFF", "DUNECITY_DIRECT_P2P": "OFF", "DUNECITY_SANITIZE": "OFF"}
    for name, value in expected.items():
        if result.get(name) != value:
            raise ValueError(f"Stale/relocated/incompatible CMake cache: {name}={result.get(name)!r}, expected {value!r}")
    return result


def _data_files(files: dict) -> dict:
    return {name: value for name, value in files.items()
            if "/Contents/Resources/" in name
            or name.startswith(("build/bin/data/", "build/bin/config/", "build/bin/mods/",
                                "build/bin/imported_sprites/", "build/share/DuneCity/"))
            or (name.startswith("build/headless-mod-cache/") and "/mods/" in name)}


@contextmanager
def _lock(path: Path):
    with path.open("a+b") as stream:
        fcntl.flock(stream, fcntl.LOCK_EX)
        yield


def _seal(directory: Path, *, include_root: bool = True) -> None:
    for base, directories, files in os.walk(directory, topdown=False):
        for name in files:
            path = Path(base) / name
            # Harness flock coordination is not game data. Existing lock files
            # must stay openable a+b; no runtime payload is writable.
            coordinate = _coordination_lock(path.relative_to(directory).as_posix())
            path.chmod(0o600 if coordinate else (0o555 if path.stat().st_mode & 0o111 else 0o444))
        for name in directories:
            (Path(base) / name).chmod(0o555)
    if include_root:
        directory.chmod(0o555)


def _norm_arch(machine: str) -> str:
    m = machine.lower()
    if m in ("arm64", "aarch64"):
        return "arm64"
    if m in ("x86_64", "amd64"):
        return "x64"
    return m


def platform_tag() -> str:
    system = platform.system().lower()
    os_name = "macos" if system == "darwin" else system
    return f"{os_name}-{_norm_arch(platform.machine())}"


def _harness_dir(root: Path) -> Path:
    candidate = root / "scenarios/harness"
    if (candidate / "agent_seat.py").is_file():
        return candidate
    here = Path(__file__).resolve().parent
    # Desktop app layout: <app>/agent/bench/tools/prepare.py -> <app>/agent
    app_agent = here.parents[1]
    if (app_agent / "agent_seat.py").is_file():
        return app_agent
    return candidate


def _validate_portable_runtime(runtime: dict, runtime_dir: Path, *, expected_source_sha: str | None = None) -> dict:
    runtime_dir = Path(runtime_dir).resolve()
    if runtime.get("format") != FORMAT or runtime.get("recipe") != RECIPE:
        raise ValueError("Unsupported runtime manifest")
    if runtime.get("seat_route") != SEAT_ROUTE or runtime.get("build_recipe") != BUILD_RECIPE:
        raise ValueError("Runtime must use the detached observer recipe; human runtimes cannot be reused")
    if not runtime.get("portable"):
        raise ValueError("Runtime is not a portable prebuilt runtime")
    source_sha = runtime.get("source_sha", "")
    if not re.fullmatch(r"[0-9a-f]{40}", source_sha):
        raise ValueError("Portable runtime lacks a valid full Git source SHA")
    if expected_source_sha and source_sha != expected_source_sha:
        raise ValueError(f"Portable runtime source SHA {source_sha} differs from expected {expected_source_sha}")
    if runtime["platform_details"]["system"].lower() != platform.system().lower():
        raise ValueError("Portable runtime belongs to a different operating system")
    if _norm_arch(runtime["platform_details"]["machine"]) != _norm_arch(platform.machine()):
        raise ValueError("Portable runtime belongs to a different machine architecture")
    if (runtime_dir / "runtime.json").stat().st_mode & 0o222:
        raise ValueError("Writable runtime manifest")
    resolved = dict(runtime)
    resolved["runtime_dir"] = str(runtime_dir)
    for key, rel_key in (("probe", "probe_rel"), ("game_binary", "game_binary_rel"),
                         ("build_dir", "build_dir_rel"), ("mod_cache", "mod_cache_rel")):
        rel = runtime.get(rel_key)
        if not isinstance(rel, str) or not rel or Path(rel).is_absolute() or ".." in Path(rel).parts:
            raise ValueError(f"Invalid portable runtime relative path: {rel_key}")
        path = (runtime_dir / rel).resolve(strict=True)
        if not path.is_relative_to(runtime_dir):
            raise ValueError(f"Runtime path escapes immutable payload: {key}")
        resolved[key] = str(path)
    for base, _, _ in os.walk(runtime_dir):
        if Path(base).stat().st_mode & 0o222:
            raise ValueError(f"Writable runtime directory: {base}")
    files = _inventory(runtime_dir)
    files.pop("runtime.json", None)
    if files != runtime.get("files"):
        raise ValueError("Portable runtime files changed; arbitrary or mutable supplied binaries are not accepted")
    for name in files:
        if (runtime_dir / name).stat().st_mode & 0o222:
            raise ValueError(f"Writable runtime payload: {name}")
        if (runtime_dir / name).stat().st_nlink != 1:
            raise ValueError(f"Hardlinked runtime payload: {name}")
    if _hash(Path(resolved["probe"])) != runtime["binary_sha256"]:
        raise ValueError("Probe binary hash differs")
    if _hash(Path(resolved["game_binary"])) != runtime["game_binary_sha256"]:
        raise ValueError("Ordinary game binary hash differs")
    if _digest(_data_files(files)) != runtime["data_sha256"]:
        raise ValueError("Runtime data hash differs")
    return resolved


def _bundle_macos_dylibs(staging: Path, binaries: list[Path]) -> None:
    """Copy non-system macOS dylibs into Contents/Frameworks and rewrite load paths to @executable_path."""
    app_contents = binaries[0].parents[1]  # .../dunecity.app/Contents
    frameworks = app_contents / "Frameworks"
    frameworks.mkdir(parents=True, exist_ok=True)
    queue = list(binaries)
    seen = set()
    bundled: dict[str, Path] = {}
    while queue:
        current = queue.pop(0)
        key = str(current.resolve())
        if key in seen:
            continue
        seen.add(key)
        out = subprocess.check_output(["otool", "-L", str(current)], text=True)
        for line in out.splitlines()[1:]:
            dep = line.strip().split(" (", 1)[0]
            if not dep or dep.startswith(("/System/", "/usr/lib/", "@rpath/", "@executable_path/", "@loader_path/")):
                continue
            dep_path = Path(dep)
            if not dep_path.is_file():
                continue
            real_dep = dep_path.resolve()
            dest_name = dep_path.name
            dest = frameworks / dest_name
            if dest_name not in bundled:
                shutil.copy2(real_dep, dest)
                dest.chmod(0o755)
                subprocess.run(["install_name_tool", "-id", f"@loader_path/{dest_name}", str(dest)],
                               check=True, stderr=subprocess.DEVNULL)
                bundled[dest_name] = dest
                queue.append(dest)
            new_ref = f"@loader_path/{dest_name}" if current.parent == frameworks else f"@executable_path/../Frameworks/{dest_name}"
            subprocess.run(["install_name_tool", "-change", dep, new_ref, str(current)],
                           check=True, stderr=subprocess.DEVNULL)
    for target in list(bundled.values()) + binaries:
        subprocess.run(["codesign", "--force", "--sign", "-", str(target)], check=True,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def _bundle_linux_libs(staging: Path, binaries: list[Path]) -> None:
    """Copy non-core Linux shared libraries into build/lib and rewrite RPATH when patchelf is available."""
    patchelf = shutil.which("patchelf")
    ldd = shutil.which("ldd")
    if not patchelf or not ldd:
        return
    lib_dir = staging / "build/lib"
    lib_dir.mkdir(parents=True, exist_ok=True)
    # Keep core libc/loader/C++ runtime from the host system; bundle SDL2, miniupnpc, curl, etc.
    system_prefixes = (
        "linux-vdso.", "ld-linux", "libc.so", "libm.so", "libdl.so", "librt.so",
        "libpthread.so", "libresolv.so", "libgcc_s.so", "libstdc++.so",
    )
    copied: dict[str, Path] = {}
    queue = list(binaries)
    seen = set()
    while queue:
        current = queue.pop(0)
        key = str(current.resolve())
        if key in seen:
            continue
        seen.add(key)
        out = subprocess.check_output([ldd, str(current)], text=True, errors="replace")
        for line in out.splitlines():
            if "=>" not in line:
                continue
            parts = line.split("=>", 1)[1].strip().split()
            if not parts or not parts[0].startswith("/"):
                continue
            src = Path(parts[0])
            name = line.split("=>", 1)[0].strip()
            if any(name.startswith(prefix) for prefix in system_prefixes) or not src.is_file():
                continue
            if name not in copied:
                dest = lib_dir / name
                shutil.copy2(src.resolve(), dest)
                dest.chmod(0o755)
                copied[name] = dest
                queue.append(dest)
    for binary in binaries:
        subprocess.run([patchelf, "--set-rpath", "$ORIGIN/../lib", str(binary)], check=True)
    for lib in copied.values():
        subprocess.run([patchelf, "--set-rpath", "$ORIGIN", str(lib)], check=True)


def package_runtime(runtime_dir: Path, archive_path: Path) -> dict:
    """Package a sealed Dune Bench runtime into a self-contained deterministic portable .tar.gz archive."""
    runtime_dir = Path(runtime_dir).resolve()
    archive_path = Path(archive_path).resolve()
    runtime = json.loads((runtime_dir / "runtime.json").read_text())
    files = _inventory(runtime_dir)
    files.pop("runtime.json", None)
    if files != runtime.get("files"):
        raise ValueError("Runtime files do not match runtime.json; cannot package")
    if _hash(Path(runtime["probe"])) != runtime["binary_sha256"]:
        raise ValueError("Probe binary hash differs")
    if _hash(Path(runtime["game_binary"])) != runtime["game_binary_sha256"]:
        raise ValueError("Ordinary game binary hash differs")
    if _digest(_data_files(files)) != runtime["data_sha256"]:
        raise ValueError("Runtime data hash differs")

    probe_rel = Path(runtime["probe"]).relative_to(runtime_dir).as_posix()
    game_rel = Path(runtime["game_binary"]).relative_to(runtime_dir).as_posix()
    build_rel = Path(runtime["build_dir"]).relative_to(runtime_dir).as_posix()
    mod_rel = Path(runtime["mod_cache"]).relative_to(runtime_dir).as_posix()

    archive_path.parent.mkdir(parents=True, exist_ok=True)
    staging = Path(tempfile.mkdtemp(prefix=".dune-bench-pkg-", dir=archive_path.parent))
    fd, tmp_name = tempfile.mkstemp(prefix="." + archive_path.name + "-", dir=archive_path.parent)
    os.close(fd)
    try:
        for rel in sorted(files):
            src = runtime_dir / rel
            dest = staging / rel
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(src, dest)
            dest.chmod(0o755 if files[rel]["executable"] else 0o644)
        binaries = [staging / probe_rel, staging / game_rel]
        if sys.platform == "darwin":
            _bundle_macos_dylibs(staging, binaries)
        elif sys.platform == "linux":
            _bundle_linux_libs(staging, binaries)

        pkg_probe_sha = _hash(staging / probe_rel)
        pkg_game_sha = _hash(staging / game_rel)
        # Relocating/bundling libraries updates the probe binary's SHA-256 without changing rules;
        # re-key the seeded headless-mod-cache manifest to the relocated probe hash.
        mod_cache_staging = staging / mod_rel
        if mod_cache_staging.is_dir():
            for child in list(mod_cache_staging.iterdir()):
                manifest_path = child / "manifest.json"
                if child.is_dir() and manifest_path.is_file():
                    mdata = json.loads(manifest_path.read_text())
                    ident = mdata.get("identity")
                    if isinstance(ident, dict) and ident.get("binary") != pkg_probe_sha:
                        ident["binary"] = pkg_probe_sha
                        new_key = hashlib.sha256(json.dumps(ident, sort_keys=True).encode()).hexdigest()
                        manifest_path.write_text(json.dumps(mdata, indent=2, sort_keys=True) + "\n")
                        if new_key != child.name:
                            child.rename(mod_cache_staging / new_key)

        pkg_files = _inventory(staging)
        pkg_data_sha = _digest(_data_files(pkg_files))

        portable = {key: value for key, value in runtime.items()
                    if key not in ("source_root", "native_build_dir", "runtime_dir",
                                   "build_dir", "probe", "game_binary", "mod_cache",
                                   "configure_command", "build_command")}
        portable["portable"] = True
        portable["platform_tag"] = platform_tag()
        portable["build_dir_rel"] = build_rel
        portable["probe_rel"] = probe_rel
        portable["game_binary_rel"] = game_rel
        portable["mod_cache_rel"] = mod_rel
        portable["binary_sha256"] = pkg_probe_sha
        portable["probe_sha256"] = pkg_probe_sha
        portable["game_binary_sha256"] = pkg_game_sha
        portable["data_sha256"] = pkg_data_sha
        portable["files"] = pkg_files
        if isinstance(portable.get("compiler"), dict):
            portable["compiler"] = {
                lang: {**info, "path": Path(info["path"]).name}
                for lang, info in portable["compiler"].items()
            }
        manifest_bytes = (json.dumps(portable, indent=2, sort_keys=True) + "\n").encode("utf-8")

        with tarfile.open(tmp_name, "w:gz", format=tarfile.PAX_FORMAT) as tar:
            info = tarfile.TarInfo(name="runtime.json")
            info.size = len(manifest_bytes)
            info.mode = 0o444
            info.mtime = 0
            info.uid = 0
            info.gid = 0
            info.uname = ""
            info.gname = ""
            tar.addfile(info, io.BytesIO(manifest_bytes))
            for rel in sorted(pkg_files):
                src = staging / rel
                st = src.stat()
                tinfo = tarfile.TarInfo(name=rel)
                tinfo.size = st.st_size
                tinfo.mode = 0o555 if pkg_files[rel]["executable"] else 0o444
                tinfo.mtime = 0
                tinfo.uid = 0
                tinfo.gid = 0
                tinfo.uname = ""
                tinfo.gname = ""
                with src.open("rb") as stream:
                    tar.addfile(tinfo, stream)
        os.replace(tmp_name, archive_path)
    finally:
        Path(tmp_name).unlink(missing_ok=True)
        if staging.exists():
            shutil.rmtree(staging, ignore_errors=True)

    return {
        "archive": str(archive_path),
        "sha256": _hash(archive_path),
        "size_bytes": archive_path.stat().st_size,
        "platform_tag": portable["platform_tag"],
        "source_sha": portable["source_sha"],
        "game_version": portable["game_version"],
        "binary_sha256": portable["binary_sha256"],
        "data_sha256": portable["data_sha256"],
    }


def unpack_runtime(source: str | Path, runtime_dir: Path, *,
                   expected_sha256: str | None = None,
                   expected_source_sha: str | None = None) -> dict:
    """Download/verify and unpack a portable prebuilt Dune Bench runtime."""
    if sys.platform not in ("darwin", "linux"):
        raise ValueError("The private native seat transport requires macOS or Linux")
    runtime_dir = Path(runtime_dir).resolve()
    runtime_dir.parent.mkdir(parents=True, exist_ok=True)
    with _lock(runtime_dir.parent / ("." + runtime_dir.name + ".prepare.lock")):
        if runtime_dir.exists():
            existing = json.loads((runtime_dir / "runtime.json").read_text())
            return _validate_portable_runtime(existing, runtime_dir, expected_source_sha=expected_source_sha)
        source_str = str(source)
        downloaded = None
        try:
            if source_str.startswith(("https://", "http://")):
                if not source_str.startswith("https://") and not source_str.startswith("http://127.0.0.1"):
                    raise ValueError("Prebuilt runtime URLs must use https://")
                fd, tmp_dl = tempfile.mkstemp(prefix=".dune-bench-runtime-", suffix=".tar.gz", dir=runtime_dir.parent)
                os.close(fd)
                downloaded = Path(tmp_dl)
                print(f"Downloading prebuilt runtime from {source_str} ...", file=sys.stderr, flush=True)
                req = urllib.request.Request(source_str, headers={"user-agent": "dune-bench"})
                with urllib.request.urlopen(req, timeout=180) as resp, downloaded.open("wb") as out:
                    shutil.copyfileobj(resp, out, 1024 * 1024)
                archive_path = downloaded
            else:
                archive_path = Path(source_str).resolve()
                if not archive_path.is_file():
                    raise ValueError(f"Runtime archive not found: {archive_path}")
            actual_sha = _hash(archive_path)
            if expected_sha256 and actual_sha != expected_sha256.lower():
                raise ValueError(f"Prebuilt runtime archive SHA-256 mismatch: got {actual_sha}, expected {expected_sha256}")
            staging = Path(tempfile.mkdtemp(prefix="." + runtime_dir.name + ".incoming-", dir=runtime_dir.parent))
            try:
                with tarfile.open(archive_path, "r:gz") as tar:
                    for member in tar.getmembers():
                        member_path = Path(member.name)
                        if member_path.is_absolute() or ".." in member_path.parts or not member.name:
                            raise ValueError(f"Unsafe archive entry path: {member.name}")
                        if member.issym() or member.islnk() or not (member.isfile() or member.isdir()):
                            raise ValueError(f"Unsupported non-regular archive entry: {member.name}")
                        dest = (staging / member_path).resolve()
                        if not dest.is_relative_to(staging.resolve()):
                            raise ValueError(f"Archive entry escapes staging directory: {member.name}")
                        if member.isdir():
                            dest.mkdir(parents=True, exist_ok=True)
                        else:
                            dest.parent.mkdir(parents=True, exist_ok=True)
                            src_stream = tar.extractfile(member)
                            if src_stream is None:
                                raise ValueError(f"Cannot read archive entry: {member.name}")
                            with src_stream, dest.open("wb") as out:
                                shutil.copyfileobj(src_stream, out, 1024 * 1024)
                            dest.chmod(0o755 if (member.mode & 0o111) else 0o644)
                manifest_file = staging / "runtime.json"
                if not manifest_file.is_file():
                    raise ValueError("Prebuilt runtime archive is missing runtime.json")
                runtime = json.loads(manifest_file.read_text())
                if not runtime.get("portable"):
                    raise ValueError("Runtime archive manifest is not marked portable")
                build_dir = staging / runtime["build_dir_rel"]
                build_dir.mkdir(parents=True, exist_ok=True)
                cache_owner = build_dir.stat()
                _atomic_json(build_dir / ".cache-reader.lock",
                             {"format": 1, "root": [cache_owner.st_dev, cache_owner.st_ino], "uid": os.getuid()})
                mod_cache_dir = staging / runtime["mod_cache_rel"]
                if mod_cache_dir.is_dir():
                    for child in sorted(mod_cache_dir.iterdir()):
                        if child.is_dir() and re.fullmatch(r"[0-9a-f]{64}", child.name):
                            (mod_cache_dir / f"{child.name}.lock").touch()
                # Record local resolved paths while preserving portable=True and *_rel fields.
                runtime["runtime_dir"] = str(runtime_dir)
                runtime["build_dir"] = str(runtime_dir / runtime["build_dir_rel"])
                runtime["probe"] = str(runtime_dir / runtime["probe_rel"])
                runtime["game_binary"] = str(runtime_dir / runtime["game_binary_rel"])
                runtime["mod_cache"] = str(runtime_dir / runtime["mod_cache_rel"])
                _atomic_json(manifest_file, runtime)
                _seal(staging, include_root=False)
                os.rename(staging, runtime_dir)
                runtime_dir.chmod(0o555)
            finally:
                if staging.exists():
                    for directory, _, _ in os.walk(staging):
                        Path(directory).chmod(0o755)
                    shutil.rmtree(staging)
        finally:
            if downloaded is not None:
                downloaded.unlink(missing_ok=True)
        loaded = json.loads((runtime_dir / "runtime.json").read_text())
        return _validate_portable_runtime(loaded, runtime_dir, expected_source_sha=expected_source_sha)


def fetch_prebuilt_runtime(runtime_dir: Path, *, pin_url: str = DEFAULT_PIN_URL,
                           runtime_url: str | None = None, runtime_sha256: str | None = None,
                           expected_source_sha: str | None = None) -> dict | None:
    """Resolve and unpack a prebuilt runtime from an explicit URL/file or source.json pin."""
    runtime_dir = Path(runtime_dir).resolve()
    if runtime_dir.exists() and (runtime_dir / "runtime.json").is_file():
        existing = json.loads((runtime_dir / "runtime.json").read_text())
        if existing.get("portable"):
            return _validate_portable_runtime(existing, runtime_dir, expected_source_sha=expected_source_sha)
    if runtime_url:
        return unpack_runtime(runtime_url, runtime_dir, expected_sha256=runtime_sha256,
                              expected_source_sha=expected_source_sha)
    req = urllib.request.Request(pin_url, headers={"user-agent": "dune-bench"})
    with urllib.request.urlopen(req, timeout=30) as response:
        pin = json.load(response)
    runtimes = pin.get("runtimes")
    if not isinstance(runtimes, dict):
        return None
    entry = runtimes.get(platform_tag())
    if not isinstance(entry, dict) or not entry.get("url") or not entry.get("sha256"):
        return None
    entry_sha = entry.get("source_sha") or pin.get("source_sha")
    if expected_source_sha and entry_sha and entry_sha != expected_source_sha:
        return None
    return unpack_runtime(entry["url"], runtime_dir, expected_sha256=entry["sha256"],
                          expected_source_sha=expected_source_sha or entry_sha)


def load_runtime(runtime_dir: Path, root: Path | None = None) -> dict:
    """Validate and load an existing sealed runtime (either portable/prebuilt or source-built)."""
    runtime_dir = Path(runtime_dir).resolve()
    runtime = json.loads((runtime_dir / "runtime.json").read_text())
    if runtime.get("portable"):
        return _validate_portable_runtime(runtime, runtime_dir)
    if root is None:
        raise ValueError("Non-portable runtime requires a Git source checkout")
    root = Path(root).resolve()
    identity = _source_identity(root)
    return _validate_runtime(runtime, root, runtime_dir, identity, runtime["preparation_sources"])


def _validate_runtime(runtime: dict, root: Path, runtime_dir: Path, identity: dict, preparation_sources: dict) -> dict:
    if runtime.get("format") != FORMAT or runtime.get("recipe") != RECIPE:
        raise ValueError("Unsupported runtime manifest")
    if runtime.get("seat_route") != SEAT_ROUTE or runtime.get("build_recipe") != BUILD_RECIPE:
        raise ValueError("Runtime must use the detached observer recipe; human runtimes cannot be reused")
    if runtime.get("runtime_dir") != str(runtime_dir) or runtime.get("source_root") != str(root):
        raise ValueError("Runtime was relocated or belongs to a different source checkout")
    if any(runtime.get(key) != value for key, value in identity.items()):
        raise ValueError("Runtime source identity changed; use a new runtime directory")
    if runtime.get("preparation_sources") != preparation_sources:
        raise ValueError("Runtime preparation sources changed; use a new runtime directory")
    if runtime["platform_details"]["machine"] != platform.machine():
        raise ValueError("Runtime belongs to a different machine architecture")
    for compiler in runtime["compiler"].values():
        if _hash(Path(compiler["path"])) != compiler["sha256"]:
            raise ValueError("Runtime compiler identity changed")
        if subprocess.check_output([compiler["path"], "--version"], text=True).strip() != compiler["version"]:
            raise ValueError("Runtime compiler version changed")
    if (runtime_dir / "runtime.json").stat().st_mode & 0o222:
        raise ValueError("Writable runtime manifest")
    for key in ("probe", "game_binary", "build_dir", "mod_cache"):
        path = Path(runtime[key])
        if path.resolve(strict=True) != path or not path.is_relative_to(runtime_dir):
            raise ValueError(f"Runtime path escapes immutable payload: {key}")
    for base, directories, _ in os.walk(runtime_dir):
        if Path(base).stat().st_mode & 0o222:
            raise ValueError(f"Writable runtime directory: {base}")
    files = _inventory(runtime_dir)
    files.pop("runtime.json", None)
    if files != runtime.get("files"):
        raise ValueError("Runtime files changed; arbitrary or mutable supplied binaries are not accepted")
    for name in files:
        if (runtime_dir / name).stat().st_mode & 0o222:
            raise ValueError(f"Writable runtime payload: {name}")
        if (runtime_dir / name).stat().st_nlink != 1:
            raise ValueError(f"Hardlinked runtime payload: {name}")
    if _hash(Path(runtime["probe"])) != runtime["binary_sha256"]:
        raise ValueError("Probe binary hash differs")
    if _hash(Path(runtime["game_binary"])) != runtime["game_binary_sha256"]:
        raise ValueError("Ordinary game binary hash differs")
    if _digest(_data_files(files)) != runtime["data_sha256"]:
        raise ValueError("Runtime data hash differs")
    return runtime


def prepare(root: Path, build_dir: Path, runtime_dir: Path, jobs: int = 4) -> dict:
    """Configure/build the real game and publish one sealed, hash-checked runtime.

    Run inside the host's build-admission wrapper. The wrapper is deliberately not
    invoked here, so Linux, CI and unmanaged clean clones use the same recipe.
    Existing unowned CMake trees and relocated caches are refused, never repointed.
    """
    if sys.platform not in ("darwin", "linux"):
        raise ValueError("The private native seat transport requires macOS or Linux")
    if not isinstance(jobs, int) or isinstance(jobs, bool) or jobs < 1:
        raise ValueError("jobs must be a positive integer")
    root, build_dir, runtime_dir = (Path(path).resolve() for path in (root, build_dir, runtime_dir))
    if runtime_dir.is_relative_to(root) or root.is_relative_to(runtime_dir):
        raise ValueError("Immutable runtime must be outside and must not contain the source checkout")
    if build_dir.is_relative_to(root) or root.is_relative_to(build_dir):
        raise ValueError("Configured build and source checkout must be disjoint")
    if build_dir.is_relative_to(runtime_dir) or runtime_dir.is_relative_to(build_dir):
        raise ValueError("Build and runtime directories must be disjoint")
    for name in ("CFLAGS", "CXXFLAGS", "CPPFLAGS", "LDFLAGS", "CMAKE_TOOLCHAIN_FILE"):
        if os.environ.get(name):
            raise ValueError(f"Unset {name}; preparation uses the repository's native Release flags")
    identity = _source_identity(root)
    preparation_paths = [Path(__file__).resolve(), root / "scenarios/harness/run-campaign-balance.py",
                         root / "scenarios/harness/agent_seat.py", root / "scenarios/harness/source_provenance.py",
                         root / "scenarios/harness/probe_profile.py", root / "scripts/check-build-deps.py",
                         root / "scenarios/harness/campaign-balance-probe.inc", root / "src/players/AgentSeat.cpp",
                         root / "include/players/AgentSeat.h", root / "scenarios/harness/robustlist-iterator-traits.inc"]
    preparation_sources = {path.relative_to(root).as_posix() if path.is_relative_to(root) else "prepare.py": _hash(path)
                           for path in preparation_paths}
    runtime_dir.parent.mkdir(parents=True, exist_ok=True)
    with _lock(runtime_dir.parent / ("." + runtime_dir.name + ".prepare.lock")):
        if runtime_dir.exists():
            runtime = json.loads((runtime_dir / "runtime.json").read_text())
            if runtime.get("native_build_dir") != str(build_dir):
                raise ValueError("Runtime belongs to a different configured build directory")
            return _validate_runtime(runtime, root, runtime_dir, identity, preparation_sources)
        build_dir.mkdir(parents=True, exist_ok=True)
        with _lock(build_dir / ".dune-bench-prepare.lock"):
            receipt = build_dir / "dune-bench-build.json"
            old = json.loads(receipt.read_text()) if receipt.exists() else None
            if (build_dir / "CMakeCache.txt").exists():
                _cache(build_dir, root)
                if not old or old.get("recipe") != BUILD_RECIPE or old.get("source_root") != str(root):
                    raise ValueError("Existing CMake tree has no matching dune-bench preparation receipt")
                if old.get("dependency_sha256") != _digest(_inventory(root / "platform/web/node_modules/p2pkit", locks=True)):
                    raise ValueError("Installed p2pkit dependency changed")
                for name, digest in old.get("binaries", {}).items():
                    if not (build_dir / name).is_file() or _hash(build_dir / name) != digest:
                        raise ValueError(f"Mutable or replaced build binary: {name}")
            elif any(path.name != ".dune-bench-prepare.lock" for path in build_dir.iterdir()):
                raise ValueError("New build directory must be empty")
            env = _environment(root)
            log = build_dir / "dune-bench-prepare.log"
            if old is None:
                _run(["npm", "ci", "--no-audit", "--no-fund"], cwd=root / "platform/web", env=env, log=log)
            dependency_sha256 = _digest(_inventory(root / "platform/web/node_modules/p2pkit", locks=True))
            configure = ["cmake", "-S", str(root), "-B", str(build_dir), "-G", "Ninja",
                         "-DCMAKE_BUILD_TYPE=Release", "-DDUNECITY_BUILD_TESTS=OFF",
                         "-DDUNECITY_DIRECT_P2P=OFF", "-DDUNECITY_SANITIZE=OFF",
                         "-DDUNECITY_RELEASE_BUILD=OFF"]
            if sys.platform == "linux":
                # Do not seed from an unrelated system-wide installation.
                configure.append("-DCMAKE_INSTALL_PREFIX=" + str(build_dir / "uninstalled"))
                if (build_dir / "uninstalled/share/DuneCity").exists():
                    raise ValueError("The private uninstalled prefix must not contain game data")
            if sys.platform == "darwin":
                brew = shutil.which("brew")
                if not brew:
                    raise ValueError("Install the documented Homebrew native dependencies first")
                prefix = subprocess.check_output([brew, "--prefix"], text=True).strip()
                configure.append("-DCMAKE_PREFIX_PATH=" + prefix)
            ccache = shutil.which("ccache")
            if ccache:
                configure += ["-DCMAKE_C_COMPILER_LAUNCHER=" + ccache, "-DCMAKE_CXX_COMPILER_LAUNCHER=" + ccache]
            _run(configure, cwd=root, env=env, log=log)
            cache = _cache(build_dir, root)
            compiler = {}
            for language in ("C", "CXX"):
                path = Path(cache["CMAKE_" + language + "_COMPILER"]).resolve()
                compiler[language] = {"path": str(path), "sha256": _hash(path),
                                      "version": subprocess.check_output([str(path), "--version"], text=True).strip()}
            build_command = ["cmake", "--build", str(build_dir), "--target", "dunecity", "--parallel", str(jobs)]
            _run(["nice", "-n", "10", *build_command], cwd=root, env=env, log=log)
            _run([sys.executable, root / "scripts/check-build-deps.py", build_dir], cwd=root, env=env, log=log)
            # The current helper owns all private hook generation and linking.
            # Do not copy its compiler recipe or edit scenarios/harness/game sources.
            with tempfile.TemporaryDirectory(prefix="dune-bench-probe-", dir=build_dir) as scratch:
                output = Path(scratch) / "prepared"
                helper = [sys.executable, root / "scenarios/harness/run-campaign-balance.py", "--build-dir", build_dir,
                          "--output-dir", output, "--agent-seat", "none", "--headless-assets",
                          "--build-only", "--no-ai-telemetry"]
                _run(helper, cwd=root, env=dict(env, AGENT_SEAT_OBSERVER="1"), log=log)
                profile = _module(root / "scenarios/harness/probe_profile.py", "dune_bench_probe_profile")
                probe = profile.probe_binary(output)
                if not probe.is_file():
                    raise ValueError("Existing harness did not publish a probe binary")
                game = build_dir / ("bin/dunecity.app/Contents/MacOS/dunecity" if sys.platform == "darwin" else "bin/dunecity")
                version = re.search(r"project\(DuneCity VERSION ([0-9.]+)", (root / "CMakeLists.txt").read_text())
                if version is None:
                    raise ValueError("Cannot determine game version from CMake project")
                # Refuse a source race before the runtime becomes consumable.
                if _source_identity(root) != identity:
                    raise ValueError("Source identity changed during preparation")
                staging = Path(tempfile.mkdtemp(prefix="." + runtime_dir.name + ".incoming-", dir=runtime_dir.parent))
                try:
                    shutil.copytree(build_dir / "bin", staging / "build/bin", symlinks=False,
                                    ignore=shutil.ignore_patterns("balance-probe-*", "__pycache__", "*.pyc"))
                    shutil.copytree(build_dir / "headless-mod-cache", staging / "build/headless-mod-cache", symlinks=False)
                    if sys.platform == "darwin":
                        probe_relative = Path("build/bin/dunecity.app/Contents/MacOS/balance-probe")
                        shutil.copy2(probe, staging / probe_relative)
                    else:
                        probe_relative = Path("build/bin/balance-probe")
                        shutil.copy2(probe, staging / probe_relative)
                        # FileSystem.cpp prefers executable-relative installed data.
                        # Keep that authoritative even if the host has another game
                        # installed. bin/ remains present for the existing seed helper.
                        for name in ("data", "config", "mods", "imported_sprites"):
                            source = staging / "build/bin" / name
                            if source.is_dir():
                                shutil.copytree(source, staging / "build/share/DuneCity" / name)
                    cache_owner = (staging / "build").stat()
                    _atomic_json(staging / "build/.cache-reader.lock",
                                 {"format": 1, "root": [cache_owner.st_dev, cache_owner.st_ino], "uid": os.getuid()})
                    files = _inventory(staging)
                    asset_files = _data_files(files)
                    runtime = {"format": FORMAT, "recipe": RECIPE, "build_recipe": BUILD_RECIPE,
                               "seat_route": SEAT_ROUTE, **identity,
                               "prepared_at": datetime.now(timezone.utc).isoformat(),
                               "source_root": str(root), "native_build_dir": str(build_dir),
                               "runtime_dir": str(runtime_dir), "build_dir": str(runtime_dir / "build"),
                               "probe": str(runtime_dir / probe_relative),
                               "game_binary": str(runtime_dir / "build" / game.relative_to(build_dir)),
                               "mod_cache": str(runtime_dir / "build/headless-mod-cache"),
                               "game_version": version.group(1) + "dev", "version": version.group(1) + "dev",
                               "binary_sha256": _hash(probe), "probe_sha256": _hash(probe),
                               "game_binary_sha256": _hash(game), "data_sha256": _digest(asset_files),
                               "platform": platform.platform(),
                               "platform_details": {"system": platform.system(), "release": platform.release(),
                                                    "machine": platform.machine()},
                               "build_description": "Detached observer; Ninja Release; direct P2P OFF; sanitizers OFF; "
                                                    + compiler["CXX"]["version"].splitlines()[0],
                               "compiler": compiler, "configure_command": configure, "build_command": build_command,
                               "compile_flags": {name: value for name, value in cache.items()
                                                 if name.startswith(("CMAKE_C_FLAGS", "CMAKE_CXX_FLAGS",
                                                                     "CMAKE_EXE_LINKER_FLAGS"))},
                               "dependency_sha256": dependency_sha256, "preparation_sources": preparation_sources,
                               "files": files}
                    _atomic_json(staging / "runtime.json", runtime)
                    _seal(staging, include_root=False)
                    os.rename(staging, runtime_dir)
                    runtime_dir.chmod(0o555)
                finally:
                    if staging.exists():
                        for directory, _, _ in os.walk(staging):
                            Path(directory).chmod(0o755)
                        shutil.rmtree(staging)
                _atomic_json(receipt, {"recipe": BUILD_RECIPE, **identity, "source_root": str(root),
                                       "compiler": compiler, "dependency_sha256": dependency_sha256,
                                       "binaries": {path.relative_to(build_dir).as_posix(): _hash(path)
                                                    for path in [game, *(build_dir / "balance-probe-cache").glob("*/balance-probe")]}})
                return runtime


def _cached_control(receipt: Path, runtime: dict, output: Path):
    try:
        saved = json.loads(receipt.read_text())
        identity = {key: runtime[key] for key in RUNTIME_ID_FIELDS}
        if saved["runtime"] != identity:
            return None
        result = saved["integrity"]
        if (result["verified"] is not True or result["match"] is not True
                or result.get("seat_route") != SEAT_ROUTE
                or result["fixture"] != CONTROL_FIXTURE_ID
                or result["ordinary_native_digest"] != result["seat_none_digest"]
                or not result["evidence"]):
            return None
        for evidence in result["evidence"]:
            path = output.parent / evidence["path"]
            if (path.resolve(strict=True) != path or not path.is_relative_to(output)
                    or not path.is_file() or _hash(path) != evidence["sha256"]):
                return None
        return result
    except (OSError, ValueError, KeyError, TypeError):
        # An interrupted/truncated receipt is preserved below, not a permanent
        # resume blocker or permission to reuse incomplete integrity evidence.
        return None


def _signal_control_group(pid: int, signum: int) -> None:
    """Only the dedicated group created by this module's control worker."""
    try:
        os.killpg(pid, signum)
    except (ProcessLookupError, PermissionError):
        pass  # The group already exited; macOS reports that as EPERM.


def verify_control(runtime: dict, root: Path, output: Path) -> dict:
    """Verify/reuse one free fixture without changing the caller's environment."""
    root, output = Path(root).resolve(), Path(output).resolve()
    if runtime.get("portable"):
        runtime = _validate_portable_runtime(runtime, Path(runtime["runtime_dir"]))
    else:
        identity = _source_identity(root)
        _validate_runtime(runtime, root, Path(runtime["runtime_dir"]), identity, runtime["preparation_sources"])
    if output.is_relative_to(root) or output.is_relative_to(Path(runtime["runtime_dir"])):
        raise ValueError("Control evidence must be outside source and immutable runtime")
    output.mkdir(parents=True, exist_ok=True)
    with _lock(output / ".integrity.lock"):
        receipt = output / "control.json"
        if receipt.exists():
            result = _cached_control(receipt, runtime, output)
            if result is not None:
                return result
            os.replace(receipt, output / ("control-" + _hash(receipt) + ".json"))
        attempt = Path(tempfile.mkdtemp(prefix="attempt-", dir=output)) / "game"
        env = _environment(root)
        env["DUNECITY_HEADLESS_MOD_CACHE"] = runtime["mod_cache"]
        # The worker installs interrupt handlers; Game's own finally/close
        # terminates its separate native process group before the worker exits.
        with subprocess.Popen([sys.executable, "-B", str(Path(__file__).resolve()), "_control", str(root), str(attempt)],
                              stdin=subprocess.PIPE, env=env, stdout=subprocess.PIPE,
                              stderr=subprocess.PIPE, text=True, start_new_session=True) as process:
            try:
                stdout, stderr = process.communicate(json.dumps(runtime))
            except BaseException:
                if process.poll() is None:
                    _signal_control_group(process.pid, signal.SIGINT)
                try:
                    process.communicate()
                finally:
                    _signal_control_group(process.pid, signal.SIGKILL)
                raise
        if process.returncode:
            # A timed-out ordinary launcher may have left a native grandchild
            # in the worker's group; drain it without touching unrelated games.
            _signal_control_group(process.pid, signal.SIGKILL)
            raise RuntimeError(f"Native integrity control failed; evidence: {attempt}\n{stderr[-6000:]}")
        result = json.loads(stdout)
        for evidence in result["evidence"]:
            evidence["path"] = (attempt.parent / evidence["path"]).relative_to(output.parent).as_posix()
        _atomic_json(receipt, {"runtime": {key: runtime[key] for key in RUNTIME_ID_FIELDS},
                               "integrity": result})
        return result


def _control_fixture(runtime: dict, root: Path, output: Path) -> dict:
    """Compare the real observer seat with detached ordinary native QuantBots."""
    root, output = Path(root).resolve(), Path(output).resolve()
    if runtime.get("seat_route") != SEAT_ROUTE:
        raise ValueError("Integrity requires the observer runtime")
    if output.is_relative_to(root) or output.is_relative_to(Path(runtime["runtime_dir"])):
        raise ValueError("Control evidence must be outside source and immutable runtime")
    output.mkdir(parents=True, exist_ok=False)
    hdir = _harness_dir(root)
    if str(hdir) not in sys.path:
        sys.path.insert(0, str(hdir))
    seat = _module(hdir / "agent_seat.py", "dune_bench_agent_seat")
    samples = {}
    with seat.Game(Path(runtime["build_dir"]), output / "none", preset="none", observer=True,
                   seed=43, minutes=1, skirmish=FIXTURE, house="atreides",
                   partner_difficulty="hard", enemy_difficulty="hard",
                   extra_args=("--prebuilt-probe", runtime["probe"], "--no-ai-telemetry")) as game:
        capabilities = game.request("get_capabilities")
        _atomic_json(output / "none/capabilities.json", capabilities)
        rules = {key: capabilities[key] for key in ("plan_building_sites", "quantbot_ai_plan_building")}
        if rules["quantbot_ai_plan_building"] is not False:
            raise ValueError("Canonical observer fixture unexpectedly enabled QuantBot AI planning")
        for cycle in (0, 1875, 3750):
            while game.state["cycle"] < cycle and not game.state["done"]:
                before = game.state["cycle"]
                game.advance_cycles(cycle - before)
                if game.state["cycle"] <= before:
                    raise ValueError("Observer control made no native progress")
            if game.state["cycle"] != cycle:
                raise ValueError("Observer control ended before its checkpoint")
            samples[cycle] = format(int(game.state["digest"]), "016x")
        final = game.end_game()
        command = list(game.command)
        command[command.index("--output-dir") + 1] = str(output / "ordinary")
        command[command.index("--wall-timeout") + 1] = "120"
        index = command.index("--agent-seat")
        del command[index:index + 2]
        ordinary_env = {key: value for key, value in game.env.items() if not key.startswith("AGENT_SEAT_")}
        ordinary_env.update(BALANCE_LOCAL_SPECTATOR="1", BALANCE_DIGEST_CYCLES="1875")
        with seat.native_launch(Path(runtime["build_dir"]), output / "ordinary"), (output / "ordinary-launcher.log").open("w") as log:
            subprocess.run(command, env=ordinary_env, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=120)
    with (output / "none/game/run.log").open() as log:
        native_observer = observer_roster((row for row in map(native_roster, log) if row is not None),
                                         house=1, player_class="qBotHard", preset="none",
                                         game_id=final["game_id"])
    ordinary_text = (output / "ordinary/run.log").read_text()
    if not re.search(r"SCENARIO_SETUP:[^\n]*\bobserving=1\b", ordinary_text):
        raise ValueError("Ordinary native control did not create a real observer")
    rosters = re.findall(r"SCENARIO_ROSTER: house=(\d+) team=(\d+) players=([^\n]+)", ordinary_text)
    if len(rosters) != 2 or {row[0] for row in rosters} != {"0", "1"} or any("Human" in row[2] for row in rosters):
        raise ValueError("Ordinary native control did not retain the two-house all-AI roster")
    ordinary = {}
    for cycle, digest in re.findall(r"PROBE_DIGEST: cycle=(\d+) digest=([0-9a-f]+)", ordinary_text):
        cycle, digest = int(cycle), format(int(digest, 16), "016x")
        if cycle in ordinary and ordinary[cycle] != digest:
            raise ValueError("Ordinary native control published conflicting checkpoint digests")
        ordinary[cycle] = digest
    finals = re.findall(r"PROBE_DIGEST: cycle=(\d+) digest=([0-9a-f]+) final=1", ordinary_text)
    if len(finals) != 1 or int(finals[0][0]) != 3750 or final["cycle"] != 3750:
        raise ValueError("Observer controls did not finish at the required one-minute cycle")
    checkpoints = [{"cycle": cycle, "ordinary_native_digest": ordinary.get(cycle), "seat_none_digest": digest,
                    "match": ordinary.get(cycle) == digest} for cycle, digest in samples.items()]
    match = all(row["match"] for row in checkpoints)
    _atomic_json(output / "control.json",
                 {"fixture": {"skirmish": FIXTURE, "game_seed": 43, "house": "atreides",
                              "difficulty": "hard", "minutes": 1},
                  "recipe": runtime["recipe"], "seat_route": SEAT_ROUTE, "source_sha": runtime["source_sha"],
                  "binary_sha256": runtime["binary_sha256"], "data_sha256": runtime["data_sha256"],
                  "cycle": 3750, "capabilities": rules,
                  "native_observer": native_observer,
                  "ordinary_roster": [{"house": int(h), "team": int(team), "players": players} for h, team, players in rosters],
                  "checkpoints": checkpoints, "ordinary_native_digest": ordinary.get(3750),
                  "seat_none_digest": samples[3750], "expected_digest": None, "match": match})
    if not match:
        raise ValueError(f"Observer seat-none/ordinary native mismatch: {output / 'control.json'}")
    evidence = [{"path": path.relative_to(output.parent).as_posix(), "sha256": _hash(path)}
                for path in (output / "control.json", output / "ordinary/run.log", output / "none/game/run.log")]
    return {"verified": True, "fixture": CONTROL_FIXTURE_ID, "seat_route": SEAT_ROUTE,
            "ordinary_native_digest": ordinary[3750], "seat_none_digest": samples[3750],
            "expected_digest": None, "match": True, "evidence": evidence,
            "limitations": "One detached-observer fixture at cycles0/1875/3750, not all states. Both arms use "
                           "the same private native probe and data; ordinary native runs without agent-seat "
                           "transport or any AGENT_SEAT environment. Digests are not attestation."}


def _interrupt_control(signum, frame):
    raise KeyboardInterrupt()


def main(argv=None) -> int:
    arguments = list(sys.argv[1:] if argv is None else argv)
    if arguments[:1] == ["_control"]:
        if len(arguments) != 3:
            raise ValueError("Internal control requires source and fresh evidence directories")
        signal.signal(signal.SIGTERM, _interrupt_control)
        signal.signal(signal.SIGINT, _interrupt_control)
        result = _control_fixture(json.load(sys.stdin), Path(arguments[1]), Path(arguments[2]))
        print(json.dumps(result))
        return 0
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[2])
    parser.add_argument("--build-dir", type=Path)
    parser.add_argument("--runtime-dir", type=Path, required=True)
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--verify-control", type=Path, metavar="OUTPUT", help="Run the free control after preparation")
    parser.add_argument("--package-runtime", type=Path, metavar="ARCHIVE",
                        help="Package an existing sealed --runtime-dir into a portable .tar.gz archive")
    parser.add_argument("--unpack-runtime", metavar="PATH_OR_URL",
                        help="Unpack and verify a portable prebuilt runtime archive into --runtime-dir")
    parser.add_argument("--download-runtime", action="store_true",
                        help="Download and verify the matching prebuilt runtime from --pin-url into --runtime-dir")
    parser.add_argument("--pin-url", default=DEFAULT_PIN_URL, help="Published source.json pin URL")
    parser.add_argument("--expected-sha256", help="Expected SHA-256 of --unpack-runtime archive")
    args = parser.parse_args(arguments)
    with redirect_stdout(sys.stderr):
        if args.package_runtime:
            output_doc = package_runtime(args.runtime_dir, args.package_runtime)
        elif args.unpack_runtime:
            output_doc = unpack_runtime(args.unpack_runtime, args.runtime_dir, expected_sha256=args.expected_sha256)
            if args.verify_control:
                output_doc = {**output_doc, "control": verify_control(output_doc, args.root, args.verify_control)}
        elif args.download_runtime:
            output_doc = fetch_prebuilt_runtime(args.runtime_dir, pin_url=args.pin_url)
            if output_doc is None:
                raise RuntimeError(f"No prebuilt runtime published for {platform_tag()} at {args.pin_url}")
            if args.verify_control:
                output_doc = {**output_doc, "control": verify_control(output_doc, args.root, args.verify_control)}
        else:
            if args.build_dir is None:
                parser.error("--build-dir is required when preparing from source")
            output_doc = prepare(args.root, args.build_dir, args.runtime_dir, args.jobs)
            if args.verify_control:
                output_doc = {**output_doc, "control": verify_control(output_doc, args.root, args.verify_control)}
    json.dump(output_doc, sys.stdout, indent=2, sort_keys=True)
    sys.stdout.write("\n")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
        print(f"dune-bench prepare: {error}", file=sys.stderr)
        raise SystemExit(1)
