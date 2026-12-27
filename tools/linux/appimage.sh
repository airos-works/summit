#!/bin/bash
# Makes Summit's AppImage for one architecture, for Linux systems that
# Summit's .deb and .rpm packages do not cover (Arch, openSUSE, and others):
# one file with the engine and both interfaces (opt/summit/bin/summit starts
# the one made for the desktop), started where it is.
#
#   tools/linux/run.sh tools/linux/appimage.sh <x86_64|arm64> [output directory]
#
# Run after tools/linux/package.sh, whose staged tree ($SUMMIT_STAGE: the
# engine, the interfaces, the libraries Summit ships, stripped) it starts from.
# The libraries the packages take from Debian, Ubuntu or Fedora come with it,
# from Ubuntu 24.04, the build container's system (RUNTIME_PACKAGES, unpacked
# for the architecture under $SUMMIT_LINUX_ROOT/appimage): GTK 4 and
# libadwaita, Qt 6 with its Wayland and X11 plugins, GStreamer with the
# plugins Summit plays and records media with (GST_PLUGINS), bubblewrap and
# xdg-dbus-proxy for the sandbox when the system has none.
#
# Left to the system (HOST_LIBS): glibc and libstdc++ (as new as Ubuntu
# 24.04's: glibc 2.39, GCC 14), the graphics drivers' libraries (Mesa's and
# NVIDIA's GL, EGL, GBM, DRM, Vulkan, VA-API), the X11 and Wayland client
# libraries, GLib (2.80 or later, with the system's GIO modules), fontconfig,
# FreeType and HarfBuzz, D-Bus, PulseAudio's, ALSA's and PipeWire's client
# libraries and GnuTLS: libraries that must match the system's drivers,
# servers and configuration, or that the system's own modules loaded beside
# Summit's link too. Not the small libraries a system may lack, without
# other versions loaded beside them (X11's extension libraries,
# libwayland-egl and -cursor, Brotli's), nor libxkbcommon: libxkbcommon-x11,
# which a system may lack, reads its private structures, so the two are of
# one version (the KDE interface crashed on X11 with a newer one).
#
# Carried for a system without its own only (COMPAT_LIBS, in
# lib/compat/SONAME, which AppRun puts on LD_LIBRARY_PATH when the system
# lacks SONAME): Nettle (Debian 13's GnuTLS needs its own Nettle 3.10, Arch
# has Nettle 4, libnettle.so.9, and no .so.8) and libglvnd's libOpenGL
# (Debian packages it apart from its GL).
#
# The engine finds its processes where the AppImage is mounted
# (WTF::relocatedInstallPath).
#
# Output: Summit-VERSION-ARCH.AppImage (ARCH: x86_64, aarch64) and its
# .zsync, for AppImageUpdate with the update information embedded
# (gh-releases-zsync, the rolling latest-linux release).
set -euo pipefail
. "$(dirname "$0")/env.sh"
summit_require_container "$@"
[ $# -ge 1 ] || { sed -n 2,33p "$0"; exit 2; }
summit_linux_arch "$1"
OUT="$(realpath -m "${2:-$SUMMIT_LINUX_ROOT/packages}")"
case "$SUMMIT_ARCH" in x86_64) APPIMAGE_ARCH=x86_64 ;; arm64) APPIMAGE_ARCH=aarch64 ;; esac

# The version, as package.sh makes it.
if [ -n "${SUMMIT_PACKAGE_VERSION:-}" ]; then
    PKG_VERSION="$SUMMIT_PACKAGE_VERSION"
else
    STAMP=$(git -C "$SUMMIT_REPO" log -1 --format=%cd --date=format-local:%Y%m%d.%H%M 2>/dev/null || TZ=UTC date +%Y%m%d.%H%M)
    PKG_VERSION="${SUMMIT_VERSION:-0.1.0}.git$STAMP"
fi
GITHUB_REPO="${GITHUB_REPOSITORY:-airos-works/summit}"
NAME="Summit-$PKG_VERSION-$APPIMAGE_ARCH.AppImage"
UPDATE_INFO="gh-releases-zsync|${GITHUB_REPO%%/*}|${GITHUB_REPO##*/}|latest-linux|Summit-*-$APPIMAGE_ARCH.AppImage.zsync"

