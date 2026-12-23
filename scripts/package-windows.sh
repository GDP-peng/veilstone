#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
make windows veilstone
mkdir -p dist
name="Veilstone-$(cat VERSION)-Windows-x64"
python3 - "dist/$name.zip" <<'PY'
import hashlib
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile

root = Path.cwd()
tools = root / ".build/windows/tools/llvm-mingw-20261215-ucrt-macos-universal"
with tempfile.TemporaryDirectory(dir=".build") as tmp:
    folder = Path(tmp)
    content = folder / "Veilstone"
    sample = content / "Samples"
    sample.mkdir(parents=True)
    notices = content / "Notices"
    notices.mkdir()
    binaries = ["Veilstone-Desktop.exe", "veilstone.exe"]
    for name in [*binaries, "LICENSE", "CHANGELOG.md", "VERSION"]:
        (content / name).write_bytes(Path(name).read_bytes())
    for path in (Path("windows/README.md"), Path("windows/README.en.md"), Path("windows/Veilstone-Test.cmd")):
        text = path.read_text().replace("\n", "\r\n")
        (content / path.name).write_bytes(text.encode("ascii" if path.suffix == ".cmd" else "utf-8-sig"))
    (sample / "sample.txt").write_bytes(Path("试用样本.txt").read_text().replace("\n", "\r\n").encode("utf-8-sig"))
    subprocess.run([root / "veilstone", "encrypt", "sample.txt", "-o", "mac-sample", "--password-stdin"],
                   cwd=sample, input=b"Veilstone-Test-Only-2026\n", check=True, capture_output=True)
    for path in Path("Notices").glob("*.txt"):
        (notices / path.name).write_bytes(path.read_bytes())
    (notices / "LLVM.txt").write_bytes((tools / "LICENSE.TXT").read_bytes())
    for path in (tools / "x86_64-w64-mingw32/share/mingw32").glob("COPYING*"):
        (notices / path.name).write_bytes(path.read_bytes())
    checksums = [hashlib.sha256((content / name).read_bytes()).hexdigest() + "  " + name for name in binaries]
    (content / "SHA256.txt").write_bytes(("\n".join(checksums) + "\n").encode())
    package = folder / "out.zip"
    with zipfile.ZipFile(package, "w", zipfile.ZIP_DEFLATED) as z:
        for path in sorted(content.rglob("*")):
            if path.is_file():
                z.write(path, path.relative_to(folder))
    package.replace(sys.argv[1])
PY
(cd dist && shasum -a 256 "$name.zip" > "$name.zip.sha256")
