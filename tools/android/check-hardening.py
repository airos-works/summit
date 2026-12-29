#!/usr/bin/env python3
"""Check one unsigned release APK per ABI before signing (#458)."""

import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET
import zipfile


ANDROID = "{http://schemas.android.com/apk/res/android}"
ENGINE = "libWPEWebKit-2.0.so"
JNI = {"libsummit.so", "libWPEAndroidCommon.so", "libWPEAndroidRuntime.so", "libWPEAndroidService.so"}
# Check several build systems. A small library can legitimately have no
# checked calls, so require imports only where both ABIs have them.
DEPS = {"libglib-2.0.so", "libcrypto.so", "libcurl.so", "libgstreamer-1.0.so"}
BRANCH_PROTECTED = JNI | DEPS | {"libtor.so"}
FORTIFIED = DEPS | {ENGINE, "libWPEWebDriver.so", "libsummit.so", "libtor.so"}
MODULES = {"libWPEInjectedBundle.so", "libgioopenssl.so", "libgstcoreelements.so", "libgstgio.so",
           "libgstplayback.so", "libgstandroidmedia.so"}

# Libraries that Android offers to apps and that Summit could ship a copy of. Its copy has another name (libZ.so), so
# that both never work on the same memory (#508, #1141). The tor program runs in a process of its own.
OFFERED = {"libz.so", "libicu.so", "libicuuc.so", "libicui18n.so"}
# The rest of what a library may ask Android for (/system/etc/public.libraries.txt).
SYSTEM = {"libc.so", "libm.so", "libdl.so", "liblog.so", "libandroid.so", "libEGL.so", "libGLESv1_CM.so", "libGLESv2.so",
          "libGLESv3.so", "libOpenSLES.so", "libOpenMAXAL.so", "libmediandk.so", "libjnigraphics.so", "libaaudio.so",
          "libcamera2ndk.so", "libvulkan.so", "libnativewindow.so", "libstdc++.so", "libsync.so", "libbinder_ndk.so"}

# A text only Summit's last patch of the plugin has (cerbero-recipes/
# gst-plugins-bad-1.0). The engine must not ship with an older one (#811, #836).
PATCHED_PLUGIN = ("libgstandroidmedia.so", (b"gst_gl_display_egl_set_foreign", b"color-standard"))


def check_manifest(apk, play_bundle=None):
    analyzer = Path(os.environ["ANDROID_HOME"]) / "cmdline-tools/latest/bin/apkanalyzer"
    manifest = ET.fromstring(subprocess.check_output([analyzer, "manifest", "print", apk]))
    app = manifest.find("application")
    if app.get(ANDROID + "extractNativeLibs") != "true":
        yield "native modules must be installed in nativeLibraryDir"
    # apkanalyzer prints the compiled enum value (1 = async).
    if app.get(ANDROID + "memtagMode") not in ("async", "1"):
        yield "missing asynchronous memory tagging"
    if app.get(ANDROID + "debuggable") == "true":
        yield "debuggable release"
    if app.get(ANDROID + "testOnly") == "true":
        yield "test-only APK cannot be installed by the Android package installer"
    if any(p.get(ANDROID + "shell") == "true" for p in app.findall("profileable")):
        yield "shell profiling enabled"
    # bindIsolatedService uses distinct instance names on this single service.
    isolated = [s for s in app.findall("service") if s.get(ANDROID + "process") == ":WPEWebProcess"]
    if (len(isolated) != 1 or isolated[0].get(ANDROID + "exported") != "false"
            or isolated[0].get(ANDROID + "isolatedProcess") != "true"):
        yield "expected one private, isolated web process service"
    # Each restart must get a different private service while Android
    # tears down its predecessor. Check the merged manifest after R8.
    for slot in range(3):
        process = f":WPEGPUProcess{slot}"
        services = [s for s in app.findall("service") if s.get(ANDROID + "process") == process]
        if len(services) != 1 or services[0].get(ANDROID + "exported") != "false":
            yield f"expected one private service in {process}"
    if play_bundle:
        permission = "android.permission.REQUEST_INSTALL_PACKAGES"
        receiver = "works.airos.summit.browser.UpdateResult"
        if not any(p.get(ANDROID + "name") == permission for p in manifest.findall("uses-permission")):
            yield "side-loaded APK missing install permission"
        callbacks = [r for r in app.findall("receiver") if r.get(ANDROID + "name") == receiver]
        if len(callbacks) != 1 or callbacks[0].get(ANDROID + "exported") != "false":
            yield "side-loaded APK must have one private update receiver"
        # AAB manifests are protobufs with UTF-8 string fields. Check the
        # merged manifests, including any permissions pulled in by libraries.
        with zipfile.ZipFile(play_bundle) as bundle:
            manifests = [path for path in bundle.namelist() if path.endswith("/manifest/AndroidManifest.xml")]
            if "base/manifest/AndroidManifest.xml" not in manifests:
                yield "Play bundle missing its base manifest"
            for name in manifests:
                data = bundle.read(name)
                if permission.encode() in data or receiver.encode() in data:
                    yield f"Play bundle contains a side-load installer declaration in {name}"


