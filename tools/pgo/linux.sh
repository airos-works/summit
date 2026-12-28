#!/bin/bash
# The shared profile-training workload (tools/pgo/workload.json) on Summit's
# Linux engine, in the Linux build container (tools/linux/Dockerfile), on a
# machine with Docker:
#
#   tools/pgo/linux.sh train ENGINE_DIR OUT_DIR [SEGMENT...]
#       an instrumented engine (SUMMIT_LINUX_PGO=generate): one fresh browser
#       per segment (default: workload.json's "train"), each capture merged
#       into OUT_DIR/SEGMENT.profdata and checked (check-capture.py), then all
#       of them with their weights into OUT_DIR/merged.profdata (merge.py),
#       checked again
#   tools/pgo/linux.sh measure ENGINE_DIR OUT_DIR [SEGMENT...]
#       one run of each segment on any engine (default: speedometer jetstream
#       motionmark pageload): results in OUT_DIR/serve/SEGMENT-1.json and
#       OUT_DIR/serve/reports.jsonl
#
#   tools/pgo/linux.sh profile ENGINE_DIR OUT_DIR [--rendering]
#       diagnostic Speedometer run with top-level mark CPU clocks. Use only
#       with trusted files. Logs contain mark names and with --rendering, URLs.
#
# ENGINE_DIR is an engine as installed in /opt/summit (tools/linux/build-engine.sh
# installs it into $SUMMIT_LINUX_ROOT/engine/ARCH). SUMMIT_PGO_BENCH holds the
# checkouts of speedometer-3.1, jetstream-3.0 and motionmark-1.3.1 (serve.py);
# SUMMIT_PGO_CPUS (default 0-7) and SUMMIT_PGO_MEMORY (16g) confine the
# container. The engine runs headless with Mesa's software renderer, web
# processes without their sandbox (Docker forbids user namespaces). Run on
# the engine's own architecture. Emulation changes benchmark and JIT timing.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
if [ "${1:-}" != inside ]; then
    . "$HERE/../linux/env.sh"
    mode="${1:?usage: linux.sh train|measure|profile ENGINE_DIR OUT_DIR [SEGMENT...]}"
    engine="$(realpath "${2:?engine directory}")" out="$(realpath -m "${3:?output directory}")"
    shift 3
    if [ "$mode" = profile ]; then
        if [ "$#" -gt 1 ] || { [ "$#" -eq 1 ] && [ "$1" != --rendering ]; }; then
            echo "usage: linux.sh profile ENGINE_DIR OUT_DIR [--rendering]" >&2
            exit 1
        fi
    fi
    bench="$(realpath "${SUMMIT_PGO_BENCH:-$SUMMIT_REPO/.cache}")"
    summit_linux_arch "$(uname -m)"
    # Refuse binfmt emulation, including an image containing a foreign
    # compiler. The small trainer and the engine must both be native.
    machine=$(LC_ALL=C readelf -h "$engine/lib/libWPEWebKit-2.0.so" | sed -n 's/^ *Machine: *//p')
    case "$SUMMIT_ARCH:$machine" in
        x86_64:*X86-64|arm64:AArch64) ;;
        *) echo "Need a native $machine host to run this engine (found $SUMMIT_ARCH)" >&2; exit 1 ;;
    esac
    deps="$(realpath -e "$SUMMIT_LINUX_ROOT/deps/$SUMMIT_ARCH")"
    mkdir -p "$out"
    docker run --rm --init --platform "linux/$SUMMIT_DEB_ARCH" --user "$(id -u):$(id -g)" --shm-size 2g \
        --memory "${SUMMIT_PGO_MEMORY:-16g}" --memory-swap "${SUMMIT_PGO_MEMORY:-16g}" --cpuset-cpus "${SUMMIT_PGO_CPUS:-0-7}" \
        --label "works.airos.summit.user=$(id -un)" \
        -v "$SUMMIT_REPO:/repo:ro" -v "$bench:/bench:ro" -v "$engine:/opt/summit:ro" \
        -v "${deps}:/opt/summit-deps:ro" -v "$out:/out" -w /out \
        "$SUMMIT_LINUX_IMAGE" /repo/tools/pgo/linux.sh inside "$mode" "$@"
    if [ "$mode" = profile ]; then
        python3 "$HERE/../bench/mark-cpu.py" "$out/profile/speedometer-1.json" "$out/profile/marks.log" --csv "$out/profile/steps.csv"
    fi
    exit
fi

