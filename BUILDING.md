# Building Vecto

Vecto builds on Windows x64 and Debian 13 x64. Other Linux distributions are untested.

Vecto uses pinned versions of Qt, Skia, FFmpeg and other libraries. One script downloads and builds them into a folder next to the source checkout. This happens once, takes a few hours and needs a lot of disk space (about 100 GB free is safe).

## Windows

Install:

- Visual Studio 2026 with **Desktop development with C++**, the MSVC v145 toolset 14.51.36231, the MSVC v143 (VS 2022) x64 build tools and Windows SDK 10.0.26100
- [LLVM](https://releases.llvm.org/) in `C:\Program Files\LLVM`, or set `LLVM_ROOT` to its folder
- [Vulkan SDK](https://vulkan.lunarg.com/)
- CMake 3.25 or newer, Ninja, Git, Python 3.12 or newer
- [Rust](https://rustup.rs/) (`rustup`)

Open the **x64 Native Tools Command Prompt for VS** in the source folder and run:

```bat
python tools/setup_sdks.py
cmake --preset windows
cmake --build --preset windows --parallel 16
```

Vecto is then at `out\build\windows\Vecto.exe`.

## Linux (Debian 13)

Install [Rust](https://rustup.rs/) and these packages:

```bash
sudo apt install build-essential clang cmake ninja-build mold git python3 python-is-python3 curl ca-certificates pkg-config libssl-dev libfontconfig1-dev libfreetype-dev libgl-dev libegl-dev libvulkan-dev vulkan-tools libdbus-1-dev libpipewire-0.3-dev libx11-dev libx11-xcb-dev libxext-dev libxfixes-dev libxi-dev libxrender-dev libxcb1-dev libxcb-cursor-dev libxcb-icccm4-dev libxcb-image0-dev libxcb-keysyms1-dev libxcb-randr0-dev libxcb-render-util0-dev libxcb-shape0-dev libxcb-shm0-dev libxcb-sync-dev libxcb-xfixes0-dev libxcb-xinerama0-dev libxcb-xkb-dev libxkbcommon-dev libxkbcommon-x11-dev libwayland-dev wayland-protocols libjpeg-dev libpng-dev
```

Then run in the source folder:

```bash
python3 tools/setup_sdks.py
cmake --preset linux
cmake --build --preset linux --parallel 16
```

Vecto is then at `out/build/linux/Vecto`.

## Notes

- Choose the `--parallel` number by memory: allow about 2 GB per job.
- If the setup script stops, fix the reported error and run it again. Finished dependencies are kept. `python tools/setup_sdks.py --check` lists what is missing.
- The 3D path tracer is compiled for seven NVIDIA GPU generations. To build faster for one, add for example `-DVECTO_SOLID_CUDA_ARCHITECTURES=89` (RTX 40 series) to the `cmake --preset` command. An NVIDIA GPU is not needed to build. To leave out the path tracer, add `-DVECTO_ENABLE_SOLID_RENDER=OFF`.
