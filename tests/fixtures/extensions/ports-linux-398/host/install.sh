#!/bin/sh
# Installs the fixture's native hosts for the current user ($HOME): a
# Chrome-format one where Chrome looks, a Firefox-only one where Firefox looks
# (a Chrome package must not find it), and one in Summit's own directory.
set -e
here=$(cd "$(dirname "$0")" && pwd)
id=melddjfinppjdikinhbgehiennejpfhp
config=${XDG_CONFIG_HOME:-$HOME/.config}
mkdir -p "$config/google-chrome/NativeMessagingHosts" "$HOME/.mozilla/native-messaging-hosts" "$config/summit/NativeMessagingHosts"
cat > "$config/google-chrome/NativeMessagingHosts/works.airos.ports_echo.json" <<JSON
{"name": "works.airos.ports_echo", "description": "fixture", "path": "$here/ports_echo.py", "type": "stdio",
 "allowed_origins": ["chrome-extension://$id/"]}
JSON
cat > "$HOME/.mozilla/native-messaging-hosts/works.airos.ports_firefox.json" <<JSON
{"name": "works.airos.ports_firefox", "description": "fixture", "path": "$here/ports_echo.py", "type": "stdio",
 "allowed_extensions": ["$id"]}
JSON
cat > "$config/summit/NativeMessagingHosts/works.airos.ports_summit.json" <<JSON
{"name": "works.airos.ports_summit", "description": "fixture", "path": "$here/ports_echo.py", "type": "stdio",
 "allowed_origins": ["chrome-extension://$id/"]}
JSON
