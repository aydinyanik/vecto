#pragma once
#include <cmath>
#include <cstdint>
#include <string_view>

namespace vecto::core {
// PDF export policy (docs/features/pdf-export.md). Output-preset state only:
// never authored artwork and never animated.
enum class PdfColorMode : std::uint8_t {
  rgb,              // All paint as ICC-characterized RGB; inks and CMYK convert.
  cmyk,             // Process CMYK output condition; CMYK numbers, pure K and
                    // named inks are preserved, overprint is honored.
  cmyk_process,     // As cmyk, but named inks convert to process CMYK.
};
enum class PdfStandard : std::uint8_t { none, pdf_x4 };
enum class PdfPageLayout : std::uint8_t { combined, separate };
struct PdfSettings final {
  PdfColorMode color{PdfColorMode::rgb};
  PdfStandard standard{PdfStandard::none};
  PdfPageLayout pages{PdfPageLayout::combined};
  // Explicit permission for scopes whose operation cannot keep a protected ink
  // (hue effects, perceptual gradients) to become process color. Off: blocker.
  bool allow_process_conversion{};
  double raster_ppi{300};       // Raster fallback resolution on the page.
  double max_image_ppi{};       // 0 keeps source pixels; otherwise downsample above.
  double minimum_stroke_pt{.25};  // Preflight reports thinner evaluated strokes.
  friend bool operator==(const PdfSettings&, const PdfSettings&) = default;
};
[[nodiscard]] inline bool valid_pdf_settings(const PdfSettings& value) noexcept {
  return (value.color == PdfColorMode::rgb || value.color == PdfColorMode::cmyk ||
          value.color == PdfColorMode::cmyk_process) &&
      (value.standard == PdfStandard::none || value.standard == PdfStandard::pdf_x4) &&
      (value.pages == PdfPageLayout::combined || value.pages == PdfPageLayout::separate) &&
      // PDF/X-4 here declares a CMYK output condition.
      (value.standard == PdfStandard::none || value.color != PdfColorMode::rgb) &&
      std::isfinite(value.raster_ppi) && value.raster_ppi >= 36 && value.raster_ppi <= 2400 &&
      std::isfinite(value.max_image_ppi) && (value.max_image_ppi == 0 ||
          (value.max_image_ppi >= 36 && value.max_image_ppi <= 4800)) &&
      std::isfinite(value.minimum_stroke_pt) && value.minimum_stroke_pt >= 0 &&
      value.minimum_stroke_pt <= 10;
}
[[nodiscard]] inline bool pdf_print_policy(const PdfSettings& value) noexcept {
  return value.color != PdfColorMode::rgb;
}
[[nodiscard]] inline std::string_view pdf_color_mode_name(PdfColorMode value) noexcept {
  switch (value) {
    case PdfColorMode::rgb: return "rgb";
    case PdfColorMode::cmyk: return "cmyk";
    case PdfColorMode::cmyk_process: return "cmyk_process";
  }
  return "invalid";
}
[[nodiscard]] inline std::string_view pdf_standard_name(PdfStandard value) noexcept {
  return value == PdfStandard::pdf_x4 ? "pdf_x4" : "none";
}
[[nodiscard]] inline std::string_view pdf_page_layout_name(PdfPageLayout value) noexcept {
  return value == PdfPageLayout::separate ? "separate" : "combined";
}
}  // namespace vecto::core
