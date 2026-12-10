#pragma once
#include "vecto/core/content_aware_fill.hpp"
#include "vecto/core/pixel_selection.hpp"
#include "fill_tool_options.hpp"
namespace vecto::ui::windows {
// Session tool preferences; masks and gestures are not animated document intent.
struct PixelSelectionOptions final {
  core::PixelSelectionShape shape{core::PixelSelectionShape::rectangle};
  core::PixelSelectionCombine combine{core::PixelSelectionCombine::replace};
  double tolerance{.12};  // Color Select: perceptual distance (PixelColorMatch)
  double falloff{};
  core::PixelColorRange color_range{core::PixelColorRange::sampled};
  // What Color, Quick, Object and Magnetic read; Reference Layers falls back to
  // the layer itself without Fill References.
  FillSample sample{FillSample::current};
  double diameter{32}; // native layer pixels
  int feather{};
  bool antialias{true};
  bool contiguous{true};
  core::PaintResampling resampling{core::PaintResampling::bicubic};
  // Magnetic Lasso: how far from the pointer edges are found (native layer
  // pixels; pen pressure narrows it) and how often anchors are placed (0-100).
  double edge_width{10};
  double frequency{57};
  // Quick Mask shows Overlay whatever this is.
  core::PixelSelectionDisplay display{core::PixelSelectionDisplay::marching_ants};
  friend bool operator==(const PixelSelectionOptions&, const PixelSelectionOptions&) = default;
};

// The shape that selects the points of a Gaussian Splat (gaussian-splats.md section 12): the four
// drawn outlines select points; Color, Quick, Object and Magnetic read pixels, which points have
// none of, so they draw a Rectangle there.
[[nodiscard]] constexpr core::PixelSelectionShape splat_point_shape(core::PixelSelectionShape shape) noexcept {
  switch (shape) {
    case core::PixelSelectionShape::rectangle:
    case core::PixelSelectionShape::ellipse:
    case core::PixelSelectionShape::lasso:
    case core::PixelSelectionShape::polygon:
      return shape;
    case core::PixelSelectionShape::color:
    case core::PixelSelectionShape::paint:
    case core::PixelSelectionShape::object:
    case core::PixelSelectionShape::magnetic:
      break;
  }
  return core::PixelSelectionShape::rectangle;
}
}
