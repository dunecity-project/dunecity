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
import tempfile
from datetime import datetime, timezone

FORMAT = 1
RECIPE = "dune-bench-native-release-v1"
FIXTURE = "size=64,base=medium,army=0,city=0,seed=7301,tech=9,credits=3000,symmetric=1"
CONTROL_FIXTURE_ID = "vanilla-64-7301-symmetric-medium-hard-harkonnen-seed43-60s-v1"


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
    env.update(PYTHONDONTWRITEBYTECODE="1", CCACHE_BASEDIR=str(root), CCACHE_COMPILERCHECK="content",
               SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy", SDL_RENDER_DRIVER="software")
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


def _seal(directory: Path) -> None:
    for base, directories, files in os.walk(directory, topdown=False):
        for name in files:
            path = Path(base) / name
            # Harness flock coordination is not game data. Existing lock files
            # must stay openable a+b; no runtime payload is writable.
            coordinate = _coordination_lock(path.relative_to(directory).as_posix())
            path.chmod(0o600 if coordinate else (0o555 if path.stat().st_mode & 0o111 else 0o444))
        for name in directories:
            (Path(base) / name).chmod(0o555)
    directory.chmod(0o555)


def _validate_runtime(runtime: dict, root: Path, runtime_dir: Path, identity: dict, preparation_sources: dict) -> dict:
    if runtime.get("format") != FORMAT or runtime.get("recipe") != RECIPE:
        raise ValueError("Unsupported runtime manifest")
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
    preparation_paths = [Path(__file__).resolve(), root / "tests/ai/run-campaign-balance.py",
                         root / "tests/ai/agent_seat.py", root / "tests/ai/source_provenance.py",
                         root / "tests/performance/probe_profile.py", root / "scripts/check-build-deps.py",
                         root / "tests/ai/campaign-balance-probe.inc", root / "tests/ai/agent-seat.inc",
                         root / "tests/ai/agent-seat-hooks.h", root / "tests/ai/robustlist-iterator-traits.inc"]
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
                if not old or old.get("recipe") != RECIPE or old.get("source_root") != str(root):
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
            # Do not copy its compiler recipe or edit tests/ai/game sources.
            with tempfile.TemporaryDirectory(prefix="dune-bench-probe-", dir=build_dir) as scratch:
                output = Path(scratch) / "prepared"
                helper = [sys.executable, root / "tests/ai/run-campaign-balance.py", "--build-dir", build_dir,
                          "--output-dir", output, "--agent-seat", "none", "--headless-assets",
                          "--build-only", "--no-ai-telemetry"]
                _run(helper, cwd=root, env=env, log=log)
                profile = _module(root / "tests/performance/probe_profile.py", "dune_bench_probe_profile")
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
                                    ignore=shutil.ignore_patterns("balance-probe-*"))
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
                    runtime = {"format": FORMAT, "recipe": RECIPE, **identity,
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
                               "build_description": "Ninja Release; direct P2P OFF; sanitizers OFF; "
                                                    + compiler["CXX"]["version"].splitlines()[0],
                               "compiler": compiler, "configure_command": configure, "build_command": build_command,
                               "compile_flags": {name: value for name, value in cache.items()
                                                 if name.startswith(("CMAKE_C_FLAGS", "CMAKE_CXX_FLAGS",
                                                                     "CMAKE_EXE_LINKER_FLAGS"))},
                               "dependency_sha256": dependency_sha256, "preparation_sources": preparation_sources,
                               "files": files}
                    _atomic_json(staging / "runtime.json", runtime)
                    _seal(staging)
                    os.rename(staging, runtime_dir)
                finally:
                    if staging.exists():
                        for directory, _, _ in os.walk(staging):
                            Path(directory).chmod(0o755)
                        shutil.rmtree(staging)
                _atomic_json(receipt, {"recipe": RECIPE, **identity, "source_root": str(root),
                                       "compiler": compiler, "dependency_sha256": dependency_sha256,
                                       "binaries": {path.relative_to(build_dir).as_posix(): _hash(path)
                                                    for path in [game, *(build_dir / "balance-probe-cache").glob("*/balance-probe")]}})
                return runtime


