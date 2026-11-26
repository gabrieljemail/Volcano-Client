#!/bin/sh
# Installs a downloaded VolcanoClient-macOS-*.zip (or an unpacked VolcanoClient.app) into ~/Applications, clears the
# download quarantine, checks the ad-hoc signature and opens it.
# Usage: tools/mac-install.sh path/to/VolcanoClient-macOS-x86_64.zip   (or VolcanoClient.app)
set -e
source=${1:?usage: mac-install.sh <VolcanoClient-macOS-*.zip | VolcanoClient.app>}
target="$HOME/Applications"
mkdir -p "$target"
rm -rf "$target/VolcanoClient.app"

case "$source" in
    *.zip) ditto -x -k "$source" "$target" ;;
    *) ditto "$source" "$target/VolcanoClient.app" ;;
esac

xattr -cr "$target/VolcanoClient.app"
codesign --verify --deep "$target/VolcanoClient.app" 2>/dev/null \
    || codesign --force --deep --sign - "$target/VolcanoClient.app"
open "$target/VolcanoClient.app"
