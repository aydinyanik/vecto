#pragma once
// Trimap-based closed-form matting on the GPU (the color-line model), shared by
// the Refine Matte FX and Pixel Select's Refine Edge. Known pixels are fixed and
// unknown alpha minimizes the matting Laplacian energy, solved coarse to fine
// with guided upsampling and over-relaxed Jacobi sweeps that rebuild each 3x3
// window in registers. No pass reads back to the CPU.
#include "include/core/SkRefCnt.h"

#include <cstdint>
#include <string>
#include <vector>

class SkImage;
class SkRuntimeEffect;
class SkShader;
class SkSurface;
namespace vecto::core {
enum class EvaluationQuality : std::uint8_t;
}
namespace vecto::renderer {
struct SceneDrawMetrics;
}

namespace vecto::renderer::detail::matte {

// Runtime shader compilation that reports errors on stderr.
[[nodiscard]] sk_sp<SkRuntimeEffect> compile(const std::string& source);
// Texel-exact sampling with clamped edges, so border windows stay well posed.
[[nodiscard]] sk_sp<SkShader> texels(const sk_sp<SkImage>& image);
// Renders `shader` into a new working-format image on `target`'s context.
[[nodiscard]] sk_sp<SkImage> render(SkSurface& target, int width, int height, const sk_sp<SkShader>& shader,
                                    SceneDrawMetrics& metrics);

// One pyramid level: linear guide colors and trimap flags (r: foreground,
// g: background).
struct Level final {
  int width{}, height{};
  sk_sp<SkImage> guide, trimap;
};
struct Budget final {
  int coarse{}, level{};
};
[[nodiscard]] Budget iterations(core::EvaluationQuality quality);
// `shader` sampled at pyramid level `level` (each level halves the resolution).
[[nodiscard]] sk_sp<SkShader> scaled(const sk_sp<SkShader>& shader, int level);

// Level 0 holds `input`'s guide colors and `trimap`; coarser levels follow down
// to at most 24 px. Empty when a surface or shader is unavailable.
[[nodiscard]] std::vector<Level> pyramid(SkSurface& target, const sk_sp<SkImage>& input, sk_sp<SkImage> trimap,
                                         SceneDrawMetrics& metrics);
// The solved matte (alpha in .a) at level 0. `smoothness` (.r, 0-1) sets the
// window regularization on a log scale.
[[nodiscard]] sk_sp<SkImage> solve(SkSurface& target, const std::vector<Level>& levels, const sk_sp<SkShader>& smoothness,
                                   Budget budget, SceneDrawMetrics& metrics);
// Decontaminate's background color: a push-pull fill of clearly transparent
// pixels' colors over the whole image (weight-premultiplied).
[[nodiscard]] sk_sp<SkImage> background_estimate(SkSurface& target, const std::vector<Level>& levels,
                                                 const sk_sp<SkImage>& input, const sk_sp<SkImage>& solved,
                                                 SceneDrawMetrics& metrics);
// The subject's color near each pixel: the same fill seeded from clearly opaque
// pixels, so edge colors can take the subject's color without unmixing.
[[nodiscard]] sk_sp<SkImage> foreground_estimate(SkSurface& target, const std::vector<Level>& levels,
                                                 const sk_sp<SkImage>& input, const sk_sp<SkImage>& solved,
                                                 SceneDrawMetrics& metrics);

}  // namespace vecto::renderer::detail::matte
