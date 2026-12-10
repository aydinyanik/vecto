#pragma once
#include "vecto/core/document_value_types.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace vecto::core {

// Puppet Jiggle (docs/features/puppet.md, PUP-005): every mesh vertex follows its
// solved pose through a damped spring, integrated on a fixed step from the start
// frame at rest, so playback, scrubbing and export follow one trajectory. The pose
// is a pure function of time; the history caches the trajectory.
struct PuppetJiggleFrame final {
  std::vector<Point> target;  // world positions of the solved pose
  double frequency{2.5};      // Hz
  double damping{0.25};       // ratio; 1 is critically damped
};

class PuppetJiggleHistory final {
 public:
  // World positions at `frame` (start frame and earlier: the targets). `key` names
  // everything the trajectory depends on; a new key restarts it.
  [[nodiscard]] std::vector<Point> positions(std::uint64_t key, std::int64_t start, double frame, double fps,
                                             const std::function<PuppetJiggleFrame(std::int64_t)>& sample);

 private:
  struct State final {
    std::int64_t frame{};
    std::vector<Point> position, velocity;
    PuppetJiggleFrame target;
  };
  void step(State& state, const PuppetJiggleFrame& next, double fps) const;
  std::uint64_t key_{};
  std::vector<State> checkpoints_;  // ascending frames
  std::optional<State> cursor_;
};
}  // namespace vecto::core