STAGE="$SUMMIT_STAGE"
for part in common gnome kde; do
    [ -d "$STAGE/$part$SUMMIT_PREFIX" ] || { echo "nothing staged in $STAGE/$part: run package.sh $SUMMIT_ARCH first" >&2; exit 1; }
done

# The AppImage runtime (type 2, static, mounts with FUSE 3), pinned.
RUNTIME_RELEASE=20251108
declare -A RUNTIME_SHA256=(
    [x86_64]=2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d
    [aarch64]=00cbdfcf917cc6c0ff6d3347d59e0ca1f7f45a6df1a428a0d6d8a78664d87444
)

# Ubuntu 24.04's packages that the AppImage takes files from; with
# everything they depend on, and the packages of the libraries the engine
# and the interfaces link (added below), unpacked into the runtime root.
RUNTIME_PACKAGES=(
    libgtk-4-1 libgtk-4-common libadwaita-1-0 adwaita-icon-theme hicolor-icon-theme
    libqt6core6t64 libqt6gui6t64 libqt6widgets6t64 libqt6opengl6t64 libqt6openglwidgets6t64
    libqt6printsupport6t64 libqt6dbus6t64 libqt6waylandclient6 qt6-wayland qt6-qpa-plugins libqt6svg6
    bubblewrap xdg-dbus-proxy glib-networking librsvg2-common
)
# The tools that make the AppImage, for the build machine (x86_64).
# gdk-pixbuf's loader query writes the loaders' list (the same for both
# architectures) from x86_64's loaders.
# shared-mime-info's database compiler, for the fallback database below.
TOOL_PACKAGES=(squashfs-tools zsync libgdk-pixbuf2.0-bin librsvg2-common shared-mime-info)
# All of Ubuntu's GStreamer plugins, to see which of them is missing here
# (appimage-plugins.py): build-media.sh builds only those that are carried.
[ "$SUMMIT_ARCH" != x86_64 ] || TOOL_PACKAGES+=(gstreamer1.0-tools gstreamer1.0-plugins-base gstreamer1.0-plugins-good
    gstreamer1.0-plugins-bad gstreamer1.0-gl gstreamer1.0-pulseaudio gstreamer1.0-alsa)

# GStreamer's plugins (libgst<name>.so): playback (WebKit's pipelines, MSE,
# Web Audio), the decoders (VA-API and V4L2 hardware, software), capture
# (PipeWire, V4L2) and MediaRecorder's encoders and muxers, the audio
# outputs of Summit's audio helper. MediaRecorder's pipeline itself is
# transcode's uritranscodebin; sound needs audiorate and, in MP4, voaacenc.
# appimage-plugins.py stops the build when one that the engine names is missing.
# No plugin with a large set of libraries of its own Summit does not use
# (GTK 3's, Qt 5's, WebRTC's: Summit has libwebrtc). H.264 and AAC in
# software are OpenH264's and FAAD2's, as Fedora's packages have them:
# gst-libav would bring all of Ubuntu's FFmpeg (libavfilter alone needs
# speech recognition and BLAS). All are built from source
# (build-media.sh: a plugin added here may need its option there).
GST_PLUGINS=(
    coreelements
    app audioconvert audioresample autodetect encoding gio ogg opengl opus pbtypes playback
    typefindfunctions videoconvertscale videorate videotestsrc audiotestsrc volume vorbis alsa
    isomp4 matroska vpx pulseaudio audioparsers id3demux wavparse flac mpg123 deinterlace
    videofilter videocrop interleave audiofx jpeg video4linux2 hls dash
    va videoparsersbad codecalpha codectimestamper debugutilsbad aom mpegtsdemux opusparse
    v4l2codecs autoconvert openh264 de265 faad subenc subparse
    pipewire
    transcode audiorate voaacenc
)
# Qt's plugins (lib/<triple>/qt6/plugins/...).
QT_PLUGINS=(
    platforms/libqwayland-egl.so platforms/libqwayland-generic.so platforms/libqxcb.so
    'wayland-shell-integration/*.so' 'wayland-decoration-client/*.so' 'wayland-graphics-integration-client/*.so'
    'xcbglintegrations/*.so' imageformats/libqsvg.so imageformats/libqgif.so imageformats/libqjpeg.so
    imageformats/libqico.so iconengines/libqsvgicon.so
    platforminputcontexts/libcomposeplatforminputcontextplugin.so
    platforminputcontexts/libibusplatforminputcontextplugin.so
)

