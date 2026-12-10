#pragma once
// Pixel Select's smart modes (docs/features/painting-and-animation.md): Object
// and Select Subject segment with SAM 2.1 when the optional model is installed
// (a GrabCut-style graph cut otherwise), Quick Select is an edge-aware graph cut
// brush, and Magnetic Lasso follows edges with a live wire. Everything reads the
// targeted Paint Layer's own pixels in its native grid and runs off the UI thread.
#include "vecto/core/pixel_selection.hpp"

#include <memory>
#include <optional>
#include <span>
#include <stop_token>
#include <vector>

namespace vecto::application {

// A Paint Layer's pixels over `domain`, box-filtered to at most 1024 pixels on
// the long side as sRGB bytes premultiplied over black. Immutable once built.
struct SmartSelectionImage final {
  core::PixelRect domain;
  int width{}, height{};
  std::vector<std::uint8_t> rgb;
};
[[nodiscard]] std::shared_ptr<const SmartSelectionImage> smart_selection_image(
    const core::PaintLayerIntent&, core::PixelRect domain, std::stop_token = {});

// Object mode's prompt in layer pixels: points that include and exclude, and an
// optional box around the object.
struct ObjectSelectionPrompt final {
  std::vector<core::Point> include, exclude;
  std::optional<core::Rect> box;
};
struct SmartSelectionResult final {
  core::PixelMask mask;
  bool ai{};  // False when the graph cut answered.
};
[[nodiscard]] SmartSelectionResult select_object_pixels(const SmartSelectionImage&, const ObjectSelectionPrompt&,
                                                        std::stop_token = {});
// The image's main subject: the most confident, most central object that does
// not run along the borders.
[[nodiscard]] SmartSelectionResult select_subject_pixels(const SmartSelectionImage&, std::stop_token = {});

// Quick Select: the region the brush stroke (layer pixels, `radius` in layer
// pixels) paints, grown to the nearest strong edges by a contrast-sensitive
// graph cut around it. Not combined with any selection.
[[nodiscard]] core::PixelMask quick_select_pixels(const core::PaintLayerIntent&, core::PixelRect domain,
                                                  std::span<const core::Point> stroke, double radius,
                                                  std::stop_token = {});

// Magnetic Lasso's edge map: low cost on strong edges, scaled to the layer's own
// contrast. Each cell box-averages `step` x `step` layer pixels from the source
// rectangle's corner, so a dense layer seen zoomed out is searched at the edges
// visible on screen. Cells are computed in 64 x 64 tiles on first use, so only
// what a search near the pointer reads is ever built; `fine()` is the same map
// at one cell per layer pixel, for placing the outline exactly. `domain()`,
// snapping and paths are in cells. Not thread-safe: one search at a time.
class EdgeCostMap final {
 public:
  static constexpr int kTile = 64;
  EdgeCostMap(core::PaintLayerIntent layer, core::PixelRect source, int step, int reference);
  ~EdgeCostMap();
  [[nodiscard]] core::PixelRect domain() const noexcept { return domain_; }
  [[nodiscard]] std::uint8_t at(int x, int y) const;
  [[nodiscard]] int step() const noexcept { return step_; }
  [[nodiscard]] core::Point to_cells(core::Point layer) const noexcept;
  [[nodiscard]] core::Point to_layer(core::Point cell) const noexcept;
  [[nodiscard]] const EdgeCostMap& fine() const;

 private:
  const std::uint8_t* tile(int tx, int ty) const;
  core::PaintLayerIntent layer_;
  core::PixelRect source_, domain_;
  int step_{1}, reference_{255}, tiles_x_{}, tiles_y_{};
  mutable std::vector<std::unique_ptr<std::uint8_t[]>> tiles_;
  mutable std::unique_ptr<EdgeCostMap> fine_;
};
// `step` layer pixels per cell (1 keeps every pixel). Only a small sample of the
// layer is read here, to scale costs to its contrast.
[[nodiscard]] std::shared_ptr<const EdgeCostMap> edge_cost_map(const core::PaintLayerIntent&, core::PixelRect domain,
                                                               std::stop_token = {}, int step = 1);
// The strongest edge pixel center within `radius` of `point`, or `point` itself
// when nothing within reach is an edge.
[[nodiscard]] core::Point snap_to_edge(const EdgeCostMap&, core::Point point, double radius);
// The cheapest 8-connected path along edges from `from` to `to` (cell centers,
// both included). With a `trail` (the pointer's path, in cells) it stays within
// `band` cells of it, so the wire follows the edge the user traced; otherwise it
// searches a corridor around the straight line.
[[nodiscard]] std::vector<core::Point> live_wire_path(const EdgeCostMap&, core::Point from, core::Point to,
                                                      std::stop_token = {}, std::span<const core::Point> trail = {},
                                                      double band = 0);

}  // namespace vecto::application
