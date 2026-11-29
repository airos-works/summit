#!/bin/bash
# WPT on Summit for Android, as tools/interop2026/run.sh runs it on air/OS.
#
#   tools/android/run-wpt.sh WPT_DIR OUT [wpt run arguments: tests, --include-file=LIST ...]
#
# WPT_DIR is a wpt checkout with tools/interop2026/wpt-summit.patch (tools/*)
# and tools/android/wpt-summit-android.patch applied. Needs a debug build of
# the app on the device or emulator (WebDriver: tools/android/summit-webdriver).
# The display is set to 800x600 at 1x for the run (tests expect that viewport),
# and put back after. Results: OUT.json (wptreport) and OUT.log.
set -uo pipefail
KIT=$(cd "$(dirname "$0")" && pwd)
WPT=$(realpath "${1:?wpt checkout}")
OUT=$(realpath -m "${2:?output name}")
shift 2
. "$KIT/env.sh" 2>/dev/null || true
[ -f ~/android/env.sh ] && . ~/android/env.sh
ADB=${ADB:-adb}

# SUMMIT_ANDROID_SERIALS: several devices (tools/android/wpt-emulators.sh),
# one wptrunner process each (summit-webdriver takes a free one); otherwise
# the one device adb picks (ANDROID_SERIAL).
SERIALS=${SUMMIT_ANDROID_SERIALS:-${ANDROID_SERIAL:-}}
on_devices() {
    if [ -z "$SERIALS" ]; then "$ADB" "$@"; return; fi
    for serial in $SERIALS; do "$ADB" -s "$serial" "$@"; done
}
on_devices shell wm size 800x600
on_devices shell wm density 160
# The settings every run gets, as tools/interop2026's summitdriver-shim gives
# air/OS (SUMMIT_TEST_ENV, default classic scroll bars: reftests expect their
# layout space). Debug builds read them from files/summit.env in every process.
# Pages paint on the CPU, as in air/OS's reference runs (QEMU VMs without a
# GPU): the emulator's GPU antialiases an edge one level differently when
# only part of a tile is repainted, which reftests count (range inputs after
# a style change: css-ui/compute-kind-widget, flexitem-stretch-range).
TEST_ENV=${SUMMIT_TEST_ENV-SUMMIT_OVERLAY_SCROLLBARS=0 WEBKIT_SKIA_ENABLE_CPU_RENDERING=1}
on_devices shell "run-as works.airos.summit sh -c 'printf \"%s\\n\" $TEST_ENV > files/summit.env'"
proxy=
# SUMMIT_ANDROID_PROXY=none: devices with hosts entries for wpt's names.
if [ "${SUMMIT_ANDROID_PROXY:-}" != none ]; then
    python3 "$KIT/wpt-proxy.py" --port 8899 > "$OUT.proxy.log" 2>&1 &
    proxy=$!
fi
cleanup() {
    [ -n "$proxy" ] && kill "$proxy" 2>/dev/null
    on_devices shell am force-stop works.airos.summit
    on_devices shell wm size reset
    on_devices shell wm density reset
    on_devices shell "run-as works.airos.summit rm -f files/summit.env"
}
trap cleanup EXIT
PROCESSES=$(echo ${SUMMIT_ANDROID_SERIALS:-x} | wc -w)
# Each summit-webdriver takes its own device of the fleet.
[ -n "${SUMMIT_ANDROID_SERIALS:-}" ] && unset ANDROID_SERIAL

cd "$WPT" || exit 1
# wptserve binds to an address: this host has no hosts entries for
# web-platform.test, and the device reaches it through the proxy anyway.
WPT_SERVER_HOST=127.0.0.1 ./wpt run webkit --webkit-port=summit-android \
    --binary="$KIT/summit-webdriver" --webdriver-binary="$KIT/summit-webdriver" \
    --processes="$PROCESSES" --no-fail-on-unexpected --no-pause-after-test \
    --test-types testharness reftest print-reftest crashtest --enable-webtransport-h3 \
    --log-wptreport="$OUT.json" --log-mach="$OUT.log" --log-mach-level=info \
    "$@"
