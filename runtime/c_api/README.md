# Vecto character runtime: C API

`include/vecto_runtime.h` is a plain C99 interface to the runtime core, for engine bindings
that cannot link C++ (Unity's native plugin, a Web player, scripting languages). The header
documents every function; this file states the rules around them.

## Libraries

| CMake target | File | Use |
|---|---|---|
| `vecto_runtime_c` | static library | define `VRT_STATIC` (the target does it); iOS and Web |
| `vecto_runtime_c_shared` | `vecto_runtime.dll` / `libvecto_runtime.so` / `.dylib` | exports exactly the `vrt_` functions |

Both wrap the core only. Engines load the binary `.vchar`; the JSON form and the tool
library are not part of the C API. The sample `sample/vrt_pose_obj.c` poses a character and
writes its triangles as OBJ.

## Ownership

- The caller owns the file bytes. `vrt_character_create` reads them in place and keeps
  pointing at them: they stay valid and unchanged until `vrt_character_destroy` returns.
- The caller creates and destroys characters and instances. A character cannot be destroyed
  while instances of it exist (`VRT_ERROR_STATE`).
- `vrt_string` values point into the file bytes (UTF-8, not NUL-terminated).
- Output buffers belong to the caller. Each writer takes a capacity and returns
  `VRT_ERROR_BUFFER_TOO_SMALL` with the needed count when it is too small.

## Threading

- A character is immutable: any number of threads may use it and its instances at once
  (Live Mesh factors are made once, lazily, and shared).
- An instance is used by one thread at a time, any thread.
- `vrt_pose_jobs` poses a range of a frame's instances: a job system splits the instances
  into ranges and runs them on its workers, with the same results as one thread.
- `vrt_set_allocator` is called once, before anything allocates. `vrt_last_error` is per thread.

## Allocation

Creating characters and instances allocates, and so may the first pose of an instance,
the first use of a mixer track, a queue or the crossfade table, and a driven-layer count
above the previous largest one. After that warm-up nothing allocates. The allocator hook
covers every allocation of the shared library on Windows (a DLL replaces `operator new` for
itself only). The static library, and the shared library on other platforms, route their
handles through the hook while the core's containers use the program's `operator new`
(replacing it would affect the whole program).

## ABI rule

- Version `0.y.z` until the format reaches 1.0 (GAME-062). A **patch** changes nothing
  visible. A **minor** version may add functions, enum values and fields at the end of a
  struct that has a `struct_size` member; it never removes, renames or reorders anything,
  never changes a signature or a meaning, and never grows a struct without `struct_size`
  (`vrt_string`, `vrt_bounds`, `vrt_transform`, `vrt_event`, `vrt_draw`, `vrt_draw_range`,
  `vrt_hit`, `vrt_driven_layer`): a new layout of those gets new functions. A **major**
  version may break any of this.
- The caller sets `struct_size` to `sizeof` of the struct it was compiled with. The library
  writes or reads only the fields that size covers, and refuses a size smaller than the
  struct had in the version that introduced it (`VRT_ERROR_INVALID_ARGUMENT`).
- Compare `vrt_library_version()` with the header's `VRT_VERSION`: the major must be equal
  and the library's minor at least the header's.
- Calling convention: the platform C convention, stated as `__cdecl` on Windows.
