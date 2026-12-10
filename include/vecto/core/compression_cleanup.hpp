#pragma once
#include <array>
#include <optional>
#include <string_view>

namespace vecto::core {
// Removes JPEG/H.264 block edges, ringing and banding. The block grid is
// measured in source pixels: an image or video owner maps it onto its decoded
// pixels; any other owner uses one document unit per pixel from its bounds.
struct CompressionCleanupSettings final {
  double strength{1.0};        // Mix of the cleaned result over the source.
  double edge_threshold{0.1};  // Encoded tone step above which a block edge is real detail.
  double dering{0.5};          // Smooths ripples beside strong edges.
  double deband{0.0};          // Smooths faint steps in gradients.
  double block_size{8.0};      // Compression block size, in source pixels.
  double offset_x{0.0}, offset_y{0.0}; // Grid offset, in source pixels.
  friend bool operator==(const CompressionCleanupSettings&, const CompressionCleanupSettings&) = default;
};
struct CompressionCleanupPatch final {
  std::optional<double> strength, edge_threshold, dering, deband, block_size, offset_x, offset_y;
  friend bool operator==(const CompressionCleanupPatch&, const CompressionCleanupPatch&) = default;
};
struct CompressionCleanupParameter final {
  std::string_view property, label;
  double CompressionCleanupSettings::* member;
  std::optional<double> CompressionCleanupPatch::* patch;
  double minimum, maximum, neutral, display_scale, scrub_step;
  bool spatial; // Per-pixel Field target; the grid itself must stay uniform.
};
inline constexpr std::array<CompressionCleanupParameter, 7> kCompressionCleanupParameters{{
    {"compression_cleanup.strength", "Strength", &CompressionCleanupSettings::strength,
        &CompressionCleanupPatch::strength, 0, 1, 0, 100, 1, true},
    {"compression_cleanup.edge_threshold", "Edge Threshold", &CompressionCleanupSettings::edge_threshold,
        &CompressionCleanupPatch::edge_threshold, 0, 1, 0, 255, 1, true},
    {"compression_cleanup.dering", "Dering", &CompressionCleanupSettings::dering,
        &CompressionCleanupPatch::dering, 0, 1, 0, 100, 1, true},
    {"compression_cleanup.deband", "Deband", &CompressionCleanupSettings::deband,
        &CompressionCleanupPatch::deband, 0, 1, 0, 100, 1, true},
    {"compression_cleanup.block_size", "Block Size", &CompressionCleanupSettings::block_size,
        &CompressionCleanupPatch::block_size, 4, 64, 8, 1, 1, false},
    {"compression_cleanup.offset_x", "Grid Offset X", &CompressionCleanupSettings::offset_x,
        &CompressionCleanupPatch::offset_x, -64, 64, 0, 1, 1, false},
    {"compression_cleanup.offset_y", "Grid Offset Y", &CompressionCleanupSettings::offset_y,
        &CompressionCleanupPatch::offset_y, -64, 64, 0, 1, 1, false},
}};
void apply_compression_cleanup_patch(CompressionCleanupSettings&, const CompressionCleanupPatch&);
[[nodiscard]] bool valid_compression_cleanup(const CompressionCleanupSettings&) noexcept;
} // namespace vecto::core
