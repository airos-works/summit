#!/usr/bin/env python3
"""Stage only the x64 runtime closure and its resources for the offline installer."""
import argparse
import pathlib
import re
import shutil
import subprocess

repo = pathlib.Path(__file__).resolve().parents[2]
# Imports supplied by Windows 10/11. Missing third-party libraries fail the
# build here, instead of giving the user a missing-DLL error at startup.
system = set("""
advapi32 avrt bcrypt bcryptprimitives comctl32 comdlg32 cfgmgr32 credui crypt32 cryptbase cryptui
d2d1 d3d9 d3d11 d3d12 d3dcompiler_47 dbghelp dcomp dnsapi dwrite dwmapi dxgi dxva2
evr gdi32 gdiplus glu32 imm32 iphlpapi kernel32 kernelbase mfuuid mf mfcore mfplat
mfreadwrite mmdevapi msimg32 msvcrt ncrypt netapi32 normaliz ntdll ole32 oleaut32
opengl32 powrprof prntvpt propsys psapi rpcrt4 runtimeobject secur32 setupapi shell32 shlwapi
shcore user32 userenv usp10 uxtheme version winhttp wininet winmm winspool wintrust
winusb wsock32 ws2_32 wtsapi32 windowscodecs xinput1_4 xaudio2_9 combase rometadata urlmon
""".split())

# Libraries that unpack what a site sends, and the oldest version without a
# known hole. A cached build must not bring an older one back: each DLL's own
# version function is asked, before the installer is made.
oldest = {
    "brotlidec.dll": ("BrotliDecoderVersion", 0x1002001),  # CVE-2026-111497
    "zstd.dll": ("ZSTD_versionNumber", 10600),
    "jxl.dll": ("JxlDecoderVersion", 13000),
    "libwebp.dll": ("WebPGetDecoderVersion", 0x10600),
}


def check_version(library):
    function, wanted = oldest[library.name.lower()]
    code = subprocess.check_output(["llvm-objdump-20", "-d", "--no-show-raw-insn", f"--disassemble-symbols={function}", library], text=True)
    # The whole function returns a constant.
    found = re.search(r"\bmovl\s+\$(0x[0-9a-f]+|\d+), %eax.*\n.*\bretq?\b", code)
    if not found:
        raise SystemExit(f"{library.name}: no version found in {function}")
    if int(found[1], 0) < wanted:
        raise SystemExit(f"{library.name} is too old: {function} gives {found[1]}, at least {wanted:#x} is needed.")


