#!/usr/bin/env bash
# tools/haiku-vm/airos-vm.sh DIR
#
# Keeps DIR an air/OS x86_64 test machine (make-stock-vm.sh) of the newest
# image airos-works/haiku published: disk.raw, data.raw, id_ed25519, and the
# image's tag in DIR/image. Does nothing when DIR has that image already.
# Boot it with run-stock-vm.sh.
#
# Summit's air/OS packages require at least the revision of the SDK that
# built them (`haiku >= r1~beta6_hrevN_M`), so an older machine cannot
# install them.
#
# Needs gh (GH_TOKEN), xz and a Haiku host build of bfs_shell (BFS_SHELL, or
# where make-stock-vm.sh looks for one).
set -euo pipefail

HERE=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
DIR=${1:?usage: airos-vm.sh DIR}
REPOSITORY=airos-works/haiku
IMAGE=airos-x86_64.iso.xz

mkdir -p "$DIR"
DIR=$(cd -- "$DIR" && pwd)
tag=$(gh release list -R "$REPOSITORY" --limit 100 --json tagName \
	--jq '[.[].tagName | select(startswith("image-x86_64-"))][0] // empty')
[[ -n $tag ]] || { echo "$REPOSITORY has no x86_64 image" >&2; exit 1; }
if [[ -f $DIR/image && $(< "$DIR/image") == "$tag" ]]; then
	echo "$DIR has $tag"
	exit 0
fi

[[ -f $DIR/id_ed25519 ]] || ssh-keygen -q -t ed25519 -N '' -C summit-check -f "$DIR/id_ed25519"
new=$(mktemp -d "$DIR/new.XXXXXX")
trap 'rm -rf "$new"' EXIT
gh release download "$tag" -R "$REPOSITORY" -D "$new" -p "$IMAGE" -p "$IMAGE.sha256"
echo "$(awk '{ print $1; exit }' "$new/$IMAGE.sha256")  $new/$IMAGE" | sha256sum -c --quiet
xz -dc "$new/$IMAGE" > "$new/$tag.iso"
"$HERE/make-stock-vm.sh" "$new/$tag.iso" "$new" 24 "$DIR/id_ed25519.pub"
# A copy that was stopped here has no image file, and is made again.
rm -f "$DIR/image"
mv "$new/disk.raw" "$new/data.raw" "$DIR/"
echo "$tag" > "$DIR/image"
