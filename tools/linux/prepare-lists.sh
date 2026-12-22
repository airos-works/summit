#!/bin/bash
# Compiles the content blocker's default lists for the packages (#747), with
# the x86_64 build's engine and core:
#
#   tools/linux/run.sh tools/linux/prepare-lists.sh [ARCHIVE.tar.xz]
#
# The lists go to $SUMMIT_LINUX_ROOT/build/prepared-lists, where package.sh
# takes them for both architectures. The archive is for the other platforms'
# packages (tools/fetch-prepared-lists.sh).
set -euo pipefail
. "$(dirname "$0")/env.sh"
summit_require_container "$@"
summit_linux_arch x86_64
LISTS="$SUMMIT_LINUX_ROOT/build/prepared-lists"
rm -rf "$LISTS"
# The libraries built from source are packaged beside the engine later.
LD_LIBRARY_PATH="$SUMMIT_PREFIX/lib:$SUMMIT_DEPS_PREFIX/lib" \
    "$SUMMIT_APP_BUILD/summit-prepare-lists" "$SUMMIT_REPO/resources/content-blocker" "$LISTS"
chmod -R u=rwX,go=rX "$LISTS"
du -sh "$LISTS"
if [ $# -ge 1 ]; then
    # The same bytes from the same lists.
    tar -C "$LISTS" --sort=name --owner=0 --group=0 --numeric-owner --mtime=@0 -cf - settings.json Store | xz -T4 -6 > "$1"
    ls -l "$1"
fi
