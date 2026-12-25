#!/bin/sh
# setup-profile.sh PROFILE: a Summit profile with the ext106 fixture installed (developer mode accepts its fingerprint).
set -eu
P=${1:?profile}
U=${EXT106_ORIGIN:-http://192.168.1.200:8851}/ext106/ext
rm -rf -- "$P"
package=$P/Extensions/packages/pkg-ext106/package
mkdir -p "$package"
# air/OS packages do not start with a profile folder that others may enter (#522).
chmod 700 "$P" "$P/Extensions" "$P/Extensions/packages"
for f in manifest.json background.js content.js rules.json; do
    curl -fsS -o "$package/$f" "$U/$f"
done
cat > "$P/Extensions/catalog.json" <<'JSON'
{"format": 1, "extensions": [{"identifier": "ext106-fixture", "name": "ext106 fixture", "version": "1.0",
 "fingerprint": "0000000000000000000000000000000000000000000000000000000000000000", "package": "pkg-ext106",
 "enabled": true, "allow_file_urls": false, "allow_private_browsing": false, "installation_order": 1,
 "source": "firefox", "update_url": "", "auto_update": false, "updated": 0, "checked": 0,
 "permissions": ["declarativeNetRequest", "declarativeNetRequestFeedback", "tabs"], "origins": ["<all_urls>"]}]}
JSON
ls -la "$P/Extensions" "$package"
