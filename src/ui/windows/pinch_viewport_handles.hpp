#pragma once
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace vecto::ui::windows {
std::array<core::Point, 3> pinch_handle_points(const core::BendIntent& bend);

template<class Overlay>
void set_pinch_overlay(Overlay& overlay, const core::BendIntent& bend, const core::AffineTransform& world) {
  const auto handles = pinch_handle_points(bend);
  for (std::size_t i = 0; i < handles.size(); ++i)
    overlay.deformer_handles[i] = core::transform_point(world, handles[i]);
  overlay.deformer_handle_count = bend.kind == core::DeformerKind::circle_inversion ? 2 : 3;
  const double radius = bend.radial_radius * std::min(bend.width, bend.height);
  overlay.deformer_radius_frame = {overlay.deformer_handles[0], overlay.deformer_handles[1],
      core::transform_point(world, {handles[0].x, handles[0].y + radius})};
  overlay.show_deformer_radius = true;
}
} // namespace vecto::ui::windows
