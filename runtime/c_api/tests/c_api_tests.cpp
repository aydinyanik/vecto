// GAME-070: the C API from C++. On every runtime sample, results through the C API equal the
// core's results bit for bit (vertices, indices, draws, world transforms, events) under
// single-action playback, the mixer and secondary motion; several threads posing instances
// of one character equal the single-thread result bit for bit; the vertex layouts and the
// remaining error paths.
//
//   vecto_runtime_c_api_tests <runtime/samples directory>

#include "vecto_runtime.h"

#include "../../tests/check.hpp"
#include "vecto_runtime/instance.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <cstring>
#include <filesystem>
#include <limits>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace vecto_runtime;

struct Sample {
  std::string name;
  std::vector<std::uint8_t> bytes;
};

std::vector<Sample> load_samples(const std::string& directory) {
  std::vector<Sample> samples;
  for (const auto& entry : std::filesystem::directory_iterator(directory)) {
    const std::string file = entry.path().filename().string();
    const std::string suffix = ".vchar.json";
    if (file.size() <= suffix.size() || file.compare(file.size() - suffix.size(), suffix.size(), suffix) != 0) {
      continue;
    }
    tools::CharacterData data;
    std::string error;
    if (!tools::read_json(test::read_text(entry.path().string()), data, error)) {
      test::report_failure(__FILE__, __LINE__, file + ": " + error);
      continue;
    }
    samples.push_back(Sample{file.substr(0, file.size() - suffix.size()), tools::encode_binary(data)});
  }
  return samples;
}

// The C API's output of the last pose, read through its writers.
struct Output {
  std::vector<Vertex> vertices;
  std::vector<std::uint32_t> indices;
  std::vector<vrt_draw> draws;
};

Output read_output(const vrt_instance* instance) {
  Output out;
  vrt_output_sizes sizes{};
  sizes.struct_size = sizeof(sizes);
  VR_CHECK(vrt_instance_get_output_sizes(instance, &sizes) == VRT_OK);
  out.vertices.resize(sizes.vertex_count);
  out.indices.resize(sizes.index_count);
  out.draws.resize(sizes.draw_count);
  // The core's Vertex layout: x y u v r g b a.
  const vrt_vertex_layout layout{sizeof(vrt_vertex_layout), sizeof(Vertex), 0, 2, 8, 16, VRT_COLOR_FLOAT4, 0};
  std::uint32_t count = 0;
  VR_CHECK(vrt_instance_write_vertices(instance, &layout, out.vertices.data(), sizes.vertex_count, &count) == VRT_OK);
  VR_CHECK(vrt_instance_write_indices(instance, out.indices.data(), 4, sizes.index_count, &count) == VRT_OK);
  VR_CHECK(vrt_instance_write_draws(instance, out.draws.data(), sizes.draw_count, &count) == VRT_OK);
  return out;
}

bool same_output(const Output& api, const Pose& core, const vrt_instance* instance) {
  if (api.vertices.size() != core.vertices().size() || api.indices.size() != core.indices().size() ||
      api.draws.size() != core.draws().size()) {
    return false;
  }
  if (!api.vertices.empty() &&
      std::memcmp(api.vertices.data(), core.vertices().data(), core.vertices().size_bytes()) != 0) {
    return false;
  }
  if (!api.indices.empty() && std::memcmp(api.indices.data(), core.indices().data(), core.indices().size_bytes()) != 0) {
    return false;
  }
  for (std::size_t index = 0; index < api.draws.size(); ++index) {
    const DrawItem& draw = core.draws()[index];
    const vrt_draw& mine = api.draws[index];
    if (mine.slot != draw.slot || mine.attachment != draw.attachment || mine.page != draw.page ||
        mine.blend != static_cast<std::uint32_t>(draw.blend) || mine.first_index != draw.first_index ||
        mine.index_count != draw.index_count) {
      return false;
    }
  }
  // World transforms: the core's float Affine is its double joint frame rounded.
  for (std::uint32_t node = 0; node < core.world().size(); ++node) {
    vrt_transform frame{};
    if (vrt_instance_get_node_transform(instance, node, VRT_SPACE_CHARACTER, &frame) != VRT_OK) {
      return false;
    }
    const Affine& world = core.world()[node];
    const float values[6] = {static_cast<float>(frame.a), static_cast<float>(frame.b), static_cast<float>(frame.c),
                             static_cast<float>(frame.d), static_cast<float>(frame.tx), static_cast<float>(frame.ty)};
    if (std::memcmp(values, &world, sizeof(values)) != 0) {
      return false;
    }
  }
  return true;
}

