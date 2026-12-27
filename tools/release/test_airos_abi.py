"""Run with python3 tools/release/test_airos_abi.py."""
import hashlib
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest


class PackageAudit(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        root = Path(temp.name)
        self.script = root / "airos-abi.py"
        shutil.copy(Path(__file__).with_name(self.script.name), self.script)
        self.stage = root / "stage"
        self.stage.mkdir()
        self.sysroot = root / "sdk"
        system = self.sysroot / "boot/system"
        lib = system / "lib/libbe.so"
        lib.parent.mkdir(parents=True)
        self.header = system / "develop/headers/View.h"
        self.header.parent.mkdir(parents=True)
        self.header.write_bytes(b"original")
        digest = hashlib.sha256(self.header.read_bytes()).hexdigest()
        (root / "airos-headers.sha256").write_text(f"{digest}  View.h\n")
        (root / "airos-libraries.txt").write_text("libbe.so\n")
        (root / "airos-imports.txt").write_text("x86_64 libbe.so known\n")
        self.compile(lib, "void known(void) {} void added(void) {}")

    def compile(self, path, source):
        subprocess.run(["cc", "-shared", "-fPIC", "-x", "c", "-", "-o", path],
                       input=source, text=True, check=True)

    def check(self, expected, arch="x86_64"):
        result = subprocess.run([sys.executable, self.script, arch, self.stage, self.sysroot],
                                capture_output=True, text=True)
        self.assertEqual(result.returncode, int(bool(expected)), result.stderr)
        self.assertIn(expected, result.stderr)

    def test_imports(self):
        self.check("no Haiku imports")
        self.compile(self.stage / "Summit", "void known(void); void run(void) { known(); }")
        self.check("")
        self.check("unaudited symbol from libbe.so known", "arm64")
        self.compile(self.stage / "libGL.so", "void added(void); void run(void) { added(); }")
        self.check("libGL.so imports an unaudited symbol from libbe.so added")

    def test_layout(self):
        self.compile(self.stage / "WebProcess", "void known(void); void run(void) { known(); }")
        self.header.write_bytes(b"changed")
        self.check("review SDK header View.h")


if __name__ == "__main__":
    unittest.main()
