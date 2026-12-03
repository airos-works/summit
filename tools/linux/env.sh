# Shared settings for Summit's Linux build scripts (sourced, not run).
#
# Everything large lives under SUMMIT_LINUX_ROOT (default /data3/airos/summit-linux):
#   deps/<arch>        libraries built from source for the engine (tools/linux/build-deps.sh)
#   engine/<arch>      the engine as installed in /opt/summit (tools/linux/build-engine.sh)
#   build/engine-<arch> the engine's build directory (tools/linux/build-engine.sh)
#   build/app-<arch>    the interfaces' build directory (tools/linux/build-app.sh)
#   stage/<arch>        /opt/summit as packaged (tools/linux/package.sh)
#   ccache              the compiler cache
#
# The scripts run inside the build container (tools/linux/Dockerfile); run.sh
# starts it with these directories mounted at the same paths.

SUMMIT_REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SUMMIT_LINUX_ROOT="${SUMMIT_LINUX_ROOT:-/data3/airos/summit-linux}"
SUMMIT_ENGINE_SOURCE="${SUMMIT_ENGINE_SOURCE:-$SUMMIT_LINUX_ROOT/webkit-src}"
# At most 16 by default: the build servers run CI's builds too (CI sets its own).
SUMMIT_LINUX_JOBS="${SUMMIT_LINUX_JOBS:-$(( $(nproc) < 16 ? $(nproc) : 16 ))}"
# The build container (tools/linux/Dockerfile): run.sh builds it when no image
# has this tag, so a change to the Dockerfile or make-sysroot.sh needs a new tag.
SUMMIT_LINUX_IMAGE="${SUMMIT_LINUX_IMAGE:-summit-linux-build:2}"
# The build servers' lock for big engine builds (airos-ci takes it for air/OS's
# engines): build-engine.sh waits for it. Empty: no lock.
SUMMIT_BUILD_LOCK="${SUMMIT_BUILD_LOCK-/data2/airos/locks/webkit-build.lock}"
# Where Summit is installed on users' systems; the engine finds its processes
# and injected bundle by these compiled-in paths.
SUMMIT_PREFIX=/opt/summit

summit_in_container() {
    [ -f /.dockerenv ] || [ -n "${SUMMIT_LINUX_CONTAINER:-}" ]
}

summit_linux_arch() {
    case "$1" in
        x86_64|amd64) SUMMIT_ARCH=x86_64; SUMMIT_TRIPLE=x86_64-linux-gnu; SUMMIT_DEB_ARCH=amd64 ;;
        arm64|aarch64) SUMMIT_ARCH=arm64; SUMMIT_TRIPLE=aarch64-linux-gnu; SUMMIT_DEB_ARCH=arm64 ;;
        *) echo "unknown architecture $1 (x86_64 or arm64)" >&2; return 2 ;;
    esac
    # Inside the container every architecture's libraries sit where they are
    # installed on users' systems, x86_64's at / and arm64's in its sysroot
    # (run.sh mounts $SUMMIT_LINUX_ROOT/deps/<arch> and engine/<arch> there):
    #   /opt/summit-deps  libraries built from source (build-deps.sh)
    #   /opt/summit       the engine (build-engine.sh), as packaged
    # so pkg-config files and CMake find them the same way for both.
    SUMMIT_SYSROOT=
    [ "$SUMMIT_ARCH" = arm64 ] && SUMMIT_SYSROOT=/opt/sysroot-arm64
    SUMMIT_DEPS_PREFIX=/opt/summit-deps
    SUMMIT_DEPS="$SUMMIT_SYSROOT$SUMMIT_DEPS_PREFIX"   # where the files are
    SUMMIT_ENGINE_INSTALL="$SUMMIT_SYSROOT$SUMMIT_PREFIX"
    SUMMIT_ENGINE_BUILD="${SUMMIT_ENGINE_BUILD_DIR:-$SUMMIT_LINUX_ROOT/build/engine-$SUMMIT_ARCH}"
    SUMMIT_APP_BUILD="${SUMMIT_APP_BUILD_DIR:-$SUMMIT_LINUX_ROOT/build/app-$SUMMIT_ARCH}"
    SUMMIT_STAGE="$SUMMIT_LINUX_ROOT/stage/$SUMMIT_ARCH"
    SUMMIT_TOOLCHAIN="$SUMMIT_REPO/tools/linux/toolchain-$SUMMIT_ARCH.cmake"
    # pkg-config sees only the target's libraries, ours first; arm64's paths
    # get the sysroot put in front (PKG_CONFIG_SYSROOT_DIR).
    export PKG_CONFIG_LIBDIR="$SUMMIT_SYSROOT/usr/lib/$SUMMIT_TRIPLE/pkgconfig:$SUMMIT_SYSROOT/usr/share/pkgconfig"
    export PKG_CONFIG_PATH="$SUMMIT_ENGINE_INSTALL/lib/pkgconfig:$SUMMIT_DEPS/lib/pkgconfig"
    if [ -n "$SUMMIT_SYSROOT" ]; then
        export PKG_CONFIG_SYSROOT_DIR="$SUMMIT_SYSROOT"
    else
        unset PKG_CONFIG_SYSROOT_DIR
    fi
    export CCACHE_DIR="${CCACHE_DIR:-$SUMMIT_LINUX_ROOT/ccache}" CCACHE_MAXSIZE="${CCACHE_MAXSIZE:-80G}"
    # Clang for both: the same compiler as the Android engine (NDK r29, Clang 21).
    if [ "$SUMMIT_ARCH" = arm64 ]; then
        SUMMIT_CC="clang --target=aarch64-linux-gnu --sysroot=$SUMMIT_SYSROOT"
        SUMMIT_CXX="clang++ --target=aarch64-linux-gnu --sysroot=$SUMMIT_SYSROOT"
    else
        SUMMIT_CC=clang
        SUMMIT_CXX=clang++
    fi
}

summit_require_container() {
    summit_in_container || { echo "run this inside the build container: tools/linux/run.sh $0 $*" >&2; exit 2; }
}
