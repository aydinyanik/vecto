#include "vecto/core/paint_brush_dabs.hpp"
#include "vecto/core/paint_tip.hpp"
#include "paint_brush_artwork.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::core {

// The Dual Brush's secondary tip is a pattern stamp along the path with its own
// spacing, scatter and dynamics (as the vector Dual Brush mask). Its grain is a
// stroke texture layer applied to the secondary mask when compositing.
void PaintBrushDabber::prepare_secondary(const AppearanceEntry& p) {
  const auto& source = p.brush_behavior.get().secondary;
  Secondary secondary;
  secondary.diameter = base_diameter_ * std::clamp(p.brush_dual_size, .01, 10.0);
  double tile_width = 1;
  if (const auto art = prepare_paint_mask_artwork(source.art)) {
    secondary.tip = art->all.pieces.front().tip;
    tile_width = art->tile_width;
  } else if (source.tip == BrushTip::image && !source.image.pixels.empty()) {
    secondary.tip = paint_image_tip(source.image);
  } else {
    secondary.tip = builtin_paint_tip(source.tip);
    secondary.texture = source.texture;
    secondary.amount = std::clamp(source.texture_amount, 0.0, 1.0);
    if (secondary.amount > 0 && source.texture == BrushTexture::soft)
      secondary.rings = soft_rings(std::min(p.brush_dual_spacing, .15), secondary.amount);
  }
  const double spacing = secondary.amount > 0 ? std::min(p.brush_dual_spacing, .15) : p.brush_dual_spacing;
  secondary.step = std::max(minimum_spacing_, std::clamp(spacing, .01, 10.0) * secondary.diameter * tile_width);
  secondary.scatter = std::clamp(p.brush_dual_scatter, 0.0, 10.0);
  secondary.angle = (source.angle + p.brush_dual_angle) * std::numbers::pi / 180;
  secondary.roundness = 1 - std::clamp(source.flattening, 0.0, .99);
  secondary.size_jitter = std::clamp(p.brush_dual_size_jitter, 0.0, 1.0);
  secondary.angle_jitter = std::clamp(p.brush_dual_angle_jitter, 0.0, 180.0) * std::numbers::pi / 180;
  secondary.opacity_jitter = std::clamp(p.brush_dual_opacity_jitter, 0.0, 1.0);
  secondary_ = std::move(secondary);
}

void PaintBrushDabber::place_secondary(Point world, Point tangent, std::vector<PaintStrokeOp>& out) {
  auto& s = *secondary_;
  // Dynamics draw from their own lanes, keyed by the secondary dab's ordinal.
  const auto random = [&](std::size_t lane) { return brush_random(seed_, s.count, lane); };
  const double angle = s.angle + (preset_->brush_follow_path ? std::atan2(tangent.y, tangent.x) : 0) +
      (s.angle_jitter > 0 ? s.angle_jitter * (2 * random(411) - 1) : 0);
  const double size = s.diameter * (s.size_jitter > 0 ? 1 - s.size_jitter * random(412) : 1);
  const double flow = s.opacity_jitter > 0 ? 1 - s.opacity_jitter * random(413) : 1;
  const double across = s.diameter * s.scatter * (s.scatter > 0 ? 2 * random(410) - 1 : 0);
  const Point center{world.x - tangent.y * across, world.y + tangent.x * across};
  const auto make = [&](double scale, double lateral) {
    const Point at{center.x - std::sin(angle) * lateral, center.y + std::cos(angle) * lateral};
    auto dab = pixel_dab(at, size * scale, angle, s.roundness, {1, 0, 0, 1}, 1);
    dab.tip = s.tip;
    dab.flow *= flow;
    return std::optional<PaintDab>{std::move(dab)};
  };
  std::vector<PaintDab> dabs;
  if (s.amount > 0 && !s.rings) grains(s.texture, s.amount, size, s.count, make, dabs);
  else {
    dabs.push_back(*make(1, 0));
    dabs.back().rings = s.rings;
  }
  for (auto& dab : dabs) out.push_back({PaintStrokeOp::Kind::secondary, std::move(dab)});
  ++s.count;
}

}  // namespace vecto::core
