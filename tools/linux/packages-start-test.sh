#!/bin/bash
# Installs the x86_64 .deb packages in a system newer than the one they are
# built in (Dockerfile.packages, without a network) and runs start-test.sh on
# both interfaces: GTK and Qt are the system's there. GNOME has IBus's input
# method, which the build's image does not: such a one kept the page of a
# closed tab (#972):
#
#   tools/linux/packages-start-test.sh DIRECTORY_WITH_THE_PACKAGES
#
# Runs on a machine with Docker. The image is built on first use; a change to
# Dockerfile.packages needs a new tag here.
set -euo pipefail
[ $# = 1 ] && [ -d "$1" ] || { echo "usage: $0 DIRECTORY_WITH_THE_PACKAGES" >&2; exit 2; }
HERE="$(cd "$(dirname "$0")" && pwd)"
PACKAGES="$(realpath "$1")"
IMAGE="${SUMMIT_LINUX_PACKAGES_IMAGE:-summit-linux-packages:1}"
docker image inspect "$IMAGE" >/dev/null 2>&1 || docker build -t "$IMAGE" -f "$HERE/Dockerfile.packages" "$HERE"
# Root installs; the interfaces run as another user, on X servers of their own.
exec docker run --rm --init --network none --memory 8g --label "works.airos.summit.user=$(id -un)" \
    -v "$HERE:/summit-tools:ro" -v "$PACKAGES:/packages:ro" --name "summit-packages-$$" "$IMAGE" bash -euc '
        dpkg -i /packages/summit-browser*_amd64.deb >/tmp/dpkg.log 2>&1 || { cat /tmp/dpkg.log; exit 1; }
        # With our libraries, not with those that this system happens to have.
        ldd /opt/summit/bin/WPEWebDriver | grep -q " /opt/summit/.*libsoup-3.0" || { echo "WPEWebDriver does not find the libraries of the package"; exit 1; }
        mkdir -p -m 1777 /tmp/.X11-unix
        exec setpriv --reuid 1000 --regid 1000 --clear-groups env HOME=/tmp GTK_IM_MODULE=ibus bash /summit-tools/start-test.sh /opt/summit'
