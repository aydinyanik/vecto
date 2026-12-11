#include "skia_cellular_noise.hpp"
#include "skia_working_color.hpp"
#include "skia_blend_color_sksl.hpp"
#include <mutex>
#include "vecto/core/gradient_color.hpp"
#include "vecto/core/particle_output.hpp"
#include "vecto/geometry/path_gradient.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_pattern_draw.hpp"
#include "skia_effect_wrap.hpp"
#include "vecto/core/evaluated_pattern.hpp"
#include "vecto/core/noise_tiling.hpp"
#include "skia_curvature_material.hpp"
#include "skia_thickness_material.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkBitmap.h"
#include "include/core/SkColor.h"
#include "include/core/SkData.h"
#include "include/core/SkGraphics.h"
#include "include/core/SkImage.h"
#include "include/core/SkImageInfo.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkRect.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkTileMode.h"
#include "include/effects/SkRuntimeEffect.h"
#include "src/core/SkRuntimeEffectPriv.h"
#include <cstdio>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <numbers>
#include <string>
#include <string_view>
#include <stdexcept>
#include <vector>

namespace vecto::renderer::detail {
namespace {

struct CachedSdfSource final {
  std::weak_ptr<const core::CanonicalPath> path;
  core::AffineTransform source_to_local;
};

struct MaterialTile final {
  core::FillMaterialIntent material;
  core::Color solid;
  core::Rect raster_bounds;
  core::Rect mapping_bounds;
  core::AffineTransform world;
  core::EvaluationQuality quality{};
  std::weak_ptr<const core::CanonicalPath> geometry;
  std::vector<CachedSdfSource> sdf_sources;
  bool sdf_distance_field{};
  float sdf_distance_scale{1.0F};
  sk_sp<SkImage> image;
  std::size_t bytes{};
  std::uint64_t sequence{};
  std::uint64_t cmyk_identity{};
};

struct MaterialTileCache final {
  std::deque<MaterialTile> entries;
  std::size_t bytes{};
  std::uint64_t sequence{};
};

struct MaterialRasterDimensions final {
  int width{1};
  int height{1};
};

#include "skia_gradient_ramp.inc"
#include "skia_noise_remap.inc"

// Spread is a compile-time constant per effect: each inlined ramp() copy is
// expensive for the driver, so only the selected mode's call sites are compiled.
sk_sp<SkRuntimeEffect> sdf_material_effect(core::GradientExtendMode extend) {
  static const std::array<sk_sp<SkRuntimeEffect>, 3> effects = [] {
    std::array<sk_sp<SkRuntimeEffect>, 3> result;
    for (std::size_t mode = 0; mode < result.size(); ++mode) {
      const std::string source = std::string(parameter_texture_source()) + std::string(gradient_ramp_source()) +
        "const float spread = " + std::to_string(mode) + ".0;" + R"(
        uniform shader distanceField;
        uniform float inverseDistance;
        uniform float distanceScale;
        uniform float rampOffset;
        uniform float repeatAaWidth;
        uniform float fieldLow;  // weight of a low-order G channel (Thickness hi/lo halves)
        float4 extendedRamp(float raw) {
          raw=windowCoordinate(raw);
          if (spread < 0.5) return ramp(turnCoordinate(clamp(raw,0.0,1.0)));
          raw-=rampWindow.z;
          if (spread > 1.5) {
            float value=mod(raw,2.0); if (value<0.0) value+=2.0;
            return ramp(value<=1.0 ? value : 2.0-value);
          }
          float t=fract(raw);
          float4 value=ramp(t);
          float aa=min(repeatAaWidth*rampWindow.x,0.25);
          if (aa<=0.0) return value;
          // At most one edge applies (aa<=0.25), so both share one ramp() call.
          if (t>=aa && t<=1.0-aa) return value;
          float4 edge=ramp(t<aa ? 1.0 : 0.0);
          if (t<aa) return mix(edge,value,smoothstep(-aa,aa,t));
          return mix(value,edge,smoothstep(1.0-aa,1.0+aa,t));
        }
        float encodeChannel(float value) {
          return value<=0.0031308 ? 12.92*value :
                 1.055*pow(max(value,0.0),0.4166666666666667)-0.055;
        }
        half4 main(float2 p) {
          if (distanceScale<=0.0) return half4(0);
          float4 field=distanceField.eval(p);
          float4 linear=extendedRamp((field.r+fieldLow*field.g)*distanceScale*inverseDistance+rampOffset);
          if (linear.a<=0.0) return half4(0);
          return half4(linear);
        })";
      result[mode] = SkRuntimeEffect::MakeForShader(SkString(source.c_str())).effect;
    }
    return result;
  }();
  const auto mode = static_cast<std::size_t>(extend);
  return mode < effects.size() ? effects[mode] : nullptr;
}

sk_sp<SkRuntimeEffect> material_effect() {
  static const sk_sp<SkRuntimeEffect> effect = [] {
    const std::string source = std::string(parameter_texture_source()) + std::string(gradient_ramp_source()) + R"(
      uniform float kind;
      uniform float spread;
      uniform float2 map0;
      uniform float2 map1;
      uniform float2 map2;
      uniform float seed;
      uniform float scale;
      uniform float octaves;
      uniform float lacunarity;
      uniform float gain;

      float hashValue(float seedValue, int ix, int iy, float salt) {
        return fract(sin(dot(float2(float(ix),float(iy)),float2(127.1,311.7))+
                         seedValue*0.000001+salt)*43758.5453123);
      }
      float fadeValue(float z) { return z*z*z*(z*(z*6.0-15.0)+10.0); }
      float gradientDot(float h, float2 delta) {
        int index = int(floor(h*8.0));
        float c = 0.7071067811865476;
        float2 g = index == 0 ? float2(1,0) : index == 1 ? float2(-1,0) :
                   index == 2 ? float2(0,1) : index == 3 ? float2(0,-1) :
                   index == 4 ? float2(c,c) : index == 5 ? float2(-c,c) :
                   index == 6 ? float2(c,-c) : float2(-c,-c);
        return dot(g, delta);
      }
      float perlin(float s, float2 p) {
        int2 cell = int2(floor(p)); float2 f = fract(p);
        float b0 = mix(gradientDot(hashValue(s,cell.x,cell.y,0.0),f),
                       gradientDot(hashValue(s,cell.x+1,cell.y,0.0),f-float2(1,0)),fadeValue(f.x));
        float b1 = mix(gradientDot(hashValue(s,cell.x,cell.y+1,0.0),f-float2(0,1)),
                       gradientDot(hashValue(s,cell.x+1,cell.y+1,0.0),f-float2(1,1)),fadeValue(f.x));
        return clamp(1.4142135623730951*mix(b0,b1,fadeValue(f.y)),-1.0,1.0);
      }
      float fbm(float2 q) {
        float sum=0.0, total=0.0, frequency=scale, amplitude=1.0;
        for (int i=0;i<8;i++) {
          if (float(i)>=octaves) break;
          sum += amplitude*perlin(seed+float(i),q*frequency);
          total += amplitude; frequency*=lacunarity; amplitude*=gain;
        }
        return 0.5+0.5*clamp(sum/total,-1.0,1.0);
      }
      float worley(float2 q) {
        float2 p=q*scale; int2 base=int2(floor(p)); float2 f=fract(p);
        float best=1e30;
        for (int y=-2;y<=2;y++) for (int x=-2;x<=2;x++) {
          int2 cell=base+int2(x,y);
          float ox=hashValue(seed,cell.x,cell.y,19.19);
          float oy=hashValue(seed,cell.x,cell.y,73.73);
          float2 d=float2(float(x)+ox,float(y)+oy)-f; best=min(best,dot(d,d));
        }
        return clamp(sqrt(best)/1.4142135623730951,0.0,1.0);
      }
      float extendCoordinate(float t) {
        if (spread < 0.5) return clamp(t,0.0,1.0);
        if (spread < 1.5) return fract(t);
        float value = mod(t,2.0); if (value < 0.0) value += 2.0;
        return value <= 1.0 ? value : 2.0-value;
      }
      float encodeChannel(float value) {
        return value<=0.0031308 ? 12.92*value :
               1.055*pow(max(value,0.0),0.4166666666666667)-0.055;
      }
      half4 main(float2 p) {
        float2 q=float2(dot(map0,p)+map2.x,dot(map1,p)+map2.y);
        float t = kind<1.5 ? q.x :
                  kind<2.5 ? length(q) :
                  kind<3.5 ? fract(atan(q.y,q.x)/6.283185307179586) :
                  kind<4.5 ? abs(q.x)+abs(q.y) :
                  kind<5.5 ? fbm(q) : worley(q);
        float u=windowCoordinate(t);
        float4 linear=ramp(spread<0.5 ? turnCoordinate(extendCoordinate(u)) : extendCoordinate(u-rampWindow.z));
        if (linear.a<=0.0) return half4(0);
        return half4(linear);
      })";
    return SkRuntimeEffect::MakeForShader(SkString(source.c_str())).effect;
  }();
  return effect;
}

