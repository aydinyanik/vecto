/*
 * vrt_pose_obj: the C API sample (GAME-070). Loads a binary .vchar, plays one action for
 * some frames as a game loop would, and writes the posed triangles of the last frame as a
 * Wavefront OBJ file: positions and UVs, then the faces of each draw range (one usemtl per
 * atlas page and blend mode, one group per slot). No engine, no window.
 *
 *   vrt_pose_obj <file.vchar> <action> <frame> <out.obj>
 *
 * The OBJ keeps character space (X right, Y down) and the atlas UVs (origin top left), so
 * its numbers equal `vchar pose <file> <action> <frame> --vertices --indices`.
 */
#include "vecto_runtime.h"

#include <stdio.h>
#include <stdlib.h>

static FILE* open_file(const char* path, const char* mode) {
#if defined(_MSC_VER)
  FILE* file = NULL;
  return fopen_s(&file, path, mode) == 0 ? file : NULL;
#else
  return fopen(path, mode);
#endif
}

/* Reads a whole file; the caller frees the result. */
static unsigned char* read_file(const char* path, size_t* size) {
  FILE* file = open_file(path, "rb");
  unsigned char* bytes = NULL;
  long length = 0;
  if (file == NULL) {
    return NULL;
  }
  if (fseek(file, 0, SEEK_END) == 0 && (length = ftell(file)) >= 0 && fseek(file, 0, SEEK_SET) == 0) {
    bytes = (unsigned char*)malloc(length > 0 ? (size_t)length : 1u);
    if (bytes != NULL && fread(bytes, 1, (size_t)length, file) != (size_t)length) {
      free(bytes);
      bytes = NULL;
    }
  }
  fclose(file);
  *size = (size_t)length;
  return bytes;
}

/* Prints the failed call and the library's message; returns nonzero on failure. */
static int failed(vrt_result result, const char* call) {
  if (result == VRT_OK) {
    return 0;
  }
  fprintf(stderr, "vrt_pose_obj: %s failed: %s (%s)\n", call, vrt_result_name(result), vrt_last_error());
  return 1;
}

static const char* blend_name(uint32_t blend) {
  switch (blend) {
    case VRT_BLEND_ADD:
      return "add";
    case VRT_BLEND_MULTIPLY:
      return "multiply";
    case VRT_BLEND_SCREEN:
      return "screen";
    default:
      return "normal";
  }
}

