#!/bin/sh
# Builds Pincel and the client on macOS into build-mac/. Usage: tools/mac-build.sh [Debug|Release] (default Release).
# Needs Xcode command line tools, the LunarG Vulkan SDK, and `brew install cmake ninja openssl@3 rustup`.
set -e
cd "$(dirname "$0")/.."

type=${1:-Release}
sdk=$(ls -d "$HOME"/VulkanSDK/*/ 2>/dev/null | sort -V | tail -n 1)
if [ -z "$VULKAN_SDK" ] && [ -n "$sdk" ]; then . "${sdk}setup-env.sh"; fi
if [ -z "$VULKAN_SDK" ]; then echo "Vulkan SDK not found: install it or source its setup-env.sh first." >&2; exit 1; fi

# Pincel builds in its own checkout, next to this one.
pincel=${PINCEL_DIR:-../Pincel}
cmake -S "$pincel" -B "$pincel" -G Ninja -DCMAKE_BUILD_TYPE="$type" -DPINCEL_BUILD_EXAMPLE=OFF
cmake --build "$pincel" --target pincel

cmake -S . -B build-mac -G Ninja -DCMAKE_BUILD_TYPE="$type" -DPINCEL_DIR="$pincel" \
    -DOPENSSL_ROOT_DIR="$(brew --prefix openssl@3)" -DVOLCANO_LIBS_DIR=
cmake --build build-mac
echo "Built build-mac/VolcanoClient. Run it with tools/mac-run.sh"
