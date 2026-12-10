// GAME-070: no heap allocation per frame through the C API after warm-up. A counting
// allocator goes in through vrt_set_allocator; this executable's global operator new counts
// too (in the static variant the core's containers use it). Over 300 frames that use the
// mixer (crossfades and a queue), events, a target, a control, Live Mesh and a weighted mesh,
// secondary motion and every output function, neither may count a single allocation.
//
//   vecto_runtime_c_api_alloc_tests <runtime/samples directory>

#include "vecto_runtime.h"

#include "../../tests/check.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>
#include <vector>

namespace {

std::atomic<std::size_t> hook_allocations{0};
std::atomic<std::size_t> hook_releases{0};
std::atomic<std::size_t> global_allocations{0};

void* counted(std::size_t size) {
  ++global_allocations;
  void* memory = std::malloc(size == 0 ? 1 : size);
  if (memory == nullptr) {
    std::abort();
  }
  return memory;
}

void* VRT_CALL hook_allocate(void*, size_t size, size_t alignment) {
  ++hook_allocations;
  // Over-allocates to honour any alignment and keeps the raw pointer in front of the block.
  auto* raw = static_cast<unsigned char*>(std::malloc(size + alignment + sizeof(void*)));
  if (raw == nullptr) {
    return nullptr;
  }
  const auto start = reinterpret_cast<std::uintptr_t>(raw + sizeof(void*));
  const std::uintptr_t aligned = (start + alignment - 1) & ~static_cast<std::uintptr_t>(alignment - 1);
  std::memcpy(reinterpret_cast<void*>(aligned - sizeof(void*)), &raw, sizeof(void*));
  return reinterpret_cast<void*>(aligned);
}

void VRT_CALL hook_release(void*, void* memory, size_t) {
  ++hook_releases;
  void* raw = nullptr;
  std::memcpy(&raw, static_cast<unsigned char*>(memory) - sizeof(void*), sizeof(void*));
  std::free(raw);
}

std::vector<std::uint8_t> sample_bytes(const std::string& directory, const char* name) {
  vecto_runtime::tools::CharacterData data;
  std::string error;
  const std::string path = directory + "/" + name + ".vchar.json";
  if (!vecto_runtime::tools::read_json(vecto_runtime::test::read_text(path), data, error)) {
    vecto_runtime::test::report_failure(__FILE__, __LINE__, path + ": " + error);
    return {};
  }
  return vecto_runtime::tools::encode_binary(data);
}

// Caller-owned output buffers, sized once.
struct Buffers {
  std::vector<float> vertices = std::vector<float>(65536);
  std::vector<std::uint32_t> indices = std::vector<std::uint32_t>(65536);
  std::vector<vrt_draw> draws = std::vector<vrt_draw>(1024);
  std::vector<vrt_draw_range> ranges = std::vector<vrt_draw_range>(1024);
  vrt_event events[VRT_EVENT_CAPACITY];
  vrt_hit hits[16];
};

struct Player {
  vrt_instance* instance = nullptr;
  std::uint32_t target_node = VRT_NONE;
  bool control = false;
  bool mixer = false;
};

// One game frame of one instance.
void frame(Player& player, int index, Buffers& buffers) {
  vrt_instance* instance = player.instance;
  if (player.mixer && index % 40 == 0) {
    // Crossfade between the first two actions and queue the first again.
    VR_CHECK(vrt_mixer_play(instance, 0, static_cast<std::uint32_t>((index / 40) % 2), 0.25) == VRT_OK);
    VR_CHECK(vrt_mixer_queue(instance, 0, 0, VRT_TABLE_MIX) == VRT_OK);
  }
  if (player.target_node != VRT_NONE) {
    VR_CHECK(vrt_instance_set_target(instance, player.target_node, 30.0 + index % 17, -10.0 - index % 11) == VRT_OK);
  }
  if (player.control) {
    VR_CHECK(vrt_instance_set_control(instance, 0, (index % 10) / 10.0) == VRT_OK);
  }
  const vrt_transform placement{1.0, 0.0, 0.0, 1.0, static_cast<double>(index % 50), 0.0};
  VR_CHECK(vrt_secondary_set_placement(instance, &placement) == VRT_OK);
  VR_CHECK(vrt_instance_advance(instance, 1.0 / 60.0) == VRT_OK);
  std::uint32_t changed = 0;
  VR_CHECK(vrt_instance_pose(instance, &changed) == VRT_OK);
  std::uint32_t count = 0;
  int32_t overflowed = 0;
  VR_CHECK(vrt_instance_drain_events(instance, buffers.events, VRT_EVENT_CAPACITY, &count, &overflowed) == VRT_OK);
  vrt_output_sizes sizes{};
  sizes.struct_size = sizeof(sizes);
  VR_CHECK(vrt_instance_get_output_sizes(instance, &sizes) == VRT_OK);
  const vrt_vertex_layout layout{sizeof(vrt_vertex_layout), 32, 0, 2, 8, 16, VRT_COLOR_FLOAT4, 0};
  VR_CHECK(vrt_instance_write_vertices(instance, &layout, buffers.vertices.data(), 8192, &count) == VRT_OK);
  VR_CHECK(vrt_instance_write_indices(instance, buffers.indices.data(), 4, 65536, &count) == VRT_OK);
  VR_CHECK(vrt_instance_write_draws(instance, buffers.draws.data(), 1024, &count) == VRT_OK);
  VR_CHECK(vrt_instance_write_draw_ranges(instance, buffers.ranges.data(), 1024, &count) == VRT_OK);
  vrt_bounds bounds{};
  VR_CHECK(vrt_instance_get_pose_bounds(instance, &bounds) == VRT_OK);
  VR_CHECK(vrt_instance_hit_test(instance, bounds.min_x + 1.0, bounds.min_y + 1.0, buffers.hits, 16, &count) ==
           VRT_OK);
  vrt_transform transform{};
  VR_CHECK(vrt_instance_get_node_transform(instance, 0, VRT_SPACE_LOCAL, &transform) == VRT_OK);
}

}  // namespace

