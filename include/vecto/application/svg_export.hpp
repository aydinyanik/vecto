#pragma once
#include "vecto/core/document.hpp"
#include "vecto/core/evaluator.hpp"
#include <functional>
#include <span>
#include <stop_token>

namespace vecto::application {
// SWATCH-003: a global color swatch written as a CSS custom property on the root
// (`--brand-blue`); linked solid Fill/Stroke entries reference it with a fallback.
struct SvgSwatchVariable final {
  std::string property;  // Custom property name without the leading "--".
  std::string swatch;    // Swatch name, restored by Vecto SVG import.
  core::Color value;     // Swatch value at the exported frame.
  std::vector<core::Uuid> entries;  // Appearance entries linked to the swatch.
};
[[nodiscard]] std::vector<SvgSwatchVariable> svg_swatch_variables(const core::Document&, double frame);
struct SvgExportSettings final {
  double raster_scale{1};
  std::uint32_t output_width{}, output_height{}; // Zero uses native artboard dimensions.
  int png_compression{6};
  double resolution_ppi{96.0}; // Raster pixel dimensions retain the page's physical size.
  std::vector<SvgSwatchVariable> swatch_variables{};
};
struct SvgExportResult final {
  std::vector<std::uint8_t> bytes;
  std::uint32_t vector_paths{}, embedded_images{}, rasterized_scopes{}, rasterized_fills{};
};
// PNG encoding of a cropped, Final-quality, isolated scene. The application
// supplies its production renderer on the existing dedicated output worker.
using SvgRasterizer=std::function<std::vector<std::uint8_t>(
    const core::EvaluatedScene&, core::Rect region, double scale, std::stop_token)>;
// PNG of the fill paint across an object-local rectangle, without path coverage,
// clipping, entry opacity or blending. SVG applies those on the vector path.
using SvgFillRasterizer=std::function<std::vector<std::uint8_t>(
    const core::DrawItem&, const core::EvaluatedAppearanceEntry&,
    core::Rect local_region, double local_scale, std::stop_token)>;
[[nodiscard]] SvgExportResult encode_svg(const core::EvaluatedScene&, SvgExportSettings,
    const SvgRasterizer&, const SvgFillRasterizer&, std::stop_token = {});
} // namespace vecto::application
