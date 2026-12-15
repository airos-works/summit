# Shared by the Windows cross build scripts. Keep paths stable across checkouts
# of the GitHub Actions workspace so Ninja can reuse the engine.
repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd -P)
root=${SUMMIT_WINDOWS_ROOT:-/data3/airos/summit-windows-ci}
mkdir -p "$root"
root=$(realpath "$root")
win=$root/windows
src=$root/webkit
out=$root/engine
triplet=x64-windows-webkit
deps=$root/deps/$triplet
jobs=${SUMMIT_WINDOWS_JOBS:-26}
export VCPKG_ROOT=$win/vcpkg VCPKG_DISABLE_METRICS=1
export PKG_CONFIG_LIBDIR=$deps/lib/pkgconfig PKG_CONFIG_PATH=''
export CCACHE_DIR=$root/ccache CCACHE_MAXSIZE=60G
unset CPATH C_INCLUDE_PATH CPLUS_INCLUDE_PATH LIBRARY_PATH LDFLAGS CFLAGS CXXFLAGS CPPFLAGS
