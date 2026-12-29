#!/usr/bin/env bash
# tools/haiku-vm/swap-haiku.sh DISK HAIKU.hpkg
#
# Puts another build of the Haiku system package into a test machine's
# DISK (make-stock-vm.sh, airos-vm.sh), in place of the image's own: kernel,
# libraries, servers and applications are HAIKU.hpkg's, everything else is
# the image's. The machine must not be running. Needs bfs_shell and the
# package tool of a Haiku host build: TOOLS, their folder (an SDK's env.sh
# names it).
set -euo pipefail

DISK=${1:?usage: swap-haiku.sh DISK HAIKU.hpkg}
PACKAGE=$(realpath -- "${2:?usage: swap-haiku.sh DISK HAIKU.hpkg}")
: "${TOOLS:?TOOLS: the tools folder of a Haiku host build}"

# The image's Haiku (BFS) partition, MBR entry 1.
read -r start size < <(python3 - "$DISK" <<'PY'
import struct, sys
entry = open(sys.argv[1], "rb").read(512)[446:462]
if entry[4] != 0xeb:
    sys.exit("the first partition is not BFS")
lba, count = struct.unpack("<II", entry[8:16])
print(lba * 512, count * 512)
PY
)
# bfs_shell's exit status is that of its unmount: read what it prints.
bfs() { "$TOOLS/bfs_shell/bfs_shell" --start-offset "$start" --end-offset "$((start + size))" "$DISK" 2>&1 || true; }
installed() { printf 'ls /myfs/system/packages\nquit\n' | bfs | grep -oE 'haiku-r[^/ ]*\.hpkg' | sort -u; }

"$TOOLS/package/package" list -i "$PACKAGE" > /dev/null
version=$("$TOOLS/package/package" list -i "$PACKAGE" | awk '$1 == "version:" { v = $2 } $1 == "architecture:" { a = $2 } END { print v "-" a }')
new=haiku-$version.hpkg
old=$(installed)
[[ $(wc -l <<< "$old") == 1 && -n $old ]] || { echo "$DISK: one Haiku package expected, found: $old" >&2; exit 1; }
if [[ $old == "$new" ]]; then
	echo "$DISK has $new"
	exit 0
fi
bfs > /dev/null <<FSSH
rm /myfs/system/packages/$old
cp :$PACKAGE /myfs/system/packages/$new
sync
quit
FSSH
[[ $(installed) == "$new" ]] || { echo "$DISK: $new is not in place of $old" >&2; exit 1; }
echo "$DISK: $new in place of $old"