#include "skia_blend_paint_effect.inc"

#include "skia_noise_material_effect.inc"

MaterialTileCache& cache() { return render_caches().get<MaterialTileCache>(); }

struct DistanceSegment final {
  core::Point first;
  core::Point last;
};

core::Point quadratic_point(core::Point p0, core::Point p1,
                            core::Point p2, double t) noexcept {
  const double u = 1.0 - t;
  return {u * u * p0.x + 2.0 * u * t * p1.x + t * t * p2.x,
          u * u * p0.y + 2.0 * u * t * p1.y + t * t * p2.y};
}

core::Point cubic_point(core::Point p0, core::Point p1, core::Point p2,
                        core::Point p3, double t) noexcept {
  const double u = 1.0 - t;
  return {u * u * u * p0.x + 3.0 * u * u * t * p1.x +
              3.0 * u * t * t * p2.x + t * t * t * p3.x,
          u * u * u * p0.y + 3.0 * u * u * t * p1.y +
              3.0 * u * t * t * p2.y + t * t * t * p3.y};
}

std::vector<DistanceSegment> sdf_segments(
    const core::CanonicalPath& path, core::AffineTransform source_to_local = {}) {
  std::vector<DistanceSegment> result;
  core::Point current{}, contour_start{};
  bool has_current{};
  const auto append = [&](core::Point point) {
    if (has_current && point != current)
      result.push_back({core::transform_point(source_to_local, current),
                        core::transform_point(source_to_local, point)});
    current = point;
    has_current = true;
  };
  for (const auto& element : path.elements) {
    switch (element.verb) {
      case core::PathVerb::move:
        current = contour_start = element.points[0]; has_current = true;
        break;
      case core::PathVerb::line: append(element.points[0]); break;
      case core::PathVerb::quadratic: {
        const auto origin = current;
        for (int step = 1; step <= 24; ++step)
          append(quadratic_point(origin, element.points[0], element.points[1],
                                 step / 24.0));
        break;
      }
      case core::PathVerb::cubic: {
        const auto origin = current;
        for (int step = 1; step <= 32; ++step)
          append(cubic_point(origin, element.points[0], element.points[1],
                             element.points[2], step / 32.0));
        break;
      }
      case core::PathVerb::close: append(contour_start); break;
    }
  }
  return result;
}

