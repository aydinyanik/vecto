/*
 * GAME-070: the C API from C. This file is compiled as C99, which proves the header is C,
 * and it calls every function of vecto_runtime.h at least once (the exports test checks
 * that each declared name appears here): success paths on runtime samples, and the error
 * paths (NULL handles, a truncated file, unknown names, too-small buffers).
 *
 *   vecto_runtime_c_api_c_tests <directory with the binary samples>
 */
#include "vecto_runtime.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures = 0;

#define CHECK(condition)                                                    \
  do {                                                                      \
    if (!(condition)) {                                                     \
      fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
      ++failures;                                                           \
    }                                                                       \
  } while (0)

#define CHECK_OK(call) CHECK((call) == VRT_OK)

/* ---- A counting allocator through the hook ---------------------------------------- */

static unsigned long allocations = 0;
static unsigned long releases = 0;

static void* VRT_CALL test_allocate(void* user, size_t size, size_t alignment) {
  unsigned char* raw = (unsigned char*)malloc(size + alignment + sizeof(void*));
  uintptr_t start;
  uintptr_t aligned;
  (void)user;
  if (raw == NULL) {
    return NULL;
  }
  start = (uintptr_t)(raw + sizeof(void*));
  aligned = (start + (uintptr_t)(alignment - 1)) & ~(uintptr_t)(alignment - 1);
  memcpy((void*)(aligned - sizeof(void*)), &raw, sizeof(void*));
  ++allocations;
  return (void*)aligned;
}

static void VRT_CALL test_release(void* user, void* memory, size_t alignment) {
  void* raw;
  (void)user;
  (void)alignment;
  memcpy(&raw, (unsigned char*)memory - sizeof(void*), sizeof(void*));
  ++releases;
  free(raw);
}

/* ---- Files ------------------------------------------------------------------------- */

static unsigned char* read_sample(const char* directory, const char* name, size_t* size) {
  char path[1024];
  FILE* file = NULL;
  unsigned char* bytes = NULL;
  long length = 0;
  snprintf(path, sizeof(path), "%s/%s.vchar", directory, name);
#if defined(_MSC_VER)
  if (fopen_s(&file, path, "rb") != 0) {
    file = NULL;
  }
#else
  file = fopen(path, "rb");
#endif
  if (file == NULL) {
    fprintf(stderr, "cannot read %s\n", path);
    ++failures;
    return NULL;
  }
  if (fseek(file, 0, SEEK_END) == 0 && (length = ftell(file)) > 0 && fseek(file, 0, SEEK_SET) == 0) {
    bytes = (unsigned char*)malloc((size_t)length);
    if (bytes != NULL && fread(bytes, 1, (size_t)length, file) != (size_t)length) {
      free(bytes);
      bytes = NULL;
    }
  }
  fclose(file);
  *size = (size_t)length;
  CHECK(bytes != NULL);
  return bytes;
}

static int same_text(vrt_string text, const char* expected) {
  return text.length == strlen(expected) && (text.length == 0 || memcmp(text.data, expected, text.length) == 0);
}

/* ---- Library and NULL handles --------------------------------------------------------- */

static void library_tests(void) {
  uint32_t major = 9;
  uint32_t minor = 9;
  CHECK(vrt_library_version() == VRT_VERSION);
  CHECK_OK(vrt_format_version(&major, &minor));
  CHECK(major == 0 && minor == 1);
  CHECK((vrt_feature_bits() & 1u) != 0);
  CHECK(strcmp(vrt_feature_name(0), "region_attachments") == 0);
  CHECK(strcmp(vrt_feature_name(63), "") == 0);
  CHECK(strcmp(vrt_result_name(VRT_ERROR_BUFFER_TOO_SMALL), "VRT_ERROR_BUFFER_TOO_SMALL") == 0);
  CHECK(vrt_format_version(NULL, &minor) == VRT_ERROR_INVALID_ARGUMENT);
  CHECK(strstr(vrt_last_error(), "vrt_format_version") != NULL);
}

