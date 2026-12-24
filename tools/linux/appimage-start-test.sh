#!/bin/bash
# Starts both interfaces of an x86_64 AppImage on X11 in a system newer than
# the one it is made from (start-test.sh in Dockerfile.start's image, without
# a network), so that a library which has to match the system's, or must not
# come from it, shows before anybody has the file (#926):
#
#   tools/linux/appimage-start-test.sh Summit-VERSION-x86_64.AppImage
#
# Runs on a machine with Docker. The image is built on first use; a change to
# Dockerfile.start needs a new tag here.
set -euo pipefail
[ $# = 1 ] && [ -f "$1" ] || { echo "usage: $0 Summit-VERSION-x86_64.AppImage" >&2; exit 2; }
HERE="$(cd "$(dirname "$0")" && pwd)"
APPIMAGE="$(realpath "$1")"
IMAGE="${SUMMIT_LINUX_START_IMAGE:-summit-linux-start:1}"
docker image inspect "$IMAGE" >/dev/null 2>&1 || docker build -t "$IMAGE" -f "$HERE/Dockerfile.start" "$HERE"
exec docker run --rm --init --network none --memory 8g --label "works.airos.summit.user=$(id -un)" --user "$(id -u):$(id -g)" \
    -v "$HERE:/summit-tools:ro" -v "$APPIMAGE:/Summit.AppImage:ro" --name "summit-start-$$" \
    "$IMAGE" bash /summit-tools/start-test.sh /Summit.AppImage
