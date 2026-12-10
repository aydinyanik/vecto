# The C API

Besides the Godot addon, the runtime has a plain C99 interface, `vecto_runtime.h`, for engines
and tools that cannot link C++: a native plugin for another engine, a web player, a scripting
language. The rules (libraries, ownership, threading, allocation, versioning) are in
[c_api/README.md](../c_api/README.md); the header documents every function.

## In short

- Two libraries: a static one (`vecto_runtime_c`, define `VRT_STATIC`) and a shared one
  (`vecto_runtime.dll`, `libvecto_runtime.so` or `.dylib`) that exports exactly the `vrt_`
  functions.
- Opaque handles: a **character** (the loaded file, immutable, shared between threads) and
  **instances** (one posed copy each, used by one thread at a time).
- Every function returns a `vrt_result`. `vrt_result_name()` and `vrt_last_error()` describe a
  failure.
- The caller owns the file bytes (they must stay alive while the character exists) and every
  output buffer. A writer that gets a too small buffer returns `VRT_ERROR_BUFFER_TOO_SMALL`
  with the count it needs.
- After an instance's first two poses nothing allocates.
- The C API reads the binary `.vchar` only, not the JSON form.

## A game loop

From the sample `c_api/sample/vrt_pose_obj.c`, which plays an Action and writes the posed
triangles as an OBJ file:

<!-- snippet: c_api/sample/vrt_pose_obj.c -->
```c
  /* The character reads `bytes` in place: they stay alive until it is destroyed. */
  if (failed(vrt_character_create(bytes, size, &character), "vrt_character_create") ||
      failed(vrt_character_find(character, VRT_ELEMENT_ACTION, argv[2], &action_index), "vrt_character_find") ||
      failed(vrt_instance_create(character, &instance), "vrt_instance_create") ||
      failed(vrt_instance_set_action(instance, action_index), "vrt_instance_set_action")) {
    goto done;
  }
  action.struct_size = sizeof(action);
  if (failed(vrt_character_action(character, action_index, &action), "vrt_character_action")) {
    goto done;
  }
  /* The game loop: one action frame per step, posing and draining events each time. */
  for (step = 0; step < (long)frame; ++step) {
    uint32_t changed = 0;
    if (failed(vrt_instance_advance(instance, 1.0 / action.frame_rate), "vrt_instance_advance") ||
        failed(vrt_instance_pose(instance, &changed), "vrt_instance_pose") ||
        failed(vrt_instance_drain_events(instance, events, VRT_EVENT_CAPACITY, &fired, NULL),
               "vrt_instance_drain_events")) {
      goto done;
    }
    total_events += fired;
  }
```

After posing, `vrt_instance_get_output_sizes` gives the buffer sizes, and
`vrt_instance_write_vertices`, `vrt_instance_write_indices`, `vrt_instance_write_draws` and
`vrt_instance_write_draw_ranges` fill the caller's buffers: vertices in a layout the caller
describes, indices, and the lists that say which atlas page and blend mode each run of
triangles uses.

## What is verified

The C API is built and tested on Windows with clang-cl and with MSVC: its tests include a C
test program, an allocation test over several hundred frames, the exports of the shared
library, and the sample's output compared with `vchar pose`. Linux, macOS, Android, iOS and Web
builds have not run.

The C API has no culling-rectangle function; an engine binding computes its own.
