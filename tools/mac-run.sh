#!/bin/sh
# Runs the macOS build with the Vulkan SDK's MoltenVK driver visible, logging to build-mac/client.log.
cd "$(dirname "$0")/../build-mac" || exit 1

sdk=$(ls -d "$HOME"/VulkanSDK/*/ 2>/dev/null | sort -V | tail -n 1)
if [ -z "$VULKAN_SDK" ] && [ -n "$sdk" ]; then . "${sdk}setup-env.sh"; fi

./VolcanoClient 2>&1 | tee client.log