#include "skia_sdf_transform.inc"

double distance_to_segments(core::Point point,
                            const std::vector<DistanceSegment>& segments) noexcept {
  double nearest = std::numeric_limits<double>::infinity();
  for (const auto& segment : segments) {
    const double dx = segment.last.x - segment.first.x;
    const double dy = segment.last.y - segment.first.y;
    const double length_squared = dx * dx + dy * dy;
    const double amount = length_squared <= 1.0e-20 ? 0.0 : std::clamp(
        ((point.x - segment.first.x) * dx +
         (point.y - segment.first.y) * dy) / length_squared, 0.0, 1.0);
    const double x = point.x - (segment.first.x + amount * dx);
    const double y = point.y - (segment.first.y + amount * dy);
    nearest = std::min(nearest, x * x + y * y);
  }
  return std::isfinite(nearest) ? std::sqrt(nearest) : 0.0;
}

double linear_to_srgb(double channel) noexcept {
  channel = std::clamp(channel, 0.0, 1.0);
  return channel <= 0.0031308 ? channel * 12.92 :
      1.055 * std::pow(channel, 1.0 / 2.4) - 0.055;
}

std::array<float, 2> shader_noise_seed(std::int32_t seed) noexcept {
  const auto avalanche = [](std::uint32_t value) {
    value = (value ^ (value >> 16U)) * 0x7feb352dU;
    value = (value ^ (value >> 15U)) * 0x846ca68bU;
    return value ^ (value >> 16U);
  };
  const auto raw = static_cast<std::uint32_t>(seed);
  return {static_cast<float>(avalanche(raw ^ 0x68bc21ebU) & 0x00ffffffU),
          static_cast<float>(avalanche(raw ^ 0x02e5be93U) & 0x00ffffffU)};
}