# The libraries left to the system (above).
HOST_LIBS='^(ld-linux[-a-z0-9_.]*|lib(c|m|dl|pthread|rt|resolv|util|anl|mvec|nsl|BrokenLocale|thread_db|nss_[a-z0-9_]+)'
HOST_LIBS+='|lib(stdc\+\+|gcc_s)'
HOST_LIBS+='|lib(EGL|GL|GLESv1_CM|GLESv2|GLX|GLdispatch|gbm|drm|drm_[a-z0-9]+|vulkan|va|va-drm|va-x11|va-wayland|vdpau)'
HOST_LIBS+='|lib(X11|X11-xcb|Xau|Xdmcp|xshmfence)'
# libxcb and the extensions Mesa's GLX loads; the others (openSUSE has each
# in a package of its own) come with Summit.
HOST_LIBS+='|libxcb(-(dri2|dri3|glx|present|randr|shm|sync|xfixes))?'
HOST_LIBS+='|lib(wayland-client|wayland-server|ffi|expat|z|zstd|elf|udev)'
HOST_LIBS+='|lib(glib|gobject|gio|gmodule|gthread)-2\.0'
HOST_LIBS+='|lib(fontconfig|freetype|harfbuzz|png16|bz2)'
HOST_LIBS+='|lib(dbus-1|pulse|pulse-simple|pulse-mainloop-glib|pulsecommon-[0-9.]+|asound|pipewire-0\.3|jack)'
HOST_LIBS+='|lib(gnutls|gmp|p11-kit|idn2|unistring|tasn1|gcrypt|gpg-error)'
HOST_LIBS+=')\.so(\.[0-9]+)*$'
COMPAT_LIBS='^lib(nettle\.so\.8|hogweed\.so\.6|OpenGL\.so\.0)$'

APPIMAGE_ROOT="$SUMMIT_LINUX_ROOT/appimage"
RUNTIME_ROOT="$APPIMAGE_ROOT/root-$SUMMIT_ARCH"
TOOLS_ROOT="$APPIMAGE_ROOT/tools-x86_64"
APPDIR="$SUMMIT_LINUX_ROOT/build/appdir-$SUMMIT_ARCH"
mkdir -p "$APPIMAGE_ROOT" "$OUT"

