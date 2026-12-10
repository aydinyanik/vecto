#include "skia_optical_flow_shader.hpp"

#include "skia_render_caches.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/evaluated_optical_flow.hpp"

#include "include/core/SkImage.h"
#include "include/core/SkM44.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkTileMode.h"
#include "include/effects/SkRuntimeEffect.h"

#include <array>
#include <cstdio>
#include <vector>

namespace vecto::renderer::detail {
namespace {

// (dx, dy, confidence, 1) per grid cell as an F16 texture (the working format every
// backend samples), cached per decoded grid and vector set.
sk_sp<SkImage> grid_image(const std::shared_ptr<const core::OpticalFlowGrid>& grid, core::OpticalFlowVectors vectors) {
  struct Entry {
    std::shared_ptr<const core::OpticalFlowGrid> grid;
    core::OpticalFlowVectors vectors{};
    sk_sp<SkImage> image;
  };
  struct Cache { std::array<Entry, 8> entries; std::size_t next{}; };
  auto& [entries, next] = render_caches().get<Cache>();
  for (const auto& entry : entries)
    if (entry.image && entry.grid == grid && entry.vectors == vectors) return entry.image;
  const auto& values = vectors == core::OpticalFlowVectors::motion ? grid->motion
      : vectors == core::OpticalFlowVectors::inverse ? grid->inverse : grid->forward;
  const auto& confidence = vectors == core::OpticalFlowVectors::motion ? grid->confidence
      : vectors == core::OpticalFlowVectors::inverse ? grid->inverse_confidence : grid->forward_confidence;
  const auto cells = std::size_t(grid->width) * grid->height;
  if (values.size() != cells * 2 || confidence.size() != cells) return nullptr;
  std::vector<SkColor4f> pixels(cells);
  for (std::size_t i = 0; i < cells; ++i) pixels[i] = {values[i * 2], values[i * 2 + 1], confidence[i] / 255.F, 1};
  const auto info = SkImageInfo::Make(int(grid->width), int(grid->height), kRGBA_F32_SkColorType, kPremul_SkAlphaType);
  auto image = working_raster_image(SkPixmap(info, pixels.data(), std::size_t(grid->width) * sizeof(SkColor4f)));
  if (image) { entries[next] = {grid, vectors, image}; next = (next + 1) % entries.size(); }
  return image;
}

}  // namespace
sk_sp<SkShader> optical_flow_grid_shader(const std::shared_ptr<const core::OpticalFlowGrid>& grid, core::OpticalFlowVectors vectors) {
  const auto image = grid ? grid_image(grid, vectors) : nullptr;
  return image ? image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions(SkFilterMode::kLinear)) : nullptr;
}

