#!/bin/bash
# linux-arm64-run.sh train|measure SEGMENT ROUNDS ENGINE...: one job of
# .github/workflows/linux-arm64-profile.yml. The engines are in
# /engines/NAME/{summit,summit-deps}; the engine finds its processes by
# compiled-in paths, so the one under test is linked to /opt/summit.
set -euo pipefail
mode=$1 segment=$2 rounds=$3
shift 3
engines=("$@")
use() {
    sudo ln -sfn "/engines/$1/summit" /opt/summit
    sudo ln -sfn "/engines/$1/summit-deps" /opt/summit-deps
}
if [ "$mode" = train ]; then
    [ ${#engines[@]} = 1 ] || { echo "train takes one engine" >&2; exit 2; }
    use "${engines[0]}"
    exec /repo/tools/pgo/linux.sh inside train "$segment"
fi
status=0
for ((round = 1; round <= rounds; round++)); do
    # Every other round in reverse, so that a drift of the machine cancels out.
    order=("${engines[@]}")
    if ((round % 2 == 0)); then
        order=()
        for engine in "${engines[@]}"; do order=("$engine" "${order[@]}"); done
    fi
    for engine in "${order[@]}"; do
        use "$engine"
        /repo/tools/pgo/linux.sh inside measure "$segment" || status=1
        # Benchmarks have a file of their own, pageload only lines in reports.jsonl.
        for result in "$segment-1.json" reports.jsonl; do
            [ ! -s "/out/serve/$result" ] || mv "/out/serve/$result" "/out/$engine-$round-$result"
        done
    done
done
exit $status