void* operator new(std::size_t size) {
  return counted(size);
}
void* operator new[](std::size_t size) {
  return counted(size);
}
void operator delete(void* memory) noexcept {
  std::free(memory);
}
void operator delete[](void* memory) noexcept {
  std::free(memory);
}
void operator delete(void* memory, std::size_t) noexcept {
  std::free(memory);
}
void operator delete[](void* memory, std::size_t) noexcept {
  std::free(memory);
}

int main(int argc, char** argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: vecto_runtime_c_api_alloc_tests <samples directory>\n");
    return 2;
  }
  const vrt_allocator allocator{sizeof(vrt_allocator), nullptr, hook_allocate, hook_release};
  VR_CHECK(vrt_set_allocator(&allocator) == VRT_OK);

  const char* names[] = {"cutout_minimal", "ik_arm",      "face_pose", "live_arm", "weighted_arm",
                         "spring_hair",    "tail_follow"};  // GAME-014: a Curve Follow mesh
  constexpr std::size_t kCount = sizeof(names) / sizeof(names[0]);
  std::vector<std::vector<std::uint8_t>> bytes;
  bytes.reserve(kCount);  // the characters read these bytes in place
  std::vector<vrt_character*> characters(kCount, nullptr);
  std::vector<Player> players(kCount);
  for (std::size_t index = 0; index < kCount; ++index) {
    bytes.push_back(sample_bytes(argv[1], names[index]));
    VR_CHECK(vrt_character_create(bytes[index].data(), bytes[index].size(), &characters[index]) == VRT_OK);
    VR_CHECK(vrt_instance_create(characters[index], &players[index].instance) == VRT_OK);
    if (players[index].instance == nullptr) {
      return vecto_runtime::test::finish("vecto_runtime_c_api_alloc_tests");
    }
    VR_CHECK(vrt_instance_set_action(players[index].instance, 0) == VRT_OK);
  }
  players[0].mixer = true;  // cutout_minimal: walk and idle, with events
  VR_CHECK(vrt_mixer_set_mix(players[0].instance, 0, 1, 0.3) == VRT_OK);
  VR_CHECK(vrt_character_target_node(characters[1], 0, &players[1].target_node) == VRT_OK);
  players[2].control = true;

  Buffers buffers;
  const std::size_t setup_hook = hook_allocations.load();
  for (int index = 0; index < 120; ++index) {  // warm-up
    for (Player& player : players) {
      frame(player, index, buffers);
    }
  }
  const std::size_t hook_before = hook_allocations.load();
  const std::size_t global_before = global_allocations.load();
  for (int index = 120; index < 420; ++index) {
    for (Player& player : players) {
      frame(player, index, buffers);
    }
  }
  const std::size_t hook_frames = hook_allocations.load() - hook_before;
  const std::size_t global_frames = global_allocations.load() - global_before;
  std::printf("allocations over 300 frames x %zu instances: %zu through the hook, %zu through operator new "
              "(%zu through the hook while loading and warming up)\n",
              kCount, hook_frames, global_frames, hook_before);
  VR_CHECK(hook_frames == 0);
  VR_CHECK(global_frames == 0);
#if defined(VRT_TEST_ROUTED)
  // The Windows DLL routes the core's own containers through the hook too: far more than the
  // twelve handle blocks.
  VR_CHECK(setup_hook > 4 * kCount);
#else
  (void)setup_hook;
#endif

  for (std::size_t index = 0; index < kCount; ++index) {
    VR_CHECK(vrt_instance_destroy(players[index].instance) == VRT_OK);
    VR_CHECK(vrt_character_destroy(characters[index]) == VRT_OK);
  }
  VR_CHECK(hook_allocations.load() == hook_releases.load());
  return vecto_runtime::test::finish("vecto_runtime_c_api_alloc_tests");
}
