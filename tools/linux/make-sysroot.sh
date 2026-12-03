#!/bin/bash
# make-sysroot.sh ARCH DIR PACKAGES...: unpacks Ubuntu 24.04's PACKAGES for
# ARCH (and everything they depend on) into DIR, for cross-compiling with
# --sysroot=DIR. No package scripts run, so no emulator is needed.
set -euo pipefail
ARCH=$1 ROOT=$2; shift 2
APTROOT=$(mktemp -d)
mkdir -p "$APTROOT/etc/apt/sources.list.d" "$APTROOT/etc/apt/preferences.d" "$APTROOT/var/lib/dpkg" \
    "$APTROOT/var/cache/apt/archives/partial" "$APTROOT/var/lib/apt/lists/partial" "$ROOT"
touch "$APTROOT/var/lib/dpkg/status"
printf '%s\n' 'Types: deb' 'URIs: http://ports.ubuntu.com/ubuntu-ports' \
    'Suites: noble noble-updates noble-security' 'Components: main restricted universe multiverse' \
    "Architectures: $ARCH" 'Signed-By: /usr/share/keyrings/ubuntu-archive-keyring.gpg' \
    > "$APTROOT/etc/apt/sources.list.d/ports.sources"
APT=(apt-get -o "Dir=$APTROOT" -o "Dir::State::status=$APTROOT/var/lib/dpkg/status"
    -o "APT::Architecture=$ARCH" -o "APT::Architectures=$ARCH" -o "Dir::Etc::Trusted=/etc/apt/trusted.gpg"
    -o "Dir::Etc::TrustedParts=/etc/apt/trusted.gpg.d" -o Debug::NoLocking=1)
"${APT[@]}" update
"${APT[@]}" install -y --download-only --no-install-recommends "$@"
for deb in "$APTROOT"/var/cache/apt/archives/*.deb; do
    dpkg-deb -x "$deb" "$ROOT"
done
# Absolute links (/usr/lib/aarch64-linux-gnu/libfoo.so -> /lib/...) point into
# the build machine; make them relative to their place in the sysroot.
find "$ROOT" -type l | while read -r link; do
    target=$(readlink "$link")
    case "$target" in
        /*) ln -sfn "$(realpath -m --relative-to="$(dirname "$link")" "$ROOT$target")" "$link" ;;
    esac
done
# Ubuntu's merged /usr (/lib is usr/lib) in the sysroot too: the few packages
# that still ship files in /lib (libc.so's linker script names
# /lib/aarch64-linux-gnu/libc.so.6) have them moved under usr.
for d in lib bin sbin; do
    if [ -d "$ROOT/$d" ] && [ ! -L "$ROOT/$d" ]; then
        mkdir -p "$ROOT/usr/$d"
        cp -a "$ROOT/$d/." "$ROOT/usr/$d/"
        rm -rf "${ROOT:?}/$d"
    fi
    [ -e "$ROOT/$d" ] || ln -s "usr/$d" "$ROOT/$d"
done
# Clang finds GCC's C++ headers as lib/gcc/<triple>/<version>/../../../../include,
# through that lib link. Ninja shortens the ".." without following the link, so
# its dependency records name <sysroot>/include/...: without this link those
# headers are missing to it and every object is rebuilt on every run.
[ -e "$ROOT/include" ] || ln -s usr/include "$ROOT/include"
rm -rf "$APTROOT"
echo "sysroot for $ARCH in $ROOT: $(du -sh "$ROOT" | cut -f1)"
