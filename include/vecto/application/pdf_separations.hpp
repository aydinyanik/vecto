#pragma once
#include "vecto/application/pdf_plan.hpp"
#include "vecto/core/color.hpp"
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <stop_token>
#include <string>
#include <vector>

// Separations Preview (docs/features/pdf-export.md section 5, preview scope): the
// printing plates of one compiled PDF page. The plates come from the same page plan
// the PDF writer serializes, so overprint, knockout, transparency groups, clips and
// flattened effects separate as the exported file does. Framework-free; the renderer
// supplies path coverage only.
//
// Coordinate spaces: plan ops map into page points (MediaBox top-left, y down);
// plate pixel (x, y) covers page points [x, x + 1) / pixels_per_point.
namespace vecto::application {

// How the plan's process encodings map into the output condition.
struct SeparationColor final {
  std::shared_ptr<const core::CmykConverter> output;  // Output condition; null: uncalibrated.
  std::shared_ptr<const core::CmykConverter> source;  // pdf::Profile::cmyk_source; null: as device.
  core::ColorProfile rgb_profile{core::ColorProfile::srgb};  // pdf::Profile::rgb encoding.
};

struct SeparationPlate final {
  std::string name;  // "Cyan", "Magenta", "Yellow", "Black" or the exact PDF colorant name.
  bool process{};
  // Full-tint appearance in output CMYK: the process ink itself, or a spot's alternate.
  std::array<float, 4> appearance_cmyk{};
  std::vector<std::uint8_t> tint;  // width * height ink amounts (255 = 100%), top row first.
};

struct SeparationPlates final {
  std::uint32_t width{}, height{};
  double pixels_per_point{};
  // Cyan, Magenta, Yellow and Black first, then spot colorants in first-use order.
  std::vector<SeparationPlate> plates;
  // Behaviors the preview simulates rather than reproduces exactly.
  std::vector<std::string> approximations;
};

// Anti-aliased 8-bit coverage of one path, limited to the plate image.
struct PdfCoverageMask final {
  std::int32_t x{}, y{};
  std::uint32_t width{}, height{};
  std::vector<std::uint8_t> alpha;  // width * height, top row first.
};
// Fills `path` (stroke: null) or its stroke outline, transformed by `to_pixels`, into
// an image of `width` x `height` pixels. Empty when nothing lands in the image.
using PdfCoverageRasterizer = std::function<PdfCoverageMask(const core::CanonicalPath& path,
    const pdf::Stroke* stroke, const core::AffineTransform& to_pixels, std::uint32_t width,
    std::uint32_t height)>;

// Largest plate image render_pdf_separations accepts.
inline constexpr std::size_t kSeparationPixelLimit = std::size_t{4} << 20;

// Composites `page` per colorant at `pixels_per_point`. Throws on cancellation or when
// the image would exceed kSeparationPixelLimit.
[[nodiscard]] SeparationPlates render_pdf_separations(const pdf::PagePlan& page,
    const SeparationColor& color, double pixels_per_point, const PdfCoverageRasterizer& coverage,
    std::stop_token stop = {});

// Simulated appearance of the visible plates on white paper: opaque linear-sRGB pixels,
// width * height, top row first. Spot plates print in their alternate colors.
[[nodiscard]] std::vector<std::array<float, 4>> separation_display(const SeparationPlates& plates,
    std::span<const bool> visible, const SeparationColor& color);

// Ink amounts (0-1) of every plate at a page point; empty outside the plates.
[[nodiscard]] std::vector<float> separation_inks_at(const SeparationPlates& plates, core::Point page_pt);

}  // namespace vecto::application