#include "skia_noise_uniforms.inc"
#include "skia_freeform_gradient.inc"
sk_sp<SkShader> runtime_material_shader(
    const core::FillMaterialIntent& material, core::Color solid,
    core::Rect mapping_bounds, core::AffineTransform world,
    core::EvaluationQuality quality, const SkCanvas& canvas) {
  if (material.type == core::FillMaterialType::freeform_gradient)
    return freeform_gradient_shader(material, mapping_bounds);
  const bool unified_noise = material.type == core::FillMaterialType::noise;
  // A Seamless noise inside a Pattern or a seamless artboard repeats with it.
  const auto* area = unified_noise && material.noise.seamless ? active_wrap_area() : nullptr;
  const auto world_to_pattern = area ? core::inverse(area->area_to_world) : std::nullopt;
  const auto tiling = world_to_pattern ?
      core::scalar_noise_tiling(material.noise, area->basis, noise_tile_axes(*area)) : std::nullopt;
  const auto effect = unified_noise ?
      specialized_noise_material_effect(material.noise, false, tiling.has_value()) : material_effect();
  (void)quality;
  if (!effect || material.type == core::FillMaterialType::sdf_gradient ||
      material.stops.empty() || material.stops.size() > 256U) return {};
  core::AffineTransform source;
  auto mapping = material.mapping_transform;
  if (tiling) {
    // The tile's space, without the owner's rotation, scale or translation: moving
    // the owner slides the noise with it, which keeps it periodic. Only the
    // mapping's translation applies; its rotation and scale would break the seam.
    auto owner_to_pattern = core::compose(*world_to_pattern, world);
    owner_to_pattern.tx = 0.0;
    owner_to_pattern.ty = 0.0;
    source = core::compose(tiling->pattern_to_domain, owner_to_pattern);
    mapping = {1.0, 0.0, 0.0, 1.0, mapping.tx, mapping.ty};
  } else if (unified_noise) {
    source=core::scalar_noise_mapping_transform(material.noise.mapping,mapping_bounds,world);
  } else if (material.mapping_space == core::MappingSpace::object_bounds) {
    if (mapping_bounds.width == 0.0 || mapping_bounds.height == 0.0) return {};
    source = {1.0 / mapping_bounds.width, 0.0, 0.0,
              -1.0 / mapping_bounds.height,
              -mapping_bounds.x / mapping_bounds.width,
              (mapping_bounds.y + mapping_bounds.height) / mapping_bounds.height};
  } else {
    source = core::compose(core::AffineTransform{1.0, 0.0, 0.0, -1.0, 0.0, 0.0}, world);
  }
  const auto map = core::compose(mapping, source);
  float kind = material.type == core::FillMaterialType::linear_gradient ? 1.0F :
      material.type == core::FillMaterialType::radial_gradient ? 2.0F :
      material.type == core::FillMaterialType::conic_gradient ? 3.0F :
      material.type == core::FillMaterialType::diamond_gradient ? 4.0F :
      material.type == core::FillMaterialType::perlin_fbm ? 5.0F :
      unified_noise ? 7.0F : 6.0F;
  SkRuntimeShaderBuilder builder(effect);
  if (!unified_noise) {
    builder.uniform("kind") = kind;
    builder.uniform("spread") = material.extend == core::GradientExtendMode::repeat
        ? 1.0F : material.extend == core::GradientExtendMode::reflect ? 2.0F : 0.0F;
  }
  builder.uniform("map0") = std::array<float, 2>{static_cast<float>(map.a),
                                                  static_cast<float>(map.c)};
  builder.uniform("map1") = std::array<float, 2>{static_cast<float>(map.b),
                                                  static_cast<float>(map.d)};
  builder.uniform("map2") = std::array<float, 2>{static_cast<float>(map.tx),
                                                  static_cast<float>(map.ty)};
  if (unified_noise)
    builder.uniform("seed") = shader_noise_seed(material.noise.seed);
  else
    builder.uniform("seed") = static_cast<float>(material.seed);
  builder.uniform("scale") = static_cast<float>(
      unified_noise ? material.noise.frequency : material.scale);
  builder.uniform("octaves") = static_cast<float>(
      unified_noise ? material.noise.octaves : material.octaves);
  if (!unified_noise)
    builder.uniform("lacunarity") = static_cast<float>(material.lacunarity);
  builder.uniform("gain") = static_cast<float>(
      unified_noise ? material.noise.roughness : material.gain);
  if (unified_noise) {
    const auto device = canvas.getLocalToDeviceAs3x3();
    const float determinant = device.getScaleX() * device.getScaleY() -
                              device.getSkewX() * device.getSkewY();
    if (std::abs(determinant) <= 1.0e-12F) return {};
    const float inverse = 1.0F / determinant;
    if(!bind_noise_uniforms(builder,*effect,material.noise,map,quality,
        {device.getScaleY()*inverse,-device.getSkewY()*inverse},
        {-device.getSkewX()*inverse,device.getScaleX()*inverse},
        tiling ? &*tiling : nullptr))return {};
  }
  if(!set_gradient_ramp_uniforms(builder,material.stops,material.interpolation,material.longest_hue_route,
      core::gradient_ramp_window(material))) return {};
  (void)solid;
  return builder.makeShader();
}

#include "skia_blend_paint_shader.inc"

