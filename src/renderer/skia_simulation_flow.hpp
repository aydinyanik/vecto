#pragma once

#include "vecto/core/simulation_flow.hpp"
#include "include/core/SkRefCnt.h"

class SkImage;
class SkShader;
class SkSurface;

namespace vecto::renderer {
struct SceneDrawMetrics;
namespace detail {

// Flow for grid simulations: after a step the state is carried along the flow velocity,
// semi-Lagrangian with bicubic (Catmull-Rom) sampling of the previous state. It is not
// mass-conserving; the simulation's own rule re-sharpens what the sampling softens.
// The state holds two values per cell as hi + lo / 1024 pairs in four F16 channels.
struct SimulationFlow final {
  core::SimulationFlowShape shape{core::SimulationFlowShape::directional};
  double cells_per_step{};  // Flow Strength as grid cells per simulation step
  double angle{};           // radians
  double center_x{}, center_y{};  // flow centre in grid pixels
  double reach{1};                // grid cells at which Rotate moves at full Strength
  // Optional per-cell Field values: .r Strength in cells per step, .g angle in radians.
  // Null takes the uniform values above.
  sk_sp<SkShader> field;
  // Encoded state outside the grid (premultiplied raw channels), e.g. empty Lenia cells.
  float outside[4]{0, 0, 0, 0};
  // Wrap Edges: what leaves one side enters the opposite one (outside is then unused).
  bool wrap{};
};

[[nodiscard]] bool simulation_flow_active(const SimulationFlow&) noexcept;

// Draws `state` advected by `flow` into `target` (same size as `state`).
[[nodiscard]] bool advect_simulation_state(SkSurface& target, const sk_sp<SkImage>& state,
    const SimulationFlow& flow, SceneDrawMetrics&);

} // namespace detail
} // namespace vecto::renderer