static void null_handle_tests(void) {
  vrt_character* character = NULL;
  vrt_instance* instance = NULL;
  uint32_t value = 0;
  double number = 0;
  int32_t flag = 0;
  vrt_transform transform;
  vrt_bounds bounds;
  vrt_output_sizes sizes;
  sizes.struct_size = sizeof(sizes);
  CHECK(vrt_character_create(NULL, 10, &character) == VRT_ERROR_INVALID_ARGUMENT);
  CHECK(vrt_character_create("x", 1, NULL) == VRT_ERROR_INVALID_ARGUMENT);
  CHECK(vrt_character_destroy(NULL) == VRT_ERROR_INVALID_ARGUMENT);
  CHECK(vrt_character_prepare(NULL) == VRT_ERROR_INVALID_ARGUMENT);
  CHECK(vrt_character_count(NULL, VRT_ELEMENT_NODE, &value) == VRT_ERROR_INVALID_ARGUMENT);
  CHECK(vrt_instance_create(NULL, &instance) == VRT_ERROR_INVALID_ARGUMENT);
  CHECK(vrt_instance_destroy(NULL) == VRT_ERROR_INVALID_ARGUMENT);
  CHECK(vrt_instance_pose(NULL, &value) == VRT_ERROR_INVALID_ARGUMENT);
  CHECK(vrt_pose_jobs(NULL, 1, 0, 1, NULL) == VRT_ERROR_INVALID_ARGUMENT);
  CHECK(vrt_pose_jobs(&instance, 1, 0, 1, &value) == VRT_ERROR_INVALID_ARGUMENT); /* a NULL instance */
  CHECK(vrt_pose_jobs(NULL, 0, 0, 1, NULL) == VRT_OK);                         /* no jobs */
  CHECK(vrt_instance_advance(NULL, 0.1) == VRT_ERROR_INVALID_ARGUMENT);
  CHECK(vrt_instance_get_time(NULL, &number) == VRT_ERROR_INVALID_ARGUMENT);
  CHECK(vrt_mixer_play(NULL, 0, 0, 0.0) == VRT_ERROR_INVALID_ARGUMENT);
  CHECK(vrt_mixer_get_state(NULL, &flag, &flag) == VRT_ERROR_INVALID_ARGUMENT);
  CHECK(vrt_instance_drain_events(NULL, NULL, 0, &value, NULL) == VRT_ERROR_INVALID_ARGUMENT);
  CHECK(vrt_instance_set_target(NULL, 0, 1.0, 2.0) == VRT_ERROR_INVALID_ARGUMENT);
  CHECK(vrt_instance_set_control(NULL, 0, 1.0) == VRT_ERROR_INVALID_ARGUMENT);
  CHECK(vrt_instance_set_bone_override(NULL, 0, VRT_BONE_ROTATE, 1.0, 0.0, 1.0) == VRT_ERROR_INVALID_ARGUMENT);
  CHECK(vrt_instance_set_deformation(NULL, 0) == VRT_ERROR_INVALID_ARGUMENT);
  CHECK(vrt_secondary_reset(NULL) == VRT_ERROR_INVALID_ARGUMENT);
  CHECK(vrt_instance_get_output_sizes(NULL, &sizes) == VRT_ERROR_INVALID_ARGUMENT);
  CHECK(vrt_instance_write_indices(NULL, NULL, 4, 0, &value) == VRT_ERROR_INVALID_ARGUMENT);
  CHECK(vrt_instance_get_node_transform(NULL, 0, VRT_SPACE_CHARACTER, &transform) == VRT_ERROR_INVALID_ARGUMENT);
  CHECK(vrt_instance_get_pose_bounds(NULL, &bounds) == VRT_ERROR_INVALID_ARGUMENT);
  CHECK(vrt_instance_hit_test(NULL, 0.0, 0.0, NULL, 0, &value) == VRT_ERROR_INVALID_ARGUMENT);
  /* GAME-034: clips, bounds and attach points (success paths: c_api_tests.cpp, sample clip_points). */
  {
    vrt_shape_info shape;
    shape.struct_size = sizeof(shape);
    CHECK(vrt_character_shape(NULL, VRT_ELEMENT_BOUNDS, 0, &shape) == VRT_ERROR_INVALID_ARGUMENT);
    CHECK(vrt_character_shape_data(NULL, VRT_ELEMENT_CLIP, 0, NULL, NULL, NULL) == VRT_ERROR_INVALID_ARGUMENT);
    CHECK(vrt_character_attach_point_node(NULL, 0, &value) == VRT_ERROR_INVALID_ARGUMENT);
    CHECK(vrt_instance_point_in_shape(NULL, VRT_ELEMENT_BOUNDS, 0, 0.0, 0.0, &flag) == VRT_ERROR_INVALID_ARGUMENT);
    CHECK(vrt_instance_hit_test_bounds(NULL, 0.0, 0.0, &value) == VRT_ERROR_INVALID_ARGUMENT);
    CHECK(vrt_instance_get_attach_point_transform(NULL, 0, &transform) == VRT_ERROR_INVALID_ARGUMENT);
    CHECK(vrt_instance_get_shape_inverse_transform(NULL, VRT_ELEMENT_CLIP, 0, &transform) ==
          VRT_ERROR_INVALID_ARGUMENT);
  }
}