is_elf() { [ -f "$1" ] && [ ! -L "$1" ] && [ "$(head -c 4 "$1" 2>/dev/null | od -An -c | tr -d ' \n')" = '177ELF' ]; }
needed() { readelf -dW "$1" | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p'; }
elves() { # ROOT...: the ELF files under them
    local f
    while IFS= read -r -d '' f; do is_elf "$f" && printf '%s\n' "$f"; done < <(find "$@" -type f -print0)
}

# ---------------------------------------------------------------- Ubuntu's packages

# ubuntu_root DEB_ARCH ROOT PACKAGE...: unpacks PACKAGE... with everything
# they depend on into ROOT (as make-sysroot.sh does, without running package
# scripts). The downloaded packages stay in ROOT.apt for the next run; ROOT
# is unpacked again only when the set of packages changed.
ubuntu_root() {
    local arch=$1 root=$2; shift 2
    local apt="$root.apt" mirror
    case "$arch" in
        amd64) mirror=http://archive.ubuntu.com/ubuntu ;;
        *) mirror=http://ports.ubuntu.com/ubuntu-ports ;;
    esac
    mkdir -p "$apt/etc/apt/sources.list.d" "$apt/etc/apt/preferences.d" "$apt/var/lib/dpkg" \
        "$apt/var/cache/apt/archives/partial" "$apt/var/lib/apt/lists/partial"
    : > "$apt/var/lib/dpkg/status"
    printf '%s\n' 'Types: deb' "URIs: $mirror" 'Suites: noble noble-updates noble-security' \
        'Components: main restricted universe multiverse' "Architectures: $arch" \
        'Signed-By: /usr/share/keyrings/ubuntu-archive-keyring.gpg' > "$apt/etc/apt/sources.list.d/ubuntu.sources"
    # (The image's docker-clean hook still runs, on the image's own cache:
    # what it cannot remove there it says on stderr, filtered out.)
    local APT=(apt-get -q -o "Dir=$apt" -o "Dir::State::status=$apt/var/lib/dpkg/status"
        -o "APT::Architecture=$arch" -o "APT::Architectures=$arch" -o "Dir::Etc::Trusted=/etc/apt/trusted.gpg"
        -o "Dir::Etc::TrustedParts=/etc/apt/trusted.gpg.d" -o Debug::NoLocking=1)
    "${APT[@]}" update 2> >(grep -v "cannot remove '/var/cache/apt" >&2) >/dev/null
    # Only what is to be unpacked stays in the cache: older versions go.
    local list
    # (The archives' names, from the simulation: "Inst NAME (VERSION ... [ARCH])".)
    list=$("${APT[@]}" install -s --no-install-recommends "$@" 2>/dev/null \
        | sed -n 's/^Inst \([^ ]*\) (\([^ ]*\) .*\[\([a-z0-9]*\)\])$/\1_\2_\3.deb/p' | sed 's/:/%3a/' | sort)
    [ -n "$list" ] || { echo "apt resolved no packages for $arch" >&2; exit 1; }
    "${APT[@]}" install -y --download-only --no-install-recommends "$@" 2> >(grep -v "cannot remove '/var/cache/apt" >&2) >/dev/null
    (cd "$apt/var/cache/apt/archives" && for deb in *.deb; do grep -qxF "$deb" <<<"$list" || rm -f "$deb"; done)
    if [ "$(cat "$root/.packages" 2>/dev/null)" != "$list" ]; then
        rm -rf "$root"; mkdir -p "$root"
        while IFS= read -r deb; do dpkg-deb -x "$apt/var/cache/apt/archives/$deb" "$root"; done <<<"$list"
        echo "$list" > "$root/.packages"
        echo "== unpacked $(wc -l <<<"$list") $arch packages into $root ($(du -sh "$root" | cut -f1))"
    fi
}

# The packages of the system libraries the staged binaries link, by the
# container's dpkg database (the same names for both architectures).
echo "== packages for $SUMMIT_ARCH"
declare -A WANT=()
for p in "${RUNTIME_PACKAGES[@]}"; do WANT[$p]=1; done
want_owners() { # ROOT...
    local f lib path owner
    for f in $(elves "$@"); do
        for lib in $(needed "$f"); do
            [[ $lib =~ $HOST_LIBS ]] && continue
            [ -e "$STAGE/common$SUMMIT_PREFIX/lib/$lib" ] || [ -e "$SUMMIT_DEPS/media/lib/$lib" ] && continue
            for path in "/usr/lib/x86_64-linux-gnu/$lib" "/lib/x86_64-linux-gnu/$lib"; do
                owner=$(dpkg -S "$path" 2>/dev/null | head -1 | cut -d: -f1) || true
                if [ -n "$owner" ]; then WANT[$owner]=1; break; fi
            done
        done
    done
}
want_owners "$STAGE/common" "$STAGE/gnome" "$STAGE/kde"
# The same for the GStreamer built from source (build-media.sh).
MEDIA="$SUMMIT_DEPS/media"
[ -f "$MEDIA/.stamp" ] || { echo "no GStreamer in $MEDIA: run build-media.sh $SUMMIT_ARCH first" >&2; exit 1; }
want_owners "$MEDIA/lib"
mapfile -t PACKAGES < <(printf '%s\n' "${!WANT[@]}" | sort)
ubuntu_root "$SUMMIT_DEB_ARCH" "$RUNTIME_ROOT" "${PACKAGES[@]}"
ubuntu_root amd64 "$TOOLS_ROOT" "${TOOL_PACKAGES[@]}"
tool() { # NAME ARGS...: a tool from the tools root
    local name=$1; shift
    LD_LIBRARY_PATH="$TOOLS_ROOT/usr/lib/x86_64-linux-gnu:$TOOLS_ROOT/lib/x86_64-linux-gnu" "$TOOLS_ROOT/usr/bin/$name" "$@"
}
RLIB="$RUNTIME_ROOT/usr/lib/$SUMMIT_TRIPLE"