def ffmpeg_library(name):
    # Keep the inventory in library-watch.py in step with packaged code (#1339).
    return re.fullmatch(r"lib(?:gstlibav|avcodec|avdevice|avfilter|avformat|avutil|postproc|swresample|swscale)(?:[-.]\d+)*\.so", name)


def check_library(path, arm64, shipped):
    if ffmpeg_library(path.name):
        yield "unexpected FFmpeg library, check the Android dependency inventory"
    info = subprocess.check_output(["readelf", "-Wldn", path], text=True)
    if path.name == ENGINE and "[libZ.so]" not in info:
        yield "engine does not use the bundled zlib"
    if path.name == "libZ.so" and "[libZ.so]" not in info:
        yield "incorrect bundled zlib SONAME"
    if path.name in OFFERED:
        yield "has the name of one of Android's own libraries"
    needed = set(re.findall(r"\(NEEDED\).*\[(.+)\]", info))
    if path.name != "libtor.so":
        for name in sorted(needed & OFFERED):
            yield f"needs Android's {name}"
    # Summit would not start, or lose what the library is for.
    for name in sorted(needed - shipped - SYSTEM - OFFERED):
        yield f"needs {name}, which is neither in the APK nor offered by Android"
    if path.name == PATCHED_PLUGIN[0]:
        data = path.read_bytes()
        if not all(marker in data for marker in PATCHED_PLUGIN[1]):
            yield "built without Summit's GStreamer patches"
    if "GNU_RELRO" not in info or "BIND_NOW" not in info:
        yield "missing full RELRO"
    if not re.search(r"GNU_STACK\s+.*\sRW\s", info):
        yield "missing non-executable stack"
    if path.name in JNI | FORTIFIED:
        symbols = subprocess.check_output(["readelf", "-W", "--dyn-syms", path], text=True)
        if "__stack_chk_fail" not in symbols:
            yield "missing stack protector"
        if path.name in FORTIFIED and not re.search(r"\b__\w+_chk\b", symbols):
            yield "missing FORTIFY calls"
        if path.name == ENGINE:
            # Service/EntryPoint.cpp loads these by name with dlsym.
            for name in ("14WebProcessMain", "18NetworkProcessMain", "14GPUProcessMain"):
                if not re.search(rf"\bFUNC\s+GLOBAL\s+DEFAULT\s+\d+\s+_ZN6WebKit{name}EiPPc\b", symbols):
                    yield f"missing exported service entry point {name[2:]}"
    if arm64 and path.name in BRANCH_PROTECTED and "AArch64 feature: BTI, PAC" not in info:
        yield "missing BTI/PAC property"
    if arm64 and path.name == ENGINE:
        if "AArch64 feature: BTI" in info:
            yield "unsafe BTI marking on the LLInt"
        if "AArch64 feature: PAC" not in info:
            yield "missing return-address signing"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("apk", type=Path)
    parser.add_argument("abi", choices=("arm64-v8a", "x86_64"))
    parser.add_argument("--play-bundle", type=Path, help="check the installer declarations against the Play bundle")
    args = parser.parse_args()
    os.environ["LC_ALL"] = "C"
    errors = list(check_manifest(args.apk, args.play_bundle))
    required = {f"lib/{args.abi}/{name}" for name in BRANCH_PROTECTED | FORTIFIED | MODULES | {"libZ.so", "libsummit_rclone.so"}}
    with zipfile.ZipFile(args.apk) as apk, tempfile.TemporaryDirectory() as directory:
        for name in sorted(required.difference(apk.namelist())):
            errors.append(f"missing {name}")
        count = 0
        shipped = {Path(name).name for name in apk.namelist() if name.startswith(f"lib/{args.abi}/")}
        for name in apk.namelist():
            if name.startswith("assets/") and name.endswith(".so"):
                errors.append(f"executable module shipped as an asset: {name}")
                continue
            if not name.endswith(".so") or f"/{args.abi}/" not in name:
                continue
            path = Path(directory) / Path(name).name
            with apk.open(name) as src, path.open("wb") as dst:
                shutil.copyfileobj(src, dst)
            errors.extend(f"{name}: {error}" for error in check_library(path, args.abi == "arm64-v8a", shipped))
            path.unlink()
            count += 1
    if errors:
        sys.exit(f"{args.apk}: hardening failed\n" + "\n".join(errors))
    print(f"{args.apk.name}: release manifest and {count} native libraries passed hardening checks")


if __name__ == "__main__":
    main()
