#!/usr/bin/env python3
"""Sign, notarize and staple a portable installed app; emit ZIP and DMG.

The input app is copied before mutation. Credentials stay in the named Keychain
profile. An unsigned or unaccepted package is never reported as a final output.
"""
import argparse
from contextlib import contextmanager
import json
import os
from pathlib import Path
import plistlib
import re
import shutil
import subprocess
import sys
import tempfile
import time


# What Apple's tools say when Apple was not reached. Anything else they refuse is final.
NO_ANSWER = re.compile(r'timed out|connect|offline|HTTPClientError|NSURLError|CloudKit|timestamp', re.I)


def run(*args):
    subprocess.run([str(a) for a in args], check=True)


def ask_apple(*args):
    """Run a command that needs Apple's servers, and again if they do not answer.

    The Mini signs over a home line that drops new connections for minutes at a time."""
    for wait in (10, 20, 40, 60, 60, None):
        result = subprocess.run([str(a) for a in args], capture_output=True, text=True)
        said = (result.stderr + result.stdout).strip()
        if not result.returncode or wait is None or not NO_ANSWER.search(said):
            return result
        print(f'Apple did not answer ({said[:200]}); trying again in {wait} s', flush=True)
        time.sleep(wait)


def run_with_apple(*args):
    result = ask_apple(*args)
    print(result.stdout + result.stderr, end='', flush=True)
    result.check_returncode()


@contextmanager
def phase(name, output):
    started, status = time.monotonic(), 0
    try:
        yield
    except BaseException:
        status = 1
        raise
    finally:
        elapsed = time.monotonic() - started
        paths = {str(output / 'macos-package-timings.tsv')}
        if os.environ.get('DUNECITY_MAC_TIMING_FILE'):
            paths.add(os.environ['DUNECITY_MAC_TIMING_FILE'])
        for path in paths:
            with Path(path).open('a') as stream:
                stream.write(f'{name}\t{elapsed:.3f}\t{status}\n')
        print(f'Mac package phase {name}: {elapsed:.3f}s, exit {status}', flush=True)


def notarize(path, profile, keychain, evidence):
    result = ask_apple("xcrun", "notarytool", "submit", path, "--keychain-profile", profile,
                       "--keychain", keychain, "--wait", "--timeout", "20m", "--output-format", "json")
    evidence.write_text(result.stdout)
    if result.returncode:
        raise RuntimeError("Apple submission did not finish successfully: " + result.stderr.strip()[:500] + ". Inspect " + str(evidence))
    status = json.loads(result.stdout)
    if status.get("status") != "Accepted":
        if status.get("id"):
            subprocess.run(["xcrun", "notarytool", "log", status["id"], "--keychain-profile", profile,
                            "--keychain", keychain, str(evidence.with_name(evidence.stem + "-log.json"))], check=False)
        raise RuntimeError("Apple did not accept this package. Inspect " + str(evidence))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--app", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--identity", required=True)
    parser.add_argument("--signing-keychain", required=True)
    parser.add_argument("--notary-profile", required=True)
    parser.add_argument("--notary-keychain", required=True)
    args = parser.parse_args()
    if not args.app.is_dir(): raise ValueError("An installed app bundle is required")
    with (args.app / "Contents/Info.plist").open("rb") as f: version = plistlib.load(f)["CFBundleShortVersionString"]
    args.output.mkdir(parents=True, exist_ok=True)
    zip_path = args.output / f"DuneCity-{version}-macOS.zip"
    dmg_path = args.output / f"DuneCity-{version}-macOS.dmg"
    if zip_path.exists() or dmg_path.exists(): raise ValueError("Use a fresh output folder; existing packages will not be overwritten")
    with tempfile.TemporaryDirectory(prefix="dunecity-sign-", dir=args.output) as temp:
        root = Path(temp); stage = root / "volume"; stage.mkdir()
        app = stage / "dunecity.app"
        run("ditto", args.app, app)
        binaries = []
        for p in app.rglob("*"):
            if p.is_file() and not p.is_symlink():
                # Some bundled data produces non-UTF-8 descriptions from file(1).
                # Only the ASCII Mach-O marker is relevant to signing.
                kind = subprocess.check_output(["file", "-b", str(p)])
                if b"Mach-O" in kind:
                    linked = subprocess.check_output(["otool", "-L", str(p)], text=True).splitlines()
                    # Universal binaries have a separate unindented filename
                    # header for every architecture; those are not dependencies.
                    if any(line.startswith("\t") and line.strip().startswith(("/Users/", "/opt/homebrew/", "/usr/local/")) for line in linked):
                        raise ValueError("App contains non-portable libraries: " + str(p))
                    binaries.append(p)
        with phase('signing', args.output):
            sign = ["codesign", "--force", "--sign", args.identity, "--keychain", args.signing_keychain,
                    "--options", "runtime", "--timestamp", "--preserve-metadata=entitlements"]
            for p in sorted(binaries, key=lambda p: len(p.parts), reverse=True): run_with_apple(*sign, p)
            bundles = [p for p in app.rglob("*") if p.is_dir() and not p.is_symlink() and p.suffix in (".app", ".xpc", ".framework")]
            for p in sorted(bundles, key=lambda p: len(p.parts), reverse=True): run_with_apple(*sign, p)
            run_with_apple(*sign, app)
            run("codesign", "--verify", "--deep", "--strict", app)
        upload = root / "submission.zip"
        run("ditto", "-c", "-k", "--sequesterRsrc", "--keepParent", app, upload)
        with phase('app-notarization', args.output):
            notarize(upload, args.notary_profile, args.notary_keychain, args.output / "app-notarization.json")
        with phase('app-stapling', args.output):
            run_with_apple("xcrun", "stapler", "staple", app)
            run_with_apple("xcrun", "stapler", "validate", app)
        # First launch follows stapling: launching accepted code first can put
        # its bundle under App Management and prevent the runner writing a ticket.
        with phase('signed-app-runtime', args.output):
            run(sys.executable, Path(__file__).with_name("verify-macos-runtime.py"), app)
            run("spctl", "--assess", "--type", "execute", "--verbose=2", app)
        # Both final containers carry the already stapled app.
        run("ditto", "-c", "-k", "--sequesterRsrc", "--keepParent", app, zip_path)
        (stage / "Applications").symlink_to("/Applications")
        # Beside the app: how to install it and set up AI model players.
        shutil.copyfile(Path(__file__).resolve().parents[1] / "docs/macos-read-me.txt", stage / "Read Me.txt")
        pending_dmg = root / dmg_path.name
        with phase('dmg-creation', args.output):
            run("hdiutil", "create", "-volname", f"Dune City {version}", "-srcfolder", stage, "-format", "UDZO", pending_dmg)
        with phase('dmg-signing', args.output):
            run_with_apple("codesign", "--force", "--sign", args.identity, "--keychain", args.signing_keychain, "--timestamp", pending_dmg)
        with phase('dmg-notarization', args.output):
            notarize(pending_dmg, args.notary_profile, args.notary_keychain, args.output / "dmg-notarization.json")
        with phase('dmg-stapling', args.output):
            run_with_apple("xcrun", "stapler", "staple", pending_dmg)
            run_with_apple("xcrun", "stapler", "validate", pending_dmg)
        with phase('dmg-verification', args.output):
            run("codesign", "--verify", "--strict", pending_dmg)
            run("spctl", "--assess", "--type", "open", "--context", "context:primary-signature", "--verbose=2", pending_dmg)
        pending_dmg.rename(dmg_path)
    print(f"Verified signed and notarized packages: {zip_path} and {dmg_path}")


if __name__ == "__main__": main()
