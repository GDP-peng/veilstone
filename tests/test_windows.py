"""Cross-test the actual Windows and macOS binaries using a disposable Wine prefix."""
import hashlib
import os
from pathlib import Path
import secrets
import subprocess
import tempfile
import unicodedata

ROOT = Path(__file__).resolve().parents[1]
MAC = [str(ROOT / "veilstone")]
WINDOWS = [os.environ["WINE"], str(Path(os.environ.get("VEILSTONE_EXE", ROOT / "veilstone.exe")).resolve())]
PASS = ("Mac Windows 密码 " + secrets.token_hex(12) + " 👋 ").encode()


def call(tool, action, *args, password=PASS, fail=False):
    cmd = [*tool, action, *(["--password-stdin"] if password is not None else []), *map(str, args)]
    # Wine service processes can keep pipe handles open after the program exits.
    with tempfile.TemporaryFile() as stdout, tempfile.TemporaryFile() as stderr:
        r = subprocess.run(cmd, input=password + b"\r\n" if password is not None else b"", stdout=stdout, stderr=stderr, timeout=100)
        stdout.seek(0)
        stderr.seek(0)
        out, err = stdout.read(), stderr.read()
    assert r.returncode == int(fail), (cmd, r.returncode, out, err.decode(errors="replace")[-1200:])
    assert not password or password not in out + err
    assert not list(Path(".").rglob(".veilstone-*.tmp"))
    return out.decode("utf8").strip()


def tree(base):
    return {unicodedata.normalize("NFC", str(p.relative_to(base))):
            (hashlib.sha256(p.read_bytes()).hexdigest() if p.is_file() else None)
            for p in base.rglob("*")}


def test():
    data = Path("表格 & 文档")
    (data / "sub folder" / "空文件夹").mkdir(parents=True)
    (data / "sub folder" / "空文件").touch()
    (data / "sub folder" / "数据 🦋.bin").write_bytes(os.urandom(2300000))
    (data / "sub folder" / "中文说明.txt").write_bytes((ROOT / "试用样本.txt").read_bytes())
    (data / ".hidden").write_bytes(b"hidden")
    (data / ("测试" * 25 + ".txt")).write_bytes(b"compressible content" * 200000)
    (data / "report.docx").write_bytes(subprocess.check_output(
        ["textutil", "-format", "txt", "-convert", "docx", "-stdin", "-stdout"],
        input=b"Veilstone, round-trip compatibility"))
    initial = tree(data)
    for origin, dest, label in [(MAC, WINDOWS, "mac-win"), (WINDOWS, MAC, "win-mac"),
                                (WINDOWS, WINDOWS, "win-win")]:
        encrypted, restored = label + ".encrypted", label + "-restored"
        call(origin, "compress" if label != "win-win" else "encrypt", data, "-o", encrypted)
        call(dest, "verify", encrypted)
        call(dest, "extract" if label != "win-win" else "decrypt", encrypted, "-o", restored)
        assert tree(Path(restored) / data) == initial
        assert tree(data) == initial
        print(label, "encrypted file digests and directories match", flush=True)

    for command in ("compress", "encrypt", "verify", "extract", "decrypt"):
        source = data if command in ("encrypt", "compress") else Path("mac-win.encrypted")
        for password in (None, b""):
            before = set(Path(".").iterdir())
            call(WINDOWS, command, source, password=password, fail=True)
            assert before == set(Path(".").iterdir())
    print("missing and empty passwords rejected without output", flush=True)

    path = Path("mac-win.encrypted")
    call(WINDOWS, "decrypt", path, "-o", "failed", password=b"wrong", fail=True)
    assert not Path("failed").exists()
    packed = path.read_bytes()
    for bad in (packed[:-1], packed + b"x", packed[:55] + bytes([packed[55] ^ 1]) + packed[56:]):
        Path("broken").write_bytes(bad)
        call(WINDOWS, "decrypt", "broken", "-o", "failed", fail=True)
        assert not Path("failed").exists()
    print("password, tamper, truncation, append rejected", flush=True)
    call(WINDOWS, "encrypt", data, "-o", path, fail=True)
    assert path.read_bytes() == packed
    call(WINDOWS, "decrypt", path, "-o", data, fail=True)
    call(WINDOWS, "encrypt", data, "-o", str(data) + r"\sub folder\output", fail=True)
    assert tree(data) == initial
    for invalid in ["CON.txt", "a:b", "tail."]:
        call(WINDOWS, "encrypt", data, "-o", invalid, fail=True)
    print("no replace, recursive output, invalid Windows names rejected", flush=True)
    generated = data / call(WINDOWS, "encrypt", data / "report.docx").split("\\")[-1]
    assert len(generated.name) == 20 and generated.is_file() and not generated.suffix, generated
    output = data / call(WINDOWS, "decrypt", generated).split("\\")[-1]
    assert (output / "report.docx").read_bytes() == (data / "report.docx").read_bytes()
    print("single DOCX and default names OK", flush=True)
    if os.environ.get("VEILSTONE_LARGE"):
        big = Path("large.bin")
        with big.open("wb") as f:
            for i in range(1024):
                f.write(os.urandom(1024 * 1024) if i % 16 == 0 else b"V" * (1024 * 1024))
        call(WINDOWS, "encrypt", big, "-o", "big-vault")
        call(WINDOWS, "decrypt", "big-vault", "-o", "big-out")
        subprocess.run(["cmp", big, Path("big-out") / big], check=True)
        print("1 GiB byte comparison OK", flush=True)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="veilstone-windows-") as folder:
        os.chdir(folder)
        try:
            test()
        finally:
            os.chdir(ROOT)
