#pragma once
#include "film_mapping.hpp"
#include "solid_frame_gather.hpp"

namespace vecto::solid {
// Workspace bounds of the painted layer, including projected solids, receivers,
// cards and child bodies. Unknown projection conservatively uses the viewport.
[[nodiscard]] std::optional<core::Rect> canvas_layer_bounds(const core::EvaluatedScene&,
    const core::Layer3DScope&, const SolidGatherCollection&, const core::CameraView&,
    core::AffineTransform board_to_world);
struct CanvasFilm final {
  unsigned x{}, y{}, width{}, height{};
  core::Rect world;
  FilmMapping mapping;
};
// Align outwards to physical pixels, add an 8 px reconstruction/denoising margin,
// and intersect the viewport (one pixel for empty child-body dependencies).
// Mapping and body placement describe the same crop.
[[nodiscard]] CanvasFilm crop_canvas_film(std::optional<core::Rect> bounds,
    core::Rect viewport, FilmMapping, unsigned width, unsigned height);
// Film for an explicit physical-pixel rect, clamped inside the viewport.
[[nodiscard]] CanvasFilm place_canvas_film(unsigned x, unsigned y, unsigned w, unsigned h,
    core::Rect viewport, FilmMapping, unsigned width, unsigned height);
}
