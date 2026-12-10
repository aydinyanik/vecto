#pragma once
// Pixel Select's Refine Edge (docs/features/painting-and-animation.md): the
// selection's outline becomes a trimap whose unknown band (Edge Radius, Smart
// Radius and the Refine Edge brush) is solved by the GPU matting solver against
// the layer's own colors, then Smooth, Feather, Contrast and Shift Edge finish
// the matte. The settings are session tool state, never document intent.
#include "vecto/core/paint_field.hpp"
#include "vecto/core/pixel_selection.hpp"

#include <functional>
#include <span>
#include <stop_token>
#include <string>
#include <vector>

namespace vecto::core {

struct RefineEdgeSettings final {
  double radius{};         // Edge Radius, layer pixels
  bool smart_radius{};     // keep only textured (soft) parts of the band unknown
  double smooth{};         // layer pixels
  double feather{};        // layer pixels
  double contrast{};       // 0-1
  double shift_edge{};     // -1 (inward) to 1 (outward)
  double decontaminate{};  // 0-1, New Paint Layer output only
  friend bool operator==(const RefineEdgeSettings&, const RefineEdgeSettings&) = default;
};
inline constexpr double kRefineEdgeMaximumRadius = 500, kRefineEdgeMaximumSmooth = 100, kRefineEdgeMaximumFeather = 250;
// Where Apply sends the refined matte. Every output but Selection is document
// intent: a new Paint Layer, a Paint Field, or a Paint Field masking the layer.
enum class RefineEdgeOutput : std::uint8_t { selection, paint_layer, mask, paint_field };

inline constexpr std::uint8_t kTrimapBackground = 0, kTrimapUnknown = 128, kTrimapForeground = 255;

// The layer pixels a refinement reads: the selection and brush strokes widened
// by the Edge Radius, inside the layer's selectable domain.
[[nodiscard]] PixelRect refine_edge_domain(const PixelMask& selection, const PixelMask& brush,
                                           const RefineEdgeSettings&, PixelRect layer_domain);
// One trimap byte per pixel of `rect`: pixels within the Edge Radius of the 50%
// outline are unknown (with Smart Radius, only where `rgba` is textured or near
// the outline), `add` makes pixels unknown and `erase` restores the selection.
// `rgba` is straight sRGB bytes over `rect`, or empty.
[[nodiscard]] std::vector<std::uint8_t> refine_edge_trimap(PixelRect rect, const PixelMask& selection,
    std::span<const std::uint8_t> rgba, const PixelMask& add, const PixelMask& erase, const RefineEdgeSettings&,
    std::stop_token = {});
// The Refine Edge brush: round, antialiased coverage `radius` around a stroke
// polyline in layer pixels (one point paints a dot).
[[nodiscard]] PixelMask brush_stroke_pixel_mask(std::span<const Point> stroke, double radius, std::stop_token = {});
// Known pixels keep the selection's coverage, unknown ones take the solved
// alpha; then Smooth, Feather, Contrast and Shift Edge, in that order.
[[nodiscard]] PixelMask finish_refine_edge(PixelRect rect, const PixelMask& selection, std::span<const std::uint8_t> trimap,
                                           std::span<const std::uint8_t> alpha, const RefineEdgeSettings&,
                                           std::stop_token = {});

// A mask as a Paint Field grid in the local space of a layer whose pixels are
// `density` per unit: corner samples one cell per pixel (coarser past the tile
// limit), uniform tiles inside and nothing outside.
[[nodiscard]] PaintFieldGrid pixel_mask_paint_field(const PixelMask&, double density, std::stop_token = {});
// The selected pixels lifted as Refine Edge's New Paint Layer output; with
// `decontaminate`, colors inside `rect` move toward `foreground` (straight sRGB
// bytes over `rect`) by that amount.
[[nodiscard]] PaintTileMap refine_edge_layer_pixels(const PaintLayerIntent&, const PixelMask&, PixelRect rect,
    std::span<const std::uint8_t> foreground, double decontaminate, std::stop_token = {});

// The GPU solve (renderer::refine_edge_matte_solver): straight sRGB colors and
// a trimap in, the solved alpha (and, on request, the decontaminated straight
// sRGB color: the subject's nearby color at the edges) out, all `width` x `height`.
struct RefineEdgeMatteRequest final {
  int width{}, height{};
  std::span<const std::uint8_t> rgba;
  std::span<const std::uint8_t> trimap;
  bool foreground{};
};
struct RefineEdgeMatteResult final {
  std::vector<std::uint8_t> alpha;
  std::vector<std::uint8_t> foreground;
  std::string error;
};
using RefineEdgeMatteSolver = std::function<RefineEdgeMatteResult(const RefineEdgeMatteRequest&, std::stop_token)>;

}  // namespace vecto::core
