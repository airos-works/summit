#!/bin/bash
# Exercise the parallel runner without building a fuzzer.
set -eu
runner=$(dirname "$0")/fuzz.sh
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

cat > "$work/worker" <<'EOF'
#!/bin/bash
if [[ $SUMMIT_FUZZ_TARGET == failed ]]; then
    echo "worker failed"
    exit 1
fi
for arg in "$@"; do
    if [[ $arg == -artifact_prefix=* && $SUMMIT_FUZZ_TARGET == slow ]]; then
        touch "${arg#*=}slow-unit-example"
    fi
done
echo "stat::number_of_executed_units: 1"
EOF
chmod +x "$work/worker"

"$runner" "$work/worker" "$work/found" "$work/output" 1 slow
test -f "$work/output/slow-slow-unit-example"
if "$runner" "$work/worker" "$work/found" "$work/errors" 1 failed passed; then
    echo "Runner ignored a failed worker" >&2
    exit 1
fi
grep -q 'worker failed' "$work/errors/failed.log"
