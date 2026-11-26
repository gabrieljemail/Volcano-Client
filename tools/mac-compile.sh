#!/bin/sh
# One command to build Volcano Client on a Mac, mirroring the CI macOS job: installs the build tools with Homebrew,
# fetches and builds Pincel, builds the client, packages VolcanoClient.app and installs it into ~/Applications.
#
# Usage, from a checkout of the client:  sh tools/mac-compile.sh [Debug|Release]   (default Release)
# Needs the Xcode command line tools (xcode-select --install) and Homebrew (https://brew.sh).
# Set PINCEL_DIR to use a Pincel checkout you already have (default: ../Pincel, cloned if missing).
# Set NO_OPEN=1 to skip installing and launching at the end.
set -e
cd "$(dirname "$0")/.."
client=$(pwd)
type=${1:-Release}

if ! xcode-select -p >/dev/null 2>&1; then echo "Install the Xcode command line tools first: xcode-select --install" >&2; exit 1; fi
if ! command -v brew >/dev/null 2>&1; then echo "Install Homebrew first: https://brew.sh" >&2; exit 1; fi

echo "==> Installing build tools"
brew install cmake ninja vulkan-headers vulkan-loader molten-vk glslang glm openssl@3 dylibbundler rustup
# rustup-init (from the brew package) sets up the default toolchain if there isn't one yet.
if ! command -v cargo >/dev/null 2>&1; then
    "$(brew --prefix rustup)/bin/rustup-init" -y --profile minimal
fi
[ -f "$HOME/.cargo/env" ] && . "$HOME/.cargo/env"

echo "==> Getting Pincel"
pincel=${PINCEL_DIR:-"$client/../Pincel"}
if [ ! -d "$pincel" ]; then
    git clone https://github.com/gabrieljemail/Pincel.git "$pincel" || {
        echo "Could not clone Pincel. If it is private, ask for access or point PINCEL_DIR at a checkout." >&2
        exit 1
    }
fi

echo "==> Building Pincel"
cmake -S "$pincel" -B "$pincel" -G Ninja -DCMAKE_BUILD_TYPE="$type" -DPINCEL_BUILD_EXAMPLE=OFF
cmake --build "$pincel" --target pincel

echo "==> Building the client"
# Apple's clang can't build the C++20 module with CMake, so the client turns VOLCANO_USE_MODULES off by itself.
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE="$type" -DPINCEL_DIR="$pincel" \
    -DOPENSSL_ROOT_DIR="$(brew --prefix openssl@3)" -DVOLCANO_LIBS_DIR=
cmake --build build

echo "==> Packaging"
tools/mac-package.sh build dist
zip=$(ls -t dist/VolcanoClient-macOS-*.zip | head -n 1)
echo "Built $zip"

if [ -z "$NO_OPEN" ]; then
    echo "==> Installing and opening"
    sh tools/mac-install.sh "$zip"
fi