bool same_events(vrt_instance* instance, Instance& core) {
  vrt_event events[VRT_EVENT_CAPACITY];
  std::uint32_t count = 0;
  if (vrt_instance_drain_events(instance, events, VRT_EVENT_CAPACITY, &count, nullptr) != VRT_OK) {
    return false;
  }
  const auto fired = core.events().events();
  bool same = fired.size() == count;
  for (std::uint32_t index = 0; same && index < count; ++index) {
    same = events[index].event == fired[index].event && events[index].key == fired[index].key &&
           events[index].action == fired[index].action && events[index].frame == fired[index].frame &&
           events[index].weight == fired[index].weight && events[index].integer == fired[index].integer;
  }
  core.events().clear();
  return same;
}

// One sample: single-action playback of every action, then the mixer, compared every frame.
void compare_sample(const Sample& sample) {
  Character character;
  if (!Character::load(sample.bytes, character).ok()) {
    test::report_failure(__FILE__, __LINE__, sample.name + ": the core does not load it");
    return;
  }
  vrt_character* api_character = nullptr;
  VR_CHECK(vrt_character_create(sample.bytes.data(), sample.bytes.size(), &api_character) == VRT_OK);
  if (api_character == nullptr) {
    return;
  }
  std::uint32_t count = 0;
  VR_CHECK(vrt_character_count(api_character, VRT_ELEMENT_NODE, &count) == VRT_OK && count == character.node_count());
  VR_CHECK(vrt_character_count(api_character, VRT_ELEMENT_ACTION, &count) == VRT_OK &&
           count == character.action_count());
  vrt_instance* instance = nullptr;
  VR_CHECK(vrt_instance_create(api_character, &instance) == VRT_OK);
  Instance core(character);
  Pose pose;
  std::uint32_t mismatches = 0;
  const double step = 1.0 / 60.0;
  for (std::uint32_t action = 0; action < character.action_count(); ++action) {
    VR_CHECK(vrt_instance_set_action(instance, action) == VRT_OK);
    core.set_action_index(action);
    for (int frame = 0; frame < 150; ++frame) {
      VR_CHECK(vrt_instance_advance(instance, step) == VRT_OK);
      core.advance(step);
      core.secondary_motion().advance(step);
      VR_CHECK(vrt_instance_pose(instance, nullptr) == VRT_OK);
      core.pose(pose);
      mismatches += same_output(read_output(instance), pose, instance) ? 0 : 1;
      mismatches += same_events(instance, core) ? 0 : 1;
    }
  }
  // The mixer: every action on track 0 in turn, crossfading, the first one additive on track 1.
  if (character.action_count() > 0) {
    VR_CHECK(vrt_mixer_set_default_mix(instance, 0.2) == VRT_OK);
    core.mixer().set_default_mix(0.2);
    VR_CHECK(vrt_mixer_set_track(instance, 1, VRT_TRACK_ADDITIVE, 1.0) == VRT_OK);
    VR_CHECK(vrt_mixer_set_track(instance, 1, VRT_TRACK_WEIGHT, 0.5) == VRT_OK);
    VR_CHECK(vrt_mixer_play(instance, 1, 0, VRT_TABLE_MIX) == VRT_OK);
    core.mixer().set_track_additive(1, true);
    core.mixer().set_track_weight(1, 0.5);
    core.mixer().play(1, 0u);
    for (std::uint32_t action = 0; action < character.action_count(); ++action) {
      VR_CHECK(vrt_mixer_play(instance, 0, action, VRT_TABLE_MIX) == VRT_OK);
      core.mixer().play(0, action);
      for (int frame = 0; frame < 60; ++frame) {
        VR_CHECK(vrt_instance_advance(instance, step) == VRT_OK);
        core.mixer().advance(step);
        core.secondary_motion().advance(step);
        VR_CHECK(vrt_instance_pose(instance, nullptr) == VRT_OK);
        core.pose(pose);
        mismatches += same_output(read_output(instance), pose, instance) ? 0 : 1;
        mismatches += same_events(instance, core) ? 0 : 1;
      }
    }
  }
  if (mismatches != 0) {
    test::report_failure(__FILE__, __LINE__,
                         sample.name + ": " + std::to_string(mismatches) + " frames differ from the core");
  }
  VR_CHECK(vrt_instance_destroy(instance) == VRT_OK);
  VR_CHECK(vrt_character_destroy(api_character) == VRT_OK);
}

