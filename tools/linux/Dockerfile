# Build environment for Summit on Linux (x86_64 and arm64).
#
# Ubuntu 24.04 is the oldest system Summit for Linux supports: what is built
# here links glibc 2.39, GLib 2.80, GStreamer 1.24, GTK 4.14, libadwaita 1.5
# and Qt 6.4 at most, so it runs on Ubuntu 24.04 and later, Debian 13 and
# Fedora 42 and later. Libraries whose versions or sonames differ between
# those systems (ICU, libxml2, libjpeg, libjxl, libavif, libzip, OpenSSL for
# WebTransport, ...) are built into Summit or shipped with it
# (tools/linux/build-deps.sh, tools/linux/package.sh).
#
# arm64 is cross-compiled: the image has a sysroot of Ubuntu 24.04's arm64
# development packages (/opt/sysroot-arm64, unpacked from ports.ubuntu.com
# without running their scripts: multiarch installs replaced the image's own
# Python with arm64's), and Clang targets both.
#
#   docker build -t summit-linux-build:1 -f tools/linux/Dockerfile tools/linux
FROM ubuntu:24.04

ENV DEBIAN_FRONTEND=noninteractive LANG=C.UTF-8

# Tools that run on the build machine.
RUN apt-get update && apt-get install -y --no-install-recommends \
    build-essential g++-14 cmake meson ninja-build ccache pkgconf perl python3 ruby \
    gperf unifdef bison flex gettext git curl wget ca-certificates xz-utils \
    bzip2 file patchelf rpm dpkg-dev fakeroot gnupg lsb-release \
    libglib2.0-dev-bin wayland-protocols libwayland-bin \
    qt6-base-dev-tools qt6-tools-dev-tools libgtk-4-bin desktop-file-utils \
    appstream imagemagick librsvg2-bin liborc-0.4-dev-bin \
 && rm -rf /var/lib/apt/lists/*

# Clang 21, as the Android engine (NDK r29) builds the same tree.
RUN curl -fsSL https://apt.llvm.org/llvm-snapshot.gpg.key | gpg --dearmor -o /usr/share/keyrings/llvm.gpg \
 && echo 'deb [signed-by=/usr/share/keyrings/llvm.gpg] http://apt.llvm.org/noble/ llvm-toolchain-noble-21 main' \
    > /etc/apt/sources.list.d/llvm.list \
 && apt-get update && apt-get install -y --no-install-recommends \
    clang-21 lld-21 llvm-21 llvm-21-dev libclang-rt-21-dev \
 && rm -rf /var/lib/apt/lists/*

# What the engine and the two interfaces link, for both architectures; the last
# two lines are for the AppImage's GStreamer (build-media.sh).
ARG LIBS="libc6-dev libstdc++-14-dev libgcc-14-dev \
    libglib2.0-dev libsoup-3.0-dev libnghttp2-dev libpsl-dev glib-networking \
    libgstreamer1.0-dev libgstreamer-plugins-base1.0-dev libgstreamer-plugins-bad1.0-dev \
    libharfbuzz-dev libfreetype-dev libfontconfig-dev libxml2-dev libxslt1-dev \
    libsqlite3-dev libpng-dev libjpeg-dev libwebp-dev libavif-dev \
    libwoff-dev liblcms2-dev libbrotli-dev libzstd-dev zlib1g-dev libbz2-dev liblzma-dev \
    libepoxy-dev libgbm-dev libdrm-dev libegl-dev libgles-dev libgl-dev \
    libwayland-dev libxkbcommon-dev libinput-dev libudev-dev \
    libseccomp-dev libgcrypt20-dev libtasn1-6-dev libatspi2.0-dev libsystemd-dev \
    libmanette-0.2-dev libhyphen-dev libenchant-2-dev libcurl4-openssl-dev \
    libgtk-4-dev libadwaita-1-dev qt6-base-dev qt6-base-private-dev \
    liborc-0.4-dev libogg-dev libvorbis-dev libopus-dev libflac-dev libmpg123-dev libvpx-dev \
    libaom-dev libfaad-dev libvo-aacenc-dev libpulse-dev libasound2-dev libva-dev libgudev-1.0-dev nettle-dev libpipewire-0.3-dev"
RUN apt-get update \
 && apt-get install -y --no-install-recommends $LIBS \
 && rm -rf /var/lib/apt/lists/*

# The arm64 sysroot: apt resolves the same packages for arm64 in a root of its
# own, and the packages are unpacked into it. Absolute symbolic links are made
# relative so that they resolve inside the sysroot.
COPY make-sysroot.sh /usr/local/bin/make-sysroot.sh
# A native arm64 training host uses its own libraries (tools/pgo/linux.sh).
RUN if [ "$(dpkg --print-architecture)" = amd64 ]; then /usr/local/bin/make-sysroot.sh arm64 /opt/sysroot-arm64 $LIBS; fi

# The engine's configure runs bubblewrap (its sandbox) to check its version;
# libwebrtc's x86 assembly (libvpx, dav1d) needs nasm.
RUN apt-get update && apt-get install -y --no-install-recommends bubblewrap xdg-dbus-proxy nasm \
 && rm -rf /var/lib/apt/lists/*

RUN for t in clang clang++ ld.lld llvm-ar llvm-ranlib llvm-nm llvm-strip llvm-objcopy llvm-profdata llvm-symbolizer; do \
        ln -sf /usr/bin/$t-21 /usr/local/bin/$t; done

# The CI runner's user (ghrunner) and developers run the container with their
# own uid; a writable HOME for ccache and git.
ENV HOME=/tmp/home
RUN mkdir -m 1777 /tmp/home

# An X server without a screen: tools/linux/start-test.sh starts KDE's
# interface on it. Last, so that the layers above stay as they are.
RUN apt-get update && apt-get install -y --no-install-recommends xvfb \
 && rm -rf /var/lib/apt/lists/*
