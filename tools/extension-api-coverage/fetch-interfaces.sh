#!/bin/sh
# fetch-interfaces.sh DIR: Source/WebKit/WebProcess/Extensions/Interfaces at the
# engine pin of engine/sources.lock.json with Summit's patch applied, in DIR
# (a sparse, blob-filtered fetch: a few hundred kilobytes), for CI.
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
interfaces=Source/WebKit/WebProcess/Extensions/Interfaces
pin=$(python3 -c 'import json, sys; print(json.load(open(sys.argv[1]))["upstream"]["commit"])' "$root/engine/sources.lock.json")
url=$(python3 -c 'import json, sys; print(json.load(open(sys.argv[1]))["upstream"]["url"])' "$root/engine/sources.lock.json")
git init -q "$1"; cd "$1"
git remote add origin "$url"
git sparse-checkout set --no-cone "/$interfaces/"
git fetch -q --depth 1 --filter=blob:none origin "$pin"
git checkout -q FETCH_HEAD
git apply --include="$interfaces/*" "$root/engine/patches/0001-haiku-port.patch"
ls "$interfaces" | wc -l
