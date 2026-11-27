#!/bin/sh
# Wraps a macOS build into VolcanoClient.app (ad-hoc signed) and zips it.
# Usage: tools/mac-package.sh [build-dir] [output-dir]   (defaults: build-mac, dist)
# Needs `brew install dylibbundler molten-vk`. Version comes from $VOLCANO_VERSION.
set -e
cd "$(dirname "$0")/.."

build=${1:-build-mac}
out=${2:-dist}
version=${VOLCANO_VERSION:-0.0.0}
arch=$(uname -m)
app="$out/VolcanoClient.app"

rm -rf "$app"
mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources/vulkan" "$app/Contents/Frameworks"

# The real executable and its resources live together, since the client reads both relative to its own folder.
cp "$build/VolcanoClient" "$app/Contents/MacOS/VolcanoClient-bin"
cp -R "$build/resources" "$app/Contents/MacOS/resources"
# Pincel XML layouts, read by relative path like resources/ (the generated *Layout.hpp headers are build-time only).
cp -R layouts "$app/Contents/MacOS/layouts"
find "$app/Contents/MacOS/layouts" -name '*.hpp' -delete

# Bundle the Homebrew libraries the executable links (OpenSSL, the Vulkan loader).
dylibbundler -od -b -x "$app/Contents/MacOS/VolcanoClient-bin" -d "$app/Contents/Frameworks" \
    -p @executable_path/../Frameworks -s "$(brew --prefix)/lib" -s "$(brew --prefix openssl@3)/lib" \
    -s "$(brew --prefix vulkan-loader)/lib"

# MoltenVK is loaded by the Vulkan loader through an ICD file, not linked.
cp "$(brew --prefix molten-vk)/lib/libMoltenVK.dylib" "$app/Contents/Resources/vulkan/"
# "./" makes library_path relative to this file; a bare name would be searched for like a system library.
cat > "$app/Contents/Resources/vulkan/MoltenVK_icd.json" <<JSON
{ "file_format_version": "1.0.0", "ICD": { "library_path": "./libMoltenVK.dylib", "api_version": "1.2.0" } }
JSON

# The launcher points the loader at the bundled driver and starts the client in its own folder.
cat > "$app/Contents/MacOS/VolcanoClient" <<'LAUNCHER'
#!/bin/sh
here=$(cd "$(dirname "$0")" && pwd)
export VK_ICD_FILENAMES="$here/../Resources/vulkan/MoltenVK_icd.json"
export DYLD_FALLBACK_LIBRARY_PATH="$here/../Frameworks"
cd "$here"
exec ./VolcanoClient-bin "$@"
LAUNCHER
chmod +x "$app/Contents/MacOS/VolcanoClient" "$app/Contents/MacOS/VolcanoClient-bin"

# Icon from resources/logo.png.
icons=$(mktemp -d)/VolcanoClient.iconset
mkdir -p "$icons"
for size in 16 32 128 256 512; do
    sips -z $size $size resources/logo.png --out "$icons/icon_${size}x${size}.png" >/dev/null
    sips -z $((size * 2)) $((size * 2)) resources/logo.png --out "$icons/icon_${size}x${size}@2x.png" >/dev/null
done
iconutil -c icns "$icons" -o "$app/Contents/Resources/VolcanoClient.icns"

cat > "$app/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
    <key>CFBundleName</key><string>Volcano Client</string>
    <key>CFBundleDisplayName</key><string>Volcano Client</string>
    <key>CFBundleIdentifier</key><string>io.github.gabrieljemail.volcano-client</string>
    <key>CFBundleExecutable</key><string>VolcanoClient</string>
    <key>CFBundleIconFile</key><string>VolcanoClient</string>
    <key>CFBundlePackageType</key><string>APPL</string>
    <key>CFBundleShortVersionString</key><string>$version</string>
    <key>CFBundleVersion</key><string>$version</string>
    <key>LSMinimumSystemVersion</key><string>11.0</string>
    <key>NSHighResolutionCapable</key><true/>
</dict></plist>
PLIST

# Changing the libraries' paths invalidated their signatures; sign the whole bundle ad hoc (no Apple account needed).
codesign --force --deep --sign - "$app"

zip="$out/VolcanoClient-macOS-$arch.zip"
rm -f "$zip"
ditto -c -k --sequesterRsrc --keepParent "$app" "$zip"
echo "Built $zip"
