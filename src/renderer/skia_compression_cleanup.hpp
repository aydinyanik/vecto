#pragma once
#include "include/core/SkRefCnt.h"
class SkShader;
class SkImage;
class SkSurface;
namespace vecto::core { struct DrawItem; struct EvaluatedEffect; struct Rect; }
namespace vecto::renderer {
struct SceneDrawMetrics;
namespace detail {
// The compression block grid in owner-local units: where source pixel (0, 0)
// starts, how wide one source pixel is, and the source-pixel phase of the
// first block edge (non-zero when an orientation flips the decoded image).
struct CompressionGrid final {
  double origin_x{}, origin_y{}, pitch_x{1}, pitch_y{1}, phase_x{}, phase_y{};
};
// Image and video owners use their decoded source pixels; any other owner uses
// one owner-local unit per pixel from its unpadded bounds.
[[nodiscard]] CompressionGrid compression_grid(const core::DrawItem&, core::Rect source_bounds) noexcept;
[[nodiscard]] sk_sp<SkShader> compression_cleanup_shader(SkSurface&, const core::EvaluatedEffect&,
    core::Rect bounds, double scale, const CompressionGrid&, const sk_sp<SkImage>&, SceneDrawMetrics&);
}
}
