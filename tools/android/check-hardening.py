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


def check_manifest(apk):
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
    if any(p.get(ANDROID + "shell") == "true" for p in app.findall("profileable")):
        yield "shell profiling enabled"


def check_library(path, arm64):
    info = subprocess.check_output(["readelf", "-Wldn", path], text=True)
    if path.name == ENGINE and "[libZ.so]" not in info:
        yield "engine does not use the bundled zlib"
    if path.name == "libZ.so" and "[libZ.so]" not in info:
        yield "incorrect bundled zlib SONAME"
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
    args = parser.parse_args()
    os.environ["LC_ALL"] = "C"
    errors = list(check_manifest(args.apk))
    required = {f"lib/{args.abi}/{name}" for name in BRANCH_PROTECTED | FORTIFIED | MODULES | {"libZ.so", "libsummit_rclone.so"}}
    with zipfile.ZipFile(args.apk) as apk, tempfile.TemporaryDirectory() as directory:
        for name in sorted(required.difference(apk.namelist())):
            errors.append(f"missing {name}")
        count = 0
        for name in apk.namelist():
            if name.startswith("assets/") and name.endswith(".so"):
                errors.append(f"executable module shipped as an asset: {name}")
                continue
            if not name.endswith(".so") or f"/{args.abi}/" not in name:
                continue
            path = Path(directory) / Path(name).name
            with apk.open(name) as src, path.open("wb") as dst:
                shutil.copyfileobj(src, dst)
            errors.extend(f"{name}: {error}" for error in check_library(path, args.abi == "arm64-v8a"))
            path.unlink()
            count += 1
    if errors:
        sys.exit(f"{args.apk}: hardening failed\n" + "\n".join(errors))
    print(f"{args.apk.name}: release manifest and {count} native libraries passed hardening checks")


if __name__ == "__main__":
    main()
