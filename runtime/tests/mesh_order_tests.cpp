// GAME-012: In Front order. Loads the Vecto-exported sample fold_arm (one rectangle bound
// with the Mesh method to a two-Bone arm whose Forearm folds back and has its In Front keyed
// at −40, 10 and 60 in the action "fold") and checks the re-stacking rule: the stored order
// at rest and at the rest values, another order for each keyed value, work only when a
// value changes, and no allocation once every value has been seen; a mixer crossfade from
// "behind" into "front" re-stacks with the blended value; it prints the cost of one re-stack
// and of the interpolation it runs per render vertex. Global operator new is
// replaced by a counting allocator for this executable only. The exact comparison with
// Vecto's order runs in `vchar conform` on fold_arm.reference.json.

#include "check.hpp"
#include "vecto_runtime/instance.hpp"
#include "vecto_runtime/mesh_order.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include "vecto/core/puppet_mesh_data.hpp"
#include "vecto/core/puppet_order.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <string>
#include <vector>

namespace {

std::size_t allocations = 0;

void* counted_allocation(std::size_t size) {
  ++allocations;
  void* memory = std::malloc(size == 0 ? 1 : size);
  if (memory == nullptr) {
    std::abort();
  }
  return memory;
}

}  // namespace

void* operator new(std::size_t size) {
  return counted_allocation(size);
}

