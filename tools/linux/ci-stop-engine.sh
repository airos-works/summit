#!/bin/bash
# A cancelled Actions step can kill the Docker client while its container
# still holds the WebKit lock. run.sh passes SUMMIT_* through to Docker.
# Check the exact attempt as other builds can use the same runner account.
set -euo pipefail
marker="SUMMIT_LINUX_CI_ATTEMPT=${SUMMIT_LINUX_CI_ATTEMPT:?}"
docker ps --quiet --no-trunc --filter "label=works.airos.summit.user=$(id -un)" \
    --filter "volume=${SUMMIT_LINUX_ROOT:?}" |
while read -r container; do
    if docker inspect --format '{{range .Config.Env}}{{println .}}{{end}}' "$container" |
            grep -Fx "$marker" >/dev/null; then
        docker stop "$container"
    fi
done
