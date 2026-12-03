#!/bin/sh
# fetch-references.sh DIR: the reference packages named in versions.json, as npm
# tarballs in DIR (chrome-types-*.tgz, mdn-browser-compat-data-*.tgz).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$1"; cd "$1"
python3 -c 'import json, sys; [print(f"{k}@{v}") for k, v in json.load(open(sys.argv[1])).items()]' "$here/versions.json" |
	while read -r package; do npm pack --silent "$package" > /dev/null; done
ls
