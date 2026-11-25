# Building on macOS

The client runs on macOS through MoltenVK (Vulkan on Metal). This port is new and has not been run on a Mac yet:
expect to fix things, and send `build-mac/client.log` and `crash-report.txt` when something breaks.

## Setup
1. Xcode command line tools: `xcode-select --install`
2. The LunarG Vulkan SDK for macOS (includes MoltenVK and `glslangValidator`): https://vulkan.lunarg.com/sdk/home
3. Homebrew packages: `brew install cmake ninja openssl@3 rustup openal-soft` then `rustup default stable`
4. Clone this repo and Pincel side by side (`../Pincel`).

## Build and run
```sh
tools/mac-build.sh          # Release by default; pass Debug for symbols
tools/mac-run.sh
```

## Notes
- C++20 modules are off with Apple's clang (`VOLCANO_USE_MODULES`); headers include `Application.hpp` instead.
- Singleplayer's automatic Java download is Windows-only so far: install Java yourself (`brew install openjdk@21`)
  and set the world's Java path.
- Quit with Cmd+Q. Audio uses Homebrew's OpenAL Soft, or Apple's OpenAL framework as a fallback.
