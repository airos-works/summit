#!/bin/bash
# Build and run tests/engine/web with the installed x86_64 Summit engine.
set -euo pipefail
. "$(dirname "$0")/env.sh"
cd "$SUMMIT_REPO"
tools/linux/run.sh tools/linux/build-app.sh x86_64 summit-web-tests
app_build="${SUMMIT_APP_BUILD_DIR:-$SUMMIT_LINUX_ROOT/build/app-x86_64}"

# As in start-test.sh, bubblewrap cannot create namespaces inside Docker.
# Use a separate offline container with just the local test files and binaries.
media=()
if [[ -n ${SUMMIT_WEB_TEST_MEDIA_IMAGE:-} ]]; then
    media=(-e SUMMIT_WEB_TEST_MEDIA=1)
fi
exec docker run --rm --init --user "$(id -u):$(id -g)" --network none --memory 4g \
    --label "works.airos.summit.user=$(id -un)" --shm-size=256m --read-only --tmpfs /tmp \
    --cap-drop ALL --security-opt no-new-privileges \
    -v "$SUMMIT_LINUX_ROOT/deps/x86_64:/opt/summit-deps:ro" \
    -v "$SUMMIT_LINUX_ROOT/engine/x86_64:/opt/summit:ro" \
    -v "$app_build/summit-web-tests:/runner:ro" -v "$SUMMIT_REPO/tests/engine/web:/cases:ro" \
    -e LD_LIBRARY_PATH=/opt/summit/lib:/opt/summit-deps/lib -e HOME=/tmp -e XDG_RUNTIME_DIR=/tmp \
    -e SUMMIT_WEB_TEST_SPEECH -e WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS=1 "${media[@]}" \
    "${SUMMIT_WEB_TEST_MEDIA_IMAGE:-$SUMMIT_LINUX_IMAGE}" /runner /cases
