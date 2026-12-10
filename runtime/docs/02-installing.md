# Installing the addon

## What is verified

Be clear about what has been tested before you plan a release around the addon:

| Platform | State |
|---|---|
| Windows x86_64, Godot 4.7 | **Built and tested.** The extension is built with clang-cl. Its checks run headless in Godot 4.7: importing, drawing, playing, the mixer, events, constraints, secondary motion, controls, meshes, the code API, level of detail, the class documentation and live reimport. The drawn result was looked at in both renderers (Forward+ and Compatibility). |
| Godot 4.4 to 4.6 | The addon declares 4.4 as its minimum (`compatibility_minimum = "4.4"`) and is built against the Godot 4.4 extension API. An extension built for an older Godot loads in newer ones. **No Godot older than 4.7 has been run.** |
| Linux (x86_64, arm64), macOS (universal), Android (arm64, x86_64), iOS (arm64), Web | The addon's configuration lists libraries for them, and a CI workflow is written that builds and checks them. **That workflow has not run yet.** No library for these platforms has been built or tested. |

There is no release download yet. Until there is, build the addon from source (below).

## Installing into a project

1. Copy the folder `addons/vecto_character/` into your Godot project, so that the project
   has `res://addons/vecto_character/vecto_character.gdextension`. The folder holds the
   `.gdextension` file, `icons/` and `bin/` with the libraries.
2. Open the project in the Godot editor. Godot loads the extension by itself; there is no
   plugin to enable in Project Settings.
3. Godot 4.7 may crash when you close the editor the first time after adding the
   extension. This is a known Godot problem with extensions (godot-cpp's own tests see it
   too) and happens only once. Open the project again; later runs are normal.

After that, `VectoCharacter` appears in the Add Node dialog under `Node2D`, and `.vchar`
files import as `VectoCharacterData`.

## Building from source

You need CMake 3.24 or newer, Ninja, a C++20 compiler (on Windows, clang-cl is the tested
one) and network access: the build fetches godot-cpp from its official repository at a
pinned commit.

```sh
cmake -S runtime/godot -B build/godot -G Ninja -DCMAKE_BUILD_TYPE=Release -DGODOTCPP_TARGET=template_debug
cmake --build build/godot --target vecto_character vchar
```

- On Windows, run these commands in a Visual Studio x64 developer prompt and add
  `-DCMAKE_CXX_COMPILER=clang-cl` to the first one.
- To build without network access, add `-DFETCHCONTENT_SOURCE_DIR_GODOT_CPP=<folder>`
  with a copy of godot-cpp at the commit `runtime/godot/CMakeLists.txt` names.
- The complete addon is then in `build/godot/addons/vecto_character/`. Copy that folder
  into your project.
- `GODOTCPP_TARGET=template_debug` gives the library the editor and debug builds load;
  build a second tree with `template_release` for exported release builds.
- The `vchar` target builds the runtime's command-line tool next to it
  (`build/godot/runtime/tools/vchar`). You need it only to convert or inspect files.

## The two file forms

| File | Use |
|---|---|
| `name.vchar` | The binary form. Ship this one. It imports on every platform. |
| `name.vchar.json` | The same content as text, for debugging. Godot reads it on Windows and Linux editors only. |
| `name@1x_0.png` | The atlas page. Keep it next to the `.vchar`. |

Godot picks importers by the last extension, so the addon reads `.vchar.json` through a
resource loader instead of an importer (an importer would claim every `.json` file).
