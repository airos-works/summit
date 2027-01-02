#!/bin/bash
# Every fuzz target in turn, as many at once as there are processors:
#   tools/ci/fuzz.sh PROGRAM FOUND CRASHES SECONDS [TARGET...]
# FOUND keeps the inputs that reached new code. Fails if any target broke.
# CORPUS is where the saved inputs are, if not in tests/fuzz/corpus.
set -u
program=$(realpath "$1") found=$2 crashes=$3 seconds=$4
shift 4
corpus=$(cd "${CORPUS:-$(dirname "$0")/../../tests/fuzz/corpus}" && pwd)
[ $# -gt 0 ] || set -- $(ls "$corpus")
mkdir -p "$found" "$crashes"

one() {
    local target=$1 log="$crashes/$1.log"
    mkdir -p "$found/$target"
    if SUMMIT_FUZZ_TARGET=$target "$program" -max_total_time="$seconds" -timeout=20 -rss_limit_mb=2560 -max_len=65536 \
            -artifact_prefix="$crashes/$target-" -print_final_stats=1 "$found/$target" "$corpus/$target" > "$log" 2>&1; then
        echo "ok $target: $(sed -n 's/^stat::number_of_executed_units: *//p' "$log") runs"
        rm -f "$log"
    else
        echo "BROKEN $target"
        grep -aE '^(broken promise|SUMMARY|==[0-9]+==ERROR)|runtime error|terminate called|what\(\)|^    #[0-9]+ .*summit' "$log" | head -20 | sed 's/^/    /'
        return 1
    fi
}

export -f one
export program found crashes seconds corpus
# xargs fails if any worker fails. A successful run can also leave a
# slow-unit sample in the artifact directory.
printf '%s\n' "$@" | xargs -P "$(nproc)" -I{} bash -c 'one "$1"' _ {}
