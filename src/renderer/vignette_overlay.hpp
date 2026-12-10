#pragma once
#include "vecto/core/canonical_path.hpp"
#include "vecto/core/vignette_effect.hpp"
#include <memory>
class SkCanvas;
namespace vecto::core { struct CanvasProjection; }
namespace vecto::renderer {
struct CanvasBackgroundPalette;
struct VignetteOverlay final {
  std::shared_ptr<const core::CanonicalPath> contour;
  core::VignetteSettings settings;
  core::AffineTransform to_world;
  friend bool operator==(const VignetteOverlay& a, const VignetteOverlay& b) {
    return a.settings == b.settings && a.to_world == b.to_world &&
        (a.contour == b.contour || (a.contour && b.contour && *a.contour == *b.contour));
  }
};
void draw_vignette_overlay(SkCanvas&, const VignetteOverlay&, const core::CanvasProjection&,
    const CanvasBackgroundPalette&, double device_scale);
}
