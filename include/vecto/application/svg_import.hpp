#pragma once
#include "vecto/core/document.hpp"
#include "vecto/core/image_intent.hpp"
#include <span>

namespace vecto::application {
// Transient codec result. Imported nodes use ordinary animated document types;
// SVG syntax and evaluated/raster fallback data never become a second document.
struct SvgImportNode final {
  enum class Kind { group, path, image } kind{Kind::group};
  std::string name;
  core::TransformIntent transform;
  double opacity{1.0};
  core::BlendMode blend{core::BlendMode::normal};
  core::Visibility visibility{core::Visibility::inherit};
  bool even_odd{};
  std::vector<core::PathContourIntent> contours;
  std::vector<core::AppearanceEntry> paints;
  core::ImageIntent image;
  std::vector<SvgImportNode> children;
};
// SWATCH-003: a global color swatch restored from Vecto-written CSS variables
// (`data-vecto-swatches` on the root); other CSS variables never become swatches.
struct SvgSwatch final {
  std::string name;
  core::Color value;
};
struct SvgArtwork final {
  std::string name{"SVG"};
  std::vector<SvgSwatch> swatches;
  double width{}, height{};
  SvgImportNode root;
  std::uint32_t rasterized_scopes{}, outlined_texts{};
};
// Throws on parse/resource/budget failures; never modifies a document.
[[nodiscard]] SvgArtwork decode_svg(std::span<const std::uint8_t> bytes,
                                    std::string_view resource_directory = {});
// Preview raster for file browsers, fitted inside max_side; never document state.
struct SvgThumbnail final {
  std::uint32_t width{}, height{};
  std::vector<std::uint8_t> rgba;  // Premultiplied RGBA8, row-major, tightly packed.
};
// Throws on parse/resource/budget failures.
[[nodiscard]] SvgThumbnail render_svg_thumbnail(std::span<const std::uint8_t> bytes,
                                                std::string_view resource_directory, std::uint32_t max_side);
} // namespace vecto::application