# ---------------------------------------------------------------- the AppDir

echo "== AppDir for $SUMMIT_ARCH $PKG_VERSION"
rm -rf "$APPDIR"
mkdir -p "$APPDIR"
OPT="$APPDIR$SUMMIT_PREFIX"
mkdir -p "$OPT"
for part in common gnome kde; do
    cp -a "$STAGE/$part$SUMMIT_PREFIX/." "$OPT/"
done
LIBEXEC="$OPT/libexec/wpe-webkit-2.0"

# The sandbox's helpers, for systems without them (the engine prefers the
# system's: WTF::bubblewrapExecutable).
install -m755 "$RUNTIME_ROOT/usr/bin/bwrap" "$LIBEXEC/bwrap"
install -m755 "$RUNTIME_ROOT/usr/bin/xdg-dbus-proxy" "$LIBEXEC/xdg-dbus-proxy"

# GStreamer: the plugins and the scanner, in lib/ (the web processes'
# sandbox sees the engine's lib/ folder).
mkdir -p "$OPT/lib/gstreamer-1.0"
for plugin in "${GST_PLUGINS[@]}"; do
    src="$MEDIA/lib/gstreamer-1.0/libgst$plugin.so"
    [ -f "$src" ] || { echo "no GStreamer plugin $plugin in $(dirname "$src")" >&2; exit 1; }
    install -m644 "$src" "$OPT/lib/gstreamer-1.0/"
done
install -m755 "$MEDIA/libexec/gstreamer-1.0/gst-plugin-scanner" "$OPT/lib/gstreamer-1.0/gst-plugin-scanner"

# Qt's plugins, found through qt.conf beside summit-kde (not QT_PLUGIN_PATH,
# which the system's Qt programs Summit starts would inherit).
for pattern in "${QT_PLUGINS[@]}"; do
    found=0
    for src in "$RLIB"/qt6/plugins/$pattern; do
        [ -f "$src" ] || continue
        rel="${src#$RLIB/qt6/plugins/}"
        install -Dm644 "$src" "$OPT/lib/qt6/plugins/$rel"
        found=1
    done
    [ $found = 1 ] || { echo "Qt plugin $pattern is not in Ubuntu's packages" >&2; exit 1; }
done
printf '%s\n' '[Paths]' 'Prefix=..' 'Plugins=lib/qt6/plugins' > "$OPT/bin/qt.conf"

