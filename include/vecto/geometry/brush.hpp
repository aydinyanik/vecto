#pragma once
#include "vecto/core/brush.hpp"
#include "vecto/geometry/path_gradient.hpp"
#include "vecto/geometry/variable_width_stroke.hpp"

#include "vecto/core/document_value_types.hpp"
#include <algorithm>
#include <memory>
namespace vecto::geometry {

struct BrushMark final {
  std::vector<StrokeCoverageContour> contours;
  std::optional<core::Color> color{};
  double opacity{1.0};
  double position{};
  bool even_odd{};
  std::size_t contour{};
  // Maps contact uv [0,1]² to owner-local points (image uv for image tips). The contours
  // (the stamp quad, or Dual Brush pieces of it) bound where the image is drawn.
  std::optional<core::AffineTransform> tip_frame{};
  // Intense Glaze: the opacity (dynamics and taper) the mark's flow builds
  // toward; `opacity` includes it, so the flow alone is opacity / cap.
  double cap{1.0};
  // Index in the shared contact-grain atlas; survives glaze sorting and clipping.
  std::size_t tip_texture_index{};
};
// Smooth per-pixel texture masking. Geometry resolves where each point lies along
// the stroke and samples each layer's dynamic parameters per frame; renderers
// evaluate the layers per pixel instead of cutting marks into flat cells.
struct BrushTextureMask final {
  std::vector<core::BrushTextureLayer> layers;  // enabled layers, in order
  double seed{};
  core::AffineTransform to_field{};             // owner-local point -> field space
  core::Rect field_bounds;                      // field space covered by the texels
  int field_width{}, field_height{};
  std::vector<float> field;                     // per texel: along, across, frame, 1
  int frames{};
  std::vector<float> parameters;                // per layer, per frame: tile, cos, sin, strength
  std::vector<float> half_widths;               // per frame: local stroke half-width
  std::vector<float> pressures;                 // per frame: pen pressure (medium without data)
  std::vector<float> offsets;                   // per layer: per-stroke grain offset s, t (texture units)
  std::vector<std::array<float, 3>> shading;     // per contact: tilt amount, unit-tip x/y projection
};
struct BrushCoverage final {
  std::vector<BrushMark> marks;
  core::Rect bounds;
  bool approximate{};
  std::shared_ptr<const BrushTextureMask> texture;  // null when untextured
  std::shared_ptr<const BrushTextureMask> tip_texture;  // grain deposited with each mark
  core::BrushTextureImage tip_image;  // image tips: marks with a tip_frame draw it
  // Glaze modes keep each point's strongest mark (by opacity, or by cap for
  // Intense Glaze); marks are then in ascending order of it, so renderers can
  // draw them with Src blending, which keeps the strongest at every pixel.
  core::BrushRendering rendering{core::BrushRendering::build_up};
};
// Each atlas cell has a one-texel guard around the contact's [0,1] square.
[[nodiscard]] inline core::Point brush_tip_texture_origin(const BrushTextureMask& mask, std::size_t index) {
  const auto columns = std::size_t(std::max(1, mask.field_width / 4));
  return {double(index % columns) * 4 + 1.5, double(index / columns) * 4 + 1.5};
}
// Texture mask alpha at an owner-local point: the CPU reference matching the
// renderer shader, for previews and consumers without a GPU pipeline.
[[nodiscard]] double brush_texture_alpha(const BrushTextureMask& mask, core::Point local) noexcept;

// All coverage is disposable owner-local appearance data. The world mapping is
// used only for non-scaling brushes, then inverted before publishing coverage.
[[nodiscard]] BrushCoverage evaluate_brush(const core::EvaluatedAppearanceEntry& entry,
    const core::CanonicalPath& path, const ArcLengthTable& table,
    const core::AffineTransform& world);
// `stamp` keys independent variation by stamp ordinal; omit it for continuous samples.
[[nodiscard]] double brush_pressure(const core::EvaluatedAppearanceEntry& entry,
    double pressure, double position, bool closed, core::Point tangent, std::size_t contour,
    std::size_t stamp = std::size_t(-1)) noexcept;
// The shaped start/end taper factor alone (1 on closed contours); brush_pressure
// includes it. Taper Opacity fades marks by it.
[[nodiscard]] double brush_taper(const core::EvaluatedAppearanceEntry& entry,
    double pressure, double position, bool closed, core::Point tangent, std::size_t contour,
    std::size_t stamp = std::size_t(-1)) noexcept;
[[nodiscard]] double brush_nib_width(const core::EvaluatedAppearanceEntry& entry,
    core::Point tangent) noexcept;
// Analytic tip outline in tip units (the round tip has radius 0.5).
[[nodiscard]] StrokeCoverageContour brush_tip_contour(core::BrushTip kind, int resolution);
// An image tip's quad in tip units (longest side 1, centered), corners in image
// order: top-left, top-right, bottom-right, bottom-left.
[[nodiscard]] StrokeCoverageContour brush_image_tip_contour(const core::BrushTextureImage& image);
// Whether stamps draw the tip image: an image tip with an image, on a family
// that stamps tips rather than captured artwork.
[[nodiscard]] bool uses_image_tip(const core::EvaluatedAppearanceEntry& entry) noexcept;
[[nodiscard]] bool uses_continuous_brush(const core::EvaluatedAppearanceEntry& entry) noexcept;

}  // namespace vecto::geometry