sk_sp<SkShader> optical_flow_parameter_shader(const core::EvaluatedOpticalFlowParameter& parameter,
    core::Rect bounds, double scale, double multiplier) {
  static const auto runtime = [] {
    auto compiled = SkRuntimeEffect::MakeForShader(SkString(R"(
      uniform shader grid;
      uniform float2 gridSize; // 0: no analysis yet (no movement, no confidence)
      uniform float2 origin; uniform float invScale;
      uniform float3 uvX; uniform float3 uvY;
      uniform int camera; uniform float2 translation; uniform float4 simA; uniform float2 simB;
      uniform int accumulated; uniform int lostZero;
      uniform float timeScale; uniform float deadzone; uniform float cellPixels; uniform float gain;
      uniform float4 cellToOwner;
      uniform int outputMode; uniform float fullMagnitude; uniform int invertSignal; uniform int vectorAxes;
      uniform int channel; uniform int valueMode; uniform int blend;
      uniform float low; uniform float high; uniform float strength;
      uniform float base; uniform float neutral; uniform float minimum; uniform float maximum; uniform float multiplier;
      // FieldBlendMode order: add, subtract, multiply, divide, minimum, maximum, difference,
      // exclude, replace, average, power.
      float operation(float current, float operand) {
        float r = current;
        if (blend == 0) r = current + operand;
        else if (blend == 1) r = current - operand;
        else if (blend == 2) r = current * operand;
        else if (blend == 3) r = abs(operand) > 1e-12 ? current / operand : current;
        else if (blend == 4) r = min(current, operand);
        else if (blend == 5) r = max(current, operand);
        else if (blend == 6) r = abs(current - operand);
        else if (blend == 7) r = current + operand - 2 * current * operand;
        else if (blend == 8) r = operand;
        else if (blend == 9) r = (current + operand) * 0.5;
        else r = pow(current, operand);
        return r;
      }
      float signal(float raw) {
        raw = max(raw, 0);
        return clamp(invertSignal != 0 ? 1 - raw : raw, 0, 1);
      }
      float4 main(float2 p) {
        float2 q = origin + p * invScale;
        float2 uv = float2(uvX.x * q.x + uvX.y * q.y + uvX.z, uvY.x * q.x + uvY.y * q.y + uvY.z);
        // Off the footage a Value keeps the incoming value; a Mask reads zero.
        bool inside = uv.x >= 0 && uv.y >= 0 && uv.x <= 1 && uv.y <= 1;
        float result = base;
        if (!inside && valueMode == 0) result = neutral + (base - neutral) * clamp(1 + strength * (operation(1, 0) - 1), 0, 1);
        if (inside) {
          float2 d = float2(0);
          float confidence = 0;
          if (gridSize.x > 0) {
            // Texel centers sit at cell + 0.5: the CPU sampler's clamped bilinear read.
            float2 t = clamp(uv * gridSize, float2(0.5), gridSize - 0.5);
            float4 c = grid.eval(t);
            d = c.xy; confidence = c.z;
            if (camera == 1) d -= translation;
            else if (camera == 2) {
              float2 r = t - simB;
              d -= float2(simA.x * r.x - simA.y * r.y + simA.z, simA.y * r.x + simA.x * r.y + simA.w);
            }
            if (accumulated != 0) { if (lostZero != 0) d *= confidence; }
            else d *= timeScale;
            if (accumulated == 0 && deadzone > 0) d *= smoothstep(deadzone * 0.5, deadzone, length(d) * cellPixels);
          }
          float2 motion = gain * float2(cellToOwner.x * d.x + cellToOwner.z * d.y, cellToOwner.y * d.x + cellToOwner.w * d.y);
          float s;
          if (vectorAxes != 0) {
            float m = channel == 0 ? motion.x : motion.y;
            s = abs(high - low) > 0 ? clamp((m - low) / (high - low), 0, 1) : 0;
          } else if (outputMode == 0) s = clamp(length(motion) / fullMagnitude, 0, 1);
          else if (outputMode == 1) s = (atan(motion.y, motion.x) / 3.14159265358979 + 1) * 0.5;
          else if (outputMode == 2) s = clamp(0.5 + 0.5 * motion.x / fullMagnitude, 0, 1);
          else if (outputMode == 3) s = clamp(0.5 + 0.5 * motion.y / fullMagnitude, 0, 1);
          else s = clamp(confidence, 0, 1);
          s = signal(s);
          if (valueMode != 0) result = base + strength * (operation(base, low + (high - low) * s) - base);
          else result = neutral + (base - neutral) * clamp(1 + strength * (operation(1, s) - 1), 0, 1);
        }
        return float4(clamp(result, minimum, maximum) * multiplier, 0, 0, 1);
      }
    )"));
    if (!compiled.effect) std::fprintf(stderr, "Optical Flow Field shader: %s\n", compiled.errorText.c_str());
    return std::move(compiled.effect);
  }();
  if (!runtime) return nullptr;
  SkRuntimeShaderBuilder builder(runtime);
  sk_sp<SkImage> image;
  if (parameter.grid && parameter.grid->width && parameter.grid->height) image = grid_image(parameter.grid, parameter.vectors);
  if (image) {
    builder.child("grid") = image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions(SkFilterMode::kLinear));
    builder.uniform("gridSize") = SkV2{float(parameter.grid->width), float(parameter.grid->height)};
  } else {
    builder.child("grid") = SkShaders::Color(SK_ColorTRANSPARENT);
    builder.uniform("gridSize") = SkV2{0, 0};
  }
  const auto& uv = parameter.owner_to_uv;
  builder.uniform("origin") = SkV2{float(bounds.x), float(bounds.y)};
  builder.uniform("invScale") = float(1 / scale);
  builder.uniform("uvX") = SkV3{float(uv.a), float(uv.c), float(uv.tx)};
  builder.uniform("uvY") = SkV3{float(uv.b), float(uv.d), float(uv.ty)};
  builder.uniform("camera") = int(parameter.camera);
  builder.uniform("translation") = SkV2{parameter.translation[0], parameter.translation[1]};
  const auto& s = parameter.similarity;
  builder.uniform("simA") = SkV4{s[0], s[1], s[2], s[3]};
  builder.uniform("simB") = SkV2{s[4], s[5]};
  builder.uniform("accumulated") = parameter.accumulated ? 1 : 0;
  builder.uniform("lostZero") = parameter.lost_zero ? 1 : 0;
  builder.uniform("timeScale") = float(parameter.time_scale);
  builder.uniform("deadzone") = float(parameter.deadzone);
  builder.uniform("cellPixels") = float(parameter.cell_source_pixels);
  builder.uniform("gain") = float(parameter.gain);
  const auto& m = parameter.cell_to_owner;
  builder.uniform("cellToOwner") = SkV4{float(m[0]), float(m[1]), float(m[2]), float(m[3])};
  builder.uniform("outputMode") = int(parameter.output);
  builder.uniform("fullMagnitude") = float(parameter.full_magnitude);
  builder.uniform("invertSignal") = parameter.invert ? 1 : 0;
  builder.uniform("vectorAxes") = parameter.vector_axes ? 1 : 0;
  builder.uniform("channel") = parameter.channel;
  builder.uniform("valueMode") = parameter.value ? 1 : 0;
  builder.uniform("blend") = int(parameter.blend);
  builder.uniform("low") = float(parameter.low);
  builder.uniform("high") = float(parameter.high);
  builder.uniform("strength") = float(parameter.strength);
  builder.uniform("base") = float(parameter.base);
  builder.uniform("neutral") = float(parameter.neutral);
  builder.uniform("minimum") = float(parameter.minimum);
  builder.uniform("maximum") = float(parameter.maximum);
  builder.uniform("multiplier") = float(multiplier);
  return builder.makeShader();
}

}  // namespace vecto::renderer::detail
