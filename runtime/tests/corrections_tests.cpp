// GAME-013: pose-driven corrections (CORR). Loads the Vecto-exported samples corrected_arm
// (Deformation Corrections: fitted weights and correction shapes, no SOLV) and both_arm
// (Deformation Both: the same arm with both data sets), checks the CORR validation rules, that
// a Both character draws Live Mesh by default and corrections on request, that posing with
// corrections allocates nothing after warm-up, and prints the per-frame time of corrections
// and of Live Mesh on the same arm. Global operator new is replaced by a counting allocator
// for this executable only. The drift comparison with Vecto runs in `vchar conform` on the
// samples' references.

#include "check.hpp"
#include "vecto_runtime/instance.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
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
using tools::CharacterData;
using Clock = std::chrono::steady_clock;

constexpr const char* kAction = "sweep";
constexpr int kFrames = 12;

LoadError load_error(const CharacterData& data) {
  const std::vector<std::uint8_t> bytes = tools::encode_binary(data);
  Character character;
  return Character::load(bytes, character).error;
}

CharacterData read_sample(const std::string& folder, const std::string& name) {
  const std::string text = vecto_runtime::test::read_text(folder + "/" + name + ".vchar.json");
  VR_CHECK(!text.empty());
  CharacterData data;
  std::string error;
  VR_CHECK(tools::read_json(text, data, error));
  if (!error.empty()) {
    std::fprintf(stderr, "read_json %s: %s\n", name.c_str(), error.c_str());
  }
  return data;
}

void validation(const CharacterData& data) {
  VR_CHECK(load_error(data) == LoadError::none);
  VR_CHECK(!data.corrected_meshes.empty() && !data.correction_deltas.empty());

  CharacterData kind = data;
  kind.correction_drivers[0].kind = 2;  // neither rotation nor stretch
  VR_CHECK(load_error(kind) == LoadError::invalid_data);

  CharacterData vertex = data;
  vertex.correction_deltas.back().vertex = data.meshes[data.corrected_meshes.back().mesh].vertex_count;
  VR_CHECK(load_error(vertex) == LoadError::invalid_data);

  CharacterData mode = data;
  mode.info.export_mode = static_cast<std::uint32_t>(ExportMode::cutout);  // CORR needs corrections or both
  VR_CHECK(load_error(mode) == LoadError::invalid_data);

  CharacterData samples = data;
  if (!samples.correction_sets.empty()) {
    const CorrectionSetRecord set = samples.correction_sets[0];
    samples.correction_samples[set.first_sample + 1] = samples.correction_samples[set.first_sample];
    VR_CHECK(load_error(samples) == LoadError::invalid_data);  // samples must increase
  }

  CharacterData skin = data;
  skin.skins.clear();
  skin.skin_bones.clear();
  skin.vertex_weights.clear();
  VR_CHECK(load_error(skin) == LoadError::invalid_data);  // a corrected mesh needs weights

  CharacterData drift = data;
  drift.corrected_meshes[0].drift_max = -1.0f;
  VR_CHECK(load_error(drift) == LoadError::invalid_data);
}

double frame_time(Instance& instance, Pose& pose) {
  constexpr int kRepeats = 1000;
  const auto start = Clock::now();
  for (int step = 0; step < kRepeats; ++step) {
    instance.set_frame(static_cast<double>(1 + step % kFrames));
    instance.pose(pose);
  }
  return std::chrono::duration<double, std::micro>(Clock::now() - start).count() / kRepeats;
}