/* ---- A truncated or foreign file ------------------------------------------------------- */

static void load_error_tests(const unsigned char* bytes, size_t size) {
  vrt_character* character = NULL;
  unsigned char foreign[64];
  CHECK(vrt_character_create(bytes, 20, &character) == VRT_ERROR_TRUNCATED);
  CHECK(vrt_character_create(bytes, size - 8, &character) != VRT_OK);
  CHECK(character == NULL);
  memset(foreign, 'x', sizeof(foreign));
  CHECK(vrt_character_create(foreign, sizeof(foreign), &character) == VRT_ERROR_BAD_MAGIC);
  CHECK(strstr(vrt_last_error(), "magic") != NULL);
}

/* ---- The character's contents ------------------------------------------------------- */

static void character_tests(vrt_character* character) {
  vrt_character_info info;
  vrt_node_info node;
  vrt_action_info action;
  vrt_event_info event;
  vrt_page_info page;
  vrt_string name;
  uint32_t count = 0;
  uint32_t index = 0;
  info.struct_size = sizeof(info);
  CHECK_OK(vrt_character_get_info(character, &info));
  CHECK(same_text(info.name, "cutout_minimal"));
  CHECK(info.format_major == 0 && info.format_minor == 1 && info.rest_bounds.empty == 0);
  info.struct_size = 4;
  CHECK(vrt_character_get_info(character, &info) == VRT_ERROR_INVALID_ARGUMENT);
  CHECK_OK(vrt_character_prepare(character));

  CHECK_OK(vrt_character_count(character, VRT_ELEMENT_NODE, &count));
  CHECK(count > 0);
  CHECK(vrt_character_count(character, 99, &count) == VRT_ERROR_INVALID_ARGUMENT);
  CHECK_OK(vrt_character_find(character, VRT_ELEMENT_ACTION, "walk", &index));
  CHECK_OK(vrt_character_name(character, VRT_ELEMENT_ACTION, index, &name));
  CHECK(same_text(name, "walk"));
  CHECK(vrt_character_find(character, VRT_ELEMENT_ACTION, "no such action", &index) == VRT_ERROR_NOT_FOUND);
  CHECK(strstr(vrt_last_error(), "no such action") != NULL);
  CHECK(vrt_character_name(character, VRT_ELEMENT_SLOT, 100000, &name) == VRT_ERROR_OUT_OF_RANGE);

  node.struct_size = sizeof(node);
  CHECK_OK(vrt_character_node(character, 0, &node));
  CHECK(node.parent == VRT_NONE);
  action.struct_size = sizeof(action);
  CHECK_OK(vrt_character_find(character, VRT_ELEMENT_ACTION, "walk", &index));
  CHECK_OK(vrt_character_action(character, index, &action));
  CHECK(action.frame_rate > 0.0 && action.duration_frames > 0.0);
  event.struct_size = sizeof(event);
  CHECK_OK(vrt_character_find(character, VRT_ELEMENT_EVENT, "footstep", &index));
  CHECK_OK(vrt_character_event(character, index, &event));
  CHECK(same_text(event.name, "footstep"));
  page.struct_size = sizeof(page);
  CHECK_OK(vrt_character_page(character, 0, &page));
  CHECK(page.width > 0 && page.path.length > 0);
  CHECK(vrt_character_control(character, 0, NULL) == VRT_ERROR_INVALID_ARGUMENT);
  CHECK_OK(vrt_character_count(character, VRT_ELEMENT_TARGET, &count));
  CHECK(count == 0);
  CHECK(vrt_character_target_node(character, 0, &index) == VRT_ERROR_OUT_OF_RANGE);
}

/* ---- Playback, mixer, events and output on cutout_minimal ------------------------------ */

