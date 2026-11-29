#!/bin/bash
# Emulators for WPT (Interop) runs, as air/OS's VM fleet: each with hosts
# entries for wpt's names (so no proxy: HTTP/2 tests work) and the debug app.
#
#   tools/android/wpt-emulators.sh start N [APK]   boot api36_wpt1..N (ports 5556, 5558, ...)
#   tools/android/wpt-emulators.sh stop             shut them down
#   tools/android/wpt-emulators.sh serials          their serials, for SUMMIT_ANDROID_SERIALS
#
# Then: SUMMIT_ANDROID_SERIALS="$(tools/android/wpt-emulators.sh serials)" \
#   SUMMIT_ANDROID_PROXY=none tools/android/run-wpt.sh WPT_DIR OUT --include-file=LIST
#
# WPT_DIR (for ./wpt make-hosts-file) defaults to $SUMMIT_ANDROID_ROOT/wpt-android.
# The AVDs are made from the API 36 Google APIs image (system writable,
# userdebug: adb root). State (PIDs, the hosts file) is in
# $SUMMIT_ANDROID_ROOT/wpt-emulators.
set -uo pipefail
KIT=$(cd "$(dirname "$0")" && pwd)
. "$KIT/env.sh" 2>/dev/null || true
[ -f ~/android/env.sh ] && . ~/android/env.sh
STATE=${SUMMIT_ANDROID_ROOT:-/data3/airos/summit-android}/wpt-emulators
WPT=${WPT_DIR:-${SUMMIT_ANDROID_ROOT:-/data3/airos/summit-android}/wpt-android}
APK_DEFAULT=$KIT/../../android/app/build/outputs/apk/debug/app-x86_64-debug.apk
mkdir -p "$STATE"

serial_of() { echo "emulator-$((5554 + 2 * $1))"; }

booted() {
    local serial=$1
    [ "$(adb -s "$serial" shell getprop sys.boot_completed 2>/dev/null | tr -d '\r')" = 1 ]
}

wait_boot() {
    local serial=$1 deadline=$((SECONDS + 300))
    until booted "$serial"; do
        [ $SECONDS -gt $deadline ] && { echo "$serial did not boot" >&2; return 1; }
        sleep 3
    done
}

start_one() {
    local i=$1 apk=$2 serial avd
    serial=$(serial_of "$i")
    avd=api36_wpt$i
    if ! booted "$serial"; then
        [ -d "$ANDROID_AVD_HOME/$avd.avd" ] || echo no | avdmanager create avd -n "$avd" \
            -k "system-images;android-36;google_apis;x86_64" -d pixel_8 > /dev/null
        nohup emulator -avd "$avd" -port $((5554 + 2 * i)) -writable-system -no-window -no-audio -no-boot-anim \
            -gpu swiftshader_indirect -no-snapshot-save -memory 3072 -cores 4 > "$STATE/$avd.log" 2>&1 &
        echo $! > "$STATE/$avd.pid"
        wait_boot "$serial" || return 1
    fi
    adb -s "$serial" root > /dev/null; sleep 2
    # The first remount turns verity off and needs a reboot.
    if adb -s "$serial" remount 2>&1 | grep -q reboot; then
        adb -s "$serial" reboot; sleep 10; wait_boot "$serial" || return 1
        adb -s "$serial" root > /dev/null; sleep 2; adb -s "$serial" remount > /dev/null
    fi
    if ! adb -s "$serial" shell grep -q web-platform.test /system/etc/hosts; then
        adb -s "$serial" shell cat /system/etc/hosts > "$STATE/hosts.$i"
        cat "$STATE/wpt-hosts" >> "$STATE/hosts.$i"
        adb -s "$serial" push "$STATE/hosts.$i" /system/etc/hosts > /dev/null
    fi
    # No window over the test activity to take its focus: crash and ANR dialogs,
    # and the confirmation shown when an app first hides the system bars.
    adb -s "$serial" shell settings put global hide_error_dialogs 1
    adb -s "$serial" shell settings put secure immersive_mode_confirmations confirmed
    adb -s "$serial" install -r "$apk" > /dev/null && echo "$serial ready"
}

case "${1:-}" in
start)
    n=${2:?count}
    apk=${3:-$APK_DEFAULT}
    # wpt's names, at the host (10.0.2.2 from an emulator).
    (cd "$WPT" && ./wpt make-hosts-file) | sed 's/^127\.0\.0\.1/10.0.2.2/' > "$STATE/wpt-hosts"
    for i in $(seq 1 "$n"); do start_one "$i" "$apk" & done
    wait
    echo "$n" > "$STATE/count"
    ;;
stop)
    for pidfile in "$STATE"/api36_wpt*.pid; do
        [ -f "$pidfile" ] || continue
        i=${pidfile##*api36_wpt}; i=${i%.pid}
        adb -s "$(serial_of "$i")" emu kill > /dev/null 2>&1
        rm -f "$pidfile"
    done
    ;;
serials)
    for i in $(seq 1 "$(cat "$STATE/count" 2>/dev/null || echo 0)"); do
        booted "$(serial_of "$i")" && printf '%s ' "$(serial_of "$i")"
    done
    echo
    ;;
*)
    sed -n 2,17p "$0"; exit 2 ;;
esac