sk_sp<SkShader> sdf_distance_shader(
    const core::FillMaterialIntent& material, sk_sp<SkShader> distance_field,
    float distance_scale, const SkCanvas& canvas) {
  const auto effect = sdf_material_effect(material.extend);
  if (!effect || !distance_field || material.stops.empty() ||
      material.stops.size() > 256U || material.distance <= 0.0) return {};
  const auto device = canvas.getLocalToDeviceAs3x3();
  const double device_scale = std::max<double>({1.0e-6,
      std::hypot(device.getScaleX(), device.getSkewY()),
      std::hypot(device.getSkewX(), device.getScaleY())});
  SkRuntimeShaderBuilder builder(effect);
  builder.child("distanceField") = std::move(distance_field);
  builder.uniform("inverseDistance") = static_cast<float>(1.0 / material.distance);
  builder.uniform("distanceScale") = distance_scale;
  builder.uniform("rampOffset") = 0.0F;
  builder.uniform("repeatAaWidth") = static_cast<float>(
      0.75 / (material.distance * device_scale));
  if(!set_gradient_ramp_uniforms(builder,material.stops,material.interpolation,material.longest_hue_route,
      core::gradient_ramp_window(material))) return {};
  return builder.makeShader();
}

// One Data Gradient channel as a raw (unmanaged) texture of values normalized to
// the grid's own range; that range travels as uniforms, so material edits never
// re-upload. Recent channels stay cached while their grid is alive.
struct DataGradientImage final {
  sk_sp<SkImage> image;
  double minimum{}, extent{};
};
DataGradientImage data_gradient_image(const std::shared_ptr<const core::DataGradientGrid>& grid,
                                      core::DataGradientChannel channel) {
  struct Entry {
    std::weak_ptr<const core::DataGradientGrid> grid;
    core::DataGradientChannel channel{};
    DataGradientImage value;
  };
  struct Cache { std::array<Entry, 8> entries; std::size_t next{}; };
  auto& [entries, next] = render_caches().get<Cache>();
  for (const auto& entry : entries)
    if (entry.value.image && entry.channel == channel && entry.grid.lock() == grid) return entry.value;
  const auto* values = grid ? grid->channel(channel) : nullptr;
  if (!values) return {};
  const auto [low, high] = std::ranges::minmax(*values);
  DataGradientImage result{nullptr, low, double(high) - low};
  const float scale = result.extent > 0 ? float(1 / result.extent) : 0.F;
  std::vector<SkColor4f> pixels(values->size());
  for (std::size_t i = 0; i < pixels.size(); ++i) pixels[i] = {((*values)[i] - low) * scale, 0, 0, 1};
  const auto info = SkImageInfo::Make(int(grid->width), int(grid->height), kRGBA_F32_SkColorType, kPremul_SkAlphaType);
  result.image = working_raster_image(SkPixmap(info, pixels.data(), std::size_t(grid->width) * sizeof(SkColor4f)));
  if (!result.image) return {};
  entries[next] = {grid, channel, result};
  next = (next + 1) % entries.size();
  return result;
}

sk_sp<SkShader> data_gradient_shader(const core::FillMaterialIntent& material, const core::DataGradientField* field) {
  const auto effect = sdf_material_effect(material.extend);
  if (!effect || !field || material.stops.empty() || material.stops.size() > 256U) return {};
  const auto texture = data_gradient_image(field->grid, material.data_channel);
  if (!texture.image) return {};
  const auto& m = field->texel_to_local;
  const auto texel_to_local = SkMatrix::MakeAll(float(m.a), float(m.c), float(m.tx),
                                                float(m.b), float(m.d), float(m.ty), 0, 0, 1);
  // A smooth B-spline hides the grid; linear filtering is the fallback.
  auto values = texture.image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp,
      SkSamplingOptions(SkCubicResampler{1.0F, 0.0F}), &texel_to_local);
  if (!values) values = texture.image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp,
      SkSamplingOptions(SkFilterMode::kLinear), &texel_to_local);
  if (!values) return {};
  // A zero span steps between the ends at the shared value, like the CPU sampler.
  double span = material.data_high - material.data_low;
  if (std::abs(span) < 1e-9) span = 1e-9;
  SkRuntimeShaderBuilder builder(effect);
  builder.child("distanceField") = std::move(values);
  builder.uniform("inverseDistance") = static_cast<float>(texture.extent / span);
  builder.uniform("distanceScale") = 1.0F;
  builder.uniform("rampOffset") = static_cast<float>((texture.minimum - material.data_low) / span);
  builder.uniform("repeatAaWidth") = 0.0F;
  if(!set_gradient_ramp_uniforms(builder,material.stops,material.interpolation,material.longest_hue_route,
      core::gradient_ramp_window(material))) return {};
  return builder.makeShader();
}