# In the container.
mode="$2"
shift 2
export XDG_RUNTIME_DIR=/tmp/run LD_LIBRARY_PATH=/opt/summit/lib:/opt/summit-deps/lib
export PKG_CONFIG_PATH=/opt/summit/lib/pkgconfig:/opt/summit-deps/lib/pkgconfig
export WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS=1 LIBGL_ALWAYS_SOFTWARE=1
mkdir -p -m 700 "$XDG_RUNTIME_DIR"
# shellcheck disable=SC2046
clang -O1 /repo/tools/pgo/linux-trainer.c -o /tmp/trainer -fuse-ld=lld -Wl,--allow-shlib-undefined \
    $(pkg-config --cflags --libs wpe-webkit-2.0 wpe-platform-headless-2.0)
segment() { python3 -c 'import json, sys; w = json.load(open("/repo/tools/pgo/workload.json")); s = {**w["segments"], **w["measure"]}[sys.argv[1]]; v = s.get(sys.argv[2], sys.argv[3]); print(" ".join(v) if isinstance(v, list) else v)' "$@"; }
if [ "$mode" = profile ]; then
    segments=(speedometer)
elif [ $# -eq 0 ]; then
    if [ "$mode" = train ]; then
        read -r -a segments <<< "$(python3 -c 'import json; print(" ".join(json.load(open("/repo/tools/pgo/workload.json"))["train"]))')"
    else
        segments=(speedometer jetstream motionmark pageload)
    fi
else
    segments=("$@")
fi

results=/out/serve
server_args=()
if [ "$mode" = profile ]; then
    results=/out/profile
    mkdir -p "$results"
    rm -f "$results/speedometer-1.json" "$results/steps.csv"
    server_args=(--instrumented)
fi
python3 /repo/tools/pgo/serve.py "$results" "${server_args[@]}" --port 8940 --speedometer /bench/speedometer-3.1 \
    --jetstream /bench/jetstream-3.0 --motionmark /bench/motionmark-1.3.1 > /out/serve.log 2>&1 &
server=$!
trap 'kill $server' EXIT
sleep 1
status=0
for name in "${segments[@]}"; do
    echo "== $(date +%T) $name"
    # A fresh home (browser data, the counters in $HOME/pgo) for each segment.
    HOME="$(mktemp -d /tmp/home-XXXXXX)"
    export HOME
    input=()
    [ "$(segment "$name" input False)" = False ] || input=(--input)
    env=()
    if [ "$mode" = train ]; then
        # One GC marker while instrumented: value profiling from many threads
        # at once stalled JavaScriptCore (docs/android.md). The processes write
        # their counters every 10 s: wait for the last write.
        env=(JSC_numberOfGCMarkers=1 SUMMIT_TRAINER_LINGER=25)
        runs=$(segment "$name" runs 1)
    else
        # One run of each benchmark; the load timings' own rounds.
        runs=1
        [ "$name" != pageload ] || runs=$(segment "$name" runs 1)
    fi
    urls="$(segment "$name" urls "")"
    if [ -n "$urls" ]; then
        # shellcheck disable=SC2086
        env "${env[@]}" /tmp/trainer --dwell "$(segment "$name" dwell 15)" "${input[@]}" $urls > "/out/$name-loads.jsonl" || status=$?
    else
        if [ "$mode" = profile ]; then
            env=(SUMMIT_MARK_CPU_TRACE=1)
            if [ "${1:-}" = --rendering ]; then
                env+=(SUMMIT_PAGE_UPDATE_TRACE=3 SUMMIT_CANVAS_TRACE=1)
            fi
            exec 2>"$results/marks.log"
        fi
        rm -f "$results/$name.done"
        env "${env[@]}" /tmp/trainer --until "$results/$name.done" --timeout "$(segment "$name" timeout 3600)" "${input[@]}" \
            "http://127.0.0.1:8940/__pgo/segment/$name?runs=$runs" || status=$?
    fi
    if [ "$mode" = train ]; then
        ls "$HOME"/pgo/*.profraw > /dev/null
        llvm-profdata merge -o "/out/$name.profdata" "$HOME"/pgo/*.profraw
        python3 /repo/tools/pgo/check-capture.py clang "/out/$name.profdata" || status=1
    fi
done
if [ "$mode" = train ] && [ $# -eq 0 ] && [ $status = 0 ]; then
    python3 /repo/tools/pgo/merge.py clang /out/merged.profdata /out
    python3 /repo/tools/pgo/check-capture.py clang /out/merged.profdata --merged || status=1
fi
exit $status