/* Writes the last pose of `instance` as OBJ. */
static int write_obj(const vrt_character* character, const vrt_instance* instance, const char* path,
                     const char* header) {
  vrt_output_sizes sizes;
  vrt_vertex_layout layout;
  float* vertices = NULL;
  uint32_t* indices = NULL;
  vrt_draw* draws = NULL;
  vrt_draw_range* ranges = NULL;
  uint32_t count = 0;
  uint32_t vertex;
  uint32_t range;
  uint32_t draw = 0;
  int status = 1;
  FILE* file = NULL;

  sizes.struct_size = sizeof(sizes);
  if (failed(vrt_instance_get_output_sizes(instance, &sizes), "vrt_instance_get_output_sizes")) {
    return 1;
  }
  /* Caller-owned buffers, sized from the query: x y u v per vertex. */
  vertices = (float*)malloc(sizeof(float) * 4u * (sizes.vertex_count + 1u));
  indices = (uint32_t*)malloc(sizeof(uint32_t) * (sizes.index_count + 1u));
  draws = (vrt_draw*)malloc(sizeof(vrt_draw) * (sizes.draw_count + 1u));
  ranges = (vrt_draw_range*)malloc(sizeof(vrt_draw_range) * (sizes.range_count + 1u));
  if (vertices == NULL || indices == NULL || draws == NULL || ranges == NULL) {
    fprintf(stderr, "vrt_pose_obj: out of memory\n");
    goto done;
  }
  layout.struct_size = sizeof(layout);
  layout.stride = 4u * sizeof(float);
  layout.position_offset = 0;
  layout.position_components = 2;
  layout.uv_offset = 2u * sizeof(float);
  layout.color_offset = VRT_SKIP;
  layout.color_format = VRT_COLOR_FLOAT4;
  layout.flags = 0;
  if (failed(vrt_instance_write_vertices(instance, &layout, vertices, sizes.vertex_count, &count),
             "vrt_instance_write_vertices") ||
      failed(vrt_instance_write_indices(instance, indices, 4, sizes.index_count, &count),
             "vrt_instance_write_indices") ||
      failed(vrt_instance_write_draws(instance, draws, sizes.draw_count, &count), "vrt_instance_write_draws") ||
      failed(vrt_instance_write_draw_ranges(instance, ranges, sizes.range_count, &count),
             "vrt_instance_write_draw_ranges")) {
    goto done;
  }
  file = open_file(path, "w");
  if (file == NULL) {
    fprintf(stderr, "vrt_pose_obj: cannot write %s\n", path);
    goto done;
  }
  fprintf(file, "# %s\n# character space: X right, Y down; atlas UVs: origin top left\n", header);
  for (vertex = 0; vertex < sizes.vertex_count; ++vertex) {
    fprintf(file, "v %.9g %.9g 0\n", vertices[4u * vertex], vertices[4u * vertex + 1u]);
  }
  for (vertex = 0; vertex < sizes.vertex_count; ++vertex) {
    fprintf(file, "vt %.9g %.9g\n", vertices[4u * vertex + 2u], vertices[4u * vertex + 3u]);
  }
  /* One material per draw range (a draw call), one group per drawn slot inside it. */
  for (range = 0; range < sizes.range_count; ++range) {
    const uint32_t end = ranges[range].first_index + ranges[range].index_count;
    fprintf(file, "usemtl page%u_%s\n", (unsigned)ranges[range].page, blend_name(ranges[range].blend));
    for (; draw < sizes.draw_count && draws[draw].first_index < end; ++draw) {
      vrt_string slot;
      uint32_t corner;
      if (failed(vrt_character_name(character, VRT_ELEMENT_SLOT, draws[draw].slot, &slot), "vrt_character_name")) {
        goto done;
      }
      fprintf(file, "g %.*s\n", (int)slot.length, slot.data);
      for (corner = 0; corner + 2u < draws[draw].index_count; corner += 3u) {
        const uint32_t* triangle = indices + draws[draw].first_index + corner;
        fprintf(file, "f %u/%u %u/%u %u/%u\n", (unsigned)triangle[0] + 1u, (unsigned)triangle[0] + 1u,
                (unsigned)triangle[1] + 1u, (unsigned)triangle[1] + 1u, (unsigned)triangle[2] + 1u,
                (unsigned)triangle[2] + 1u);
      }
    }
  }
  status = ferror(file) ? 1 : 0;

done:
  if (file != NULL && fclose(file) != 0) {
    status = 1;
  }
  free(vertices);
  free(indices);
  free(draws);
  free(ranges);
  return status;
}

int main(int argc, char** argv) {
  unsigned char* bytes = NULL;
  size_t size = 0;
  vrt_character* character = NULL;
  vrt_instance* instance = NULL;
  vrt_action_info action;
  vrt_event events[VRT_EVENT_CAPACITY];
  uint32_t action_index = 0;
  uint32_t fired = 0;
  uint32_t total_events = 0;
  double frame = 0.0;
  long step;
  char header[512];
  int status = 1;

  if (argc != 5) {
    fprintf(stderr, "usage: vrt_pose_obj <file.vchar> <action> <frame> <out.obj>\n");
    return 2;
  }
  frame = strtod(argv[3], NULL);
  bytes = read_file(argv[1], &size);
  if (bytes == NULL) {
    fprintf(stderr, "vrt_pose_obj: cannot read %s\n", argv[1]);
    return 1;
  }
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
  /* Time adds up in floating point; seek to the exact frame for the written pose. */
  if (failed(vrt_instance_set_frame(instance, frame), "vrt_instance_set_frame") ||
      failed(vrt_instance_pose(instance, NULL), "vrt_instance_pose")) {
    goto done;
  }
  snprintf(header, sizeof(header), "vrt_pose_obj: %s, action %s, frame %s (%ld frames played, %u events)",
           argv[1], argv[2], argv[3], step, (unsigned)total_events);
  status = write_obj(character, instance, argv[4], header);

done:
  if (instance != NULL) {
    vrt_instance_destroy(instance);
  }
  if (character != NULL) {
    vrt_character_destroy(character);
  }
  free(bytes);
  return status;
}
