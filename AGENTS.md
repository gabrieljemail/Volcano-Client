# Volcano Client - Agents Guide
This document is for AI agents interacting with this project. This file was probably automatically read or linked to by your system. This document uses the following pronouns:
- **I/Me**: The developer/user.
- **You**: The AI agent or reader of this doc.

## Codebase Structure
The codebase is split mostly clearly. If you list the `src/` directory, you'll find the following subdirectories with self-explanatory purposes. I have mapped these subdirectories to internal names that you and me will use to refer to each component, and some extra descriptions.
- `audio/` (Null): The audio and music controllers.
- `dialog/` (Null): The dialog/modal manager.
- `interaction/` (Null): The interaction manager, intent resolver, and client predictions.
- `inventory/` (Null): Self inventory management and container interaction management.
- `mods/` (Null): Modding-related APIs and libraries.
- `modules/` (Null): C++20 modules used to export commonly shared interfaces.
- `network/` (Conduit): The ASIO network loop and TCP client.
- `platform/` (OSAL, or Operating System Abstraction Layer): OS-level abstractions for Windows, Linux, macOS, and later Android.
- `renderer/` (Magma): The largest part of the client. Contains the Vulkan and Direct3D 11 renderers, chunk mesher, Pincel implementation, Screen API, etc.
- `resources/` (Null): Manages resource pack loading, protocol/ID mappings, and the asset downloaders.

## Code Style
This codebase uses a BSD-like code style. Here are the basic rules, with correct and incorrect examples:
- **Brackets:** Next line, except for classes, structs, namespaces, and `case` blocks enclosed in braces.
  Correct:
  ```cpp
  if (true)
  {
      // Code...
  }
  else { // Code... }
  ```
  Incorrect:
  ```cpp
  if (true) {
      // Code...
  } else { // Code... }
  ```
- **Names:** Uses UpperCamelCase most of the time.
    - Variables & Fields: lowerCamelCase
    - Functions & Methods: UpperCamelCase
    - Structs & Types: UpperCamelCase
- **Width Limit:** 80 columns. If this limit is hit, the next line continues things with at least two extra indents to indicate the next line is part of the previous one.
  Correct:
  ```cpp
  std::cout << "This is a looooooooooooooooooooooooooooooooooooooooooooooooooooooo"
               "oooooooooong string!!!" << std::endl;
  ```
  Incorrect:
  ```cpp
  std::cout << "This is a looooooooooooooooooooooooooooooooooooooooooooooooooooooooooooooooong string!!!" << std::endl;
  ```

## Implementation Practices
This is an open-source client designed to make modding and customization first-class citizens and allow users to do whatever they want with their own client. This means you need to follow the following points with your code:
- **Object-oriented:** This codebase splits components into classes to keep maintainability and sanity.
- **Modular:** Split large things into separate components and sub-components, with their own directory structure.
- **Public-first:** Mods need to access internal code to use it and link against it for hooks. That means most code in a class should either be public or have a public way to access it in a safe way.
- **Self-explanatory code:** Instead of writing long comments (which you tend to do), write short comments and make the code clear and self-explanatory instead of a blob of characters that needs a long comment.

## Build and Usage
This project uses CMake and Ninja. Below are some commands you'll use frequently that can be adapted to Linux and macOS easily:
**Configure:** `cmake -S . -B . -G Ninja -DCMAKE_CXX_COMPILER=clang++.exe -DCMAKE_RC_COMPILER=rc.exe -DCMAKE_MAKE_PROGRAM=ninja.exe`
**Build:** `ninja`
**Launch:** `.\VolcanoClient.exe`

If you need to interact with the client, use `tools/ui.ps1`. If you read the file, you will find the different actions you can perform.

### Common Mistakes
- **Oversleeping:** Most operations are very fast; often much faster than how long you wait. You only need to wait about 250ms for a single click to register or about 5 seconds for a world to load.
- **Repeated `cd`:** You don't need to change your directory at all, unless you are reading and editing this project when I set the session dir to another location.

### Autonomy
In most cases, you should rely on me to build and test the app. There are only two cases where you should not do that:
- The user asks you to build or test on your own.
- The user is not physically at the device or is talking remotely.

## State Recording
You will record your edits every turn into `STATE.md`, which describes the project and its state, completed tasks, commonly read technical details, and known obvious uncompleted tasks. This file can be stale sometimes, so if the user asks for a report on progress/state or next tasks, read the code instead of solely relying on `STATE.md`.

# Happy Coding!
