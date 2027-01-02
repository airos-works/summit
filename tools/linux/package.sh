#!/bin/bash
# Makes Summit's Linux packages for one architecture from the engine
# (build-engine.sh) and the interfaces (build-app.sh):
#
#   summit-browser        /opt/summit: the engine and its processes, the libraries
#                         it brings, the launcher (/usr/bin/summit); the desktop
#                         entry, icons, AppStream data, an AppArmor profile (.deb)
#   summit-browser-gnome  the GNOME interface (GTK 4, libadwaita)
#   summit-browser-kde    the KDE interface (Qt 6)
#
# as .deb (Debian 13, Ubuntu 24.04 and later) and .rpm (Fedora 42 and later):
#
#   tools/linux/run.sh tools/linux/package.sh <x86_64|arm64> [output directory]
#
# Libraries: the distribution's own for the desktop, graphics, media and the
# system (SYSTEM_LIBS below: the same sonames on every target, and the ones
# that must match the machine: Mesa, GStreamer with its hardware decoders,
# GTK, Qt); every other library the engine or the interfaces load is copied
# from the build container (Ubuntu 24.04) into /opt/summit/lib. Libraries whose
# sonames differ between distributions are built into the engine instead
# (build-deps.sh). The packages depend on the system libraries by package
# name (.deb, names from the container's dpkg database) or by soname (.rpm).
#
# The version is SUMMIT_VERSION (0.1.0) with the commit's date, as air/OS's
# packages have it (0.1.0.git20261203.0120); SUMMIT_PACKAGE_VERSION overrides.
# Debug information goes to summit-browser-debug-VERSION-ARCH.tar.xz.
set -euo pipefail
. "$(dirname "$0")/env.sh"
summit_require_container "$@"
[ $# -ge 1 ] || { sed -n 2,26p "$0"; exit 2; }
summit_linux_arch "$1"
OUT="$(realpath -m "${2:-$SUMMIT_LINUX_ROOT/packages}")"

case "$SUMMIT_ARCH" in x86_64) RPM_ARCH=x86_64 ;; arm64) RPM_ARCH=aarch64 ;; esac
if [ -n "${SUMMIT_PACKAGE_VERSION:-}" ]; then
    PKG_VERSION="$SUMMIT_PACKAGE_VERSION"
else
    STAMP=$(git -C "$SUMMIT_REPO" log -1 --format=%cd --date=format-local:%Y%m%d.%H%M 2>/dev/null || TZ=UTC date +%Y%m%d.%H%M)
    PKG_VERSION="${SUMMIT_VERSION:-0.1.0}.git$STAMP"
fi
PKG_RELEASE=1
HOMEPAGE=https://summitbrowser.works
MAINTAINER="Summit <https://github.com/airos-works/summit/issues>"

ENGINE_PROCESS="$SUMMIT_ENGINE_INSTALL/libexec/wpe-webkit-2.0/WPEWebProcess"
[ -x "$ENGINE_PROCESS" ] || { echo "no engine in $SUMMIT_ENGINE_INSTALL: run build-engine.sh $SUMMIT_ARCH" >&2; exit 1; }
[ -f "$SUMMIT_APP_BUILD/build.ninja" ] || { echo "no interfaces in $SUMMIT_APP_BUILD: run build-app.sh $SUMMIT_ARCH" >&2; exit 1; }

