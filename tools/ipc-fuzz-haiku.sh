#!/bin/sh
# ipc-fuzz-haiku.sh SUMMIT PROFILE [URL] (on air/OS): runs the web-process IPC
# fuzz harness (summit#476, docs/hardening.md) case by case. SUMMIT is a
# Summit binary whose engine was configured with -DSUMMIT_IPC_FUZZ=ON
# (WEBKIT_EXEC_PATH and LIBRARY_PATH set for its engine), PROFILE a folder for
# a scratch profile, URL a page that draws (default https://example.com/).
# Each case starts Summit with SUMMIT_IPC_FUZZ=CASE:SEED, waits for the web
# process to send its messages, and checks that the browser is still running;
# the log of each run is PROFILE-CASE-SEED.log. It also reports whether the
# web process that sent them was ended: bitmap, surface and filter must end
# it (one variant per seed); transport and body (several seeds) may.
SUMMIT=${1:?Summit binary}; PROFILE=${2:?profile folder}; URL=${3:-https://example.com/}
WAIT=${WAIT:-20}
# CASES="CASE:SEED ..." runs only those cases.
failed=0
run() {
	name=$1; seed=$2
	log="$PROFILE-$name-$seed.log"
	rm -rf "$PROFILE"; mkdir -p "$PROFILE"
	SUMMIT_IPC_FUZZ="$name:$seed" "$SUMMIT" --profile "$PROFILE" "$URL" > "$log" 2>&1 &
	pid=$!
	sleep "$WAIT"
	if kill -0 $pid 2>/dev/null; then
		state="browser alive"
	else
		state="BROWSER ENDED"; failed=1
	fi
	sent=$(grep -c "Summit IPC fuzz" "$log")
	last=$(grep "Summit IPC fuzz" "$log" | tail -1 | sed 's/^Summit IPC fuzz \[[0-9]*\]: //')
	web=$(grep -m1 -o "^Summit IPC fuzz \[[0-9]*\]" "$log" | tr -dc 0-9)
	if [ -z "$web" ]; then
		webstate="no web process ran the case"; failed=1
	elif kill -0 "$web" 2>/dev/null; then
		webstate="web process alive"
		case $name in bitmap|surface|filter) webstate="WEB PROCESS NOT ENDED"; failed=1;; esac
	else
		webstate="web process ended"
	fi
	echo "$name:$seed: $state, $webstate; $sent harness lines; last: $last"
	hey $pid quit > /dev/null 2>&1; sleep 3
	kill -9 $pid 2>/dev/null; sleep 1
}
if [ -n "$CASES" ]; then
	# CASES="bitmap:1 surface:2": only these.
	for c in $CASES; do run ${c%%:*} ${c#*:}; done
	[ $failed = 0 ] && echo "PASS" || echo "FAIL: see the cases above"
	exit $failed
fi
for name in a11y spell sensor device protocol fallback bytecode; do run $name 1; done
for seed in 1 2 3 4; do run bitmap $seed; run surface $seed; done
for seed in 1 2; do run filter $seed; done
seed=0; while [ $seed -lt 13 ]; do run transport $seed; seed=$((seed + 1)); done
seed=1; while [ $seed -le 20 ]; do run body $seed; seed=$((seed + 1)); done
[ $failed = 0 ] && echo "PASS: the browser survived every case" || echo "FAIL: see the cases above"
exit $failed
