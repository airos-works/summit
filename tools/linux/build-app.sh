#!/bin/bash
# Builds Summit's Linux interfaces (linux/: GNOME's summit-gnome and KDE's
# summit-kde, with the shared core and browser) against the engine that
# tools/linux/build-engine.sh installed (/opt/summit in the container).
#
#   tools/linux/run.sh tools/linux/build-app.sh <x86_64|arm64> [--reconfigure] [ninja targets...]
#
# The build is in $SUMMIT_LINUX_ROOT/build/app-<arch>; SUMMIT_VERSION sets
# the version About shows.
set -euo pipefail
. "$(dirname "$0")/env.sh"
summit_require_container "$@"

[ $# -ge 1 ] || { sed -n 2,9p "$0"; exit 2; }
summit_linux_arch "$1"; shift
RECONFIGURE=0
if [ "${1:-}" = "--reconfigure" ]; then RECONFIGURE=1; shift; fi

[ -f "$SUMMIT_ENGINE_INSTALL/lib/pkgconfig/wpe-webkit-2.0.pc" ] ||
    { echo "no engine in $SUMMIT_ENGINE_INSTALL: run tools/linux/build-engine.sh $SUMMIT_ARCH" >&2; exit 1; }

# The hardening flags (env.sh): a build made with others is configured again.
CFLAGS_="$SUMMIT_HARDEN_CFLAGS $SUMMIT_HARDEN_ZERO_CFLAGS $SUMMIT_HARDEN_ARCH_CFLAGS"
LDFLAGS_="-fuse-ld=lld $SUMMIT_HARDEN_LDFLAGS"
FLAGS_STAMP="$SUMMIT_APP_BUILD/.summit-flags"
[ "$(cat "$FLAGS_STAMP" 2>/dev/null)" = "$CFLAGS_ | $LDFLAGS_" ] || RECONFIGURE=1

if [ $RECONFIGURE = 1 ] || [ ! -f "$SUMMIT_APP_BUILD/build.ninja" ]; then
    cmake -G Ninja -S "$SUMMIT_REPO/linux" -B "$SUMMIT_APP_BUILD" \
        -DCMAKE_TOOLCHAIN_FILE="$SUMMIT_TOOLCHAIN" \
        -DCMAKE_BUILD_TYPE=RelWithDebInfo \
        -DCMAKE_C_FLAGS="$CFLAGS_" -DCMAKE_CXX_FLAGS="$CFLAGS_" \
        -DCMAKE_EXE_LINKER_FLAGS="$LDFLAGS_" -DCMAKE_SHARED_LINKER_FLAGS="$LDFLAGS_" -DCMAKE_MODULE_LINKER_FLAGS="$LDFLAGS_" \
        -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
        -DCMAKE_INSTALL_PREFIX="$SUMMIT_PREFIX" \
        -DCMAKE_PREFIX_PATH="$SUMMIT_DEPS_PREFIX" \
        -DOPENSSL_ROOT_DIR="$SUMMIT_DEPS_PREFIX" \
        -DSUMMIT_VERSION="${SUMMIT_VERSION:-0.1.0}"
    echo "$CFLAGS_ | $LDFLAGS_" > "$FLAGS_STAMP"
fi
ninja -C "$SUMMIT_APP_BUILD" -j "$SUMMIT_LINUX_JOBS" "$@"
