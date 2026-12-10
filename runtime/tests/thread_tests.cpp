// GAME-061: different Instances of one Character pose from several threads at once
// (vecto_runtime/pose_batch.hpp). Every sample is posed twice: once on one thread, once by
// eight threads that share a freshly loaded Character (so its Live Mesh factors are built
// lazily while the threads race for them) and split the instances with pose_jobs(). Every
// buffer of every pose must be the same bits.

#include "check.hpp"
#include "vecto_runtime/pose_batch.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <cmath>
#include <cstdio>
#include <latch>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace vecto_runtime;

constexpr std::size_t kInstances = 24;
constexpr int kFrames = 40;
constexpr std::size_t kThreads = 8;

template <class T>
void append(std::vector<std::uint8_t>& out, std::span<const T> values) {
  const auto* bytes = reinterpret_cast<const std::uint8_t*>(values.data());
  out.insert(out.end(), bytes, bytes + values.size_bytes());
}

void append(std::vector<std::uint8_t>& out, const Pose& pose) {
  append(out, pose.world());
  append(out, pose.vertices());
  append(out, pose.indices());
  append(out, pose.draws());
}

// The instances of one run: each plays one of the actions from its own start, and every
// second instance of a file with both data sets uses the corrections.
struct Crowd {
  std::vector<std::unique_ptr<Instance>> instances;
  std::vector<Pose> poses;
  std::vector<PoseJob> jobs;
  std::vector<std::vector<std::uint8_t>> results;

  explicit Crowd(const Character& character) : poses(kInstances), results(kInstances) {
    for (std::size_t index = 0; index < kInstances; ++index) {
      instances.push_back(std::make_unique<Instance>(character));
      Instance& instance = *instances.back();
      if (character.action_count() > 0) {
        instance.set_action_index(static_cast<std::uint32_t>(index % character.action_count()));
      }
      if (index % 2 == 1 && character.corrected_mesh_count() > 0) {
        instance.set_deformation(Deformation::corrections);
      }
    }
    for (std::size_t index = 0; index < kInstances; ++index) {
      jobs.push_back(PoseJob{instances[index].get(), &poses[index]});
    }
  }

  // Inputs of frame k of instance `index`, then the pose of jobs [first, first + count).
  void run(std::size_t first, std::size_t count, int k) {
    for (std::size_t index = first; index < first + count; ++index) {
      Instance& instance = *instances[index];
      instance.set_frame(std::fmod(0.37 * static_cast<double>(k) + 0.5 * static_cast<double>(index), 12.0));
      instance.secondary_motion().advance(1.0 / 60.0);
    }
    pose_jobs(jobs, first, count);
    for (std::size_t index = first; index < first + count; ++index) {
      append(results[index], poses[index]);
    }
  }
};

}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: vecto_runtime_thread_tests <samples directory>\n");
    return 2;
  }
  const char* names[] = {"live_arm",  "both_arm",     "corrected_arm", "fold_arm",  "weighted_arm",
                         "spring_hair", "ik_arm",     "face_pose",     "rail_ride", "sequence_minimal",
                         "cutout_minimal"};
  for (const char* name : names) {
    std::vector<std::uint8_t> bytes;
    Character reference;
    std::string error;
    if (!tools::load_any(std::string(argv[1]) + "/" + name + ".vchar.json", bytes, reference, error)) {
      std::fprintf(stderr, "%s: %s\n", name, error.c_str());
      return 1;
    }
    Crowd alone(reference);
    for (int k = 0; k < kFrames; ++k) {
      alone.run(0, kInstances, k);
    }

    // A second Character from the same bytes: nothing factored yet.
    Character shared;
    VR_CHECK(Character::load(bytes, shared).ok());
    Crowd together(shared);
    std::latch start(static_cast<std::ptrdiff_t>(kThreads));
    std::vector<std::thread> threads;
    for (std::size_t thread = 0; thread < kThreads; ++thread) {
      threads.emplace_back([&, thread] {
        const std::size_t first = thread * kInstances / kThreads;
        const std::size_t last = (thread + 1) * kInstances / kThreads;
        start.arrive_and_wait();
        for (int k = 0; k < kFrames; ++k) {
          together.run(first, last - first, k);
        }
      });
    }
    for (std::thread& thread : threads) {
      thread.join();
    }
    std::size_t differing = 0;
    for (std::size_t index = 0; index < kInstances; ++index) {
      differing += alone.results[index] == together.results[index] ? 0 : 1;
      VR_CHECK(!alone.results[index].empty());
    }
    VR_CHECK(differing == 0);
    std::printf("%s: %zu instances x %d frames on %zu threads, %zu differ from one thread\n", name, kInstances,
                kFrames, kThreads, differing);
  }
  return vecto_runtime::test::finish("threads");
}
