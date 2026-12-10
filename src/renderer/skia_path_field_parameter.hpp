#pragma once
#include "include/core/SkRefCnt.h"

#include <cstdint>
#include <memory>

class SkShader;
class SkSurface;

namespace vecto::core {
enum class EvaluationQuality : std::uint8_t;
struct EvaluatedEffect;
struct EvaluatedPathFieldProgram;
struct Rect;
}  // namespace vecto::core

namespace vecto::renderer {
struct SceneDrawMetrics;
namespace detail {

// Path Field curve data on the GPU. Each curve is flooded once into a retained nearest-point
// image, reaching only as far as Radius; X and Y of one Field and unchanged frames share it.
// Reading any Output per pixel is then two texture reads. Nothing is read back to the CPU.
//
// Call before an FX stage reads its parameters: it floods every curve the effect uses that
// is not already retained. `raster_scale` is the FX raster's pixels per owner unit.
void prepare_path_field_parameters(SkSurface& target, const core::EvaluatedEffect& effect,
    double raster_scale, core::EvaluationQuality quality, SceneDrawMetrics& metrics);

// The same for one program outside an effect.
void prepare_path_field_program(SkSurface& target, const std::shared_ptr<const core::EvaluatedPathFieldProgram>& program,
    core::Rect field_bounds, double raster_scale, core::EvaluationQuality quality, SceneDrawMetrics& metrics);

// The Field's signal and contribution in R and G, in FX raster pixels, for the Field program
// that reads this source (skia_field_pass_shader.cpp). `field_bounds` is the owner-local
// rectangle the Field was prepared for; `bounds` and `scale` describe the FX raster. Contributes
// nothing where the curve has not been flooded. `channel`: 0 X, 1 Y, 2 scalar. `radius_map` and
// `inner_map`, in FX pixels, drive Radius and Inner Radius per pixel; the program's Radius is then
// the most the flood reaches.
[[nodiscard]] sk_sp<SkShader> path_field_signal_shader(
    const std::shared_ptr<const core::EvaluatedPathFieldProgram>& program, int channel,
    core::Rect field_bounds, core::Rect bounds, double scale,
    sk_sp<SkShader> radius_map = {}, sk_sp<SkShader> inner_map = {});

}  // namespace detail
}  // namespace vecto::renderer
