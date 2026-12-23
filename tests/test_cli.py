"""Black-box regression tests. Use only data created in private temporary directories."""
import hashlib
import os
from pathlib import Path
import pty
import select
import stat
import subprocess
import tempfile
import termios
import unittest

EXE = Path(os.environ.get("VEILSTONE_TEST_BIN", Path(__file__).resolve().parents[1] / "veilstone")).resolve()
PASSWORD = "仅测试 password 🪨 with spaces "


def digest(path):
    hasher = hashlib.sha256()
    with path.open("rb") as stream:
        for part in iter(lambda: stream.read(1024 * 1024), b""):
            hasher.update(part)
    return hasher.hexdigest()


class TestVeilstone(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.root = Path(work.name).resolve()
        self.src = self.root / "隐私 🪨.docx"
        self.src.write_bytes(subprocess.check_output(
            ["textutil", "-format", "txt", "-convert", "docx", "-stdin", "-stdout"],
            input=b"Veilstone test document\n"))

    def use(self, *args, password=PASSWORD, success=True):
        result = subprocess.run([EXE, args[0], "--password-stdin", *args[1:]],
                                input=(password + "\n").encode(), cwd=self.root,
                                capture_output=True, timeout=60)
        self.assertNotIn(PASSWORD.encode(), result.stdout + result.stderr)
        self.assertFalse(list(self.root.rglob(".veilstone-*.tmp")))
        self.assertEqual(result.returncode, 0 if success else 1, (args, result.stderr))
        return result.stdout.decode().rstrip("\n")

    def test_docx_default_names_and_fresh_randomness(self):
        original = digest(self.src)
        a = Path(self.use("encrypt", self.src))
        b = Path(self.use("encrypt", self.src))
        self.assertNotEqual(a, b)
        self.assertEqual(a.parent, self.root)
        self.assertRegex(a.name, "^[a-f0-9]{20}$")
        self.assertEqual(stat.S_IMODE(a.stat().st_mode), 0o600)
        self.assertNotEqual(a.read_bytes(), b.read_bytes())
        for marker in (self.src.name.encode(), b"word/document.xml", b"[Content_Types].xml"):
            self.assertNotIn(marker, a.read_bytes())
        before = set(self.root.iterdir())
        self.use("verify", a)
        self.assertEqual(set(self.root.iterdir()), before)
        out = Path(self.use("decrypt", a))
        self.assertEqual(stat.S_IMODE(out.stat().st_mode), 0o700)
        self.assertEqual(digest(out / self.src.name), original)
        self.assertEqual(digest(self.src), original)
        subprocess.run([EXE, "compare", self.src, out / self.src.name], capture_output=True, check=True)
        not_equal = subprocess.run([EXE, "compare", self.src, a], capture_output=True)
        self.assertEqual(not_equal.returncode, 1)

    def test_multiblock_hidden_files_and_empty_folders(self):
        tree = self.root / "folder 空格"
        folder = tree / ("中文" * 22)
        folder.mkdir(parents=True)
        (folder / "empty").mkdir()
        (tree / ".hidden").touch()
        (tree / "._literal").write_bytes(b"plain file")
        (folder / "large").write_bytes(os.urandom(3 * 1024 * 1024 + 79))
        (tree / "-file").write_bytes(b"repeated" * 150000)
        self.use("encrypt", str(tree) + "/", "-o", "encrypted")
        self.use("decrypt", "encrypted", "-o", "restored")
        restored = self.root / "restored" / tree.name
        def summary(path):
            return {p.relative_to(path): None if p.is_dir() else digest(p) for p in path.rglob("*")}
        self.assertEqual(summary(tree), summary(restored))
        self.assertLess((self.root / "encrypted").stat().st_size, 3500000)

    def test_empty_inputs(self):
        for name in ("empty_file", "empty_dir"):
            p = self.root / name
            if name == "empty_file":
                p.touch()
            else:
                p.mkdir()
            out = Path(self.use("decrypt", self.use("encrypt", p))) / name
            self.assertTrue(out.exists())
            self.assertEqual(p.is_dir(), out.is_dir())
        self.use("encrypt", self.src, password="", success=False)
        self.use("encrypt", self.src, password="z" * 1025, success=False)

    def test_password_damage_truncation_and_trailing_bytes(self):
        original = self.root / "multi.bin"
        original.write_bytes(os.urandom(680000))
        packed = Path(self.use("encrypt", original))
        self.use("decrypt", packed, "-o", "failed", password="different", success=False)
        data = packed.read_bytes()
        bad = self.root / "modified"
        cases = [data[:10], data[:40], data[:40 + 262144 + 17], data[:-1], data + b"x"]
        for offset in (0, 16, 41, 440000, len(data) - 1):
            change = bytearray(data)
            change[offset] ^= 1
            cases.append(change)
        for case in cases:
            bad.write_bytes(case)
            self.use("decrypt", bad, "-o", "failed", success=False)
            self.assertFalse((self.root / "failed").exists())
        self.use("verify", bad, success=False)
        self.use("verify", self.src, success=False)

    def test_reject_links_clobber_and_nested_output(self):
        tree = self.root / "original"
        tree.mkdir()
        alias = tree / "alias"
        alias.symlink_to(self.src)
        original = digest(self.src)
        self.use("encrypt", tree, "-o", "blocked", success=False)
        self.assertFalse((self.root / "blocked").exists())
        self.use("encrypt", alias, success=False)
        self.use("encrypt", tree, "-o", tree / "child", success=False)
        self.use("encrypt", self.src, "-o", self.src, success=False)
        self.use("encrypt", self.src, "-o", alias, success=False)
        good = self.use("encrypt", self.src)
        self.use("decrypt", good, "-o", tree, success=False)
        self.use("decrypt", good, "-o", self.src, success=False)
        self.assertTrue(alias.is_symlink())
        self.assertEqual(digest(self.src), original)

    def test_interactive_password_hidden_and_retry(self):
        primary, tty = pty.openpty()
        self.addCleanup(os.close, primary)
        self.addCleanup(os.close, tty)
        p = subprocess.Popen([EXE], cwd=self.root, stdin=tty, stdout=tty, stderr=tty)
        self.addCleanup(lambda: p.kill() if p.poll() is None else None)
        def waitfor(marker):
            output = bytearray()
            while marker.encode() not in output:
                self.assertTrue(select.select([primary], [], [], 8)[0], output)
                output.extend(os.read(primary, 4096))
            self.assertNotIn(b"dummy-password", output)
            return output
        waitfor("选择操作")
        os.write(primary, b"1\n")
        waitfor("拖入")
        os.write(primary, (str(self.src).replace(" ", "\\ ") + " \n").encode())
        waitfor("设置密码")
        for prompt in ["再次输入密码", "两次密码不一致"]:
            self.assertFalse(termios.tcgetattr(tty)[3] & termios.ECHO)
            os.write(primary, ("dummy-password-" + prompt + "\n").encode())
            waitfor(prompt)
        self.assertTrue(termios.tcgetattr(tty)[3] & termios.ECHO)
        os.write(primary, b"q\n")
        self.assertEqual(p.wait(timeout=5), 0)
        self.assertEqual(set(self.root.iterdir()), {self.src})

    @unittest.skipUnless(os.environ.get("VEILSTONE_LARGE"), "set VEILSTONE_LARGE=1 for the 1 GiB test")
    def test_one_gibibyte(self):
        src = self.root / "large"
        with src.open("wb") as f:
            for i in range(1024):
                f.write(os.urandom(1024 * 1024) if i % 4 == 0 else b"V" * (1024 * 1024))
        packed = Path(self.use("encrypt", src))
        self.use("verify", packed)
        result = Path(self.use("decrypt", packed)) / src.name
        self.assertEqual(digest(src), digest(result))


if __name__ == "__main__":
    unittest.main(verbosity=2)
