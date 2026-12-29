#!/bin/bash
# Runs the newest "Unit tests on macOS and iOS" of a branch again if GitHub
# found no Mac for it: after 15 minutes it ends such a job as cancelled, with
# no runner, and the run as failed, though nothing was tested.
#   GH_TOKEN=... GITHUB_REPOSITORY=OWNER/REPO tools/ci/rerun-without-mac.sh [--dry-run] [RUN]
# RUN is for trying it out. A failed test, or a run that a newer one follows
# (running it again would push the newer one out of the queue), stays as it is.
set -euo pipefail
dry=
[ "${1:-}" != --dry-run ] || { dry=1; shift; }
runs=repos/$GITHUB_REPOSITORY/actions/runs
run=${1:-$(gh api "repos/$GITHUB_REPOSITORY/actions/workflows/unit-tests-apple.yml/runs?branch=${BRANCH:-main}&per_page=1" --jq '.workflow_runs[0].id')}
read -r status conclusion attempt <<< "$(gh api "$runs/$run" --jq '"\(.status) \(.conclusion) \(.run_attempt)"')"
echo "run $run, attempt $attempt: $status, $conclusion"
[ "$status $conclusion" = "completed failure" ] || exit 0
# Jobs that did not succeed, and those of them that never had a runner.
read -r bad waited <<< "$(gh api "$runs/$run/jobs" --jq '[.jobs[]|select(.conclusion != "success" and .conclusion != "skipped")]
    | "\(length) \(map(select(.conclusion == "cancelled" and (.runner_name // "") == ""))|length)"')"
if [ "$bad" = 0 ] || [ "$bad" != "$waited" ]; then
    echo "$((bad - waited)) jobs failed on a runner: not a missing Mac"
    exit 0
fi
if [ "$attempt" -ge 12 ]; then
    echo "no Mac in $attempt attempts: giving up"
    exit 0
fi
echo "no Mac for $waited jobs: again"
[ -n "$dry" ] || gh run rerun "$run" --failed -R "$GITHUB_REPOSITORY"