static void playback_tests(vrt_character* character) {
  vrt_instance* instance = NULL;
  vrt_event events[VRT_EVENT_CAPACITY];
  vrt_track_info track;
  vrt_driven_layer layer;
  vrt_output_sizes sizes;
  vrt_vertex_layout layout;
  vrt_draw draws[64];
  vrt_draw_range ranges[64];
  vrt_hit hits[8];
  vrt_bounds bounds;
  vrt_transform transform;
  float vertices[4096];
  uint16_t indices[4096];
  uint32_t walk = 0;
  uint32_t idle = 0;
  uint32_t value = 0;
  uint32_t changed = 0;
  uint32_t fired = 0;
  int32_t active = 0;
  int32_t driven = 0;
  int32_t flag = 0;
  double number = 0;
  double x = 0;
  double y = 0;
  int frame;

  CHECK_OK(vrt_character_find(character, VRT_ELEMENT_ACTION, "walk", &walk));
  CHECK_OK(vrt_character_find(character, VRT_ELEMENT_ACTION, "idle", &idle));
  CHECK_OK(vrt_instance_create(character, &instance));
  CHECK(vrt_character_destroy(character) == VRT_ERROR_STATE);

  CHECK(vrt_instance_get_node_transform(instance, 0, VRT_SPACE_CHARACTER, &transform) == VRT_ERROR_STATE);
  CHECK_OK(vrt_instance_set_action(instance, walk));
  CHECK_OK(vrt_instance_get_action(instance, &value));
  CHECK(value == walk);
  CHECK(vrt_instance_set_action(instance, 100000) == VRT_ERROR_OUT_OF_RANGE);
  CHECK_OK(vrt_instance_set_speed(instance, 2.0));
  CHECK_OK(vrt_instance_get_speed(instance, &number));
  CHECK(number == 2.0);
  CHECK_OK(vrt_instance_set_time(instance, 0.25));
  CHECK_OK(vrt_instance_get_time(instance, &number));
  CHECK(number > 0.24 && number < 0.26);
  CHECK_OK(vrt_instance_set_frame(instance, 0.0));
  CHECK_OK(vrt_instance_get_frame(instance, &number));
  CHECK(number == 0.0);
  CHECK_OK(vrt_instance_set_speed(instance, 1.0));

  /* Single-action playback fires the walk's events. */
  for (frame = 0; frame < 120; ++frame) {
    CHECK_OK(vrt_instance_advance(instance, 1.0 / 30.0));
  }
  CHECK(vrt_instance_drain_events(instance, events, 0, &fired, NULL) == VRT_ERROR_BUFFER_TOO_SMALL);
  CHECK(fired > 0);
  CHECK_OK(vrt_instance_drain_events(instance, events, VRT_EVENT_CAPACITY, &fired, &flag));
  CHECK(fired > 0 && flag == 0 && events[0].name.length > 0 && events[0].track == VRT_NONE);
  CHECK_OK(vrt_instance_drain_events(instance, events, VRT_EVENT_CAPACITY, &fired, NULL));
  CHECK(fired == 0);

  /* The mixer. */
  CHECK_OK(vrt_mixer_set_default_mix(instance, 0.1));
  CHECK_OK(vrt_mixer_get_default_mix(instance, &number));
  CHECK(number == 0.1);
  CHECK_OK(vrt_mixer_set_mix(instance, walk, idle, 0.3));
  CHECK_OK(vrt_mixer_get_mix(instance, walk, idle, &number));
  CHECK(number == 0.3);
  CHECK_OK(vrt_mixer_set_event_threshold(instance, 0.25));
  CHECK_OK(vrt_mixer_get_event_threshold(instance, &number));
  CHECK(number == 0.25);
  CHECK_OK(vrt_mixer_play(instance, 0, walk, VRT_TABLE_MIX));
  CHECK_OK(vrt_mixer_queue(instance, 0, idle, VRT_TABLE_MIX));
  CHECK(vrt_mixer_play(instance, VRT_MAX_TRACKS, walk, 0.0) == VRT_ERROR_OUT_OF_RANGE);
  CHECK_OK(vrt_mixer_set_track(instance, 1, VRT_TRACK_WEIGHT, 0.5));
  CHECK_OK(vrt_mixer_set_track(instance, 1, VRT_TRACK_ADDITIVE, 1.0));
  CHECK_OK(vrt_mixer_set_track(instance, 0, VRT_TRACK_TIME_SCALE, 1.0));
  CHECK_OK(vrt_mixer_set_track(instance, 0, VRT_TRACK_LOOP, 0.0));
  CHECK_OK(vrt_mixer_set_track(instance, 0, VRT_TRACK_TIME, 0.0));
  CHECK(vrt_mixer_set_track(instance, 0, 99, 0.0) == VRT_ERROR_INVALID_ARGUMENT);
  track.struct_size = sizeof(track);
  CHECK_OK(vrt_mixer_get_track(instance, 0, &track));
  CHECK(track.action == walk && track.queue_size == 1 && track.loop == 0);
  CHECK_OK(vrt_mixer_get_state(instance, &active, &driven));
  CHECK(active == 1 && driven == 0);
  for (frame = 0; frame < 90; ++frame) {
    CHECK_OK(vrt_instance_advance(instance, 1.0 / 30.0));
    CHECK_OK(vrt_instance_pose(instance, &changed));
    CHECK_OK(vrt_instance_drain_events(instance, events, VRT_EVENT_CAPACITY, &fired, NULL));
  }
  CHECK_OK(vrt_mixer_clear_track(instance, 1, 0.0));
  layer.action = idle;
  layer.additive = 0;
  layer.time = 0.5;
  layer.weight = 1.0;
  CHECK_OK(vrt_mixer_set_driven(instance, &layer, 1));
  CHECK_OK(vrt_mixer_get_state(instance, &active, &driven));
  CHECK(driven == 1);
  CHECK_OK(vrt_mixer_clear_driven(instance));
  CHECK_OK(vrt_mixer_clear(instance));

  /* Output. */
  CHECK_OK(vrt_instance_set_action(instance, walk));
  CHECK_OK(vrt_instance_pose(instance, &changed));
  CHECK_OK(vrt_instance_pose(instance, &changed));
  CHECK(changed == 0);
  {
    /* The batch entry point: the same pose again changes nothing; entries outside the range stay. */
    vrt_instance* jobs[2];
    uint32_t job_changed[2] = {77u, 77u};
    jobs[0] = instance;
    jobs[1] = instance;
    CHECK_OK(vrt_pose_jobs(jobs, 2, 0, 1, job_changed));
    CHECK(job_changed[0] == 0 && job_changed[1] == 77u);
    CHECK_OK(vrt_pose_jobs(jobs, 2, 2, 5, job_changed)); /* an empty range */
    CHECK(job_changed[0] == 0 && job_changed[1] == 77u);
  }
  sizes.struct_size = sizeof(sizes);
  CHECK_OK(vrt_instance_get_output_sizes(instance, &sizes));
  CHECK(sizes.vertex_count > 0 && sizes.vertex_count * 4u <= 4096u && sizes.draw_count <= 64u);
  layout.struct_size = sizeof(layout);
  layout.stride = 16;
  layout.position_offset = 0;
  layout.position_components = 2;
  layout.uv_offset = 8;
  layout.color_offset = VRT_SKIP;
  layout.color_format = VRT_COLOR_FLOAT4;
  layout.flags = VRT_LAYOUT_FLIP_Y;
  CHECK(vrt_instance_write_vertices(instance, &layout, vertices, 1, &value) == VRT_ERROR_BUFFER_TOO_SMALL);
  CHECK(value == sizes.vertex_count);
  CHECK_OK(vrt_instance_write_vertices(instance, &layout, vertices, 1024, &value));
  layout.stride = 4;
  CHECK(vrt_instance_write_vertices(instance, &layout, vertices, 1024, &value) == VRT_ERROR_INVALID_ARGUMENT);
  CHECK(vrt_instance_write_indices(instance, indices, 2, 0, &value) == VRT_ERROR_BUFFER_TOO_SMALL);
  CHECK(value == sizes.index_count);
  CHECK(vrt_instance_write_indices(instance, indices, 3, 4096, &value) == VRT_ERROR_INVALID_ARGUMENT);
  CHECK_OK(vrt_instance_write_indices(instance, indices, 2, 4096, &value));
  CHECK_OK(vrt_instance_write_draws(instance, draws, 64, &value));
  CHECK(value == sizes.draw_count);
  CHECK_OK(vrt_instance_write_draw_ranges(instance, ranges, 64, &value));
  CHECK(value == sizes.range_count && ranges[0].first_index == 0);
  CHECK_OK(vrt_instance_get_pose_bounds(instance, &bounds));
  CHECK(bounds.empty == 0 && bounds.min_x <= bounds.max_x);
  CHECK_OK(vrt_instance_hit_test(instance, 0.5 * (bounds.min_x + bounds.max_x), 0.5 * (bounds.min_y + bounds.max_y),
                                 hits, 8, &value));
  CHECK_OK(vrt_instance_hit_test(instance, 1.0e9, 1.0e9, hits, 8, &value));
  CHECK(value == 0);
  CHECK_OK(vrt_instance_get_node_transform(instance, 1, VRT_SPACE_LOCAL, &transform));
  CHECK_OK(vrt_instance_get_node_transform(instance, 1, VRT_SPACE_CHARACTER, &transform));
  CHECK_OK(vrt_instance_get_bone_tip(instance, 1, VRT_SPACE_CHARACTER, &x, &y));
  CHECK_OK(vrt_instance_get_bone_tip(instance, 1, VRT_SPACE_LOCAL, &x, &y));
  CHECK(vrt_instance_get_bone_tip(instance, 1, 7, &x, &y) == VRT_ERROR_INVALID_ARGUMENT);

  /* Bone overrides and deformation. */
  CHECK_OK(vrt_instance_set_bone_override(instance, 1, VRT_BONE_ROTATE, 30.0, 0.0, 1.0));
  CHECK_OK(vrt_instance_get_bone_overridden(instance, 1, &flag));
  CHECK(flag == 1);
  CHECK_OK(vrt_instance_pose(instance, &changed));
  CHECK((changed & VRT_CHANGED_TRANSFORMS) != 0);
  CHECK(vrt_instance_set_bone_override(instance, 1, 7, 0.0, 0.0, 1.0) == VRT_ERROR_INVALID_ARGUMENT);
  CHECK_OK(vrt_instance_clear_bone_override(instance, 1, VRT_BONE_ROTATE));
  CHECK_OK(vrt_instance_clear_bone_override(instance, 1, VRT_BONE_ALL));
  CHECK_OK(vrt_instance_clear_bone_overrides(instance));
  CHECK_OK(vrt_instance_set_deformation(instance, VRT_DEFORMATION_SKINNING));
  CHECK_OK(vrt_instance_get_deformation(instance, &flag));
  CHECK(flag == VRT_DEFORMATION_SKINNING);
  CHECK(vrt_instance_set_deformation(instance, 9) == VRT_ERROR_INVALID_ARGUMENT);
  CHECK_OK(vrt_instance_get_deformation_in_effect(instance, &flag));
  CHECK(flag == VRT_DEFORMATION_AUTOMATIC);

  CHECK_OK(vrt_instance_destroy(instance));
}

