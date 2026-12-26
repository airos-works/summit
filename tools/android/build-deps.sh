#!/bin/bash
# Cross-builds the engine's dependencies for Android with cerbero (Igalia's
# wpe-android-cerbero fork, which knows how to build GLib, libsoup, GStreamer
# with the androidmedia hardware codecs, ICU, HarfBuzz and the rest for the NDK).
#
#   tools/android/build-deps.sh <arm64|x86_64>
#
# The first run clones cerbero into $SUMMIT_ANDROID_ROOT, bootstraps it (its
# own NDK and build tools) and takes a couple of hours; later runs only build
# what changed. The engine itself is built by tools/android/build-engine.sh.
set -euo pipefail
. "$(dirname "$0")/env.sh"

[ $# -eq 1 ] || { sed -n 2,10p "$0"; exit 2; }
summit_android_arch "$1"

# The cerbero revision Summit is tested with (wpe-android-cerbero main, 2026-11-27).
CERBERO_URL=https://github.com/Igalia/wpe-android-cerbero.git
CERBERO_REV=ded357926f4168241f49b5f7731df87cda543b04

# cerbero commits each extracted source and applies recipe patches with git am,
# which needs an identity.
export GIT_AUTHOR_NAME=cerbero GIT_AUTHOR_EMAIL=cerbero@localhost
export GIT_COMMITTER_NAME=cerbero GIT_COMMITTER_EMAIL=cerbero@localhost

mkdir -p "$SUMMIT_ANDROID_ROOT"
if [ ! -e "$SUMMIT_CERBERO_DIR/.git" ]; then
    git clone --no-checkout "$CERBERO_URL" "$SUMMIT_CERBERO_DIR"
    git -C "$SUMMIT_CERBERO_DIR" checkout -q --detach "$CERBERO_REV"
fi
# Persistent runners reuse this tree with Summit's recipes overlaid. Check
# the base before copying anything and leave a mismatched tree untouched.
if [ "$(git -C "$SUMMIT_CERBERO_DIR" rev-parse HEAD)" != "$CERBERO_REV" ]; then
    echo "Expected Cerbero $CERBERO_REV in $SUMMIT_CERBERO_DIR. Check out that commit or set SUMMIT_CERBERO_DIR to a fresh directory." >&2
    exit 1
fi
if [ ! -f "$SUMMIT_CERBERO_CONFIG" ]; then
    cat > "$SUMMIT_CERBERO_CONFIG" <<CBC
# Summit Android: keep every cerbero file under SUMMIT_ANDROID_ROOT.
home_dir = '$SUMMIT_CERBERO_HOME'
local_sources = '$SUMMIT_ANDROID_ROOT/cerbero-sources'
num_of_cpus = $SUMMIT_ANDROID_JOBS
CBC
fi

# Cerbero caches completed recipes even when the toolchain flags change.
# Rebuild once per change, including on persistent CI workers (#458).
config="$(dirname "$0")/cerbero-hardening.config"
cp "$config" "$SUMMIT_CERBERO_DIR/config/android_$SUMMIT_ARCH.config"
stamp="$SUMMIT_DIST/.summit-android-flags"
build_options=()
if ! cmp -s "$config" "$stamp"; then
    build_options+=(--force)
fi

# Summit's own recipes (libraries the engine needs that cerbero does not build,
# and cerbero's recipes with Summit's patches), with their patch directories.
cp "$(dirname "$0")"/cerbero-recipes/*.recipe "$SUMMIT_CERBERO_DIR/recipes/"
for patches in "$(dirname "$0")"/cerbero-recipes/*/; do
    cp -r "$patches" "$SUMMIT_CERBERO_DIR/recipes/"
done

if [ ! -d "$SUMMIT_CERBERO_HOME/build-tools/bin" ] || [ ! -d "$SUMMIT_CERBERO_HOME/android-ndk-29" ]; then
    summit_cerbero bootstrap --system=no -j "$SUMMIT_ANDROID_JOBS"
fi

# What the engine links (cerbero's wpewebkit recipe deps, less OpenXR, which
# Summit does not enable) plus curl for the network process, libzip for
# WebExtension archives, and libavif, lcms2 and woff2 (with brotli) for AVIF
# images, colour management and WOFF2 web fonts (as air/OS has them).
summit_cerbero build "${build_options[@]}" -j "$SUMMIT_ANDROID_JOBS" \
    icu freetype expat gettext gstreamer-1.0 gst-plugins-base-1.0 gst-plugins-good-1.0 gst-plugins-bad-1.0 \
    harfbuzz libepoxy libjpeg-turbo libpng libsoup libxslt libwebp openssl xkbcommon \
    curl nghttp2 nghttp3 ngtcp2 sqlite3 libzip libavif lcms2 brotli woff2

cp "$config" "$stamp"

# The engine uses MediaCodec's codecs, which need Summit's last patch of this
# plugin (recipes/gst-plugins-bad-1.0). Cerbero rebuilds a recipe when one of
# its patches changes; make sure that it did. check-hardening.py looks for the
# same text in the finished packages.
plugin="$SUMMIT_DIST/lib/gstreamer-1.0/libgstandroidmedia.so"
if ! grep -qaF "gst_gl_display_egl_set_foreign" "$plugin" || ! grep -qaF "color-standard" "$plugin"; then
    echo "$plugin was built without Summit's patches (#811)" >&2
    exit 1
fi
