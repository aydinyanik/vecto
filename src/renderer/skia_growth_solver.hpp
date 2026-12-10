#pragma once
#include "include/core/SkRefCnt.h"

class SkShader;
class SkSurface;

namespace vecto::core {
enum class EvaluationQuality : std::uint8_t;
struct EvaluatedEffect;
struct EvaluatedGrowthParameter;
struct Rect;
}  // namespace vecto::core

namespace vecto::renderer {
struct SceneDrawMetrics;
namespace detail {

// Growth Field arrival maps, retained on the GPU per solve input. The map only ever
// advances as far as the clock needs: scrubbing back costs nothing, and playback spends
// a few passes per frame. Nothing is read back to the CPU.
//
// Call before an FX stage reads its parameters: it builds or advances the map of every
// Growth Field the effect uses. Final quality finishes all outstanding work in this
// call; other qualities spend a bounded budget and mark the draw as needing another frame.
void prepare_growth_parameters(SkSurface& target, const core::EvaluatedEffect& effect,
    core::EvaluationQuality quality, SceneDrawMetrics& metrics);

// The Field's scalar signal, mapped onto the FX parameter. `bounds` and `scale` describe
// the FX raster. Falls back to the parameter's neutral value until the map exists.
[[nodiscard]] sk_sp<SkShader> growth_parameter_shader(const core::EvaluatedGrowthParameter& parameter,
    core::Rect bounds, double scale, double multiplier);

}  // namespace detail
}  // namespace vecto::renderer
