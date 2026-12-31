#!/bin/sh
# Register the HX-IDM native messaging host for the current user (Linux / macOS).
# Usage: install-host.sh /path/to/hxidm <chrome-extension-id>
set -eu
exe=${1:?path to the hxidm executable}
ext=${2:?Chrome/Edge extension id}
here=$(cd "$(dirname "$0")" && pwd)

install() { # install <template> <dir>
    mkdir -p "$2"
    sed -e "s|@HXIDM_PATH@|$exe|" -e "s|@EXTENSION_ID@|$ext|" "$here/$1" > "$2/org.hx.idm.json"
}

if [ "$(uname)" = Darwin ]; then
    base="$HOME/Library/Application Support"
    install org.hx.idm.chromium.json.in "$base/Google/Chrome/NativeMessagingHosts"
    install org.hx.idm.chromium.json.in "$base/Chromium/NativeMessagingHosts"
    install org.hx.idm.chromium.json.in "$base/Microsoft Edge/NativeMessagingHosts"
    install org.hx.idm.firefox.json.in "$base/Mozilla/NativeMessagingHosts"
else
    install org.hx.idm.chromium.json.in "$HOME/.config/google-chrome/NativeMessagingHosts"
    install org.hx.idm.chromium.json.in "$HOME/.config/chromium/NativeMessagingHosts"
    install org.hx.idm.chromium.json.in "$HOME/.config/microsoft-edge/NativeMessagingHosts"
    install org.hx.idm.firefox.json.in "$HOME/.mozilla/native-messaging-hosts"
fi
echo "registered org.hx.idm -> $exe"
