#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
make all
codesign --verify --strict --deep Veilstone.app
mkdir -p dist
name="Veilstone-$(cat VERSION)-macOS-arm64"
python3 - "dist/$name.zip" <<'PY'
import shutil
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

with tempfile.TemporaryDirectory(dir=".build") as stage:
    stage = Path(stage)
    package = stage / "release.zip"
    # Remove local build paths from debug symbols in the distribution copies.
    app = stage / "Veilstone.app"
    cli = stage / "veilstone"
    shutil.copytree("Veilstone.app", app, ignore=shutil.ignore_patterns(".DS_Store"))
    shutil.copy2("veilstone", cli)
    for binary in (cli, app / "Contents/MacOS/Veilstone"):
        subprocess.run(["strip", "-S", binary], check=True)
    subprocess.run(["codesign", "--force", "--sign", "-", "--identifier", "local.veilstone.cli", cli], check=True)
    subprocess.run(["codesign", "--force", "--sign", "-", app], check=True)
    for target in (cli, app):
        subprocess.run(["codesign", "--verify", "--strict", "--deep", target], check=True)
    files = ["veilstone", "Veilstone.command", "试用样本.txt", "README.md", "README.en.md", "LICENSE", "CHANGELOG.md", "VERSION"]
    files.extend(["docs/images/compress.png", "docs/images/extract.png"])
    files.extend(p.relative_to(stage) for p in sorted(app.rglob("*")) if p.is_file())
    files.extend(sorted(Path("Notices").glob("*.txt")))
    with zipfile.ZipFile(package, "w", zipfile.ZIP_DEFLATED) as archive:
        for path in files:
            staged = stage / path
            archive.write(staged if staged.is_file() else path, Path("Veilstone") / path)
    package.replace(sys.argv[1])
PY
(cd dist && shasum -a 256 "$name.zip" > "$name.zip.sha256")
