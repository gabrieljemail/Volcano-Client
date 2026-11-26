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

## Prebuilt app (no compiling)
Each CI run builds an Intel `.app` (the `macOS` job). On the repository's Actions page, open a run and download the
`VolcanoClient-macOS` artifact, then:
```sh
sh tools/mac-install.sh ~/Downloads/VolcanoClient-macOS-x86_64.zip
```
That unpacks it into `~/Applications`, clears the download quarantine, checks the ad-hoc signature and opens it. By hand:
`unzip`, `xattr -cr VolcanoClient.app`, `open VolcanoClient.app`. The bundled launcher finds MoltenVK itself (it writes an
ICD file with an absolute path to a temp folder on every start), and the package step signs the app ad hoc, so there is
nothing else to patch. The app is not notarized: if macOS says it can't be opened, right-click it, choose Open, or run the
script above. If the app runs from a read-only "AppTranslocation" copy it says so and quits; move it to a normal folder.

The app writes settings, logs and downloads inside itself (`VolcanoClient.app/Contents/MacOS`), so keep it somewhere
you can write to, such as `~/Applications`. If it doesn't start, run
`VolcanoClient.app/Contents/MacOS/VolcanoClient` from Terminal to see the output.

`tools/mac-package.sh` makes the same `.app` from a local build (it needs `brew install dylibbundler molten-vk`).