// 200 frames of the first action through one instance; returns every frame's vertex bytes.
std::vector<std::uint8_t> play(const vrt_character* character) {
  std::vector<std::uint8_t> frames;
  vrt_instance* instance = nullptr;
  if (vrt_instance_create(character, &instance) != VRT_OK) {
    return frames;
  }
  (void)vrt_instance_set_action(instance, 0);
  for (int frame = 0; frame < 200; ++frame) {
    (void)vrt_instance_advance(instance, 1.0 / 60.0);
    (void)vrt_instance_pose(instance, nullptr);
    const Output output = read_output(instance);
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(output.vertices.data());
    frames.insert(frames.end(), bytes, bytes + output.vertices.size() * sizeof(Vertex));
  }
  (void)vrt_instance_destroy(instance);
  return frames;
}

// Several threads pose instances of one shared character (Live Mesh factors are made lazily
// and shared) and get the single-thread result bit for bit.
void threading(const Sample& sample) {
  vrt_character* character = nullptr;
  VR_CHECK(vrt_character_create(sample.bytes.data(), sample.bytes.size(), &character) == VRT_OK);
  if (character == nullptr) {
    return;
  }
  constexpr int kThreads = 6;
  std::vector<std::vector<std::uint8_t>> results(kThreads);
  std::vector<std::thread> threads;
  for (int thread = 0; thread < kThreads; ++thread) {
    threads.emplace_back([&results, character, thread] { results[thread] = play(character); });
  }
  for (std::thread& thread : threads) {
    thread.join();
  }
  const std::vector<std::uint8_t> single = play(character);
  VR_CHECK(!single.empty());
  for (const std::vector<std::uint8_t>& result : results) {
    VR_CHECK(result == single);
  }
  // LEFTOVERS-1: the same instances posed each frame through vrt_pose_jobs, the jobs split in
  // two ranges on two threads, give the single-thread result and changed bits too.
  std::vector<vrt_instance*> instances(kThreads, nullptr);
  for (vrt_instance*& instance : instances) {
    VR_CHECK(vrt_instance_create(character, &instance) == VRT_OK && instance != nullptr);
    if (instance == nullptr) {
      return;
    }
    (void)vrt_instance_set_action(instance, 0);
  }
  std::vector<std::vector<std::uint8_t>> batched(kThreads);
  std::vector<std::uint32_t> changed(kThreads, 0);
  std::uint32_t first_changed = 0;
  for (int frame = 0; frame < 200; ++frame) {
    for (vrt_instance* instance : instances) {
      (void)vrt_instance_advance(instance, 1.0 / 60.0);
    }
    constexpr std::uint32_t kSplit = 2;
    std::thread worker([&] {
      VR_CHECK(vrt_pose_jobs(instances.data(), kThreads, kSplit, kThreads, changed.data()) == VRT_OK);
    });
    VR_CHECK(vrt_pose_jobs(instances.data(), kThreads, 0, kSplit, changed.data()) == VRT_OK);
    worker.join();
    if (frame == 0) {
      first_changed = changed[0];
    }
    for (int job = 0; job < kThreads; ++job) {
      const Output output = read_output(instances[job]);
      const auto* bytes = reinterpret_cast<const std::uint8_t*>(output.vertices.data());
      batched[job].insert(batched[job].end(), bytes, bytes + output.vertices.size() * sizeof(Vertex));
      VR_CHECK(changed[job] == changed[0]);
    }
  }
  VR_CHECK(first_changed == (VRT_CHANGED_VERTICES | VRT_CHANGED_INDICES | VRT_CHANGED_TRANSFORMS));
  for (const std::vector<std::uint8_t>& result : batched) {
    VR_CHECK(result == single);
  }
  for (vrt_instance* instance : instances) {
    VR_CHECK(vrt_instance_destroy(instance) == VRT_OK);
  }
  VR_CHECK(vrt_character_destroy(character) == VRT_OK);
}