def stage(root, dest, commit):
    engine = root / "engine/bin"
    app = root / "app"
    deps = root / "deps/x64-windows-webkit"
    media = root / "media/prefix"
    dest.mkdir(parents=True)
    runtime = {}
    # The engine directory can hold stale CMake copies after a package upgrade.
    for folder in (engine, deps / "bin", root / "windows/redist", media / "bin"):
        for library in folder.glob("*.dll"):
            runtime[library.name.lower()] = library

    required = [app / "Summit.exe", app / "SummitUpdate.exe", app / "summit-rclone.exe",
                engine / "WebKitWebProcess.exe", engine / "WebKitNetworkProcess.exe",
                engine / "WebKitGPUProcess.exe", engine / "libEGL.dll", engine / "libGLESv2.dll"]
    # The launcher sits one directory above the payload and uses only the OS.
    # So does the command line tool beside it.
    launcher = app / "Launcher.exe"
    alone = {launcher, app / "summit-cli.exe"}
    seen = set()
    imports = []
    exports = {}
    required.extend(sorted(alone))
    while required:
        binary = required.pop()
        if binary in seen:
            continue
        seen.add(binary)
        pe = subprocess.check_output(["llvm-readobj-20", "--coff-imports", "--coff-exports", binary], text=True)
        if "Format: COFF-x86-64" not in pe:
            raise SystemExit(f"Wrong architecture: {binary}")
        # This DLL contains only constant data. A writable section costs
        # every WebKit process about 30 MiB of private commit on Windows.
        if re.fullmatch(r"icudt\d+\.dll", binary.name, re.I):
            sections = subprocess.check_output(["llvm-readobj-20", "--sections", binary], text=True)
            if "IMAGE_SCN_MEM_WRITE" in sections:
                raise SystemExit(f"Writable ICU data in {binary.name}. Check the ICU linker options.")
        if binary not in alone:
            shutil.copy2(binary, dest)
        # Check the export table in the actual DLL. A port can build a
        # working import library against a stub and leave an export out of
        # the final binary (notably ICU's assembler-generated data library).
        tables = re.findall(r"^Export \{\n(.*?)^\}", pe, re.M | re.S)
        exports[binary] = {symbol for table in tables for symbol in re.findall(r"^  Name: (.+)$", table, re.M)}
        exports[binary].update("#" + n for table in tables for n in re.findall(r"^  Ordinal: (\d+)$", table, re.M))
        for table in re.findall(r"^(?:Delay)?Import \{\n(.*?)^\}", pe, re.M | re.S):
            dep = re.search(r"^  Name: (\S+)", table, re.M).group(1)
            name = dep.lower()
            if name.startswith(("api-ms-", "ext-ms-")) or name.rsplit(".", 1)[0] in system:
                continue
            if binary in alone or name not in runtime:
                raise SystemExit(f"Unresolved import {dep} in {binary.name}")
            required.append(runtime[name])
            for symbol, ordinal in re.findall(r"^ +Symbol: (.*?) \((\d+)\)$", table, re.M):
                imports.append((binary, runtime[name], symbol or "#" + ordinal))

    for binary, library, symbol in imports:
        if symbol not in exports[library]:
            raise SystemExit(f"{library.name} does not export {symbol} required by {binary.name}")

    staged = {library.name.lower(): library for library in seen}
    for name in oldest:
        if name not in staged:
            raise SystemExit(f"{name} is not part of the package. Is it linked into another library now?")
        check_version(staged[name])

    resources = engine / "WebKit.resources"
    for part in ("WebInspectorUI", "media-controls", "quirks", "icons"):
        if not (resources / part).is_dir():
            raise SystemExit(f"Missing WebKit resource directory: {part}")
    # WebKit only logs a missing table, and a build folder can hold an older WebKit's.
    if not (resources / "quirks/QuirkTable.jsonl").is_file():
        raise SystemExit("Missing WebKit's site quirks: quirks/QuirkTable.jsonl")
    shutil.copytree(resources, dest / resources.name)
    shutil.copy2(repo / "resources/ct/logs.cnf", dest)
    # The network process looks for it beside the program (NetworkSessionCurl.cpp).
    shutil.copy2(repo / "resources/hsts/preload.bin", dest / "hsts-preload.bin")
    shutil.copytree(repo / "resources/content-blocker", dest / "content-blocker")
    licenses = dest / "Licenses"
    licenses.mkdir()
    shutil.copy2(app / "summit-rclone.exe.notices.txt", licenses / "SummitSync.txt")
    source = root / "webkit/Source"
    shutil.copy2(root / "zip/prefix/LICENSE", licenses / "libzip.txt")
    shutil.copy2(repo / "LICENSE", licenses / "Summit.txt")
    shutil.copy2(repo / "vendor/nanosvg/LICENSE.txt", licenses / "NanoSVG.txt")
    shutil.copy2(repo / "vendor/nlohmann/LICENSE.MIT", licenses / "JSON.txt")
    # Scripts built into Summit.exe (windows/Data.rc.in).
    shutil.copy2(repo / "resources/reader/LICENSE-Readability", licenses / "Readability.txt")
    shutil.copy2(repo / "resources/reader/LICENSE-DOMPurify", licenses / "DOMPurify.txt")
    shutil.copy2(repo / "resources/translation/bergamot/LICENSE", licenses / "Bergamot.txt")
    shutil.copy2(repo / "docs/translation-runtime-notices.txt", licenses / "TranslationRuntime.txt")
    for project in ("JavaScriptCore", "WebCore", "WebKit", "WTF", "bmalloc/mimalloc/mimalloc", "ThirdParty/skia", "ThirdParty/ANGLE", "ThirdParty/pdfjs",
                    "ThirdParty/libwebrtc/Source/third_party/libwebm",
                    "ThirdParty/libwebrtc/Source/third_party/pffft"):
        for pattern in ("LICENSE*", "COPYING*"):
            for notice in (source / project).glob(pattern):
                if notice.is_file():
                    shutil.copy2(notice, licenses / (notice.parent.name + "-" + notice.name))
    # Tor windows (#609): tor.exe and lyrebird.exe (build-tor.sh), which use
    # only Windows' own DLLs, and Tor Browser's built-in bridges.
    tor = root / "tor/out"
    (dest / "Tor").mkdir()
    for name in ("tor.exe", "lyrebird.exe"):
        pe = subprocess.check_output(["llvm-readobj-20", "--file-headers", "--coff-imports", tor / name], text=True)
        if "Format: COFF-x86-64" not in pe:
            raise SystemExit(f"Wrong architecture: {name}")
        for dep in re.findall(r"^  Name: (\S+)", pe, re.M):
            if not dep.lower().startswith(("api-ms-", "ext-ms-")) and dep.lower().rsplit(".", 1)[0] not in system:
                raise SystemExit(f"Unresolved import {dep} in {name}")
        shutil.copy2(tor / name, dest / "Tor")
    shutil.copy2(repo / "android/app/src/main/assets/tor/bridges.json", dest / "Tor")
    for notice in sorted(tor.glob("*-LICENSE.txt")):
        shutil.copy2(notice, licenses / notice.name)
    for notice in sorted((deps / "share").glob("*/copyright")):
        shutil.copy2(notice, licenses / (notice.parent.name + ".txt"))
    if any(item.name.startswith("avcodec-") for item in seen):
        shutil.copy2(root / "media/ffmpeg-9.1/COPYING.LGPLv2.1", licenses / "FFmpeg.txt")
        shutil.copy2(media / "include/ffnvcodec/dynlink_loader.h", licenses / "NVIDIA.txt")
    (dest / "Source.txt").write_text(
        f"Summit for Windows x64\r\nhttps://github.com/airos-works/summit/tree/{commit}\r\n"
        "WebKit sources, patches and build instructions are in engine/ and docs/windows.md.\r\n"
        "This build uses libraries from the FFmpeg project under LGPL 2.1 or later.\r\n"
        "Their source is available with the Windows release at\r\n"
        "https://github.com/airos-works/summit/releases/tag/latest-windows\r\n", encoding="utf-8")
    print(f"Staged {len(seen) - len(alone)} x64 binaries for {commit}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("root", type=pathlib.Path)
    parser.add_argument("destination", type=pathlib.Path)
    parser.add_argument("commit")
    args = parser.parse_args()
    stage(args.root, args.destination, args.commit)
