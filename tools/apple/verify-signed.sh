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
codesign --display --entitlements - --xml "$app" | python3 -c '
import plistlib
import subprocess
import sys
from datetime import datetime, timezone
from pathlib import Path

app = Path(sys.argv[1])
team = sys.argv[2]
with (app / "Info.plist").open("rb") as file:
    info = plistlib.load(file)
entitlements = plistlib.loads(sys.stdin.buffer.read())
profile = plistlib.loads(subprocess.check_output(
    ["security", "cms", "-D", "-i", str(app / "embedded.mobileprovision")]))
identifier = entitlements.get("application-identifier", "")
if (info.get("DTPlatformName") != "iphoneos"
        or info.get("CFBundleIdentifier") != "works.airos.summit"
        or entitlements.get("com.apple.developer.team-identifier") != team
        or identifier.partition(".")[2] != "works.airos.summit"):
    raise SystemExit("Expected a Summit device signature from the selected team")
if ("iOS" not in profile.get("Platform", [])
        or team not in profile.get("TeamIdentifier", [])
        or profile["Entitlements"].get("application-identifier") != identifier
        or profile["ExpirationDate"].replace(tzinfo=timezone.utc) <= datetime.now(timezone.utc)):
    raise SystemExit("Expected a current iOS profile for the signed Summit app")
print("Verified Summit", info["CFBundleShortVersionString"], "build", info["CFBundleVersion"])
' "$app" "$team"
"$(dirname "$0")/package.sh" iphoneos "$archive" --verify-only