// Layout options and the remaining error paths on one sample.
void layouts_and_errors(const Sample& sample) {
  // Every truncation fails cleanly.
  vrt_character* character = nullptr;
  for (std::size_t size = 0; size < sample.bytes.size(); size += 1 + sample.bytes.size() / 37) {
    VR_CHECK(vrt_character_create(sample.bytes.data(), size, &character) != VRT_OK);
    VR_CHECK(character == nullptr);
  }
  VR_CHECK(vrt_character_create(sample.bytes.data(), sample.bytes.size(), &character) == VRT_OK);
  vrt_instance* instance = nullptr;
  VR_CHECK(vrt_instance_create(character, &instance) == VRT_OK);
  VR_CHECK(vrt_instance_set_action(instance, 0) == VRT_OK);
  VR_CHECK(vrt_instance_set_frame(instance, 3.5) == VRT_OK);
  VR_CHECK(vrt_instance_pose(instance, nullptr) == VRT_OK);
  const Output reference = read_output(instance);
  const std::uint32_t vertex_count = static_cast<std::uint32_t>(reference.vertices.size());

  // x y z, flipped v, RGBA8 colour, in a 24-byte stride.
  struct Packed {
    float x, y, z;
    float u, v;
    std::uint8_t rgba[4];
  };
  static_assert(sizeof(Packed) == 24);
  std::vector<Packed> packed(vertex_count);
  const vrt_vertex_layout layout{sizeof(vrt_vertex_layout), sizeof(Packed), 0, 3, 12, 20, VRT_COLOR_RGBA8,
                                 VRT_LAYOUT_FLIP_Y | VRT_LAYOUT_FLIP_V};
  std::uint32_t count = 0;
  VR_CHECK(vrt_instance_write_vertices(instance, &layout, packed.data(), vertex_count, &count) == VRT_OK);
  for (std::uint32_t index = 0; index < vertex_count; ++index) {
    const Vertex& vertex = reference.vertices[index];
    VR_CHECK(packed[index].x == vertex.x && packed[index].y == -vertex.y && packed[index].z == 0.0f);
    VR_CHECK(packed[index].u == vertex.u && packed[index].v == 1.0f - vertex.v);
    VR_CHECK(packed[index].rgba[3] == static_cast<std::uint8_t>(vertex.a * 255.0f + 0.5f));
  }
  std::vector<std::uint16_t> short_indices(reference.indices.size());
  VR_CHECK(vrt_instance_write_indices(instance, short_indices.data(), 2,
                                      static_cast<std::uint32_t>(short_indices.size()), &count) == VRT_OK);
  for (std::size_t index = 0; index < short_indices.size(); ++index) {
    VR_CHECK(short_indices[index] == reference.indices[index]);
  }
  // Too-small buffers report the needed size.
  vrt_draw_range range{};
  VR_CHECK(vrt_instance_write_draws(instance, nullptr, 0, &count) == VRT_ERROR_BUFFER_TOO_SMALL);
  VR_CHECK(count == reference.draws.size());
  VR_CHECK(vrt_instance_write_draw_ranges(instance, nullptr, 0, &count) == VRT_ERROR_BUFFER_TOO_SMALL);
  VR_CHECK(count >= 1 && count <= reference.draws.size());
  VR_CHECK(vrt_instance_write_draw_ranges(instance, &range, 0, &count) == VRT_ERROR_BUFFER_TOO_SMALL);
  // Bad layouts and arguments.
  vrt_vertex_layout bad = layout;
  bad.position_components = 4;
  VR_CHECK(vrt_instance_write_vertices(instance, &bad, packed.data(), vertex_count, &count) ==
           VRT_ERROR_INVALID_ARGUMENT);
  bad = layout;
  bad.struct_size = 8;
  VR_CHECK(vrt_instance_write_vertices(instance, &bad, packed.data(), vertex_count, &count) ==
           VRT_ERROR_INVALID_ARGUMENT);
  VR_CHECK(vrt_instance_set_time(instance, std::numeric_limits<double>::quiet_NaN()) == VRT_ERROR_INVALID_ARGUMENT);
  VR_CHECK(vrt_mixer_queue(instance, 0, VRT_NONE, 0.0) == VRT_ERROR_OUT_OF_RANGE);
  VR_CHECK(vrt_mixer_play(instance, 0, 0, -2.0) == VRT_ERROR_INVALID_ARGUMENT);
  VR_CHECK(vrt_character_find(character, VRT_ELEMENT_SLOT, "", &count) == VRT_ERROR_NOT_FOUND);
  vrt_allocator allocator{};
  VR_CHECK(vrt_set_allocator(&allocator) == VRT_ERROR_STATE);
  VR_CHECK(vrt_instance_destroy(instance) == VRT_OK);
  VR_CHECK(vrt_character_destroy(character) == VRT_OK);
}