# GTK's print backends (GTK_PATH: AppRun).
mkdir -p "$OPT/lib/gtk-4.0/4.0.0/printbackends"
install -m644 "$RLIB"/gtk-4.0/4.0.0/printbackends/*.so "$OPT/lib/gtk-4.0/4.0.0/printbackends/"

# gdk-pixbuf's loaders (SVG: GTK draws icons with it). Their list
# (loaders.cache) names each by its absolute path, which AppRun writes in
# where the AppImage is mounted (@LOADERS@).
PIXBUF=lib/gdk-pixbuf-2.0/2.10.0
mkdir -p "$OPT/$PIXBUF/loaders"
install -m644 "$RLIB/gdk-pixbuf-2.0/2.10.0/loaders/"*.so "$OPT/$PIXBUF/loaders/"
TOOL_LOADERS="$TOOLS_ROOT/usr/lib/x86_64-linux-gnu/gdk-pixbuf-2.0/2.10.0/loaders"
(cd "$OPT/$PIXBUF/loaders" && ls *.so) | while read -r loader; do
    [ -f "$TOOL_LOADERS/$loader" ] || { echo "no x86_64 $loader to list" >&2; exit 1; }
done
LD_LIBRARY_PATH="$TOOLS_ROOT/usr/lib/x86_64-linux-gnu" \
    "$TOOLS_ROOT/usr/lib/x86_64-linux-gnu/gdk-pixbuf-2.0/gdk-pixbuf-query-loaders" \
    $(cd "$OPT/$PIXBUF/loaders" && ls *.so | sed "s|^|$TOOL_LOADERS/|") \
    | sed "s|$TOOL_LOADERS|@LOADERS@|; /^#/d" > "$OPT/$PIXBUF/loaders.cache.in"
grep -q '"svg"' "$OPT/$PIXBUF/loaders.cache.in" || { echo "gdk-pixbuf's loader list has no SVG" >&2; exit 1; }

# shared-mime-info's database, last on XDG_DATA_DIRS (AppRun), for a system
# without one: gdk-pixbuf recognizes SVG by GIO's content types.
mkdir -p "$APPDIR/usr/share-fallback/mime/packages"
cp "$TOOLS_ROOT/usr/share/mime/packages/freedesktop.org.xml" "$APPDIR/usr/share-fallback/mime/packages/"
PKGSYSTEM_ENABLE_FSYNC=0 tool update-mime-database "$APPDIR/usr/share-fallback/mime" > /dev/null

# GIO's TLS module, for a system without one (AppRun).
install -Dm644 "$RLIB/gio/modules/libgiognutls.so" "$OPT/lib/gio/modules/libgiognutls.so"

# GTK's settings schemas, the icon themes GTK and libadwaita draw with (on
# XDG_DATA_DIRS: AppRun).
SHARE="$APPDIR/usr/share"
mkdir -p "$SHARE/glib-2.0/schemas" "$SHARE/icons"
cp "$RUNTIME_ROOT"/usr/share/glib-2.0/schemas/org.gtk.gtk4.*.gschema.xml "$SHARE/glib-2.0/schemas/"
glib-compile-schemas "$SHARE/glib-2.0/schemas"
cp -a "$RUNTIME_ROOT/usr/share/icons/hicolor" "$SHARE/icons/"
mkdir -p "$SHARE/icons/Adwaita"
(cd "$RUNTIME_ROOT/usr/share/icons/Adwaita" && cp -a $(ls | grep -v '^cursors$') "$SHARE/icons/Adwaita/")
cp -a "$STAGE/common/usr/share/icons/hicolor/." "$SHARE/icons/hicolor/"
install -Dm644 "$STAGE/common/usr/share/metainfo/works.airos.Summit.metainfo.xml" "$SHARE/metainfo/works.airos.Summit.appdata.xml"

# The libraries everything here links (from the runtime root), as package.sh
# gathers them, in the engine's lib/.
echo "== libraries"
SEARCH=("$MEDIA/lib" "$RLIB" "$RUNTIME_ROOT/lib/$SUMMIT_TRIPLE" "$RLIB/pulseaudio" "$RUNTIME_ROOT/usr/lib")
declare -A SEEN=()
mapfile -t QUEUE < <(elves "$OPT")
for f in "${QUEUE[@]}"; do SEEN[$(basename "$f")]=1; done
BUNDLED=()
i=0
while [ $i -lt ${#QUEUE[@]} ]; do
    f="${QUEUE[$i]}"; i=$((i + 1))
    for lib in $(needed "$f"); do
        [ -n "${SEEN[$lib]:-}" ] && continue
        SEEN[$lib]=1
        [[ $lib =~ $HOST_LIBS ]] && continue
        [ -e "$OPT/lib/$lib" ] && continue
        found=
        for dir in "${SEARCH[@]}"; do
            if [ -e "$dir/$lib" ]; then found="$dir/$lib"; break; fi
        done
        [ -n "$found" ] || { echo "$lib (needed by ${f#$APPDIR/}) is neither a system library nor in Ubuntu's packages" >&2; exit 1; }
        to="$OPT/lib/$lib"
        if [[ $lib =~ $COMPAT_LIBS ]]; then
            mkdir -p "$OPT/lib/compat/$lib"
            to="$OPT/lib/compat/$lib/$lib"
        fi
        cp -L "$found" "$to"
        chmod 644 "$to"
        BUNDLED+=("$lib")
        QUEUE+=("$to")
    done
done
echo "added: ${#BUNDLED[@]} libraries"
"$SUMMIT_REPO/tools/linux/check-bundled.py" "$OPT/lib" "$MEDIA/share/licenses/versions.txt"
# (The plugins are the same for both architectures; gst-inspect runs x86_64's.)
if [ "$SUMMIT_ARCH" = x86_64 ]; then
    TLIB="$TOOLS_ROOT/usr/lib/$SUMMIT_TRIPLE"
    LD_LIBRARY_PATH="$TLIB:$TLIB/pulseaudio:$TLIB/blas:$TLIB/lapack" GST_REGISTRY="$APPIMAGE_ROOT/inspect.registry" \
        GST_PLUGIN_SYSTEM_PATH=/nonexistent "$SUMMIT_REPO/tools/linux/appimage-plugins.py" \
        "$OPT/lib" "$TLIB/gstreamer-1.0" "$TOOLS_ROOT/usr/bin/gst-inspect-1.0"
fi
# (HOST_LIBS, above.)
if [ -e "$OPT/lib/libxkbcommon-x11.so.0" ] && [ ! -e "$OPT/lib/libxkbcommon.so.0" ]; then
    echo "libxkbcommon-x11 is carried without its libxkbcommon: the KDE interface would crash on X11 (#926)" >&2
    exit 1
fi

# Every binary finds the libraries in the engine's lib/ relative to itself
# (the interfaces were linked with /opt/summit/lib).
lib_dir="$OPT/lib"
while IFS= read -r f; do
    rel=$(realpath -m --relative-to="$(dirname "$f")" "$lib_dir")
    want='$ORIGIN'; [ "$rel" = . ] || want="\$ORIGIN/$rel"
    current=$(patchelf --print-rpath "$f" 2>/dev/null || true)
    case ":$current:" in *":$want:"*) continue ;; esac
    if [ -z "$current" ] || [[ $current == /* ]] || [[ $current == *:/* ]]; then
        patchelf --set-rpath "$want" "$f"
    else
        patchelf --set-rpath "$current:$want" "$f"
    fi
done < <(elves "$OPT")

# What came from Ubuntu, for the notices: the packages and their versions,
# whose sources are in Ubuntu's archive, with their licences and notices, and
# the licences those refer to (/usr/share/common-licenses, this image's).
mkdir -p "$OPT/share/doc/summit"
{
    echo "Summit's AppImage carries files from these Ubuntu 24.04 packages ($SUMMIT_DEB_ARCH);"
    echo "their licences are in packages/NAME/copyright here, and their sources in Ubuntu's archive"
    echo "(https://packages.ubuntu.com, apt-get source). Texts that name a file in /usr/share/common-licenses"
    echo "mean the one in common-licenses/ here."
    echo
    for deb in $(cat "$RUNTIME_ROOT/.packages"); do
        echo "$deb" | sed -E 's/^([^_]+)_([^_]+)_.*/\1 \2/; s/%3a/:/'
    done
} > "$OPT/share/doc/summit/appimage-packages.txt"
for name in $(sed 's/_.*//' "$RUNTIME_ROOT/.packages"); do
    [ -f "$RUNTIME_ROOT/usr/share/doc/$name/copyright" ] || { echo "$name has no copyright file" >&2; exit 1; }
    mkdir -p "$OPT/share/doc/summit/packages/$name"
    for text in "$RUNTIME_ROOT/usr/share/doc/$name"/{copyright,NOTICE*}; do
        [ ! -f "$text" ] || install -m644 "$text" "$OPT/share/doc/summit/packages/$name/"
    done