/* ---- Targets on ik_arm, controls on face_pose, secondary motion on spring_hair --------- */

static void rig_tests(vrt_character* ik, vrt_character* face, vrt_character* hair) {
  vrt_instance* instance = NULL;
  vrt_control_info control;
  vrt_transform placement = {1.0, 0.0, 0.0, 1.0, 100.0, 0.0};
  uint32_t target = 0;
  uint32_t node = 0;
  uint32_t count = 0;
  uint32_t changed = 0;
  int32_t active = 0;
  double x = 0;
  double y = 0;
  double value = 0;

  CHECK_OK(vrt_character_count(ik, VRT_ELEMENT_TARGET, &count));
  CHECK(count > 0);
  CHECK_OK(vrt_character_target_node(ik, target, &node));
  CHECK_OK(vrt_instance_create(ik, &instance));
  CHECK_OK(vrt_instance_set_action(instance, 0));
  CHECK_OK(vrt_instance_set_target(instance, node, 40.0, -20.0));
  CHECK_OK(vrt_instance_set_target_rotation(instance, node, 15.0));
  CHECK_OK(vrt_instance_pose(instance, &changed));
  CHECK_OK(vrt_instance_clear_target(instance, node));
  CHECK_OK(vrt_instance_clear_targets(instance));
  CHECK(vrt_instance_set_target(instance, 100000, 0.0, 0.0) == VRT_ERROR_OUT_OF_RANGE);
  CHECK_OK(vrt_instance_destroy(instance));

  control.struct_size = sizeof(control);
  CHECK_OK(vrt_character_control(face, 0, &control));
  CHECK(control.max_x >= control.min_x);
  CHECK_OK(vrt_instance_create(face, &instance));
  CHECK_OK(vrt_instance_set_control(instance, 0, control.max_x));
  CHECK_OK(vrt_instance_pose(instance, &changed));
  CHECK_OK(vrt_instance_get_control(instance, 0, &x, &y));
  CHECK(x == control.max_x);
  CHECK_OK(vrt_instance_set_control_2d(instance, 0, control.min_x, 0.0));
  CHECK_OK(vrt_instance_clear_control(instance, 0));
  CHECK_OK(vrt_instance_clear_controls(instance));
  CHECK(vrt_instance_set_control(instance, 5, 1.0) == VRT_ERROR_OUT_OF_RANGE);
  CHECK_OK(vrt_instance_destroy(instance));

  CHECK_OK(vrt_instance_create(hair, &instance));
  CHECK_OK(vrt_secondary_get_active(instance, &active));
  CHECK(active == 1);
  CHECK_OK(vrt_secondary_set(instance, VRT_SECONDARY_PREROLL, 0.5));
  CHECK_OK(vrt_secondary_get(instance, VRT_SECONDARY_PREROLL, &value));
  CHECK(value == 0.5);
  CHECK_OK(vrt_secondary_set(instance, VRT_SECONDARY_TELEPORT_DISTANCE, 500.0));
  CHECK_OK(vrt_secondary_set(instance, VRT_SECONDARY_WORLD_GRAVITY, 1.0));
  CHECK_OK(vrt_secondary_get(instance, VRT_SECONDARY_WORLD_GRAVITY, &value));
  CHECK(value == 1.0);
  CHECK(vrt_secondary_set(instance, 42, 1.0) == VRT_ERROR_INVALID_ARGUMENT);
  CHECK_OK(vrt_secondary_set_placement(instance, &placement));
  CHECK_OK(vrt_instance_pose(instance, &changed));
  placement.tx = 140.0;
  CHECK_OK(vrt_secondary_set_placement(instance, &placement));
  CHECK_OK(vrt_secondary_advance(instance, 1.0 / 60.0));
  CHECK_OK(vrt_instance_pose(instance, &changed));
  CHECK_OK(vrt_secondary_reset(instance));
  CHECK_OK(vrt_instance_destroy(instance));
}