// GAME-034: clips, bounds and attach points through the C API (sample clip_points; its Arm turns
// 90 degrees by frame 10).
void clips_bounds_points(const Sample& sample) {
  vrt_character* character = nullptr;
  VR_CHECK(vrt_character_create(sample.bytes.data(), sample.bytes.size(), &character) == VRT_OK);
  std::uint32_t count = 0;
  VR_CHECK(vrt_character_count(character, VRT_ELEMENT_CLIP, &count) == VRT_OK && count == 1);
  VR_CHECK(vrt_character_count(character, VRT_ELEMENT_BOUNDS, &count) == VRT_OK && count == 2);
  VR_CHECK(vrt_character_count(character, VRT_ELEMENT_ATTACH_POINT, &count) == VRT_OK && count == 1);
  std::uint32_t hand_box = VRT_NONE;
  VR_CHECK(vrt_character_find(character, VRT_ELEMENT_BOUNDS, "Hand Box", &hand_box) == VRT_OK && hand_box == 1);
  vrt_shape_info info{};
  info.struct_size = sizeof(info);
  VR_CHECK(vrt_character_shape(character, VRT_ELEMENT_CLIP, 0, &info) == VRT_OK);
  VR_CHECK(info.contour_count == 1 && info.point_count == 4 && info.slot_count == 1);
  std::uint32_t points[1] = {};
  float xy[8] = {};
  std::uint32_t slots[1] = {VRT_NONE};
  VR_CHECK(vrt_character_shape_data(character, VRT_ELEMENT_CLIP, 0, points, xy, slots) == VRT_OK);
  VR_CHECK(points[0] == 4 && xy[1] == -16.0f && slots[0] == 1);

  vrt_instance* instance = nullptr;
  VR_CHECK(vrt_instance_create(character, &instance) == VRT_OK);
  std::uint32_t hit = 0;
  VR_CHECK(vrt_instance_hit_test_bounds(instance, 0.0, 70.0, &hit) == VRT_ERROR_STATE);  // not posed yet
  std::uint32_t swing = VRT_NONE;
  VR_CHECK(vrt_character_find(character, VRT_ELEMENT_ACTION, "swing", &swing) == VRT_OK);
  VR_CHECK(vrt_instance_set_action(instance, swing) == VRT_OK);
  VR_CHECK(vrt_instance_set_frame(instance, 10.0) == VRT_OK);
  std::uint32_t changed = 0;
  VR_CHECK(vrt_instance_pose(instance, &changed) == VRT_OK);
  VR_CHECK(vrt_instance_hit_test_bounds(instance, 0.0, 70.0, &hit) == VRT_OK && hit == hand_box);
  VR_CHECK(vrt_instance_hit_test_bounds(instance, 100.0, 100.0, &hit) == VRT_OK && hit == VRT_NONE);
  int32_t inside = 0;
  VR_CHECK(vrt_instance_point_in_shape(instance, VRT_ELEMENT_CLIP, 0, 55.0, 0.0, &inside) == VRT_OK && inside == 1);
  vrt_transform frame{};
  VR_CHECK(vrt_instance_get_attach_point_transform(instance, 0, &frame) == VRT_OK);
  VR_CHECK_NEAR(frame.tx, 0.0, 1e-4);
  VR_CHECK_NEAR(frame.ty, 70.0, 1e-4);
  VR_CHECK(vrt_instance_get_shape_inverse_transform(instance, VRT_ELEMENT_BOUNDS, hand_box, &frame) == VRT_OK);
  VR_CHECK_NEAR(frame.a * 0.0 + frame.c * 70.0 + frame.tx, 40.0, 1e-4);
  VR_CHECK(vrt_instance_destroy(instance) == VRT_OK);
  VR_CHECK(vrt_character_destroy(character) == VRT_OK);
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: vecto_runtime_c_api_tests <samples directory>\n");
    return 2;
  }
  const std::vector<Sample> samples = load_samples(argv[1]);
  VR_CHECK(samples.size() >= 15);
  for (const Sample& sample : samples) {
    compare_sample(sample);
    if (sample.name == "live_arm" || sample.name == "spring_hair" || sample.name == "both_arm") {
      threading(sample);
    }
    if (sample.name == "weighted_arm") {
      layouts_and_errors(sample);
    }
    if (sample.name == "clip_points") {
      clips_bounds_points(sample);  // GAME-034
    }
  }
  return test::finish("vecto_runtime_c_api_tests");
}
