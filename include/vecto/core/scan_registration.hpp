#pragma once
// Scan registration (docs/features/painting-and-animation.md Stage 12a): finds a
// reference scan's two register marks in another scan and turns the matches into a
// rigid change of that scan Image's transform.
#include "vecto/core/document_primitives.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace vecto::core {

struct ImagePixels;

// Greyscale composited over white paper, row-major, 0 (black) to 1 (white).
struct ScanGray final {
  std::uint32_t width{}, height{};
  std::vector<float> values;
};
[[nodiscard]] ScanGray scan_gray(const ImagePixels&);

// The position (in `target` pixels, centres at +0.5) of the patch around `mark` in
// `reference`, searched within `radius` pixels: normalized cross-correlation, coarse
// to fine with sub-pixel refinement. Score is the correlation (-1..1); nullopt when the
// patch is flat or leaves either image.
struct ScanMarkMatch final {
  Point position;
  double score{};
};
inline constexpr double kScanMatchMinimumScore = 0.5;
[[nodiscard]] std::optional<ScanMarkMatch> match_scan_mark(const ScanGray& reference, Point mark,
                                                           const ScanGray& target, double radius);

// Image-local position of a pixel position, and back, for an Image of `width` x
// `height` units showing `pixel_width` x `pixel_height` pixels.
[[nodiscard]] Point scan_pixel_to_local(Point pixel, double width, double height, double pixel_width, double pixel_height) noexcept;
[[nodiscard]] Point scan_local_to_pixel(Point local, double width, double height, double pixel_width, double pixel_height) noexcept;

// `current` turned and moved (scale and origin kept) so that its image-local marks
// land where `reference` places the reference marks, both transforms in the same
// parent space. Nullopt for a transform with an explicit affine or coincident marks.
[[nodiscard]] std::optional<TransformIntent> registered_scan_transform(
    const TransformIntent& reference, const std::array<Point, 2>& reference_marks,
    const TransformIntent& current, const std::array<Point, 2>& current_marks);

}  // namespace vecto::core
