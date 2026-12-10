#pragma once
#include "vecto/core/compression_cleanup.hpp"
#include <optional>

namespace vecto::core {
struct ImagePixels;
// The decoded image's oriented size and the source-pixel phase of its first
// compression block: EXIF orientation can move the encoded image's first pixel
// to the right or bottom edge.
struct CompressionBlockOrigin final {
  double width{}, height{}, phase_x{}, phase_y{};
};
[[nodiscard]] std::optional<CompressionBlockOrigin> compression_block_origin(const ImagePixels&) noexcept;

// Detect Settings: Compression Cleanup settings measured from one decoded frame.
// The block grid is the size and offset at which tone steps peak periodically;
// Edge Threshold and Dering follow the size and contrast of those steps;
// Deband follows how often smooth areas step by one to six levels between
// flat runs.
struct CompressionEstimate final {
  CompressionCleanupPatch settings; // Every field but Strength, which stays the user's mix.
  bool grid_found{};
  double grid_contrast{};           // Block-edge steps relative to other steps; 1 means none.
  bool banding{};
};
// Nullopt when the pixels are missing, not fully decoded or too small to measure.
[[nodiscard]] std::optional<CompressionEstimate> estimate_compression_cleanup(const ImagePixels&);
} // namespace vecto::core