int main(int argc, char** argv) {
  vrt_allocator allocator;
  const char* names[4] = {"cutout_minimal", "ik_arm", "face_pose", "spring_hair"};
  unsigned char* bytes[4] = {NULL, NULL, NULL, NULL};
  size_t sizes[4] = {0, 0, 0, 0};
  vrt_character* characters[4] = {NULL, NULL, NULL, NULL};
  int index;
  if (argc != 2) {
    fprintf(stderr, "usage: vecto_runtime_c_api_c_tests <directory with the binary samples>\n");
    return 2;
  }
  allocator.struct_size = sizeof(allocator);
  allocator.user = NULL;
  allocator.allocate = test_allocate;
  allocator.release = test_release;
  CHECK_OK(vrt_set_allocator(&allocator));
  library_tests();
  null_handle_tests();
  for (index = 0; index < 4; ++index) {
    bytes[index] = read_sample(argv[1], names[index], &sizes[index]);
    if (bytes[index] == NULL) {
      return 1;
    }
    CHECK_OK(vrt_character_create(bytes[index], sizes[index], &characters[index]));
  }
  CHECK(vrt_set_allocator(NULL) == VRT_ERROR_STATE);
  load_error_tests(bytes[0], sizes[0]);
  if (failures == 0) {
    character_tests(characters[0]);
    playback_tests(characters[0]);
    rig_tests(characters[1], characters[2], characters[3]);
  }
  for (index = 0; index < 4; ++index) {
    if (characters[index] != NULL) {
      CHECK_OK(vrt_character_destroy(characters[index]));
    }
    free(bytes[index]);
  }
  CHECK(allocations > 0 && allocations == releases);
  if (failures != 0) {
    fprintf(stderr, "vecto_runtime_c_api_c_tests: %d checks failed\n", failures);
    return 1;
  }
  printf("vecto_runtime_c_api_c_tests: all checks passed (%lu allocations through the hook)\n", allocations);
  return 0;
}