// The ramp at a coordinate shader's red channel (a Curvature Fill's ramp position).
sk_sp<SkShader> ramp_coordinate_shader(const core::FillMaterialIntent& material, sk_sp<SkShader> coordinate) {
  const auto effect = sdf_material_effect(material.extend);
  if (!effect || !coordinate || material.stops.empty() || material.stops.size() > 256U) return {};
  SkRuntimeShaderBuilder builder(effect);
  builder.child("distanceField") = std::move(coordinate);
  builder.uniform("inverseDistance") = 1.0F;
  builder.uniform("distanceScale") = 1.0F;
  builder.uniform("rampOffset") = 0.0F;
  builder.uniform("repeatAaWidth") = 0.0F;
  if(!set_gradient_ramp_uniforms(builder,material.stops,material.interpolation,material.longest_hue_route,
      core::gradient_ramp_window(material))) return {};
  return builder.makeShader();
}

// The ramp over a Thickness Fill's per-pixel values: (r + g / 2048) * scale is the local
// thickness; Min..Max spans the ramp (an empty span steps at Min, like the CPU).
sk_sp<SkShader> thickness_ramp_shader(const core::FillMaterialIntent& material, ThicknessValues values) {
  const auto effect = sdf_material_effect(material.extend);
  if (!effect || !values.shader || material.stops.empty() || material.stops.size() > 256U) return {};
  double span = material.thickness.max_thickness - material.thickness.min_thickness;
  if (std::abs(span) < 1e-9) span = 1e-9;
  SkRuntimeShaderBuilder builder(effect);
  builder.child("distanceField") = std::move(values.shader);
  builder.uniform("inverseDistance") = static_cast<float>(1.0 / span);
  builder.uniform("distanceScale") = values.scale;
  builder.uniform("rampOffset") = static_cast<float>(-material.thickness.min_thickness / span);
  builder.uniform("repeatAaWidth") = 0.0F;
  builder.uniform("fieldLow") = 1.0F / 2048.0F;
  if(!set_gradient_ramp_uniforms(builder,material.stops,material.interpolation,material.longest_hue_route,
      core::gradient_ramp_window(material))) return {};
  return builder.makeShader();
}

SkColor4f sample_color(core::LinearRgba value, double opacity) noexcept {
  return {static_cast<float>(value.red * opacity), static_cast<float>(value.green * opacity),
          static_cast<float>(value.blue * opacity), static_cast<float>(value.alpha * opacity)};
}

#include "skia_material_tile_dimensions.inc"

