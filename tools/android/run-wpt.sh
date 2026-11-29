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
# A window over the test activity takes its focus, and pages then have no
# focus (document.hasFocus(), :focus, Tab navigation and focus-reset tests
# fail): Android's "Viewing full screen" confirmation, shown when the activity
# hides the system bars until someone taps "Got it", and error dialogs (a
# fresh emulator's "System UI isn't responding"). Confirm the first for every
# app, close the second and keep new ones from showing.
close_error_dialogs() {
    local serial=$1 bounds
    "$ADB" -s "$serial" shell settings put secure immersive_mode_confirmations confirmed
    "$ADB" -s "$serial" shell settings put global hide_error_dialogs 1
    "$ADB" -s "$serial" shell dumpsys window | grep -q "mCurrentFocus=.*Not Responding" || return 0
    "$ADB" -s "$serial" shell uiautomator dump /data/local/tmp/ui.xml > /dev/null 2>&1
    bounds=$("$ADB" -s "$serial" shell cat /data/local/tmp/ui.xml | grep -o 'text="Close app"[^>]*bounds="[^"]*"' | grep -o '\[[0-9]*,[0-9]*\]\[[0-9]*,[0-9]*\]' | tr '[],' '   ')
    # shellcheck disable=SC2086
    [ -n "$bounds" ] && set -- $bounds && "$ADB" -s "$serial" shell input tap $(( ($1 + $3) / 2 )) $(( ($2 + $4) / 2 ))
    return 0
}
for serial in ${SERIALS:-$("$ADB" get-serialno)}; do close_error_dialogs "$serial"; done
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
# A phone or tablet reaches this host's proxy through adb reverse: 10.0.2.2 (the
# default) is only the emulator's alias for its host.
if [ -z "${SUMMIT_ANDROID_PROXY:-}" ]; then
    for serial in ${SERIALS:-$("$ADB" get-serialno)}; do
        case "$serial" in emulator-*) ;; *) export SUMMIT_ANDROID_PROXY=127.0.0.1:8899 ;; esac
    done
    [ -n "${SUMMIT_ANDROID_PROXY:-}" ] && on_devices reverse tcp:8899 tcp:8899 > /dev/null
fi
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
# A phone answers WebDriver over (often wireless) adb, ~150 ms a command:
# tests that ask for many computed roles or labels (html-aam/names: 128) ran
# out of their 10 s half-way on the OPPO. Phones get 3x the time, unless the
# arguments say otherwise (SUMMIT_ANDROID_TIMEOUT_MULTIPLIER).
MULTIPLIER=()
case " $* " in *" --timeout-multiplier"*) ;; *)
    for serial in ${SERIALS:-$("$ADB" get-serialno)}; do
        case "$serial" in emulator-*) ;; *) MULTIPLIER=(--timeout-multiplier="${SUMMIT_ANDROID_TIMEOUT_MULTIPLIER:-3}") ;; esac
    done ;;
esac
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
    "${MULTIPLIER[@]}" "$@"
