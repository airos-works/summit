#!/bin/bash
set -euo pipefail
win=$(realpath "$1")
# Under MSYS2 the Windows compiler and linker need C:/ style paths.
if command -v cygpath >/dev/null; then win=$(cygpath -m "$win"); fi
jobs=${2:-12}
# The native Windows build (native-build.ps1) runs this in vcpkg's MSYS2
# with LLVM's unversioned Windows executables. CI keeps the defaults.
suffix=${SUMMIT_LLVM_SUFFIX--20}
export CC=clang$suffix AR=llvm-ar$suffix RANLIB=llvm-ranlib$suffix
# OpenSSL's mingw64 rules produce the Win64 assembly, export definitions
# and response files with GNU make on the host. Clang targets the same CRT
# as WebKit and vcpkg, including the compiler's intrinsic headers.
export CFLAGS="--target=x86_64-pc-windows-msvc -O2 -fms-runtime-lib=dll -D_CRT_SECURE_NO_WARNINGS -D_WIN32_WINNT=0x0A00 -isystem $win/crt/include -isystem $win/sdk/include/ucrt -isystem $win/sdk/include/shared -isystem $win/sdk/include/um -Wno-unused-command-line-argument"
./Configure mingw64 no-tests no-docs no-apps no-module no-autoload-config --prefix=/opt/openssl --libdir=lib --openssldir=/opt/openssl
make -j"$jobs" build_generated
make -j"$jobs" libcrypto-3-x64.dll.args libssl-3-x64.dll.args libcrypto.def libssl.def providers/libdefault.a providers/liblegacy.a providers/libcommon.a
extra=(providers/libdefault.a providers/liblegacy.a providers/libcommon.a)
for lib in crypto ssl; do
    lld-link$suffix /machine:x64 /dll /opt:ref /libpath:"$win/crt/lib/x64" \
        /libpath:"$win/sdk/lib/ucrt/x64" /libpath:"$win/sdk/lib/um/x64" \
        /def:lib$lib.def /out:lib$lib-3-x64.dll /implib:lib$lib.lib @lib$lib-3-x64.dll.args \
        "${extra[@]}" kernel32.lib ws2_32.lib crypt32.lib user32.lib advapi32.lib gdi32.lib bcrypt.lib
    extra=(libcrypto.lib)
done