sk_sp<SkImage> build_tile(const core::FillMaterialIntent& material,
                          core::Color solid, core::Rect raster_bounds,
                          core::Rect mapping_bounds, core::AffineTransform world,
                          core::EvaluationQuality quality,
                          const std::shared_ptr<const core::CanonicalPath>& geometry,
                          const std::vector<core::EvaluatedSdfSource>& sdf_sources,
                          MaterialRasterDimensions dimensions,
                          bool& sdf_distance_field, float& sdf_distance_scale,
                          std::size_t& bytes, SceneDrawMetrics& metrics) {
  if (raster_bounds.empty()) return {};
  // Keep the sampled domain identical across selection/interaction quality
  // transitions. Final rendering can later replace this fallback with an exact
  // backend without changing the authored noise phase.
  (void)quality;
  const int width = dimensions.width;
  const int height = dimensions.height;
  std::vector<DistanceSegment> segments;
  if (material.type == core::FillMaterialType::sdf_gradient) {
    if (material.sdf_source) {
      for (const auto& source : sdf_sources) {
        if (!source.path) continue;
        auto source_segments = sdf_segments(*source.path, source.source_to_local);
        segments.insert(segments.end(), source_segments.begin(), source_segments.end());
      }
    } else if (geometry) {
      segments = sdf_segments(*geometry);
    }
  }
  std::optional<core::AffineTransform> anisotropic_sample_transform;
  if (material.type == core::FillMaterialType::sdf_gradient && !segments.empty()) {
    const auto transform = sdf_authored_transform(
        material, segment_bounds(segments), raster_bounds);
    if (material.sdf_scale_mode == core::SdfScaleMode::anisotropic) {
      anisotropic_sample_transform = core::inverse(transform);
    } else {
      for (auto& segment : segments) {
        segment.first = core::transform_point(transform, segment.first);
        segment.last = core::transform_point(transform, segment.last);
      }
    }
  }
  sk_sp<SkImage> image;
  if (material.type == core::FillMaterialType::sdf_gradient &&
      material.stops.size() <= 256U) {
    std::vector<float> distances(static_cast<std::size_t>(width) * height);
    float maximum_distance{};
    for (int y = 0; y < height; ++y) {
      for (int x = 0; x < width; ++x) {
        const core::Point local{
            raster_bounds.x + (static_cast<double>(x) + 0.5) * raster_bounds.width / width,
            raster_bounds.y + (static_cast<double>(y) + 0.5) * raster_bounds.height / height};
        const std::size_t index = static_cast<std::size_t>(y) * width + x;
        const core::Point sample = anisotropic_sample_transform
            ? core::transform_point(*anisotropic_sample_transform, local) : local;
        distances[index] = segments.empty() ? 0.0F :
            static_cast<float>(distance_to_segments(sample, segments));
        maximum_distance = std::max(maximum_distance, distances[index]);
      }
    }
    sdf_distance_scale = maximum_distance;
    const float denominator = std::max(maximum_distance, 1.0e-6F);
    std::vector<std::uint16_t> normalized(distances.size());
    for (std::size_t index = 0; index < distances.size(); ++index)
      normalized[index] = static_cast<std::uint16_t>(std::clamp(
          std::lround(distances[index] / denominator * 65535.0F),
          0L, 65535L));
    const auto info = SkImageInfo::Make(
        width, height, kR16_unorm_SkColorType, kOpaque_SkAlphaType);
    const SkPixmap pixmap(info, normalized.data(),
                          static_cast<std::size_t>(width) * sizeof(std::uint16_t));
    image = SkImages::RasterFromPixmapCopy(pixmap);
    sdf_distance_field = image != nullptr;
    bytes = static_cast<std::size_t>(width) * height * sizeof(std::uint16_t);
  } else {
    std::vector<SkColor4f> pixels(static_cast<std::size_t>(width) * height);
    bool zero_extent = false;
    for (int y = 0; y < height; ++y) {
      for (int x = 0; x < width; ++x) {
        const core::Point local{
            raster_bounds.x + (static_cast<double>(x) + 0.5) * raster_bounds.width / width,
            raster_bounds.y + (static_cast<double>(y) + 0.5) * raster_bounds.height / height};
        core::LinearRgba sample;
        if (material.type == core::FillMaterialType::sdf_gradient) {
          if (!segments.empty()) sample = core::sample_sdf_fill_material(
              material, distance_to_segments(local, segments));
        } else {
          const core::MaterialSampleContext context{
              local, core::transform_point(world, local), mapping_bounds};
          sample = core::sample_fill_material(material, context, solid, &zero_extent);
        }
        pixels[static_cast<std::size_t>(y) * width + x] = sample_color(sample, 1.0);
      }
    }
    const auto info = SkImageInfo::Make(width, height, kRGBA_F32_SkColorType, kPremul_SkAlphaType);
    const SkPixmap pixmap(
        info, pixels.data(), static_cast<std::size_t>(width) * sizeof(SkColor4f));
    image = working_raster_image(pixmap);
    bytes = static_cast<std::size_t>(width) * height * 8U;
  }
  if (image) {
    ++metrics.material_tile_allocations;
    metrics.material_sampled_pixels += static_cast<std::uint64_t>(width) * height;
  }
  return image;
}

std::shared_ptr<const core::CanonicalPath> material_geometry(
    const core::EvaluatedAppearanceEntry&, const core::DrawItem& item) {
  return item.path;
}

std::shared_ptr<const core::CanonicalPath> material_geometry(
    const core::EvaluatedAppearanceLayer& layer, const core::DrawItem&) {
  return layer.path;
}

#include "skia_material_apply.inc"

}  // namespace

sk_sp<SkShader> scalar_noise_shader(
    const core::ScalarNoiseSettings& noise, core::AffineTransform map,
    core::EvaluationQuality quality,core::Point pixel_dx,core::Point pixel_dy,
    const core::ScalarNoiseTiling* tiling, const NoiseShaderControls* controls) {
  const auto effect = specialized_noise_material_effect(noise, true, tiling != nullptr);
  if (!effect || !core::valid_scalar_noise_settings(noise)) return {};
  SkRuntimeShaderBuilder builder(effect);
  if(!bind_noise_uniforms(builder,*effect,noise,map,quality,pixel_dx,pixel_dy,tiling,controls))return {};
  return builder.makeShader();
}

sk_sp<SkShader> evaluated_fill_shader(
    const core::EvaluatedAppearanceEntry& entry,
    core::EvaluationQuality quality, const SkCanvas& canvas) {
  if (entry.kind != core::AppearanceEntryKind::fill) return {};
  if (entry.material.type == core::FillMaterialType::solid)
    return working_color_shader(entry.color);
  return runtime_material_shader(
      entry.material, entry.color, entry.mapping_bounds,
      entry.mapping_world, quality, canvas);
}