void* operator new[](std::size_t size) {
  return counted_allocation(size);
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

namespace {

using namespace vecto_runtime;

constexpr const char* kAction = "fold";
constexpr int kFrames = 3;

void crossfading(const Character& character, const std::vector<std::uint32_t>& stored);
void timing(const Character& character, MeshOrder& order, std::uint32_t lower);

// The index output of the character's mesh attachment, relative to its first vertex.
std::vector<std::uint32_t> mesh_indices(const Character& character, const Pose& pose) {
  std::vector<std::uint32_t> out;
  for (const DrawItem& draw : pose.draws()) {
    if (character.attachment(draw.attachment).kind != static_cast<std::uint32_t>(AttachmentKind::mesh)) {
      continue;
    }
    std::uint32_t first = pose.indices()[draw.first_index];
    for (std::uint32_t k = 0; k < draw.index_count; ++k) {
      first = std::min(first, pose.indices()[draw.first_index + k]);
    }
    for (std::uint32_t k = 0; k < draw.index_count; ++k) {
      out.push_back(pose.indices()[draw.first_index + k] - first);
    }
  }
  return out;
}

void posing(const std::vector<std::uint8_t>& bytes) {
  Character character;
  VR_CHECK(Character::load(bytes, character).ok());
  VR_CHECK(character.mesh_count() == 1 && character.solved_mesh_count() == 1);
  if (character.mesh_count() != 1 || character.solved_mesh_count() != 1) {
    return;
  }
  const MeshRecord mesh = character.mesh(0);
  std::vector<std::uint32_t> stored;
  for (std::uint32_t triangle = 0; triangle < mesh.triangle_count; ++triangle) {
    const MeshTriangleRecord corners = character.mesh_triangle(mesh.first_triangle + triangle);
    stored.insert(stored.end(), {corners.a, corners.b, corners.c});
  }

  Instance instance(character);
  Pose pose;
  instance.pose(pose);
  VR_CHECK(mesh_indices(character, pose) == stored);  // rest: the stored order
  VR_CHECK(instance.set_action(kAction));
  std::vector<std::vector<std::uint32_t>> orders;
  for (int frame = 0; frame <= kFrames; ++frame) {
    instance.set_frame(frame);
    instance.pose(pose);
    orders.push_back(mesh_indices(character, pose));
  }
  VR_CHECK(orders[0] == stored);  // the rest values: the stored order
  VR_CHECK(orders[1] != stored && orders[3] != stored && orders[1] != orders[3]);
  // Back at a value seen before: the same order again.
  instance.set_frame(1);
  instance.pose(pose);
  VR_CHECK(mesh_indices(character, pose) == orders[1]);
  instance.set_frame(0);
  instance.pose(pose);
  VR_CHECK(mesh_indices(character, pose) == stored);

  // The re-stacking rule, on the order alone: one stacking per change of a value.
  MeshOrder order;
  order.reset(character);
  const std::uint32_t lower = character.find_node("Lower");
  VR_CHECK(lower != kNone);
  order.begin_pose();
  VR_CHECK(order.order(0) == nullptr && order.stackings() == 0);  // rest values: nothing to do
  for (int repeat = 0; repeat < 10; ++repeat) {
    order.begin_pose();
    order.set_in_front(lower, -40.0);
    VR_CHECK(order.order(0) != nullptr);
  }
  VR_CHECK(order.stackings() == 1);  // the same value ten times: stacked once
  order.begin_pose();
  order.set_in_front(lower, 60.0);
  VR_CHECK(order.order(0) != nullptr && order.stackings() == 2);
  order.begin_pose();
  VR_CHECK(order.order(0) == nullptr && order.stackings() == 2);  // back at rest: the stored order, no work

  // No allocation once every keyed value has been seen.
  const std::size_t before = allocations;
  constexpr int kRepeats = 1000;
  for (int step = 0; step < kRepeats; ++step) {
    instance.set_frame(static_cast<double>(step % (kFrames + 1)));
    instance.pose(pose);
  }
  const std::size_t during = allocations - before;
  VR_CHECK(during == 0);
  if (during != 0) {
    std::fprintf(stderr, "pose allocated %zu times after warm-up\n", during);
  }

  crossfading(character, stored);
  timing(character, order, lower);
}

// The mixer blends in_front like a number (Vecto's clip crossfade): a crossfade from "behind"
// (−40) into "front" (60) re-stacks on the frames where the blended value changes, and a
// second run allocates nothing.
void crossfading(const Character& character, const std::vector<std::uint32_t>& stored) {
  if (character.find_action("behind") == kNone || character.find_action("front") == kNone) {
    VR_CHECK(false);
    return;
  }
  Instance instance(character);
  Pose pose;
  const auto fade = [&](std::vector<std::vector<std::uint32_t>>* orders) {
    Mixer& mixer = instance.mixer();
    mixer.clear();
    VR_CHECK(mixer.play(0, "behind", 0.0));
    VR_CHECK(mixer.play(0, "front", 0.25));
    for (int step = 0; step <= 10; ++step) {
      instance.pose(pose);
      if (orders != nullptr) {
        orders->push_back(mesh_indices(character, pose));
      }
      mixer.advance(0.03);
    }
  };
  std::vector<std::vector<std::uint32_t>> orders;
  fade(&orders);
  VR_CHECK(orders.front() != stored && orders.back() != stored);
  VR_CHECK(orders.front() != orders.back());  // behind at the start, in front at the end
  const std::size_t before = allocations;
  fade(nullptr);
  const std::size_t during = allocations - before;
  VR_CHECK(during == 0);
  if (during != 0) {
    std::fprintf(stderr, "a crossfade allocated %zu times after warm-up\n", during);
  }
}

// Cost on this machine: one re-stack of fold_arm's attachment, and the interpolation
// (puppet_value_at, two std::fma calls) it runs once per render vertex.
void timing(const Character& character, MeshOrder& order, std::uint32_t lower) {
  using Clock = std::chrono::steady_clock;
  constexpr int kStacks = 1000;
  const std::uint32_t first = order.stackings();
  const auto start = Clock::now();
  for (int step = 0; step < kStacks; ++step) {
    order.begin_pose();
    order.set_in_front(lower, step % 2 == 0 ? -40.0 : 60.0);
    VR_CHECK(order.order(0) != nullptr);
  }
  const auto done = Clock::now();
  VR_CHECK(order.stackings() - first == static_cast<std::uint32_t>(kStacks));

  // The interpolation alone over the attachment's render points, on its solve mesh.
  const SolvedMeshRecord solved = character.solved_mesh(0);
  const SolveMeshRecord record = character.solve_mesh(solved.solve);
  vecto::core::PuppetMesh mesh;
  for (std::uint32_t vertex = 0; vertex < record.vertex_count; ++vertex) {
    const SolveVertexRecord at = character.solve_vertex(record.first_vertex + vertex);
    mesh.rest.push_back({at.x, at.y});
    mesh.vertex_component.push_back(at.component);
  }
  for (std::uint32_t triangle = 0; triangle < record.triangle_count; ++triangle) {
    const SolveTriangleRecord at = character.solve_triangle(record.first_triangle + triangle);
    mesh.triangles.push_back({at.a, at.b, at.c});
  }
  for (std::uint32_t edge = 0; edge < record.edge_count; ++edge) {
    const SolveEdgeRecord at = character.solve_edge(record.first_edge + edge);
    mesh.boundary.push_back({at.a, at.b});
  }
  mesh.components = record.components;
  mesh.spacing = record.spacing;
  mesh.index();
  std::vector<float> values(record.vertex_count);
  for (std::size_t vertex = 0; vertex < values.size(); ++vertex) {
    values[vertex] = static_cast<float>(vertex % 17) * 0.5F;
  }
  const std::uint32_t points = character.mesh(solved.mesh).vertex_count;
  constexpr int kRounds = 200;
  double checksum = 0;
  const auto value_start = Clock::now();
  for (int round = 0; round < kRounds; ++round) {
    for (std::uint32_t point = 0; point < points; ++point) {
      const SolvePointRecord at = character.solve_point(solved.first_point + point);
      checksum += vecto::core::puppet_value_at(mesh, values, {at.x, at.y});
    }
  }
  const auto value_done = Clock::now();
  VR_CHECK(checksum != 0);
  const double stack_us = std::chrono::duration<double, std::micro>(done - start).count() / kStacks;
  const double value_ns =
      std::chrono::duration<double, std::nano>(value_done - value_start).count() / (double(kRounds) * points);
  std::printf("fold_arm: one re-stack %.1f us (%u render vertices, %u triangles, %u solve vertices, %u pins; mean of %d)\n",
              stack_us, points, character.mesh(solved.mesh).triangle_count, record.vertex_count, record.pin_count,
              kStacks);
  std::printf("fold_arm: puppet_value_at %.1f ns per call (locate plus two fma), %u calls per re-stack\n", value_ns,
              points);

  // std::fma alone, as this build compiles it (a library call where no fused multiply-add
  // instruction is enabled), on values the optimizer cannot fold.
  constexpr int kFma = 10000000;
  volatile double a = 0.75;
  volatile double b = 1.25;
  double c = 0.5;
  const auto fma_start = Clock::now();
  for (int step = 0; step < kFma; ++step) {
    c = std::fma(a, b, c) * 0.5;
  }
  const auto fma_done = Clock::now();
  VR_CHECK(c != 0);
  std::printf("fold_arm: std::fma %.2f ns per call (mean of %d)\n",
              std::chrono::duration<double, std::nano>(fma_done - fma_start).count() / kFma, kFma);
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: vecto_runtime_mesh_order_tests <samples directory>\n");
    return 2;
  }
  const std::string sample = vecto_runtime::test::read_text(std::string(argv[1]) + "/fold_arm.vchar.json");
  VR_CHECK(!sample.empty());
  tools::CharacterData data;
  std::string error;
  VR_CHECK(tools::read_json(sample, data, error));
  if (!error.empty()) {
    std::fprintf(stderr, "read_json: %s\n", error.c_str());
  }
  posing(tools::encode_binary(data));
  return vecto_runtime::test::finish("mesh_order");
}
