#!/bin/bash
# Runs a command in Summit's Linux build container (tools/linux/Dockerfile),
# as the calling user, with the repository, SUMMIT_LINUX_ROOT and the engine
# source mounted at the paths they have here.
#
#   tools/linux/run.sh tools/linux/build-engine.sh x86_64
#   tools/linux/run.sh bash            # a shell in the container
#
# The image is built on first use. SUMMIT_* variables pass through.
# SUMMIT_LINUX_MEMORY (for example 48g) limits the container's memory, with no
# swap: on a shared build server a build that outgrows it is killed instead of
# driving the machine into swap until it hangs.
set -euo pipefail
. "$(dirname "$0")/env.sh"

if ! docker image inspect "$SUMMIT_LINUX_IMAGE" >/dev/null 2>&1; then
    docker build -t "$SUMMIT_LINUX_IMAGE" -f "$SUMMIT_REPO/tools/linux/Dockerfile" "$SUMMIT_REPO/tools/linux"
fi

mkdir -p "$SUMMIT_LINUX_ROOT"/{deps,engine}/{x86_64,arm64}
MOUNTS=(-v "$SUMMIT_REPO:$SUMMIT_REPO" -v "$SUMMIT_LINUX_ROOT:$SUMMIT_LINUX_ROOT"
    # Each architecture's libraries and engine where they are installed
    # (env.sh): x86_64's at /opt, arm64's in its sysroot.
    -v "$SUMMIT_LINUX_ROOT/deps/x86_64:/opt/summit-deps"
    -v "$SUMMIT_LINUX_ROOT/engine/x86_64:/opt/summit"
    -v "$SUMMIT_LINUX_ROOT/deps/arm64:/opt/sysroot-arm64/opt/summit-deps"
    -v "$SUMMIT_LINUX_ROOT/engine/arm64:/opt/sysroot-arm64/opt/summit")
# The engine source may live outside SUMMIT_LINUX_ROOT (CI prepares its own).
SRC="$(realpath -m "$SUMMIT_ENGINE_SOURCE")"
case "$SRC/" in "$SUMMIT_LINUX_ROOT"/*) ;; *) [ -d "$SRC" ] && MOUNTS+=(-v "$SRC:$SRC") ;; esac
# The build servers' lock directory (env.sh SUMMIT_BUILD_LOCK).
LOCKDIR="$(dirname "${SUMMIT_BUILD_LOCK:-/nonexistent/lock}")"
[ -n "$SUMMIT_BUILD_LOCK" ] && [ -d "$LOCKDIR" ] && MOUNTS+=(-v "$LOCKDIR:$LOCKDIR")
# /data3 is a symbolic link on some hosts: mount the target too.
for p in "$SUMMIT_LINUX_ROOT" "$SUMMIT_REPO" "$SRC"; do
    r="$(realpath -m "$p")"
    [ "$r" = "$p" ] || MOUNTS+=(-v "$r:$r")
done

ENVS=()
while IFS='=' read -r name _; do
    case "$name" in SUMMIT_*|CCACHE_*) ENVS+=(-e "$name") ;; esac
done < <(env)

TTY=()
[ -t 0 ] && [ -t 1 ] && TTY=(-it)
LIMITS=()
[ -n "${SUMMIT_LINUX_MEMORY:-}" ] && LIMITS=(--memory "$SUMMIT_LINUX_MEMORY" --memory-swap "$SUMMIT_LINUX_MEMORY")
# SUMMIT_LINUX_NETWORK=none: a container without a network (start-test.sh).
[ -n "${SUMMIT_LINUX_NETWORK:-}" ] && LIMITS+=(--network "$SUMMIT_LINUX_NETWORK")
GROUPS_=()
for g in $(id -G); do GROUPS_+=(--group-add "$g"); done
# The label names who started the container, so a person's own builds can be
# found and stopped (docker ps --filter label=works.airos.summit.user=NAME).
exec docker run --rm "${TTY[@]}" "${LIMITS[@]}" --label "works.airos.summit.user=$(id -un)" --init --user "$(id -u):$(id -g)" "${GROUPS_[@]}" \
    -e SUMMIT_LINUX_CONTAINER=1 "${ENVS[@]}" "${MOUNTS[@]}" -w "$PWD" \
    --name "summit-linux-$$" "$SUMMIT_LINUX_IMAGE" "$@"
