#include "skia_effect_parameter.hpp"
#include "skia_color_range_shader.hpp"
#include "skia_growth_solver.hpp"
#include "skia_object_field_shader.hpp"
#include "skia_optical_flow_shader.hpp"
#include "skia_curvature_parameter.hpp"
#include "skia_noise_field_parameter.hpp"
#include "skia_field_pass_shader.hpp"
#include "skia_render_caches.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "vecto/core/image_intent.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkTileMode.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <array>
#include <cstdio>

namespace vecto::renderer::detail {
namespace {
sk_sp<SkImage> field_map_image(const core::EvaluatedEffect::ParameterMap& map) {
  struct Entry {
    std::shared_ptr<const std::vector<float>> pixels;
    std::uint32_t width{}, height{};
    sk_sp<SkImage> image;
  };
  struct Cache { std::array<Entry, 8> entries; std::size_t next{}, bytes{}; };
  auto& [entries, next, bytes] = render_caches().get<Cache>();
  for (auto& entry : entries) {
    if (!entry.image || entry.width != map.width || entry.height != map.height) continue;
    if (entry.pixels == map.pixels || *entry.pixels == *map.pixels) return entry.image;
  }
  const auto info = SkImageInfo::Make(int(map.width), int(map.height), kRGBA_F32_SkColorType, kPremul_SkAlphaType);
  std::vector<SkColor4f> pixels(map.pixels->size());
  for (std::size_t i = 0; i < pixels.size(); ++i) pixels[i] = {0, 0, 0, (*map.pixels)[i]};
  auto image = working_raster_image(SkPixmap(info, pixels.data(), std::size_t(map.width) * sizeof(SkColor4f)));
  // Native-resolution maps must not turn the small entry-count cache into an
  // unbounded image allocation. Include both retained samples and RGBA storage.
  constexpr std::size_t budget = 128U * 1024U * 1024U;
  const auto entry_bytes = [](const Entry& entry) {
    return entry.pixels ? entry.pixels->size() * (sizeof(float) + sizeof(SkColor4f)) : 0U;
  };
  const auto size = map.pixels->size() * (sizeof(float) + sizeof(SkColor4f));
  if (image && size <= budget) {
    bytes -= entry_bytes(entries[next]);
    entries[next] = {};
    for (std::size_t offset = 1; bytes + size > budget && offset < entries.size(); ++offset) {
      auto& entry = entries[(next + offset) % entries.size()];
      bytes -= entry_bytes(entry);
      entry = {};
    }
    entries[next] = {map.pixels, map.width, map.height, image};
    bytes += size;
    next = (next + 1) % entries.size();
  }
  return image;
}
}
sk_sp<SkShader> effect_parameter(const core::EvaluatedEffect& effect, std::string_view property,
    double base, core::Rect bounds, double scale, double multiplier) {
  for (const auto& map : effect.parameter_maps) if (map.property == property && map.pass_program)
    return field_pass_parameter_shader(map, bounds, scale, multiplier);
  for (const auto& map : effect.parameter_maps) if (map.property == property && map.color_range)
    return color_range_parameter_shader(*map.color_range, bounds, scale, multiplier);
  for (const auto& map : effect.parameter_maps) if (map.property == property && map.object_field)
    return object_field_parameter_shader(*map.object_field, map.bounds, bounds, scale, multiplier);
  for (const auto& map : effect.parameter_maps) if (map.property == property && map.optical_flow)
    return optical_flow_parameter_shader(*map.optical_flow, bounds, scale, multiplier);
  for (const auto& map : effect.parameter_maps) if (map.property == property && map.curvature)
    return curvature_parameter_shader(*map.curvature, bounds, scale, multiplier);
  for (const auto& map : effect.parameter_maps) if (map.property == property && map.growth)
    return growth_parameter_shader(*map.growth, bounds, scale, multiplier);
  for (const auto& map : effect.parameter_maps) if (map.property == property && map.noise)
    return noise_field_parameter_shader(*map.noise, bounds, scale, multiplier);
  static const auto runtime = [] {
    auto compiled = SkRuntimeEffect::MakeForShader(SkString(R"(
      uniform shader grid; uniform float minimum; uniform float extent;
      float4 main(float2 p) { return float4(minimum + extent*grid.eval(p).a,0,0,1); }
    )"));
    if (!compiled.effect) std::fprintf(stderr, "FX Field shader: %s\n", compiled.errorText.c_str());
    return std::move(compiled.effect);
  }();
  if (!runtime) return nullptr;
  SkRuntimeEffectBuilder builder(runtime);
  builder.uniform("minimum") = float(base * multiplier); builder.uniform("extent") = 0.f;
  builder.child("grid") = SkShaders::Color(SK_ColorBLACK);
  for (const auto& map : effect.parameter_maps) if (map.property == property && map.pixels) {
    builder.uniform("minimum") = float(map.minimum * multiplier);
    builder.uniform("extent") = float((map.maximum - map.minimum) * multiplier);
    if (map.minimum == map.maximum) break;
    const auto image = field_map_image(map);
    if (!image) return nullptr;
    SkMatrix matrix;
    matrix.setScaleTranslate(float(map.bounds.width * scale / map.width), float(map.bounds.height * scale / map.height),
        float((map.bounds.x - bounds.x) * scale), float((map.bounds.y - bounds.y) * scale));
    builder.child("grid") = image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions(SkFilterMode::kLinear), &matrix);
    break;
  }
  return builder.makeShader();
}
std::optional<double> uniform_effect_parameter(const core::EvaluatedEffect& effect, std::string_view property) {
  // Both map kinds stay within [minimum, maximum]: a point range is the exact value.
  for (const auto& map : effect.parameter_maps)
    if (map.property == property && (map.pass_program || map.pixels))
      return map.minimum == map.maximum ? std::optional{map.minimum} : std::nullopt;
  return std::nullopt;
}
sk_sp<SkShader> hsl_color_range_parameters(const core::EvaluatedEffect& effect, core::Rect bounds, double scale) {
  return color_range_hsl_shader(effect, bounds, scale);
}
std::size_t effect_parameter_storage_bytes(const core::EvaluatedEffect& effect) {
  std::size_t bytes{};
  std::vector<const core::ImagePixels*> sources;
  // Per-pass maps of repeating FX Groups share base pixels and one program per target.
  std::vector<const void*> shared;
  const auto once = [&](const void* data) {
    if (!data || std::find(shared.begin(), shared.end(), data) != shared.end()) return false;
    shared.push_back(data); return true;
  };
  for (const auto& map : effect.parameter_maps) (void)once(map.pixels.get());
  if (!effect.pass_slots.empty()) for (const auto& slot : *effect.pass_slots.entries) for (const auto& map : slot.parameter_maps) {
    if (once(map.pixels.get())) bytes += map.pixels->size() * sizeof(float);
    if (map.pass_program && once(map.pass_program.get()))
      for (const auto& operand : map.pass_program->operands) bytes += operand->size() * sizeof(float);
  }
  for (const auto& map : effect.parameter_maps) {
    if (map.pixels) bytes += map.pixels->size()*sizeof(float);
    if (!map.color_range) continue;
    bytes += sizeof(*map.color_range) + map.color_range->layers.capacity()*sizeof(core::EvaluatedColorRangeLayer);
    for (const auto& layer : map.color_range->layers) {
      if (!layer.pixels || std::find(sources.begin(), sources.end(), layer.pixels.get()) != sources.end()) continue;
      sources.push_back(layer.pixels.get());
      bytes += sizeof(core::ImagePixels) + core::image_pixel_bytes(*layer.pixels);
    }
  }
  return bytes;
}
}
