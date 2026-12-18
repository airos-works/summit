#!/bin/bash
# remap-profdata.sh IN.profdata OUT.profdata FROM=TO...
#
# Clang names a function local to its file (static, or in an anonymous
# namespace) by the compiled file's path in a profile, so an engine built at
# another path does not find it. This renames the paths: FROM and TO are
# directories (the source tree's and the build directory's). LLVM_PROFDATA:
# the llvm-profdata to use.
set -euo pipefail
in="${1:?usage: remap-profdata.sh IN OUT FROM=TO...}" out="${2:?}"
shift 2
edits=()
for map in "$@"; do edits+=(-e "s#^${map%%=*}/#${map#*=}/#"); done
text="$(mktemp "$out.XXXXXX")"
trap 'rm -f "$text"' EXIT
"${LLVM_PROFDATA:-llvm-profdata}" merge -text "$in" -o /dev/stdout | sed "${edits[@]}" > "$text"
"${LLVM_PROFDATA:-llvm-profdata}" merge "$text" -o "$out"
