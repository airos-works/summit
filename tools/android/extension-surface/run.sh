#!/bin/bash
# Lists the WebExtension API a probe extension sees at run time on an Android
# device (debug build of Summit installed) and compares it with the IDL the
# engine builds (what air/OS has too: everything but Platform=COCOA).
#
#   tools/android/extension-surface/run.sh mv2|mv3 ENGINE_TREE [SERIAL]
#
# CLEARS THE APP'S DATA on the device (pm clear): use an emulator. The probe
# gets a Chrome identity (a generated manifest key) for mv3, a Gecko one for mv2,
# so its pages and worker carry the store user agents. The install dialog is
# accepted by tapping its Add button (uiautomator).
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
KIND="$1"; TREE="$2"; [ -n "${3:-}" ] && export ANDROID_SERIAL="$3"
P=works.airos.summit
WORK="$(mktemp -d)"; trap 'kill $RECEIVER 2>/dev/null; rm -rf "$WORK"' EXIT
cp "$HERE/probe/bg.js" "$HERE/probe/bg.html" "$WORK/"
python3 - "$HERE/probe/manifest-$KIND.json" "$WORK/manifest.json" "$KIND" <<'PY'
import json, subprocess, sys, base64
m = json.load(open(sys.argv[1]))
if sys.argv[3] == 'mv3':
    key = subprocess.run('openssl genrsa 2048 2>/dev/null | openssl rsa -pubout -outform DER 2>/dev/null', shell=True, capture_output=True).stdout
    m['key'] = base64.b64encode(key).decode()
json.dump(m, open(sys.argv[2], 'w'))
PY
(cd "$WORK" && zip -q probe.zip manifest.json bg.js bg.html)
python3 "$HERE/receive.py" 8769 "$WORK/surface.json" & RECEIVER=$!
adb reverse tcp:8769 tcp:8769 >/dev/null
adb shell pm clear $P >/dev/null
adb push "$WORK/probe.zip" /data/local/tmp/summit-probe.zip >/dev/null
adb shell am start -n $P/.ui.MainActivity >/dev/null; sleep 8; adb shell am force-stop $P
adb shell "run-as $P cp /data/local/tmp/summit-probe.zip files/summit-probe.zip"
adb shell am start -n $P/.ui.MainActivity --es summit.installExtension summit-probe.zip >/dev/null
for _ in $(seq 30); do
    adb shell uiautomator dump /sdcard/summit-ui.xml >/dev/null 2>&1 || true
    bounds="$(adb shell cat /sdcard/summit-ui.xml | grep -oE 'text="Add"[^>]*bounds="\[[0-9]+,[0-9]+\]\[[0-9]+,[0-9]+\]"' | grep -oE '[0-9]+' | tail -4 | tr '\n' ' ')" || true
    [ -n "$bounds" ] && break; sleep 1
done
read -r x1 y1 x2 y2 <<<"$bounds"
adb shell input tap $(( (x1 + x2) / 2 )) $(( (y1 + y2) / 2 ))
for _ in $(seq 60); do [ -s "$WORK/surface.json" ] && break; sleep 1; done
[ -s "$WORK/surface.json" ] || { echo "no result from the probe" >&2; exit 1; }
cp "$WORK/surface.json" "surface-$KIND.json"
python3 "$HERE/compare.py" "surface-$KIND.json" "$TREE"