# Libraries left to the distribution.
SYSTEM_LIBS='^(ld-linux[-a-z0-9_.]*|lib(c|m|dl|pthread|rt|resolv|util|anl|stdc\+\+|gcc_s|atomic)'
SYSTEM_LIBS+='|lib(EGL|GL|GLESv2|GLX|GLdispatch|OpenGL|gbm|drm|vulkan)'
SYSTEM_LIBS+='|lib(X11|X11-xcb|Xext|Xrender|Xi|Xfixes|Xcursor|Xrandr|Xinerama|Xdamage|Xcomposite|Xau|Xdmcp|xcb[-a-z0-9]*|xkbcommon|xkbcommon-x11|xshmfence|wayland-client|wayland-server|wayland-egl|wayland-cursor)'
SYSTEM_LIBS+='|lib(glib|gobject|gio|gmodule|gthread)-2\.0'
SYSTEM_LIBS+='|lib(gtk-4|adwaita-1|pango-1\.0|pangocairo-1\.0|pangoft2-1\.0|cairo|cairo-gobject|gdk_pixbuf-2\.0|graphene-1\.0|harfbuzz|harfbuzz-icu|harfbuzz-subset|fontconfig|freetype|fribidi|pixman-1|epoxy)'
SYSTEM_LIBS+='|libQt6[A-Za-z]*|libgst[a-z0-9]*-1\.0'
SYSTEM_LIBS+='|lib(pulse|pulse-simple|asound|pipewire-0\.3|dbus-1|systemd|udev|seccomp|cap|z|expat|ffi|pcre2-8|mount|blkid|selinux|uuid|lzma|zstd|brotlicommon|brotlidec|brotlienc)'
SYSTEM_LIBS+='|lib(png16|webp|webpdemux|webpmux|sharpyuv|sqlite3|lcms2|tasn1|gnutls|nettle|hogweed|gmp|p11-kit|idn2|unistring|psl|nghttp2|secret-1|gcrypt|gpg-error)'
SYSTEM_LIBS+='|lib(avif|dav1d|aom|hyphen|manette-0\.2|evdev|gudev-1\.0|enchant-2|woff2dec|woff2common|atspi|orc-0\.4|opus|ogg|vorbis|inih|INIReader)'
SYSTEM_LIBS+=')\.so(\.[0-9]+)*$'

# Packages the engine needs beyond its libraries: the sandbox, media
# (GStreamer's elements, hardware decoders through VA-API and V4L2), TLS for libsoup.
DEB_DEPENDS="bubblewrap, xdg-dbus-proxy, glib-networking, ca-certificates, gstreamer1.0-plugins-base, gstreamer1.0-plugins-good, gstreamer1.0-plugins-bad, gstreamer1.0-gl"
# The VA-API drivers (Intel, AMD) are recommended: GStreamer's va elements
# decode nothing without them. eSpeak NG is speechSynthesis's voices (loaded
# at run time: without it pages list none).
DEB_RECOMMENDS="gstreamer1.0-libav, gstreamer1.0-pipewire, va-driver-all, xdg-desktop-portal, fonts-noto-color-emoji, libespeak-ng1"
# Fedora's openh264 plugin comes with a stub library (noopenh264) that decodes
# nothing; openh264 is Cisco's, from a repository Fedora enables. A recommended
# package never replaces an installed stub (Workstation has it): docs/linux.md.
# The VA-API drivers, as va-driver-all for Debian: Mesa's (AMD and others;
# on Fedora 45 mesa-dri-drivers provides mesa-va-drivers) and Intel's
# (Fedora's own build, x86 only: dnf skips a recommended package it lacks).
RPM_REQUIRES="bubblewrap xdg-dbus-proxy glib-networking ca-certificates gstreamer1-plugins-base gstreamer1-plugins-good gstreamer1-plugins-bad-free"
RPM_RECOMMENDS="gstreamer1-plugin-libav gstreamer1-plugin-openh264 openh264 mesa-va-drivers libva-intel-media-driver xdg-desktop-portal google-noto-color-emoji-fonts espeak-ng"
# Minimum versions: what the build container links (Dockerfile).
declare -A DEB_MIN=([libgtk-4-1]=4.14 [libadwaita-1-0]=1.5 [libgstreamer1.0-0]=1.24 [libglib2.0-0t64]=2.80
    [libstdc++6]=14)

STAGE="$SUMMIT_STAGE"
WORK="$SUMMIT_LINUX_ROOT/build/package-$SUMMIT_ARCH"
rm -rf "$STAGE" "$WORK"
mkdir -p "$STAGE"/{common,gnome,kde,debug} "$WORK" "$OUT"
OPT="$STAGE/common/opt/summit"

# ---------------------------------------------------------------- the files

echo "== staging $SUMMIT_ARCH $PKG_VERSION"
mkdir -p "$OPT"
cp -a "$SUMMIT_ENGINE_INSTALL/." "$OPT/"
rm -rf "$OPT/include" "$OPT/lib/pkgconfig" "$OPT/share/gir-1.0" "$OPT/lib/girepository-1.0" "$OPT/share/vala" "$OPT/share/doc"
find "$OPT" \( -name '*.a' -o -name '*.la' \) -delete
# Development links (libWPEWebKit-2.0.so -> .so.1).
find "$OPT/lib" -maxdepth 1 -type l -name '*.so' -delete

