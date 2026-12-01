#!/bin/sh
# Builds the client on Linux and packs it into VolcanoClient.tgz: VolcanoClient.elf plus the resources it reads.
# Usage: tools/linux-package.sh [-n] [output-dir]   (default dist; -n packs the last build without building)
# Needs clang 23 (or set CXX), lld, CMake, Ninja, Rust, glslangValidator and the Vulkan, OpenSSL, zlib, Asio, OpenAL
# and X11/Wayland development packages (see the Linux job in .github/workflows/ci.yml for the apt list).
# Pincel is built in ../Pincel (or $PINCEL_DIR). Version comes from $VOLCANO_VERSION, else CMakeLists.txt's.
set -e
cd "$(dirname "$0")/.."

build_it=1
if [ "$1" = "-n" ]; then build_it=0; shift; fi
out=${1:-dist}
build=${BUILD_DIR:-build-linux}
type=${BUILD_TYPE:-Release}
pincel=${PINCEL_DIR:-../Pincel}
name=VolcanoClient

if [ "$build_it" = 1 ]; then
    for tool in cmake ninja cargo glslangValidator; do
        command -v "$tool" >/dev/null || { echo "Missing $tool." >&2; exit 1; }
    done

    # clang++-23 and its clang-scan-deps-23 go together; the client needs them for its C++20 module.
    cxx=${CXX:-}
    if [ -z "$cxx" ]; then
        for candidate in clang++-23 clang++-22 clang++; do
            if command -v "$candidate" >/dev/null; then cxx=$candidate; break; fi
        done
    fi
    [ -n "$cxx" ] || { echo "No clang++ found: install clang 23 or set CXX." >&2; exit 1; }
    suffix=${cxx#clang++}
    cc=${CC:-clang$suffix}
    scan=${CLANG_SCAN_DEPS:-$(command -v "clang-scan-deps$suffix" || true)}

    cmake -S "$pincel" -B "$pincel" -G Ninja -DCMAKE_BUILD_TYPE="$type" \
        -DCMAKE_C_COMPILER="$cc" -DCMAKE_CXX_COMPILER="$cxx" -DPINCEL_BUILD_EXAMPLE=OFF
    cmake --build "$pincel" --target pincel

    version_arg=
    if [ -n "$VOLCANO_VERSION" ]; then version_arg=-DVOLCANO_VERSION=$VOLCANO_VERSION; fi
    # shellcheck disable=SC2086
    cmake -S . -B "$build" -G Ninja -DCMAKE_BUILD_TYPE="$type" -DPINCEL_DIR="$pincel" \
        -DCMAKE_C_COMPILER="$cc" -DCMAKE_CXX_COMPILER="$cxx" \
        ${scan:+-DCMAKE_CXX_COMPILER_CLANG_SCAN_DEPS="$scan"} -DVOLCANO_LIBS_DIR= $version_arg
    cmake --build "$build"
fi

[ -f "$build/$name" ] || { echo "$build/$name isn't there: build first." >&2; exit 1; }
[ -f resources/shaders/terrain.vert.spv ] || { echo "The shaders aren't compiled: is glslangValidator installed?" >&2; exit 1; }

stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
root="$stage/$name"
mkdir -p "$root/resources" "$root/mods"

# The client reads everything relative to its own folder.
cp "$build/$name" "$root/$name.elf"
# Mods link against the executable's exported symbols, which strip --strip-debug leaves alone.
if command -v strip >/dev/null; then strip --strip-debug "$root/$name.elf"; fi
chmod +x "$root/$name.elf"

# Pincel XML layouts (the generated *Layout.hpp headers are build-time only).
cp -R layouts "$root/layouts"
find "$root/layouts" -name '*.hpp' -delete

# Volcano's own files: the loose images and JSON, fonts, shaders (compiled .spv and sources), shader packs, models.
for file in resources/*.png resources/*.json; do cp "$file" "$root/resources/"; done
for dir in fonts shaders shaderpacks volcano; do cp -R "resources/$dir" "$root/resources/$dir"; done

# minecraft-data is data, not Mojang's assets. Without it the client downloads it on first run, after asking.
if [ -f resources/minecraft-data/data/pc/26.1/blocks.json ]; then
    cp -R resources/minecraft-data "$root/resources/minecraft-data"
else
    echo "Note: resources/minecraft-data is missing, so the client will download it on first run." >&2
fi

cat > "$root/README.txt" <<'TEXT'
Volcano Client for Linux

Run ./VolcanoClient.elf from anywhere. Settings, saves, logs and screenshots are kept in this folder.
Needs a Vulkan driver and these libraries: libvulkan.so.1, libssl.so.3, libopenal.so.1 and X11 or Wayland.
(Debian/Ubuntu: sudo apt install libvulkan1 libssl3 libopenal1)
Mojang's game assets are not included; the client asks before downloading them on first run.
TEXT

mkdir -p "$out"
tgz="$out/$name.tgz"
rm -f "$tgz"
tar -czf "$tgz" -C "$stage" "$name"
echo "Built $tgz"