done
# What was built from source (build-media.sh).
mkdir -p "$OPT/share/doc/summit/built"
cp -r "$MEDIA/share/licenses/." "$OPT/share/doc/summit/built/"
mkdir -p "$OPT/share/doc/summit/common-licenses"
cp -L /usr/share/common-licenses/* "$OPT/share/doc/summit/common-licenses/"

# ---------------------------------------------------------------- AppRun, desktop entry, icon

sed -e 's|^Exec=/opt/summit/bin/summit|Exec=summit|' "$STAGE/common/usr/share/applications/works.airos.Summit.desktop" \
    > "$APPDIR/works.airos.Summit.desktop"
echo "X-AppImage-Version=$PKG_VERSION" >> "$APPDIR/works.airos.Summit.desktop"
install -Dm644 "$APPDIR/works.airos.Summit.desktop" "$SHARE/applications/works.airos.Summit.desktop"
cp "$STAGE/common/usr/share/icons/hicolor/256x256/apps/works.airos.Summit.png" "$APPDIR/works.airos.Summit.png"
ln -s works.airos.Summit.png "$APPDIR/.DirIcon"
install -m755 "$SUMMIT_REPO/linux/data/AppRun" "$APPDIR/AppRun"
sed -i "s|@ARCH@|$SUMMIT_ARCH|; s|@TRIPLE@|$SUMMIT_TRIPLE|g; s|@VERSION@|$PKG_VERSION|" "$APPDIR/AppRun"

# The modes users' systems get (package.sh's reason: CI's tree is set-group-ID).
find "$APPDIR" \( -type d -exec chmod 00755 {} + \) -o \( -type f -perm /022 -exec chmod go-w {} + \)

# ---------------------------------------------------------------- the AppImage

echo "== $NAME"
RUNTIME="$APPIMAGE_ROOT/runtime-$APPIMAGE_ARCH-$RUNTIME_RELEASE"
if [ "$(sha256sum "$RUNTIME" 2>/dev/null | cut -d' ' -f1)" != "${RUNTIME_SHA256[$APPIMAGE_ARCH]}" ]; then
    curl -fsSL --retry 3 -o "$RUNTIME.part" \
        "https://github.com/AppImage/type2-runtime/releases/download/$RUNTIME_RELEASE/runtime-$APPIMAGE_ARCH"
    echo "${RUNTIME_SHA256[$APPIMAGE_ARCH]}  $RUNTIME.part" | sha256sum -c --quiet
    mv "$RUNTIME.part" "$RUNTIME"
fi
WORK="$SUMMIT_LINUX_ROOT/build/appimage-$SUMMIT_ARCH"
rm -rf "$WORK"; mkdir -p "$WORK"
cp "$RUNTIME" "$WORK/runtime"
# The update information, in the runtime's .upd_info section.
read -r offset size < <(readelf -SW "$WORK/runtime" \
    | sed -n 's/^ *\[ *[0-9]*\] \.upd_info  *[A-Z_]*  *[0-9a-f]*  *\([0-9a-f]*\)  *\([0-9a-f]*\) .*/\1 \2/p')