def _cached_control(receipt: Path, runtime: dict, output: Path):
    try:
        saved = json.loads(receipt.read_text())
        identity = {key: runtime[key] for key in ("source_sha", "binary_sha256", "data_sha256")}
        if saved["runtime"] != identity:
            return None
        result = saved["integrity"]
        if (result["verified"] is not True or result["match"] is not True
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


def verify_control(runtime: dict, root: Path, output: Path) -> dict:
    """Verify/reuse one free fixture without changing the caller's environment."""
    root, output = Path(root).resolve(), Path(output).resolve()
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
                    try:
                        os.killpg(process.pid, signal.SIGINT)
                    except ProcessLookupError:
                        pass
                process.communicate()
                raise
        if process.returncode:
            raise RuntimeError(f"Native integrity control failed; evidence: {attempt}\n{stderr[-6000:]}")
        result = json.loads(stdout)
        for evidence in result["evidence"]:
            evidence["path"] = (attempt.parent / evidence["path"]).relative_to(output.parent).as_posix()
        _atomic_json(receipt, {"runtime": {key: runtime[key] for key in ("source_sha", "binary_sha256", "data_sha256")},
                               "integrity": result})
        return result


def _control_fixture(runtime: dict, root: Path, output: Path) -> dict:
    """Existing agent-seat-test.py plain-control path; no model calls or builds."""
    root, output = Path(root).resolve(), Path(output).resolve()
    if output.is_relative_to(root) or output.is_relative_to(Path(runtime["runtime_dir"])):
        raise ValueError("Control evidence must be outside source and immutable runtime")
    output.mkdir(parents=True, exist_ok=False)
    seat = _module(root / "tests/ai/agent_seat.py", "dune_bench_agent_seat")
    with seat.Game(Path(runtime["build_dir"]), output / "none", preset="none", seed=43, minutes=1,
                   skirmish=FIXTURE, house="harkonnen", partner_difficulty="hard", enemy_difficulty="hard",
                   extra_args=("--prebuilt-probe", runtime["probe"], "--no-ai-telemetry")) as game:
        while not game.state["done"]:
            game.advance(30)
        final = game.end_game()
        command = list(game.command)
        command[command.index("--output-dir") + 1] = str(output / "ordinary")
        ordinary_env = dict(game.env, AGENT_SEAT_PLAIN_CONTROL="1")
        for name in ("AGENT_SEAT_READ_FD", "AGENT_SEAT_WRITE_FD"):
            ordinary_env.pop(name, None)
        with seat.native_launch(Path(runtime["build_dir"])), (output / "ordinary-launcher.log").open("w") as log:
            subprocess.run(command, env=ordinary_env, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=120)
    matches = re.findall(r"PROBE_DIGEST: cycle=(\d+) digest=([0-9a-f]+) final=1",
                         (output / "ordinary/run.log").read_text())
    if len(matches) != 1:
        raise ValueError("Ordinary native control did not publish exactly one final digest")
    cycle, ordinary_digest = int(matches[0][0]), matches[0][1]
    match = cycle == final["cycle"] and int(ordinary_digest, 16) == int(final["digest"])
    none_digest = format(int(final["digest"]), "016x")
    expected = "00fb4d880cb928fa" if runtime["source_sha"] == "5a3650be5aebd05e1318575121d14cfe51ba3d99" else None
    match = match and (expected is None or ordinary_digest == expected)
    _atomic_json(output / "control.json",
                 {"fixture": {"skirmish": FIXTURE, "game_seed": 43, "house": "harkonnen",
                              "difficulty": "hard", "minutes": 1},
                  "source_sha": runtime["source_sha"], "binary_sha256": runtime["binary_sha256"],
                  "data_sha256": runtime["data_sha256"], "cycle": cycle,
                  "ordinary_native_digest": ordinary_digest, "seat_none_digest": none_digest,
                  "expected_digest": expected, "match": match})
    if not match:
        raise ValueError(f"Seat-none/ordinary native control mismatch: {output / 'control.json'}")
    evidence = [{"path": path.relative_to(output.parent).as_posix(), "sha256": _hash(path)}
                for path in (output / "control.json", output / "ordinary/run.log", output / "none/game/run.log")]
    return {"verified": True, "fixture": CONTROL_FIXTURE_ID,
            "ordinary_native_digest": ordinary_digest, "seat_none_digest": none_digest,
            "expected_digest": expected, "match": True, "evidence": evidence,
            "limitations": "One deterministic one-minute fixture, not all states. The ordinary arm uses "
                           "the existing plain-control bypass in the same private probe, not a separately "
                           "instrumented executable. Digests are reproducibility evidence, not attestation."}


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
    parser.add_argument("--build-dir", type=Path, required=True)
    parser.add_argument("--runtime-dir", type=Path, required=True)
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--verify-control", type=Path, metavar="OUTPUT", help="Run the free control after preparation")
    args = parser.parse_args(arguments)
    with redirect_stdout(sys.stderr):
        runtime = prepare(args.root, args.build_dir, args.runtime_dir, args.jobs)
        if args.verify_control:
            runtime = {**runtime, "control": verify_control(runtime, args.root, args.verify_control)}
    json.dump(runtime, sys.stdout, indent=2, sort_keys=True)
    sys.stdout.write("\n")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
        print(f"dune-bench prepare: {error}", file=sys.stderr)
        raise SystemExit(1)
