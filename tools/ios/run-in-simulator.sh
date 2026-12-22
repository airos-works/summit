#!/bin/sh
# Runs a unit test program in the booted iOS simulator: CMake's
# CMAKE_CROSSCOMPILING_EMULATOR in .github/workflows/unit-tests.yml. The
# program sees the Mac's files, so the tests' fixture paths work unchanged.
exec xcrun simctl spawn booted "$@"