DESTDIR="$WORK/app" cmake --install "$SUMMIT_APP_BUILD" >/dev/null
for component in summit-audio audio/libgstsummitaudio.so; do
    path="libexec/wpe-webkit-2.0/$component"
    install -Dm755 "$WORK/app$SUMMIT_PREFIX/$path" "$OPT/$path"
done
for shell in gnome kde; do
    if [ -f "$WORK/app$SUMMIT_PREFIX/bin/summit-$shell" ]; then
        install -Dm755 "$WORK/app$SUMMIT_PREFIX/bin/summit-$shell" "$STAGE/$shell$SUMMIT_PREFIX/bin/summit-$shell"
    fi
done

# The hosts that are only reached over https: the network process reads the list
# beside its own program (SoupNetworkSession.cpp).
install -Dm644 "$SUMMIT_REPO/resources/hsts/preload.bin" "$OPT/libexec/wpe-webkit-2.0/hsts/preload.bin"
install -Dm755 "$SUMMIT_APP_BUILD/summit-rclone" "$OPT/bin/summit-rclone"
install -Dm644 "$SUMMIT_APP_BUILD/summit-rclone.notices.txt" "$OPT/share/doc/summit/summit-rclone-notices.txt"
DATA="$SUMMIT_REPO/linux/data"
install -Dm755 "$DATA/summit" "$OPT/bin/summit"
install -Dm755 "$WORK/app$SUMMIT_PREFIX/bin/summit-cli" "$OPT/bin/summit-cli"
install -Dm755 "$WORK/app$SUMMIT_PREFIX/libexec/summit-open" "$OPT/libexec/summit-open"
install -Dm644 "$SUMMIT_REPO/tools/cli/summit-cli.1" "$STAGE/common/usr/share/man/man1/summit-cli.1"
# The content blocker's compiled lists (prepare-lists.sh, #747). Without them
# a new profile compiles them itself while its first pages load.
PREPARED="$SUMMIT_LINUX_ROOT/build/prepared-lists"
if [ -f "$PREPARED/settings.json" ]; then
    mkdir -p "$OPT/share/summit"
    cp -r "$PREPARED" "$OPT/share/summit/content-blocker"
else
    echo "warning: no compiled lists (tools/linux/prepare-lists.sh)" >&2
fi
mkdir -p "$STAGE/common/usr/bin"
ln -sf "$SUMMIT_PREFIX/bin/summit" "$STAGE/common/usr/bin/summit"
ln -sf "$SUMMIT_PREFIX/bin/summit-cli" "$STAGE/common/usr/bin/summit-cli"
install -Dm644 "$DATA/works.airos.Summit.desktop" "$STAGE/common/usr/share/applications/works.airos.Summit.desktop"
# The question before a locked space shows (#1377).
install -Dm644 "$DATA/works.airos.Summit.policy" "$STAGE/common/usr/share/polkit-1/actions/works.airos.Summit.policy"
install -Dm644 "$DATA/works.airos.Summit.metainfo.xml" "$STAGE/common/usr/share/metainfo/works.airos.Summit.metainfo.xml"
for size in 16 24 32 48 64 128 256 512; do
    dir="$STAGE/common/usr/share/icons/hicolor/${size}x${size}/apps"
    mkdir -p "$dir"
    convert "$SUMMIT_REPO/resources/artwork/launcher.png" -resize "${size}x${size}" -strip "$dir/works.airos.Summit.png"
done
install -Dm644 "$DATA/apparmor-summit" "$STAGE/common/etc/apparmor.d/summit"
# Summit's signed package repository (#481), so a package installed from a
# file updates with the system afterwards, as Chrome's does: apt's source and
# keyring in the .deb, dnf's repository and key in the .rpm.
install -Dm644 "$DATA/summit-browser.sources" "$STAGE/deb-repo/etc/apt/sources.list.d/summit-browser.sources"
install -Dm644 "$DATA/summit-browser.gpg" "$STAGE/deb-repo/usr/share/keyrings/summit-browser.gpg"
install -Dm644 "$DATA/summit-browser.repo" "$STAGE/rpm-repo/etc/yum.repos.d/summit-browser.repo"
install -Dm644 "$DATA/summit-browser.asc" "$STAGE/rpm-repo/etc/pki/rpm-gpg/RPM-GPG-KEY-summit-browser"
install -Dm644 "$SUMMIT_REPO/LICENSE" "$OPT/share/doc/summit/LICENSE"
desktop-file-validate "$STAGE/common/usr/share/applications/works.airos.Summit.desktop" || true
appstreamcli validate --no-net --pedantic "$STAGE/common/usr/share/metainfo/works.airos.Summit.metainfo.xml" >&2 || true

