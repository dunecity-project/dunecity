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
import shutil
import subprocess
import sys
import tempfile
import time


def run(*args):
    subprocess.run([str(a) for a in args], check=True)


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
    result = subprocess.run(["xcrun", "notarytool", "submit", str(path), "--keychain-profile", profile,
                             "--keychain", keychain, "--wait", "--timeout", "20m", "--output-format", "json"],
                            capture_output=True, text=True)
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
            for p in sorted(binaries, key=lambda p: len(p.parts), reverse=True): run(*sign, p)
            bundles = [p for p in app.rglob("*") if p.is_dir() and not p.is_symlink() and p.suffix in (".app", ".xpc", ".framework")]
            for p in sorted(bundles, key=lambda p: len(p.parts), reverse=True): run(*sign, p)
            run(*sign, app)
            run("codesign", "--verify", "--deep", "--strict", app)
        upload = root / "submission.zip"
        run("ditto", "-c", "-k", "--sequesterRsrc", "--keepParent", app, upload)
        with phase('app-notarization', args.output):
            notarize(upload, args.notary_profile, args.notary_keychain, args.output / "app-notarization.json")
        with phase('app-stapling', args.output):
            run("xcrun", "stapler", "staple", app)
            run("xcrun", "stapler", "validate", app)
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
            run("codesign", "--force", "--sign", args.identity, "--keychain", args.signing_keychain, "--timestamp", pending_dmg)
        with phase('dmg-notarization', args.output):
            notarize(pending_dmg, args.notary_profile, args.notary_keychain, args.output / "dmg-notarization.json")
        with phase('dmg-stapling', args.output):
            run("xcrun", "stapler", "staple", pending_dmg)
            run("xcrun", "stapler", "validate", pending_dmg)
        with phase('dmg-verification', args.output):
            run("codesign", "--verify", "--strict", pending_dmg)
            run("spctl", "--assess", "--type", "open", "--context", "context:primary-signature", "--verbose=2", pending_dmg)
        pending_dmg.rename(dmg_path)
    print(f"Verified signed and notarized packages: {zip_path} and {dmg_path}")


if __name__ == "__main__": main()
