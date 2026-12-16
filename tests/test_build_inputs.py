"""Offline checks for the sources shared by Summit release jobs (#482)."""
from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]
WORKFLOWS = ROOT / ".github/workflows"
ANDROID = ROOT / "tools/android"
SHA = r"[0-9a-f]{40}"


class BuildInputs(unittest.TestCase):
    def test_actions_and_release_scripts_are_pinned(self):
        workflow = (WORKFLOWS / "airos.yml").read_text()
        match = re.search(r"uses: airos-works/airos-ci/\.github/workflows/summit\.yml@(" + SHA + r")\b", workflow)
        self.assertIsNotNone(match)
        revision = match.group(1)
        for path in WORKFLOWS.glob("*.yml"):
            with self.subTest(workflow=path.name):
                source = path.read_text()
                for action in re.findall(r"^\s*(?:- )?uses:\s+(\S+)", source, re.MULTILINE):
                    if not action.startswith("./"):
                        self.assertRegex(action, "@" + SHA + "$")
                self.assertNotIn("github.com/airos-works/airos-ci.git", source)
                if path.stem in ("android", "linux", "windows", "library-watch"):
                    self.assertRegex(source, r"repository: airos-works/airos-ci\s+ref: " + revision + r"\b")

    def test_cerbero_revision(self):
        self.assertRegex((ANDROID / "build-deps.sh").read_text(), r"(?m)^CERBERO_REV=" + SHA + "$")

    def test_android_updates_expect_the_published_certificate(self):
        signer = (ANDROID / "ci-sign.sh").read_text()
        cert = re.search(r"(?m)^SIDELOAD_CERT=([0-9a-f]{64})$", signer)
        self.assertIsNotNone(cert)
        app = ROOT / "android/app/src/main"
        check = app / "java/works/airos/summit/browser/UpdateCheck.kt"
        self.assertIn(f'SIDELOAD_CERT = "{cert.group(1)}"', check.read_text())
        self.assertNotIn("REQUEST_INSTALL_PACKAGES", (app / "AndroidManifest.xml").read_text())

    def test_cerbero_patches_are_mail(self):
        # patch -p1 accepts bare diffs on Linux. Cerbero uses git am, which
        # needs a message with an author, a subject and a usable patch.
        with tempfile.TemporaryDirectory() as tmp:
            message = Path(tmp) / "message"
            diff = Path(tmp) / "diff"
            patches = sorted((ANDROID / "cerbero-recipes").glob("*/*.patch"))
            self.assertTrue(patches)
            for path in patches:
                with self.subTest(patch=path.name):
                    data = path.read_bytes()
                    self.assertTrue(data.startswith(b"From "))
                    info = subprocess.check_output(["git", "mailinfo", message, diff], input=data)
                    for field in (b"Author", b"Email", b"Subject"):
                        self.assertRegex(info, rb"(?m)^" + field + rb": \S")
                    self.assertTrue(subprocess.check_output(["git", "apply", "--numstat", diff], cwd=tmp))


if __name__ == "__main__":
    unittest.main()
