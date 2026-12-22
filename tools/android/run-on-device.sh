#!/bin/sh
# Runs a unit test program on the connected Android device or emulator: CMake's
# CMAKE_CROSSCOMPILING_EMULATOR in .github/workflows/unit-tests.yml, which puts
# the source tree at the same path on both sides.
command=
for word in "$@"; do command="$command '$word'"; done
exec adb shell "mkdir -p /data/local/tmp/t && cd '$PWD' && HOME=/data/local/tmp/t TMPDIR=/data/local/tmp/t $command"