is_elf() { [ -f "$1" ] && [ ! -L "$1" ] && [ "$(head -c 4 "$1" 2>/dev/null | od -An -c | tr -d ' \n')" = '177ELF' ]; }
needed() { readelf -dW "$1" | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p'; }
elves() { # ROOT...: the ELF files under them
    local f
    while IFS= read -r -d '' f; do is_elf "$f" && printf '%s\n' "$f"; done < <(find "$@" -type f -print0)
}

# ---------------------------------------------------------------- libraries

echo "== libraries"
[ -e "$SUMMIT_DEPS/lib/libsoup-3.0.so.0" ] || { echo "Rebuild deps for local network access" >&2; exit 1; }
SEARCH=("$SUMMIT_DEPS/lib" "$SUMMIT_SYSROOT/usr/lib/$SUMMIT_TRIPLE" "$SUMMIT_SYSROOT/usr/lib")
declare -A SEEN
FROM_SYSTEM=()
mapfile -t QUEUE < <(elves "$STAGE/common" "$STAGE/gnome" "$STAGE/kde")
for f in "${QUEUE[@]}"; do SEEN[$(basename "$f")]=1; done
BUNDLED=()
i=0
while [ $i -lt ${#QUEUE[@]} ]; do
    f="${QUEUE[$i]}"; i=$((i + 1))
    for lib in $(needed "$f"); do
        [ -n "${SEEN[$lib]:-}" ] && continue
        SEEN[$lib]=1
        [[ $lib =~ $SYSTEM_LIBS ]] && continue
        [ -e "$OPT/lib/$lib" ] && continue
        found=
        for dir in "${SEARCH[@]}"; do
            if [ -e "$dir/$lib" ]; then found="$dir/$lib"; break; fi
        done
        [ -n "$found" ] || { echo "$lib (needed by ${f#$STAGE/}) is neither a system library nor found to ship" >&2; exit 1; }
        cp -L "$found" "$OPT/lib/$lib"
        chmod 644 "$OPT/lib/$lib"
        patchelf --set-rpath '$ORIGIN' "$OPT/lib/$lib"
        BUNDLED+=("$lib")
        [[ $found == "$SUMMIT_DEPS/lib/"* ]] || FROM_SYSTEM+=("$lib")
        QUEUE+=("$OPT/lib/$lib")
    done
done
echo "shipped: ${BUNDLED[*]:-none}"
"$SUMMIT_REPO/tools/linux/check-bundled.py" "$OPT/lib"
# The engine gives all its programs the path that is right in libexec/wpe-webkit-2.0.
patchelf --set-rpath '$ORIGIN/../lib' "$OPT/bin/WPEWebDriver"

# The system libraries each package needs.
system_needs() { # ROOT
    local f lib
    for f in $(elves "$1"); do
        for lib in $(needed "$f"); do
            [[ $lib =~ $SYSTEM_LIBS ]] && echo "$lib"
        done
    done | sort -u
}
glibc_needs() { # ROOT: the newest glibc symbol version used
    local f
    for f in $(elves "$1"); do readelf -VW "$f"; done | grep -o 'GLIBC_2\.[0-9]*' | sort -uV | tail -1 | sed 's/GLIBC_//'
}

# The modes users' systems get. A tree shared by a group (CI's) has folders
# that are group-writable and carry the set-group-ID bit, which every folder
# made in it inherits and cp -a keeps (/opt/summit is the engine's install
# folder): dpkg-deb refuses a control folder with that bit. The leading zeros
# make chmod clear it; folders made below (the debug tree, the package roots)
# no longer inherit it.
find "$STAGE" "$WORK" \( -type d -exec chmod 00755 {} + \) -o \( -type f -perm /022 -exec chmod go-w {} + \)

# ---------------------------------------------------------------- debug information

echo "== debug information"
while IFS= read -r f; do
    rel="${f#$STAGE/*/}"
    if readelf -SW "$f" | grep -q '\.debug_info'; then
        mkdir -p "$STAGE/debug/$(dirname "$rel")"
        llvm-objcopy --only-keep-debug "$f" "$STAGE/debug/$rel.debug"
        llvm-strip --strip-debug --strip-unneeded "$f"
        llvm-objcopy --add-gnu-debuglink="$STAGE/debug/$rel.debug" "$f"
    else
        llvm-strip --strip-unneeded "$f"
    fi
done < <(elves "$STAGE/common" "$STAGE/gnome" "$STAGE/kde")
tar -C "$STAGE/debug" -cJf "$OUT/summit-browser-debug-$PKG_VERSION-$SUMMIT_ARCH.tar.xz" .

# ---------------------------------------------------------------- hardening

# env.sh's hardening, checked on what is packaged (#458): every binary built
# here (the engine, the interfaces, the libraries built from source) has full
# RELRO and a stack that is not executable, and the engine and the interfaces
# use the stack protector and FORTIFY's checked functions. Libraries copied
# from the build system's distribution are as their distribution built them.
echo "== hardening"
hardening_ok=1
while IFS= read -r f; do
    name=$(basename "$f")
    case " ${FROM_SYSTEM[*]:-} " in *" $name "*) continue ;; esac
    headers=$(readelf -lW "$f") dynamic=$(readelf -dW "$f")
    problems=()
    grep -q GNU_RELRO <<<"$headers" || problems+=("no RELRO")
    grep -q BIND_NOW <<<"$dynamic" || problems+=("no BIND_NOW")
    grep GNU_STACK <<<"$headers" | grep -q RWE && problems+=("executable stack")
    case "$name" in
        libWPEWebKit-*.so*|summit-gnome|summit-kde)
            symbols=$(readelf --dyn-syms -W "$f")
            grep -q __stack_chk_fail <<<"$symbols" || problems+=("no stack protector")
            grep -q -E ' __[a-z0-9_]+_chk(@|$)' <<<"$symbols" || problems+=("no FORTIFY")
            ;;
    esac
    if [ ${#problems[@]} -gt 0 ]; then
        echo "${f#$STAGE/*/}: ${problems[*]}" >&2
        hardening_ok=0
    fi
done < <(elves "$STAGE/common" "$STAGE/gnome" "$STAGE/kde")
[ $hardening_ok = 1 ] || { echo "packaged binaries lack env.sh's hardening (above)" >&2; exit 1; }

# ---------------------------------------------------------------- .deb

deb_package_of() { # SONAME -> Debian package name (from the container's dpkg database)
    case "$1" in ld-linux*) echo libc6; return ;; esac
    local path owner
    for path in "/usr/lib/x86_64-linux-gnu/$1" "/lib/x86_64-linux-gnu/$1" "/usr/lib/$1"; do
        owner=$(dpkg -S "$path" 2>/dev/null | head -1 | cut -d: -f1) || true
        [ -n "$owner" ] && { echo "$owner"; return; }
    done
    echo "warning: no Debian package has $1" >&2
}
deb_depends() { # ROOT
    local lib pkg glibc
    declare -A pkgs=()
    for lib in $(system_needs "$1"); do
        pkg=$(deb_package_of "$lib")
        [ -n "$pkg" ] && pkgs[$pkg]=1
    done
    glibc=$(glibc_needs "$1")
    local out=() dep
    for pkg in $(printf '%s\n' "${!pkgs[@]}" | sort); do
        if [ "$pkg" = libc6 ] && [ -n "$glibc" ]; then
            dep="libc6 (>= $glibc)"
        elif [ -n "${DEB_MIN[$pkg]:-}" ]; then
            dep="$pkg (>= ${DEB_MIN[$pkg]})"
        else
            dep="$pkg"
        fi
        # Ubuntu 24.04 (where this is built) named some libraries for the
        # 64-bit time_t transition (libqt6gui6t64); Debian 13 kept or went
        # back to the plain names for many: either one does.
        case "$pkg" in *t64) dep="$dep | ${dep/t64/}" ;; esac
        out+=("$dep")
    done
    local IFS=,
    echo "${out[*]}" | sed 's/,/, /g'
}
deb_build() { # NAME ROOT DEPENDS RECOMMENDS DESCRIPTION...
    local name=$1 root=$2 depends=$3 recommends=$4; shift 4
    local dir="$WORK/deb-$name"
    rm -rf "$dir"; mkdir -p "$dir/DEBIAN"
    cp -a "$root/." "$dir/"
    if [ "$name" = summit-browser ]; then cp -a "$STAGE/deb-repo/." "$dir/"; fi
    {
        echo "Package: $name"
        echo "Version: $PKG_VERSION-$PKG_RELEASE"
        echo "Architecture: $SUMMIT_DEB_ARCH"
        echo "Maintainer: $MAINTAINER"
        echo "Installed-Size: $(du -sk --exclude=DEBIAN "$dir" | cut -f1)"
        echo "Depends: $depends"
        [ -n "$recommends" ] && echo "Recommends: $recommends"
        # Tor windows (#556) run the distribution's tor: suggested, not
        # recommended, since its package starts a system tor daemon.
        [ "$name" = summit-browser ] && echo "Suggests: tor, obfs4proxy | lyrebird"
        echo "Section: web"
        echo "Priority: optional"
        echo "Homepage: $HOMEPAGE"
        echo "Description: $1"
        shift
        local line
        for line in "$@"; do echo " $line"; done
    } > "$dir/DEBIAN/control"
    if [ -d "$dir/etc" ]; then
        (cd "$dir" && find etc -type f | sed 's|^|/|') > "$dir/DEBIAN/conffiles"
    fi
    if [ -f "$dir/etc/apparmor.d/summit" ]; then
        cat > "$dir/DEBIAN/postinst" <<'EOF'
#!/bin/sh
set -e
# Load the profile that lets Summit's sandbox make user namespaces (Ubuntu).
if [ "$1" = configure ] && command -v apparmor_parser >/dev/null 2>&1 && [ -d /sys/kernel/security/apparmor ]; then
    apparmor_parser -r -T -W /etc/apparmor.d/summit || true
fi
EOF
        cat > "$dir/DEBIAN/prerm" <<'EOF'
#!/bin/sh
set -e
if [ "$1" = remove ] && command -v apparmor_parser >/dev/null 2>&1 && [ -d /sys/kernel/security/apparmor ]; then
    apparmor_parser -R /etc/apparmor.d/summit 2>/dev/null || true
fi
EOF
        chmod 755 "$dir/DEBIAN/postinst" "$dir/DEBIAN/prerm"
    fi
    dpkg-deb --root-owner-group -Zxz --build "$dir" "$OUT/${name}_${PKG_VERSION}-${PKG_RELEASE}_$SUMMIT_DEB_ARCH.deb" >/dev/null
    echo "$OUT/${name}_${PKG_VERSION}-${PKG_RELEASE}_$SUMMIT_DEB_ARCH.deb"
}

echo "== .deb"
SAME="summit-browser (= $PKG_VERSION-$PKG_RELEASE)"
deb_build summit-browser "$STAGE/common" "$(deb_depends "$STAGE/common"), $DEB_DEPENDS" "$DEB_RECOMMENDS" \
    "Fast, private web browser (engine)" \
    "Summit is a web browser built on WebKit, with extensions, tracker and ad" \
    "blocking, private windows, and hardware-accelerated graphics and video." \
    "." "This package has the engine; install summit-browser-gnome or" "summit-browser-kde for the interface."
if [ -d "$STAGE/gnome$SUMMIT_PREFIX" ]; then
    deb_build summit-browser-gnome "$STAGE/gnome" "$SAME, $(deb_depends "$STAGE/gnome")" "" \
        "Fast, private web browser (GNOME interface)" \
        "Summit's interface for GNOME and other GTK desktops (GTK 4, libadwaita)."
fi
if [ -d "$STAGE/kde$SUMMIT_PREFIX" ]; then
    deb_build summit-browser-kde "$STAGE/kde" "$SAME, $(deb_depends "$STAGE/kde"), qt6-wayland" "" \
        "Fast, private web browser (KDE interface)" \
        "Summit's interface for KDE Plasma and other Qt desktops (Qt 6)."
fi

# ---------------------------------------------------------------- .rpm

rpm_requires() { # ROOT
    local lib glibc
    for lib in $(system_needs "$1"); do echo "Requires: $lib()(64bit)"; done
    glibc=$(glibc_needs "$1")
    [ -n "$glibc" ] && echo "Requires: libc.so.6(GLIBC_$glibc)(64bit)"
}
rpm_files() { # ROOT: the package's files, and the directories it owns (under /opt/summit)
    (cd "$1" && find . -mindepth 1 \( -type f -o -type l \) | sed 's|^\.||' | grep -v '^/etc/apparmor.d/' | sed 's/^/"/; s/$/"/'
     cd "$1" && find ".$SUMMIT_PREFIX" -mindepth 1 -type d 2>/dev/null | sed 's|^\.|%dir "|; s/$/"/') || true
}

echo "== .rpm"
RPM_TOP="$WORK/rpm"
mkdir -p "$RPM_TOP"/{SPECS,RPMS,BUILD,BUILDROOT}
rpm_files "$STAGE/common" > "$WORK/common.files"
echo "%dir \"$SUMMIT_PREFIX\"" >> "$WORK/common.files"
rpm_files "$STAGE/gnome" > "$WORK/gnome.files"
rpm_files "$STAGE/kde" > "$WORK/kde.files"
{
    cat <<EOF
%global debug_package %{nil}
%global __os_install_post %{nil}
%global _build_id_links none
%global _binary_payload w6.xzdio
Name: summit-browser
Version: $PKG_VERSION
Release: $PKG_RELEASE
Summary: Fast, private web browser (engine)
License: MIT
URL: $HOMEPAGE
AutoReqProv: no
$(rpm_requires "$STAGE/common")
$(for r in $RPM_REQUIRES; do echo "Requires: $r"; done)
$(for r in $RPM_RECOMMENDS; do echo "Recommends: $r"; done)
Suggests: tor

%description
Summit is a web browser built on WebKit, with extensions, tracker and ad
blocking, private windows, and hardware-accelerated graphics and video.
This package has the engine; install summit-browser-gnome or
summit-browser-kde for the interface.

%install
cp -a "$STAGE/common/." %{buildroot}/
rm -rf %{buildroot}/etc/apparmor.d
cp -a "$STAGE/rpm-repo/." %{buildroot}/
EOF
    [ -s "$WORK/gnome.files" ] && echo "cp -a \"$STAGE/gnome/.\" %{buildroot}/"
    [ -s "$WORK/kde.files" ] && echo "cp -a \"$STAGE/kde/.\" %{buildroot}/"
    cat <<EOF

%files -f $WORK/common.files
%defattr(-,root,root,-)
%config(noreplace) /etc/yum.repos.d/summit-browser.repo
/etc/pki/rpm-gpg/RPM-GPG-KEY-summit-browser
EOF
    if [ -s "$WORK/gnome.files" ]; then
        cat <<EOF

%package gnome
Summary: Fast, private web browser (GNOME interface)
AutoReqProv: no
Requires: summit-browser = %{version}-%{release}
$(rpm_requires "$STAGE/gnome")

%description gnome
Summit's interface for GNOME and other GTK desktops (GTK 4, libadwaita).

%files gnome -f $WORK/gnome.files
%defattr(-,root,root,-)
EOF
    fi
    if [ -s "$WORK/kde.files" ]; then
        cat <<EOF

%package kde
Summary: Fast, private web browser (KDE interface)
AutoReqProv: no
Requires: summit-browser = %{version}-%{release}
Requires: qt6-qtwayland
$(rpm_requires "$STAGE/kde")

%description kde
Summit's interface for KDE Plasma and other Qt desktops (Qt 6).

%files kde -f $WORK/kde.files
%defattr(-,root,root,-)
EOF
    fi
} > "$RPM_TOP/SPECS/summit-browser.spec"
# The KDE and GNOME directories own no /opt/summit/bin themselves: the engine package does.
sed -i '/^%dir "\/opt\/summit\/bin"$/d' "$WORK/gnome.files" "$WORK/kde.files"
rpmbuild -bb --quiet --target "$RPM_ARCH-linux" --define "_topdir $RPM_TOP" \
    --define "_rpmdir $OUT" --define "_build_name_fmt %%{NAME}-%%{VERSION}-%%{RELEASE}.%%{ARCH}.rpm" \
    "$RPM_TOP/SPECS/summit-browser.spec"
ls -1 "$OUT"/*"$PKG_VERSION"*"$RPM_ARCH".rpm

echo "== packages for $SUMMIT_ARCH in $OUT"