void clear_material_cache() noexcept {
  cache() = {}; gradient_ramp_cache() = {}; noise_remap_cache() = {};
}

void warm_material_pipelines(SkCanvas& canvas) {
  (void)working_color_shader(core::Color{255,255,255,255});
  const std::array<std::uint16_t, 2> values{0U, UINT16_MAX};
  const auto info = SkImageInfo::Make(
      2, 1, kR16_unorm_SkColorType, kOpaque_SkAlphaType);
  const SkPixmap pixmap(info, values.data(), values.size() * sizeof(values[0]));
  auto image = SkImages::RasterFromPixmapCopy(pixmap);
  if (!image) return;
  SkMatrix image_to_local;
  image_to_local.setIdentity();
  auto field = image->makeShader(SkTileMode::kClamp, SkTileMode::kClamp,
                                 SkSamplingOptions(SkFilterMode::kLinear),
                                 &image_to_local);
  core::FillMaterialIntent material;
  material.type = core::FillMaterialType::sdf_gradient;
  material.type_discriminator = "sdf_gradient";
  material.distance = 1.0;
  material.extend = core::GradientExtendMode::repeat;
  material.stops = {{core::Uuid{"sdf-warm-0"}, 0.0, {0, 0, 0, 255}},
                    {core::Uuid{"sdf-warm-1"}, 1.0, {255, 255, 255, 255}}};
  auto shader = sdf_distance_shader(material, std::move(field), 1.0F, canvas);
  if (!shader) return;
  SkPaint paint;
  paint.setShader(std::move(shader));
  canvas.drawRect(SkRect::MakeWH(1.0F, 1.0F), paint);
}

void apply_material_paint(const core::EvaluatedAppearanceEntry& entry,
                          const core::DrawItem& item, SkCanvas& canvas,
                          SkPaint& paint, core::EvaluationQuality quality,
                          SceneDrawMetrics& metrics) {
  apply(entry, item, canvas, paint, quality, metrics);
}

void apply_material_paint(const core::EvaluatedAppearanceLayer& layer,
                          const core::DrawItem& item, SkCanvas& canvas,
                          SkPaint& paint, core::EvaluationQuality quality,
                          SceneDrawMetrics& metrics) {
  apply(layer, item, canvas, paint, quality, metrics);
}

}  // namespace vecto::renderer::detail

namespace vecto::renderer {
namespace {
// Skia picks its CPU raster code (AVX2, F16C) only when asked. Without this a baseline
// x86-64 Skia keeps its SSE2 fallback: slower, and its F16 conversion turns NaN and Inf
// into finite numbers, which hides defects from NaN Cleanup. It runs before main() because
// Skia replaces function tables that raster threads read; those tables have constant
// initializers, so static initialization order does not matter.
[[maybe_unused]] const bool skia_cpu_code_selected = (SkGraphics::Init(), true);
}  // namespace
sk_sp<SkImage> working_raster_image(const SkPixmap& pixels) {
  // D3D12 Ganesh cannot sample RGBA_F32 as a native color texture and may select
  // RGBA8. Quantize explicitly to the supported F16 working format before upload.
  SkBitmap bitmap;
  if(!bitmap.tryAllocPixels(working_info(pixels.width(),pixels.height())) ||
      !pixels.readPixels(bitmap.pixmap())) return nullptr;
  // Share the converted pixels instead of copying them a second time.
  bitmap.setImmutable();
  return SkImages::RasterFromBitmap(bitmap);
}
sk_sp<SkImage> precise_raster_image(const SkPixmap& pixels) {
  if (!full_precision_active() || pixels.colorType() != kRGBA_F32_SkColorType)
    return working_raster_image(pixels);
  return SkImages::RasterFromPixmapCopy(pixels);
}
sk_sp<SkShader> working_color_shader(core::Color color) {
  // Ganesh may pack constant paint colors into RGBA8 vertices, even on F16
  // targets. A uniform shader keeps authored fractional RGB/alpha floating.
  static const auto effect=[] {
    auto result=SkRuntimeEffect::MakeForShader(SkString(
        "uniform float4 rgba; half4 main(float2 p) { return half4(rgba.rgb*rgba.a,rgba.a); }"));
    if(!result.effect) throw std::runtime_error(result.errorText.c_str());
    return result.effect;
  }();
  SkRuntimeShaderBuilder builder(effect);
  const auto c=working_color(color);
  builder.uniform("rgba")=c;
  return builder.makeShader();
}
void set_working_color(SkPaint& paint, core::Color color) {
  paint.setColor(SK_ColorWHITE);
  paint.setShader(working_color_shader(color));
}
}