void posing(const std::vector<std::uint8_t>& corrected_binary, const std::vector<std::uint8_t>& both_binary) {
  Character corrected;
  VR_CHECK(Character::load(corrected_binary, corrected).ok());
  VR_CHECK((corrected.required_features() & feature::corrections) != 0 && corrected.solve_binding_count() == 0);
  Character both;
  VR_CHECK(Character::load(both_binary, both).ok());
  VR_CHECK(both.info().export_mode == static_cast<std::uint32_t>(ExportMode::both) && both.solve_binding_count() > 0);

  // A Both character: Live Mesh by default, corrections on request.
  Instance live(both);
  Instance cheap(both);
  cheap.set_deformation(Deformation::corrections);
  const std::uint32_t mesh = both.corrected_mesh(0).mesh;
  VR_CHECK(!live.mesh_corrected(mesh) && cheap.mesh_corrected(mesh));
  Pose live_pose;
  Pose cheap_pose;
  VR_CHECK(live.set_action(kAction) && cheap.set_action(kAction));
  double largest = 0;
  for (int frame = 0; frame <= kFrames; ++frame) {
    live.set_frame(frame);
    live.pose(live_pose);
    cheap.set_frame(frame);
    cheap.pose(cheap_pose);
    VR_CHECK(live_pose.vertices().size() == cheap_pose.vertices().size());
    for (std::size_t index = 0; index < live_pose.vertices().size() && index < cheap_pose.vertices().size(); ++index) {
      const double dx = static_cast<double>(live_pose.vertices()[index].x) - cheap_pose.vertices()[index].x;
      const double dy = static_cast<double>(live_pose.vertices()[index].y) - cheap_pose.vertices()[index].y;
      largest = std::max(largest, std::sqrt(dx * dx + dy * dy));
    }
  }
  float stated = 0;
  for (std::uint32_t index = 0; index < both.corrected_mesh_count(); ++index) {
    stated = std::max(stated, both.corrected_mesh(index).drift_max);
  }
  // The corrections stay within the drift the file states of the Live Mesh data.
  VR_CHECK(largest > 0 && largest <= static_cast<double>(stated) + 1e-5);

  // No allocation once warm, with corrections.
  Instance instance(corrected);
  Pose pose;
  VR_CHECK(instance.set_action(kAction));
  for (int frame = 0; frame <= kFrames; ++frame) {
    instance.set_frame(frame);
    instance.pose(pose);
  }
  const std::size_t before = allocations;
  const double corrections_us = frame_time(instance, pose);
  const std::size_t during = allocations - before;
  VR_CHECK(during == 0);
  if (during != 0) {
    std::fprintf(stderr, "pose with corrections allocated %zu times after warm-up\n", during);
  }

  both.prepare_solve();
  const double live_us = frame_time(live, live_pose);
  const double cheap_us = frame_time(cheap, cheap_pose);
  std::size_t deltas = 0;
  for (std::uint32_t index = 0; index < corrected.correction_shape_count(); ++index) {
    deltas += corrected.correction_shape(index).delta_count;
  }
  std::printf("corrected_arm: %u corrected meshes, %u sets, %u drivers, %u shapes, %zu deltas, %zu output vertices\n",
              corrected.corrected_mesh_count(), corrected.correction_set_count(), corrected.correction_driver_count(),
              corrected.correction_shape_count(), deltas, pose.vertices().size());
  std::printf("corrected_arm: pose with corrections %.1f us per frame (mean of 1000)\n", corrections_us);
  std::printf("both_arm: pose with corrections %.1f us, with Live Mesh %.1f us per frame; largest difference %g "
              "units (stated drift %g)\n",
              cheap_us, live_us, largest, static_cast<double>(stated));
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: vecto_runtime_corrections_tests <samples directory>\n");
    return 2;
  }
  const CharacterData corrected = read_sample(argv[1], "corrected_arm");
  const CharacterData both = read_sample(argv[1], "both_arm");
  if (corrected.corrected_meshes.empty() || both.corrected_meshes.empty()) {
    std::fprintf(stderr, "the samples have no corrected mesh\n");
    return vecto_runtime::test::finish("corrections") + 1;
  }
  // The JSON form rejects an unknown driver kind.
  std::string text = vecto_runtime::test::read_text(std::string(argv[1]) + "/corrected_arm.vchar.json");
  const auto at = text.find("\"kind\": \"rotation\"");
  VR_CHECK(at != std::string::npos);
  if (at != std::string::npos) {
    text.replace(at, 18, "\"kind\": \"twist\"");
    CharacterData rejected;
    std::string error;
    VR_CHECK(!tools::read_json(text, rejected, error));
  }
  validation(corrected);
  posing(tools::encode_binary(corrected), tools::encode_binary(both));
  return vecto_runtime::test::finish("corrections");
}
