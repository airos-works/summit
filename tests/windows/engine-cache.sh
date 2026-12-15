#!/bin/bash
# Exercise the Windows engine cache without compiling WebKit. Only an exact
# no-op may skip the shared lock. Use real Ninja and flock on a temporary tree.
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd -P)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
export SUMMIT_WINDOWS_ROOT="$work/cache" SUMMIT_BUILD_LOCK="$work/test.lock"
export PATH="$work/bin:$PATH"
mkdir -p "$work"/{bin,tools,engine/patches}
cp -r "$repo/tools/windows" "$work/tools/"
cp -r "$repo/engine/windows" "$work/engine/"
touch "$work/engine/sources.lock.json" "$work/engine/patches/test.patch"
cd "$work"

# The only toolchain command used for the cache key.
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
    command = bash -c 'if flock -n "$$SUMMIT_BUILD_LOCK" true; then exit 1; fi; echo compile >>../../steps; touch $out'
build WebKit WebProcess NetworkProcess GPUProcess: compile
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
echo 'Windows engine cache and lock tests passed.'