[ -n "${offset:-}" ] && [ ${#UPDATE_INFO} -lt $((16#$size)) ] || { echo "the runtime has no room for the update information" >&2; exit 1; }
offset=$((16#$offset))
printf '%s' "$UPDATE_INFO" | dd of="$WORK/runtime" bs=1 seek="$offset" conv=notrunc status=none
# Root-owned files, fixed times (the commit's) for a reproducible image.
EPOCH=$(git -C "$SUMMIT_REPO" log -1 --format=%ct 2>/dev/null || date +%s)
tool mksquashfs "$APPDIR" "$WORK/image.squashfs" -root-owned -noappend -no-xattrs -comp zstd -Xcompression-level 19 \
    -b 1M -processors "$SUMMIT_LINUX_JOBS" -mkfs-time "$EPOCH" -all-time "$EPOCH" -quiet -no-progress
cat "$WORK/runtime" "$WORK/image.squashfs" > "$OUT/$NAME"
chmod 755 "$OUT/$NAME"
(cd "$OUT" && tool zsyncmake -u "$NAME" -o "$NAME.zsync" "$NAME" >/dev/null)
rm -rf "$WORK"
echo "$OUT/$NAME ($(du -h "$OUT/$NAME" | cut -f1); AppDir $(du -sh "$APPDIR" | cut -f1))"
