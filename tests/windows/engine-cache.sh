#!/bin/bash
# Exercise the Windows engine cache without compiling WebKit. Only an exact
# no-op may skip the shared lock. Use real Ninja and flock on a temporary tree.
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd -P)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
export SUMMIT_WINDOWS_ROOT="$work/cache" SUMMIT_BUILD_LOCK="$work/test.lock"
if command -v ccache >/dev/null && command -v clang-cl-20 >/dev/null; then
    real_clang=$(command -v clang-cl-20)
    export real_clang
fi
# OptionsWin defaults only affect fresh builds. TouchPageWin.cpp also
# needs WebTouchEvent on builders configured before touch support landed.
cat >"$work/touch.cmake" <<'EOF'
set(ENABLE_TOUCH_EVENTS OFF CACHE BOOL "Pre-touch build")
include("${REPO}/tools/windows/engine-options.cmake")
if (NOT ENABLE_TOUCH_EVENTS)
    message(FATAL_ERROR "Incremental build still has touch events disabled")
endif ()
EOF
cmake -DREPO="$repo" -P "$work/touch.cmake"

export PATH="$work/bin:$PATH"
mkdir -p "$work"/{bin,tools,engine/patches}
cp -r "$repo/tools/windows" "$work/tools/"
cp -r "$repo/engine/windows" "$work/engine/"
touch "$work/engine/sources.lock.json" "$work/engine/patches/test.patch"
cd "$work"

# Use the real compiler when available on the Windows builder. Changing only
# a definition leaves the preprocessed stub unchanged. A stale PCH can then
# silently restore a feature's old value even when both headers are the same size.
cat >bin/compile-fixture <<'EOF'
#!/bin/bash
set -eu
if flock -n "$SUMMIT_BUILD_LOCK" true; then exit 1; fi
[[ $CCACHE_DEPEND == 1 && -n $CCACHE_NAMESPACE ]]
if [[ -n ${real_clang:-} ]]; then
    echo '#include "config.h"' >prefix.h
    echo '#include "prefix.h"' >stub.cpp
    for flag in 0 1 100 0; do
        echo "#define FEATURE $flag" >config.h
        ccache "$real_clang" /nologo -TP -Xclang -fno-pch-timestamp /Ycprefix.h /Fptest.pch \
            /FIprefix.h /showIncludes /Fostub.obj -c -- stub.cpp
        echo "static_assert(FEATURE == $flag, \"stale feature\");" >check.cpp
        "$real_clang" /nologo -TP /Yuprefix.h /Fptest.pch /FIprefix.h /Zs -- check.cpp
    done
fi
echo compile >>../../steps
touch "$@"
EOF

# Stub the version check so the locking tests also run without clang-cl.
printf '#!/bin/bash\necho test-compiler\n' >bin/clang-cl-20
cat >bin/cmake <<'EOF'
#!/bin/bash
set -eu
if [[ $1 == --version ]]; then echo test-cmake; exit; fi
if flock -n "$SUMMIT_BUILD_LOCK" true; then echo "Configured outside lock" >&2; exit 1; fi
echo configure >>steps
mkdir -p "$SUMMIT_WINDOWS_ROOT/engine"
cat >"$SUMMIT_WINDOWS_ROOT/engine/build.ninja" <<'NINJA'
rule compile
    command = compile-fixture $out
build WebKit WebProcess NetworkProcess GPUProcess WebCore_CopyQuirkTable: compile
NINJA
EOF
chmod +x bin/*
build() { tools/windows/build-engine.sh >log 2>&1 || { cat log; exit 1; }; }
build
[[ $(xargs <steps) == 'configure compile' ]]
# An unchanged build must finish even with another port holding the lock.
flock "$SUMMIT_BUILD_LOCK" timeout 10s tools/windows/build-engine.sh >log
grep -q 'Reusing the completed build' log
rm cache/engine/WebKit
build
[[ $(xargs <steps) == 'configure compile configure compile' ]]
echo test >>engine/windows/port.patch
build
[[ $(xargs <steps) == 'configure compile configure compile configure' ]]
echo test >>engine/windows/sync.patch
build
[[ $(xargs <steps) == 'configure compile configure compile configure configure' ]]
echo test >>engine/windows/extensions.patch
build
echo '# New archive reader build' >>tools/windows/build-zip.sh
build
[[ $(xargs <steps) == 'configure compile configure compile configure configure configure configure' ]]
echo '# New engine option' >>tools/windows/engine-options.cmake
build
[[ $(xargs <steps) == 'configure compile configure compile configure configure configure configure configure' ]]
# Link-time optimization and the profile's contents are inputs too (#611).
: >steps
export SUMMIT_WINDOWS_LTO=thin SUMMIT_WINDOWS_PGO="$work/test.profdata"
echo one >test.profdata
build
echo two >test.profdata
build
flock "$SUMMIT_BUILD_LOCK" timeout 10s tools/windows/build-engine.sh >log
grep -q 'Reusing the completed build' log
[[ $(xargs <steps) == 'configure configure' ]]
rm test.profdata
if tools/windows/build-engine.sh >log 2>&1; then echo 'Accepted a missing profile.' >&2; exit 1; fi
echo 'Windows engine cache and lock tests passed.'
