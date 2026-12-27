"""Offline checks for the sources shared by Summit release jobs (#482)."""
from pathlib import Path
import re
import runpy
import subprocess
import tempfile
import unittest
import xml.etree.ElementTree as ET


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

    def test_android_ffmpeg_packaging(self):
        check = runpy.run_path(ANDROID / "check-hardening.py")["ffmpeg_library"]
        for name in ("libgstlibav.so", "libavcodec.so", "libavformat-61.so", "libavutil.so"):
            self.assertTrue(check(name), name)
        self.assertFalse(check("libavif.so"))
        self.assertFalse(check("libgstandroidmedia.so"))
        self.assertNotIn("libav", runpy.run_path(ANDROID / "stage-engine.py")["GST_PLUGINS"])

    def test_cerbero_revision(self):
        self.assertRegex((ANDROID / "build-deps.sh").read_text(), r"(?m)^CERBERO_REV=" + SHA + "$")

    def test_android_reconfigures_a_cached_engine_missing_required_features(self):
        # Earlier WPE configurations disabled the GPU process when GBM was
        # unavailable. Exercise the actual cache decision without an SDK.
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            build = root / "build/engine-x86_64"
            build.mkdir(parents=True)
            (build / "build.ninja").touch()
            (root / "cerbero-home/android-ndk-29").mkdir(parents=True)
            glib = root / "cerbero-home/dist/android_x86_64/lib/libglib-2.0.so"
            glib.parent.mkdir(parents=True)
            glib.touch()
            cerbero = root / "cerbero/cerbero-uninstalled"
            cerbero.parent.mkdir()
            cerbero.write_text('#!/bin/sh\nprintf "%s\\n" "$@"\n')
            cerbero.chmod(0o755)
            for gpu, capture, session in (("OFF", "ON", "ON"), ("ON", "OFF", "ON"),
                                          ("ON", "ON", "OFF"), ("ON", "ON", "ON")):
                with self.subTest(gpu=gpu, capture=capture, session=session):
                    (build / "CMakeCache.txt").write_text(
                        f"ENABLE_GPU_PROCESS:BOOL={gpu}\nENABLE_WEB_AUTHN:BOOL=ON\n"
                        f"ENABLE_MEDIA_SESSION:BOOL={session}\n"
                        f"ENABLE_MEDIA_CAPTURE:BOOL={capture}\n"
                        "ENABLE_ENCRYPTED_MEDIA:BOOL=ON\n"
                        "SUMMIT_ANDROID_PGO_GENERATE:BOOL=OFF\nSUMMIT_ANDROID_PGO_USE:FILEPATH=\n"
                        "LTO_MODE:STRING=\nCMAKE_C_FLAGS_RELEASE:STRING=\n"
                        "CMAKE_CXX_FLAGS_RELEASE:STRING=\nCMAKE_ASM_FLAGS_RELEASE:STRING=\n"
                        "CMAKE_SHARED_LINKER_FLAGS_RELEASE:STRING=-Wl,-z,keep-text-section-prefix\n")
                    args = subprocess.check_output(
                        ["bash", ANDROID / "build-engine.sh", "x86_64"], text=True,
                        env={"SUMMIT_ANDROID_ROOT": tmp, "SUMMIT_BUILD_LOCK": ""}).splitlines()
                    self.assertIn("ninja", args)
                    self.assertEqual("cmake" in args, "OFF" in (gpu, capture, session))
                    if "OFF" in (gpu, capture, session):
                        self.assertIn("-DENABLE_MEDIA_SESSION=ON", args)
                        self.assertIn("-DENABLE_MEDIA_CAPTURE=ON", args)
                        self.assertIn("-DENABLE_GPU_PROCESS=ON", args)

    def test_android_updates_expect_the_published_certificate(self):
        signer = (ANDROID / "ci-sign.sh").read_text()
        cert = re.search(r"(?m)^SIDELOAD_CERT=([0-9a-f]{64})$", signer)
        self.assertIsNotNone(cert)
        app = ROOT / "android/app/src/main"
        check = app / "java/works/airos/summit/browser/UpdateCheck.kt"
        self.assertIn(f'SIDELOAD_CERT = "{cert.group(1)}"', check.read_text())
        self.assertNotIn("REQUEST_INSTALL_PACKAGES", (app / "AndroidManifest.xml").read_text())

    def test_only_sideload_apks_declare_the_installer(self):
        source = ROOT / "android/app/src"
        key = "{http://schemas.android.com/apk/res/android}"
        variant = source / "sideload/AndroidManifest.xml"
        for path in sorted(source.glob("*/AndroidManifest.xml")):
            manifest = ET.parse(path)
            permissions = {node.get(key + "name") for node in manifest.findall("uses-permission")}
            self.assertEqual("android.permission.REQUEST_INSTALL_PACKAGES" in permissions, path == variant, path)
            receivers = [node for node in manifest.findall("application/receiver")
                         if node.get(key + "name", "").endswith(".UpdateResult")]
            self.assertEqual(len(receivers), int(path == variant), path)
            for receiver in receivers:
                self.assertEqual(receiver.get(key + "exported"), "false")
        self.assertTrue(variant.is_file())
        build = (ANDROID / "ci-build-apk.sh").read_text()
        self.assertIn(":app:assembleSideload", build)
        self.assertIn("apk/sideload/app-$apkabi-sideload-unsigned.apk", build)
        self.assertIn("apk/sideload/app-universal-sideload-unsigned.apk", build)
        self.assertIn("bundle/release/app-release.aab", build)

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

    def test_cerbero_recipes_name_every_patch(self):
        # Cerbero applies only what the recipe lists, in that order. Linux
        # takes every libsoup patch in the folder, so a forgotten line is a
        # fix that Android alone lacks.
        recipes = ANDROID / "cerbero-recipes"
        folders = sorted({path.parent for path in recipes.glob("*/*.patch")})
        self.assertTrue(folders)
        for folder in folders:
            with self.subTest(recipe=folder.name):
                source = (recipes / f"{folder.name}.recipe").read_text()
                source = re.sub(r"(?m)^\s*#.*$", "", source)
                listed = re.findall(r"['\"]" + re.escape(folder.name) + r"/([^/'\"]+\.patch)['\"]", source)
                ours = sorted(path.name for path in folder.glob("*.patch"))
                # The others are Cerbero's own, from its folder of that name.
                self.assertEqual([name for name in listed if name in ours], ours)

    def test_windows_libraries_may_be_imported(self):
        # stage.py ends a release build whose program needs a DLL it does not
        # know, after hours of compiling. It knows each one linked by name.
        source = re.sub(r"(?m)#.*$", "", (ROOT / "windows/CMakeLists.txt").read_text())
        system = re.search(r'(?s)^system = set\("""(.*?)"""', (ROOT / "tools/windows/stage.py").read_text(), re.M)
        allowed = set(system.group(1).split())
        linked = {name for block in re.findall(r"target_link_libraries\((?:Summit|SummitUpdate|summit-cli|summit_\w+) (?:PRIVATE|PUBLIC) ([^)]*)\)", source)
                  for name in re.sub(r'"[^"]*"', "", block).split() if not name.startswith(("summit_", "${"))}
        self.assertIn("ws2_32", linked)
        self.assertEqual(sorted(linked - allowed), [])


if __name__ == "__main__":
    unittest.main()
