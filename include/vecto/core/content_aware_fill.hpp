#pragma once
#include "vecto/core/pixel_selection.hpp"

#include <stop_token>
#include <vector>

namespace vecto::core {

// Content-Aware Fill (Pixel Select context bar): synthesizes the selected pixels
// of a Paint Layer from the surrounding pixels. A one-shot command, not a live
// effect: the result is written to a new layer above or into the layer itself.
enum class ContentFillOutput : std::uint8_t { new_layer, current_layer };
// How far a copied patch may change brightness and contrast to match its target.
enum class ContentFillColor : std::uint8_t { none, normal, high };
// How far a copied patch may rotate: none, ±22.5°, ±45°, ±90°, any angle.
enum class ContentFillRotation : std::uint8_t { none, low, medium, high, full };

inline constexpr int kMinimumContentFillPatch = 5, kMaximumContentFillPatch = 21;
struct ContentFillOptions final {
  ContentFillOutput output{ContentFillOutput::new_layer};
  bool sample_all_layers{};
  int patch_size{7};        // odd pixel width of the compared patches
  double structure{0.5};    // 0..1: preference for copying larger contiguous regions
  ContentFillColor color{ContentFillColor::normal};
  ContentFillRotation rotation{ContentFillRotation::none};
  friend bool operator==(const ContentFillOptions&, const ContentFillOptions&) = default;
};

// Linear premultiplied pixels of a layer-pixel rectangle, row-major.
struct ContentFillImage final {
  PixelRect rect;
  std::vector<PaintPixel> pixels;
};

// The work area: the selection plus surrounding context to copy from, inside
// `domain`. Empty when the selection misses the domain or the area would exceed
// kMaximumContentFillPixels.
inline constexpr std::size_t kMaximumContentFillPixels = 8 * 1024 * 1024;
[[nodiscard]] PixelRect content_fill_window(const PixelMask& hole, PixelRect domain, int patch_size);
// `source` with every pixel the mask covers synthesized from the uncovered ones.
// Deterministic. Throws std::runtime_error when there is nothing to copy from or
// when `stop` is requested.
[[nodiscard]] ContentFillImage content_aware_fill(const ContentFillImage& source, const PixelMask& hole,
                                                  const ContentFillOptions&, std::stop_token = {});

// A layer's own pixels over `rect`.
[[nodiscard]] ContentFillImage paint_layer_window(const PaintLayerIntent&, PixelRect rect);
// The filled pixels weighted by selection coverage: the tiles of a layer above.
[[nodiscard]] PaintTileMap content_fill_patch(const ContentFillImage& filled, const PixelMask&,
                                              PaintPixelFormat, std::stop_token = {});
// The layer's tiles with the selected pixels blended toward the fill by coverage.
[[nodiscard]] PaintTileMap content_fill_in_place(const PaintLayerIntent&, const ContentFillImage& filled,
                                                 const PixelMask&, std::stop_token = {});

}  // namespace vecto::core
