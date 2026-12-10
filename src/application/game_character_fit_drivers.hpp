#pragma once
// GAME-013: the drivers of the corrections fit (game_character_corrections.cpp), the
// two-driver grids, and the Actions that pose them: a sweep per driver, the random poses and
// one Action per two-driver grid, added to a copy of the character for the runtime to pose.
#include "vecto_runtime/corrections_format.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include "game_character_fit_weights.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace vecto::application::corrections {

inline constexpr std::uint32_t kRandomPoses = 48;

struct Driver final {
  vecto_runtime::CorrectionDriverKind kind{};
  std::uint32_t node{}, reference{vecto_runtime::kNone};
  vecto_runtime::Channel channel{};
  double channel_rest{};  // the node's rest rotate (degrees) or stretch
  float rest{};           // the raw value at rest
  double low{}, high{};
  std::vector<double> grid;          // offsets of the channel from its rest value
  std::size_t zero{};                // grid index of 0
  std::vector<double> values;        // the driver read at each sweep pose
  std::vector<std::size_t> samples;  // grid indices that keep a shape, increasing
  // Per grid value, per fitted mesh, per vertex: the rest-space offset at that sweep pose.
  std::vector<std::vector<std::vector<Point2>>> shapes;
};

// The driver's value in `pose`, as the runtime reads it.
[[nodiscard]] double driver_value(const Driver& driver, const PoseSample& pose);

// A two-driver grid: two joints that move together bend the mesh more than the sum of their
// one-driver shapes follows. The truth is sampled on a grid of both drivers (the others at
// rest) and the offset the other sets leave is stored as one set of both drivers.
struct Pair final {
  std::size_t driver_0{}, driver_1{};
  std::vector<std::size_t> grid_0, grid_1;        // the drivers' grid indices where the truth is sampled
  std::vector<std::size_t> samples_0, samples_1;  // positions in grid_0 and grid_1 that keep a shape, increasing
  // Per grid point (position 0 · grid_1.size() + position 1), per mesh, per vertex: the offset.
  std::vector<std::vector<std::vector<Point2>>> shapes;
  std::size_t point(std::size_t position_0, std::size_t position_1) const {
    return position_0 * grid_1.size() + position_1;
  }
};

// The interval of `value` among `count` increasing sample values `at(i)` and the share of its
// upper end, as the runtime brackets a driver (runtime/spec/format.md section 17.3).
template <class Value>
void bracket(std::size_t count, const Value& at, double value, std::size_t& lower, double& share) {
  lower = 0;
  share = 0;
  if (value >= at(count - 1)) {
    lower = count - 2;
    share = 1;
    return;
  }
  if (!(value > at(0))) return;
  while (lower + 2 < count && value >= at(lower + 1)) ++lower;
  share = (value - at(lower)) / (at(lower + 1) - at(lower));
}

// The sweep Actions (one per driver, one frame per grid value), the random Action and one
// Action per two-driver grid (one frame per grid point).
void add_fit_actions(vecto_runtime::tools::CharacterData& data, const std::vector<Driver>& drivers,
                     const std::vector<std::vector<double>>& random, const std::vector<Pair>& pairs);

}  // namespace vecto::application::corrections
