#!/usr/bin/env bash
# Run the shared tests and report GCC coverage of the code in summit_core.
# Usage: tools/ci/core-coverage.sh [build-directory [extra CMake options...]]
set -euo pipefail
cd "$(dirname "$0")/../.."
build=${1:-build-coverage}
if (( $# )); then shift; fi
if ! command -v gcovr >/dev/null; then
    echo 'Install gcovr in a Python virtual environment first (see tests/browser/README.md).' >&2
    exit 1
fi

cmake -S . -B "$build" -G Ninja "$@" -DSUMMIT_COVERAGE=ON -DCMAKE_BUILD_TYPE=
cmake --build "$build" --parallel "${JOBS:-4}"

# Incremental builds keep old counters, including those from removed tests.
objects="$build/CMakeFiles/summit_core.dir"
find "$objects" -type f -name '*.gcda' -delete
ctest --test-dir "$build" --output-on-failure --no-tests=error --timeout 600 -j 4

report="$build/coverage"
mkdir -p "$report"
gcovr -r . --filter 'src/core/' -j 4 --print-summary --fail-under-line 90 \
    --json-summary "$report/summary.json" --html-details "$report/index.html" "$objects"
