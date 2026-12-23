#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
make veilstone
mkdir -p dist
name=Veilstone-0.1.0-macOS-arm64
python3 - "dist/$name.zip" <<'PY'
import sys
import tempfile
import zipfile
from pathlib import Path

with tempfile.TemporaryDirectory(dir=".build") as stage:
    package = Path(stage) / "release.zip"
    files = ["veilstone", "Veilstone.command", "试用样本.txt", "README.md", "README.en.md", "LICENSE"]
    files.extend(sorted(Path("Notices").glob("*.txt")))
    with zipfile.ZipFile(package, "w", zipfile.ZIP_DEFLATED) as archive:
        for path in files:
            archive.write(path, Path("Veilstone") / path)
    package.replace(sys.argv[1])
PY
(cd dist && shasum -a 256 "$name.zip" > "$name.zip.sha256")
