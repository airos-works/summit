#!/bin/bash
# GStreamer, OpenH264, libde265 and PipeWire's plugin for the AppImage, with the plugins it carries
# (appimage.sh, GST_PLUGINS). The .deb and .rpm use the system's GStreamer: the
# engine is built against Ubuntu 24.04's and must not find this one, so it is
# installed in a folder of its own, /opt/summit-deps/media, which only this
# script and appimage.sh look in.
#
#   tools/linux/run.sh tools/linux/build-media.sh <x86_64|arm64>
#
# The options follow Ubuntu's package. A plugin added to GST_PLUGINS needs its
# option here; its library's -dev package comes from the Dockerfile.
set -euo pipefail
. "$(dirname "$0")/env.sh"
summit_require_container "$@"
[ $# -eq 1 ] || { sed -n 2,13p "$0"; exit 2; }
summit_linux_arch "$1"

MESON_VERSION=1.9.2   # GStreamer needs 1.4, Ubuntu 24.04 has 1.3
OPENH264_VERSION=2.7.0
LIBDE265_VERSION=1.1.3
GST_VERSION=1.28.10
PIPEWIRE_VERSION=1.6.12
declare -A SHA256=(
    [meson]=3499b59bb23982496e01e57b4103ac2f826f9c3a3f59e507a0a832487fe55e3d
    [openh264]=5178775c8b440073e70920e97d195efff721c0e56d0a78cc82c919e95d54924d
    [libde265]=554228bd17788c99a7e63b37ab5634722190e6e2bf60c1dcb01cef328e133905
    [gstreamer]=041320e1889a998af84084546dbc4028d977727c4b9e247e67b6716dc0e597f8
    [gst-plugins-base]=b8794b37bf24ab961444a32e4584d80718ef46f6172b5894a1cff472703520ab
    [gst-plugins-good]=1d5b4eadb355abebc73007431040802697331f50800b301369dcdbe1435ecd80
    [gst-plugins-bad]=d1f977b31a955f2e4056bf76e4140aedb6514dd4ac6cf827677053b6778b37ae
    [pipewire]=73dd5d5c7e67993d33de0930df5189bd5cb8883d8e3c81ab7866b1370f029eb3
)

SOURCES="$SUMMIT_LINUX_ROOT/sources"
WORK="$SUMMIT_LINUX_ROOT/deps/build-media-$SUMMIT_ARCH"
PREFIX="$SUMMIT_DEPS_PREFIX/media"
MEDIA="$SUMMIT_SYSROOT$PREFIX"
STAMP="$MEDIA/.stamp"
DECODEBIN_PATCH="$SUMMIT_REPO/tools/android/cerbero-recipes/gst-plugins-base-1.0/0001-decodebin-late-errors.patch"
PARSEBIN_PATCH="$SUMMIT_REPO/tools/linux/patches/parsebin-late-errors.patch"
WANT="$(sha256sum < "$0") $(sha256sum < "$DECODEBIN_PATCH") $(sha256sum < "$PARSEBIN_PATCH") | $SUMMIT_HARDEN_CFLAGS $SUMMIT_HARDEN_ZERO_CFLAGS $SUMMIT_HARDEN_ARCH_CFLAGS | $SUMMIT_HARDEN_LDFLAGS"
if [ "$(cat "$STAMP" 2>/dev/null)" = "$WANT" ]; then
    echo "GStreamer $GST_VERSION for $SUMMIT_ARCH is built"
    exit 0
fi
mkdir -p "$SOURCES" "$WORK"
[ -d "$SUMMIT_DEPS" ] || { echo "$SUMMIT_DEPS is not mounted: start this with tools/linux/run.sh" >&2; exit 1; }
rm -rf "$MEDIA"

# Only the system's libraries and these: not the engine's nor build-deps.sh's.
export PKG_CONFIG_PATH="$MEDIA/lib/pkgconfig"
export DESTDIR="$SUMMIT_SYSROOT"
CFLAGS="-O2 $SUMMIT_HARDEN_CFLAGS $SUMMIT_HARDEN_ZERO_CFLAGS $SUMMIT_HARDEN_ARCH_CFLAGS"
LDFLAGS="-fuse-ld=lld $SUMMIT_HARDEN_LDFLAGS"

fetch() { # NAME URL -> path of the archive
    local file="$SOURCES/$1-${2##*/}"
    if [ ! -f "$file" ]; then
        curl -fL --retry 3 -o "$file.part" "$2"
        mv "$file.part" "$file"
    fi
    echo "${SHA256[$1]}  $file" | sha256sum -c --quiet - >&2 || { echo "checksum mismatch: $file" >&2; rm -f "$file"; exit 1; }
    echo "$file"
}
unpack() { # NAME ARCHIVE
    rm -rf "${WORK:?}/$1"; mkdir -p "$WORK/$1"
    tar -xf "$2" -C "$WORK/$1" --strip-components=1
}

unpack meson "$(fetch meson "https://github.com/mesonbuild/meson/releases/download/$MESON_VERSION/meson-$MESON_VERSION.tar.gz")"

list() { # WORDS -> a Meson list
    local word out=
    for word in "$@"; do out+="'$word', "; done
    echo "[${out%, }]"
}
MACHINE="$WORK/machine.ini"
{
    echo "[binaries]"
    echo "c = $(list $SUMMIT_CC)"
    echo "cpp = $(list $SUMMIT_CXX)"
    printf '%s\n' "ar = 'llvm-ar'" "strip = 'llvm-strip'" "pkg-config = 'pkg-config'"
    echo "[built-in options]"
    for language in c cpp; do
        echo "${language}_args = $(list $CFLAGS)"
        echo "${language}_link_args = $(list $LDFLAGS)"
    done
    if [ "$SUMMIT_ARCH" = arm64 ]; then
        printf '%s\n' "[properties]" "sys_root = '$SUMMIT_SYSROOT'" "pkg_config_libdir = '$PKG_CONFIG_LIBDIR'" \
            "[host_machine]" "system = 'linux'" "cpu_family = 'aarch64'" "cpu = 'aarch64'" "endian = 'little'"
    fi
} > "$MACHINE"
FILE=(--native-file "$MACHINE"); [ "$SUMMIT_ARCH" = arm64 ] && FILE=(--cross-file "$MACHINE")

build() { # NAME options...
    local name=$1; shift
    rm -rf "${WORK:?}/$name-build"
    python3 "$WORK/meson/meson.py" setup "$WORK/$name-build" "$WORK/$name" "${FILE[@]}" --prefix "$PREFIX" --libdir lib \
        --buildtype plain --wrap-mode=nofallback "$@"
    ninja -C "$WORK/$name-build" -j "$SUMMIT_LINUX_JOBS" install
}

unpack openh264 "$(fetch openh264 "https://github.com/cisco/openh264/archive/refs/tags/v$OPENH264_VERSION.tar.gz")"
build openh264 -Dtests=disabled --default-library=shared

# Only the HEVC library. The decoder program and its SDL display are optional.
unpack libde265 "$(fetch libde265 "https://github.com/strukturag/libde265/releases/download/v$LIBDE265_VERSION/libde265-$LIBDE265_VERSION.tar.gz")"
rm -rf "${WORK:?}/libde265-build"
cmake -G Ninja -S "$WORK/libde265" -B "$WORK/libde265-build" \
    -DCMAKE_TOOLCHAIN_FILE="$SUMMIT_TOOLCHAIN" -DCMAKE_INSTALL_PREFIX="$PREFIX" -DCMAKE_INSTALL_LIBDIR=lib \
    -DCMAKE_C_FLAGS="$CFLAGS" -DCMAKE_CXX_FLAGS="$CFLAGS" -DCMAKE_SHARED_LINKER_FLAGS="$LDFLAGS" \
    -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=ON -DENABLE_SDL=OFF -DENABLE_DECODER=OFF
ninja -C "$WORK/libde265-build" -j "$SUMMIT_LINUX_JOBS" install

# Everything off that is not named: a library that happens to be installed adds nothing.
gst() { # MODULE options...
    local module=$1; shift
    unpack "$module" "$(fetch "$module" "https://gstreamer.freedesktop.org/src/$module/$module-$GST_VERSION.tar.xz")"
    if [ "$module" = gst-plugins-base ]; then
        # Like Android, keep a demuxer's error during preroll (#1271).
        patch -d "$WORK/$module" -p1 < "$DECODEBIN_PATCH"
        patch -d "$WORK/$module" -p1 < "$PARSEBIN_PATCH"
    fi
    build "$module" -Dauto_features=disabled -Dpackage-origin=https://github.com/airos-works/summit \
        -Dpackage-name="GStreamer $GST_VERSION, built for Summit" "$@"
}
on() { local option; for option in "$@"; do echo "-D$option=enabled"; done; }

gst gstreamer $(on tools)
gst gst-plugins-base $(on orc orc-compiler app audioconvert audiorate audioresample audiotestsrc encoding gio pbtypes playback \
    subparse typefind videoconvertscale videorate videotestsrc volume alsa drm gl ogg opus vorbis x11) \
    -Dgl_api=opengl,gles2 -Dgl_platform=egl,glx -Dgl_winsys=x11,wayland,egl,gbm
gst gst-plugins-good $(on orc orc-compiler asm audiofx audioparsers autodetect deinterlace id3demux interleave isomp4 matroska \
    videocrop videofilter wavparse bz2 flac jpeg mpg123 pulse v4l2 v4l2-gudev vpx)
gst gst-plugins-bad $(on orc orc-compiler gpl autoconvert codecalpha codectimestamper debugutils mpegtsdemux subenc videoparsers \
    drm udev aom dash faad hls openh264 libde265 opus transcode v4l2codecs va voaacenc) -Dhls-crypto=nettle

# PipeWire's plugin (cameras and shared screens) alone. PipeWire's library is
# the system's, as old as Ubuntu 24.04's 1.0.5 or newer: the plugin is built
# against 1.0.5's, and a function that one does not have stops the build here.
# Ubuntu 24.04's own plugin crashes or stops with some cameras.
unpack pipewire "$(fetch pipewire "https://gitlab.freedesktop.org/pipewire/pipewire/-/archive/$PIPEWIRE_VERSION/pipewire-$PIPEWIRE_VERSION.tar.gz")"
mkdir "$WORK/pipewire/plugin"
cp -r "$WORK/pipewire/src/gst" "$WORK/pipewire/spa/include/spa" "$WORK/pipewire/plugin/"
# Without pipewiresink: Summit does not play through it, and it needs more
# functions that 1.0.5 does not have. The list of devices stays: the engine
# takes the cameras from it.
sed -i '/gst_element_register (plugin, "pipewiresink"/,/GST_TYPE_PIPEWIRE_SINK);/d' "$WORK/pipewire/plugin/gst/gstpipewire.c"
! grep -q PIPEWIRE_SINK "$WORK/pipewire/plugin/gst/gstpipewire.c" || { echo "build-media.sh: pipewiresink is still registered" >&2; exit 1; }
sed -i 's/!GST_IS_PIPEWIRE_SINK (element)/TRUE/' "$WORK/pipewire/plugin/gst/gstpipewiredeviceprovider.c"
cat > "$WORK/pipewire/plugin/config.h" <<C
#include <errno.h>
#define PACKAGE "pipewire"
#define PACKAGE_VERSION "$PIPEWIRE_VERSION"
#define HAVE_GSTREAMER_DEVICE_PROVIDER 1
#define HAVE_GSTREAMER_DMA_DRM 1
#define HAVE_GSTREAMER_SHM_ALLOCATOR 1
/* Not in 1.0.5; only pipewiresink's buffers are given back this way. */
#define pw_stream_return_buffer(stream, buffer) (-ENOTSUP)
C
cat > "$WORK/pipewire/plugin/meson.build" <<'M'
project('pipewire-gstreamer', 'c', default_options: ['c_std=gnu11'])
sources = files('gst/gstpipewire.c', 'gst/gstpipewirecore.c', 'gst/gstpipewireclock.c', 'gst/gstpipewireformat.c',
    'gst/gstpipewirepool.c', 'gst/gstpipewiresrc.c', 'gst/gstpipewirestream.c',
    'gst/gstpipewiredeviceprovider.c')
modules = [dependency('libpipewire-0.3'), dependency('gio-unix-2.0'), meson.get_compiler('c').find_library('m')]
foreach name : ['', '-base', '-video', '-audio', '-allocators']
    modules += dependency('gstreamer' + name + '-1.0')
endforeach
shared_library('gstpipewire', sources, include_directories: include_directories('.'), dependencies: modules,
    c_args: ['-D_GNU_SOURCE', '-Werror=implicit-function-declaration'], link_args: '-Wl,--no-undefined',
    install: true, install_dir: get_option('libdir') / 'gstreamer-1.0')
M
cp "$WORK/pipewire/COPYING" "$WORK/pipewire/plugin/"
mv "$WORK/pipewire/plugin" "$WORK/pipewire-plugin"
rm -rf "${WORK:?}/pipewire"
mv "$WORK/pipewire-plugin" "$WORK/pipewire"
build pipewire

# The licences, for the AppImage's notices.
for name in openh264 libde265 pipewire gstreamer gst-plugins-base gst-plugins-good gst-plugins-bad; do
    mkdir -p "$MEDIA/share/licenses/$name"
    for text in COPYING LICENSE; do
        [ ! -f "$WORK/$name/$text" ] || install -m644 "$WORK/$name/$text" "$MEDIA/share/licenses/$name/"
    done
done
printf '%s\n' "GStreamer $GST_VERSION https://gstreamer.freedesktop.org/src/" \
    "OpenH264 $OPENH264_VERSION https://github.com/cisco/openh264/releases/tag/v$OPENH264_VERSION" \
    "libde265 $LIBDE265_VERSION https://github.com/strukturag/libde265/releases/tag/v$LIBDE265_VERSION" \
    "PipeWire $PIPEWIRE_VERSION https://gitlab.freedesktop.org/pipewire/pipewire/-/tree/$PIPEWIRE_VERSION/src/gst" > "$MEDIA/share/licenses/versions.txt"

echo "$WANT" > "$STAMP"
echo "== GStreamer $GST_VERSION built for $SUMMIT_ARCH"
