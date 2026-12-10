#pragma once

#include "include/core/SkRefCnt.h"

#include <array>

class SkImage;
class SkShader;
class SkSurface;

namespace vecto::renderer {
struct SceneDrawMetrics;
namespace detail {

// Lenia Crowding: how much of each cell's positive growth is held back, Crowding x
// max(local fill - floor, 0) (1 or more holds it all), where the local fill is the mean state
// within Crowding Radius kernel radii. Decay is never changed. The fill is
// measured on a coarse grid (one coarse cell per kLeniaCrowdingCell fine cells a side), so a
// six-radius neighbourhood stays cheap; the result is sampled bilinearly on the fine grid.
struct LeniaCrowding final {
  double strength{};  // Crowding
  double radius{3};   // Crowding Radius, in kernel radii
  // Optional per-cell Field values on the fine grid: .r Crowding, .g Crowding Radius.
  // Null takes the uniform values above.
  sk_sp<SkShader> field;
  bool wrap{};  // Wrap Edges: the neighbourhood reads across to the opposite side
};

struct LeniaCrowdingSurfaces final {
  std::array<sk_sp<SkSurface>, 2> coarse;
};

[[nodiscard]] bool lenia_crowding_active(const LeniaCrowding&) noexcept;

// The penalty for the current state, as a shader in fine grid pixels (.r), or null on failure.
[[nodiscard]] sk_sp<SkShader> lenia_crowding_penalty(SkSurface& destination, const sk_sp<SkImage>& state,
    const LeniaCrowding&, LeniaCrowdingSurfaces&, SceneDrawMetrics&);

} // namespace detail
} // namespace vecto::renderer
