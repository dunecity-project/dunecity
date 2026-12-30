#!/usr/bin/env python3
"""One-command Dune Bench bootstrap (Python 3.9+ stdlib only).

Fetches the pinned Dune Bench release from https://dunelegacy.com/dune-bench/source.json,
checks out or updates the exact pinned commit, uses a verified prebuilt headless runtime
when published for this OS/architecture (or builds from source automatically), and runs
tools/dune-bench/run.py with any arguments you pass.

Examples:
  python3 bootstrap.py --tier lite --engine openai --model gpt-5
  python3 bootstrap.py --tier lite --engine claude --model claude-sonnet-5-5 --billing subscription
  python3 bootstrap.py --tier lite --engine ollama --model qwen2.5:14b
  python3 bootstrap.py --tier lite --agent my-model
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import subprocess
import sys
import urllib.request

DEFAULT_PIN_URL = "https://dunelegacy.com/dune-bench/source.json"
DEFAULT_REPO = "https://github.com/dunecity-project/dunecity.git"


def platform_tag() -> str:
    system = platform.system().lower()
    os_name = "macos" if system == "darwin" else system
    machine = platform.machine().lower()
    arch = "arm64" if machine in ("arm64", "aarch64") else "x64" if machine in ("x86_64", "amd64") else machine
    return f"{os_name}-{arch}"


def fetch_pin(pin_url: str) -> dict:
    req = urllib.request.Request(pin_url, headers={"user-agent": "dune-bench-bootstrap"})
    with urllib.request.urlopen(req, timeout=30) as response:
        pin = json.load(response)
    sha = pin.get("source_sha", "")
    manifest_sha = pin.get("manifest_sha256", "")
    version = pin.get("suite_version", "")
    if not re.fullmatch(r"[0-9a-f]{40}", sha):
        raise SystemExit(f"Invalid source_sha in pin: {sha!r}")
    if not re.fullmatch(r"[0-9a-f]{64}", manifest_sha):
        raise SystemExit(f"Invalid manifest_sha256 in pin: {manifest_sha!r}")
    if not re.fullmatch(r"\d+\.\d+\.\d+", version):
        raise SystemExit(f"Invalid suite_version in pin: {version!r}")
    return pin


def ensure_checkout(workspace: Path, repo_url: str, pin: dict) -> Path:
    source = workspace / "dunecity"
    sha = pin["source_sha"]
    if not source.exists():
        print(f"Cloning DuneCity ({sha[:12]}) into {source} ...", file=sys.stderr, flush=True)
        subprocess.run(["git", "clone", "--filter=blob:none", "--no-checkout", repo_url, str(source)], check=True)
    have = subprocess.run(["git", "-C", str(source), "cat-file", "-e", f"{sha}^{{commit}}"],
                          stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    if have.returncode != 0:
        print(f"Fetching pinned commit {sha[:12]} ...", file=sys.stderr, flush=True)
        subprocess.run(["git", "-C", str(source), "fetch", "--depth", "1", "origin", sha], check=True)
    head = subprocess.run(["git", "-C", str(source), "rev-parse", "HEAD"],
                          stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True).stdout.strip()
    if head != sha:
        subprocess.run(["git", "-C", str(source), "checkout", "--detach", sha], check=True)
    manifest = source / "benchmarks/dune-bench" / f"{pin['suite_version']}.json"
    if not manifest.is_file():
        raise SystemExit(f"Pinned suite manifest missing: {manifest}")
    actual_sha = hashlib.sha256(manifest.read_bytes()).hexdigest()
    if actual_sha != pin["manifest_sha256"]:
        raise SystemExit(f"Manifest SHA-256 mismatch: got {actual_sha}, expected {pin['manifest_sha256']}")
    return source


def main() -> int:
    if sys.version_info < (3, 9):
        raise SystemExit("Dune Bench requires Python 3.9 or newer.")
    if sys.platform not in ("darwin", "linux"):
        raise SystemExit(
            "Native Dune Bench requires macOS or Linux. On Windows, run via Docker:\n"
            "  docker run --rm -it -e OPENAI_API_KEY -v \"%cd%\\results:/results\" "
            "ghcr.io/dunecity-project/dune-bench --tier lite --engine openai --model gpt-5 --results /results/run1"
        )
    parser = argparse.ArgumentParser(description=__doc__, add_help=False)
    parser.add_argument("--workspace", type=Path, default=Path.home() / "dune-bench",
                        help="Directory for Dune Bench source, runtime cache, and results (default: ~/dune-bench)")
    parser.add_argument("--pin-url", default=os.environ.get("DUNE_BENCH_PIN_URL", DEFAULT_PIN_URL))
    parser.add_argument("--repo", default=os.environ.get("DUNE_BENCH_REPOSITORY", DEFAULT_REPO))
    parser.add_argument("--from-source", action="store_true",
                        help="Compile the headless runtime from source even if a prebuilt runtime is available")
    parser.add_argument("--help", "-h", action="store_true")
    known, forwarded = parser.parse_known_args()
    if known.help and not forwarded:
        print(__doc__)
        print("Bootstrap options: --workspace DIR  --pin-url URL  --repo URL  --from-source")
        print("All other flags are forwarded directly to tools/dune-bench/run.py (default tier: lite).")
        return 0
    if known.help:
        forwarded.append("--help")

    workspace = known.workspace.expanduser().resolve()
    workspace.mkdir(parents=True, exist_ok=True)
    pin = fetch_pin(known.pin_url)
    source = ensure_checkout(workspace, known.repo, pin)

    cmd = [sys.executable, str(source / "tools/dune-bench/run.py")]
    if not any(arg == "--tier" or arg.startswith("--tier=") for arg in forwarded) and "--help" not in forwarded and "--validate-result" not in forwarded:
        cmd += ["--tier", "lite"]
    if not known.from_source and "--help" not in forwarded and "--validate-result" not in forwarded:
        if not any(arg in ("--runtime", "--build-dir", "--download-runtime") or arg.startswith(("--runtime=", "--build-dir=")) for arg in forwarded):
            cmd += ["--download-runtime", "--pin-url", known.pin_url]
    if not any(arg == "--results" or arg.startswith("--results=") for arg in forwarded) and "--help" not in forwarded and "--validate-result" not in forwarded:
        results_base = workspace / "results"
        results_base.mkdir(parents=True, exist_ok=True)
    cmd += forwarded
    print("+ " + " ".join(cmd), file=sys.stderr, flush=True)
    return subprocess.call(cmd)


if __name__ == "__main__":
    raise SystemExit(main())
