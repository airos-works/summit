#!/bin/bash
# Local checks before opening the archive in Xcode Organizer. No network
# access, profile creation, export or upload.
set -euo pipefail
if [[ $# != 2 || $1 != *.xcarchive || ! $2 =~ ^[A-Z0-9]{10}$ ]]; then
    echo "Usage: $0 Summit.xcarchive TEAM_ID" >&2
    exit 2
fi
archive=$1
if [[ $archive != /* ]]; then archive="$PWD/$archive"; fi
team=$2
app="$archive/Products/Applications/Summit.app"
if [[ $(plutil -extract ApplicationProperties.Team raw "$archive/Info.plist") != "$team" ||
      ! -s "$app/embedded.mobileprovision" ]]; then
    echo "Expected a signed Summit archive for the selected team with an embedded provisioning profile" >&2
    exit 1
fi
codesign --verify --deep --strict "$app"
codesign --display --entitlements - "$app" | python3 -c '
import plistlib
import sys
from pathlib import Path

app = Path(sys.argv[1])
team = sys.argv[2]
with (app / "Info.plist").open("rb") as file:
    info = plistlib.load(file)
entitlements = plistlib.loads(sys.stdin.buffer.read())
if (info.get("DTPlatformName") != "iphoneos"
        or info.get("CFBundleIdentifier") != "works.airos.summit"
        or entitlements.get("com.apple.developer.team-identifier") != team
        or entitlements.get("application-identifier", "").partition(".")[2] != "works.airos.summit"):
    raise SystemExit("Expected a Summit device signature from the selected team")
print("Verified Summit", info["CFBundleShortVersionString"], "build", info["CFBundleVersion"])
' "$app" "$team"
"$(dirname "$0")/package.sh" iphoneos "$archive" --verify-only
