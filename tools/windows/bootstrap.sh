#!/bin/bash
# Ubuntu host prerequisites and SDK terms are listed in docs/windows.md.
set -euo pipefail
. "$(dirname "$0")/env.sh"

mkdir -p "$win"
cd "$win"
download() {
    if ! echo "$1  $2" | sha256sum --check --status; then
        curl --proto '=https' -fsSL --retry 4 -o "$2.part" "$3"
        echo "$1  $2.part" | sha256sum -c -
        mv "$2.part" "$2"
    fi
}

if ! test -x xwin; then
    download d870eb4b2f390878af6da1ccd3cf321d22fcb72720984853b4be732ae597fc88 xwin10.tar.gz \
        https://github.com/Jake-Shadle/xwin/releases/download/0.10.0/xwin-0.10.0-x86_64-unknown-linux-musl.tar.gz
    tar -xzf xwin10.tar.gz --strip-components=1 xwin-0.10.0-x86_64-unknown-linux-musl/xwin
fi
sdk=$(sha256sum "$repo/tools/windows/sdk.json" | cut -d' ' -f1)
if [[ ! -e "sdk-$sdk.done" || ! -s sdk/include/um/Windows.h || ! -s crt/include/vector ]]; then
    python3 "$repo/tools/windows/sdk-cache.py"
    ./xwin --accept-license --manifest "$repo/tools/windows/sdk.json" --cache-dir .xwin \
        splat --preserve-ms-arch-notation --include-debug-libs --output .
    touch "sdk-$sdk.done"
fi
builtins=clang_rt.builtins-x86_64.lib
if ! echo "1477e258099a9be4ce1302ff0f111891a215ff1cb1c62e657c47ab36a19b938b  $builtins" | sha256sum -c --status; then
    download 91e29416f4a0c188368f0540a5538efc0d8a9f7134afba7a2160296472ce84eb llvm.tar.xz \
        https://github.com/llvm/llvm-project/releases/download/llvmorg-20.1.0/clang%2Bllvm-20.1.0-x86_64-pc-windows-msvc.tar.xz
    tar -xJf llvm.tar.xz --strip-components=6 clang+llvm-20.1.0-x86_64-pc-windows-msvc/lib/clang/20/lib/windows/"$builtins"
fi
redist=4aaf54db0bfc9435f7c3660e1a00237a4b556042bfeea64bde44c2e0194e6ee5
download "$redist" crt.vsix "https://download.visualstudio.microsoft.com/download/pr/45d3b8dd-bced-4b37-9974-142f748d710c/$redist/Microsoft.VC.14.44.17.14.CRT.Redist.X64.base.vsix"
unzip -joq crt.vsix '*/Microsoft.VC143.CRT/*.dll' -d redist
pin=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["default-registry"]["baseline"])' "$src/vcpkg-configuration.json")
if [[ ! -d "$VCPKG_ROOT/.git" ]]; then
    git clone --no-checkout --filter=blob:none https://github.com/microsoft/vcpkg.git "$VCPKG_ROOT"
fi
if [[ $(git -C "$VCPKG_ROOT" rev-parse HEAD) != "$pin" || ! -x "$VCPKG_ROOT/vcpkg" ]]; then
    git -C "$VCPKG_ROOT" fetch origin "$pin"
    git -C "$VCPKG_ROOT" checkout --detach "$pin"
    "$VCPKG_ROOT/bootstrap-vcpkg.sh" -disableMetrics
fi

cd "$src"
mkdir -p WebKitLibraries
ln -sfn "$win" WebKitLibraries/windows
python3 Tools/Scripts/check-win-cross-build-deps </dev/null
export PATH="$win/bin:$PATH" VCPKG_MAX_CONCURRENCY=14
"$VCPKG_ROOT/vcpkg" install --overlay-ports="$repo/tools/windows/ports" \
    --x-install-root="$root/deps" --triplet="$triplet" --x-feature=web --x-feature=woff2 \
    --x-feature=skia --x-feature=lcms --x-feature=avif --x-feature=jpeg-xl --x-feature=summit-media
