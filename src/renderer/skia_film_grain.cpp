#include "skia_scene_draw_internal.hpp"
#include "skia_blend_mode.hpp"
#include "skia_effect_wrap.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "vecto/core/evaluated_pattern.hpp"
#include "vecto/core/noise_tiling.hpp"

#include "include/core/SkImage.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkTileMode.h"
#include "include/effects/SkRuntimeEffect.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <optional>
#include <string>

namespace vecto::renderer::detail {

bool effect_is_active(const core::EvaluatedEffect& effect) noexcept {
  if (effect.baked_bypass) return false;
  if (effect.type == core::EffectType::fx_baker) return effect.enabled && effect.baked.has_value();
  if (effect.type == core::EffectType::video_denoise && effect.video_denoise.strength <= 0 &&
      !std::ranges::any_of(effect.parameter_maps, [](const auto& map) {
        return map.property == "video_denoise.strength" && map.support_maximum > 0;
      })) return false;
  return effect.enabled && (core::has_effect_opacity(effect) || effect.hsv_preview) && effect.type != core::EffectType::unknown &&
      (effect.type != core::EffectType::temporal_shift || effect.temporal_ready) &&
      ((effect.type != core::EffectType::organic_flow && effect.type != core::EffectType::ink_bleed) ||
          (effect.temporal_ready && effect.datamosh_source &&
          effect.temporal_frame > effect.datamosh_source->start_frame)) &&
      // Grid simulations already show their Evolution on the playback start frame.
      (!core::is_grid_simulation(effect.type) || core::grid_simulation_live(effect) ||
          (effect.temporal_ready && effect.datamosh_source)) &&
      (effect.type != core::EffectType::datamosh || (effect.temporal_ready && effect.datamosh_source &&
          effect.temporal_frame > effect.datamosh_source->start_frame &&
          (!effect.parameter_maps.empty() || (effect.datamosh.corruption > 0 &&
              effect.datamosh.persistence > 0 && effect.datamosh.refresh_amount < 1)))) &&
      (effect.type != core::EffectType::color_palette || !effect.palette_source_only) &&
      (effect.type != core::EffectType::dither || effect.dither.color_mode != core::DitherColorMode::palette || effect.palette_available) &&
      ((effect.type != core::EffectType::echo && effect.type != core::EffectType::motion_blur) || !effect.echo_samples.empty()) &&
      (effect.type != core::EffectType::film_grain ||
       effect.film_grain_amount > 0.0) &&
      (effect.type != core::EffectType::noise_deform ||
       effect.noise_deform_amount.x != 0.0 ||
       effect.noise_deform_amount.y != 0.0) &&
      (effect.type != core::EffectType::neighborhood_filter || effect.neighborhood.strength > 0.0) &&
      (effect.type != core::EffectType::speed_lines || effect.speed_lines_geometry.geometry) &&
      (effect.type != core::EffectType::chromatic_aberration ||
       effect.chromatic_aberration_distance > 0.0 || !effect.parameter_maps.empty());
}

core::AffineTransform film_grain_canvas_mapping_transform(
    const core::DrawItem& item) noexcept {
  for (const auto& style : item.style_program)
    for (const auto& effect : style.effects)
      if (effect_is_active(effect) &&
          ((effect.type == core::EffectType::film_grain &&
            effect.film_grain_mapping == core::FilmGrainMapping::canvas) ||
           (effect.type == core::EffectType::dither && effect.dither.space == core::DitherSpace::screen) ||
           (effect.type == core::EffectType::noise &&
            effect.noise_texture.noise.mapping == core::ScalarNoiseMapping::canvas) ||
           (effect.type == core::EffectType::noise_deform &&
            effect.noise_deform_noise.mapping == core::ScalarNoiseMapping::canvas) ||
           (effect.type == core::EffectType::transition && effect.transition.mode == core::TransitionMode::noise &&
            effect.transition_noise.mapping == core::ScalarNoiseMapping::canvas)))
        return item.world_matrix;
  return {};
}

sk_sp<SkShader> film_grain_shader(
    const core::EvaluatedEffect& effect, core::Rect bounds,
    double raster_scale, core::EvaluationQuality quality,
    core::AffineTransform world_matrix, const sk_sp<SkImage>& input_image) {
  if (!input_image || effect.film_grain_amount <= 0.0) return nullptr;
  // Seamless grain is a compile-time variant, so free grain pays nothing for it.
  const auto make_runtime = [](bool tiled) {
    static constexpr char source[] = R"(
      uniform shader inputImage;
      uniform blender grainBlend;
      uniform float2 boundsOrigin;
      uniform float rasterScale;
      uniform float4 worldLinear;
      uniform float2 worldTranslation;
      uniform float grainSize;
      uniform float amount;
      uniform float roughness;
      uniform float softness;
      uniform float colorAmount;
      uniform float shadows;
      uniform float midtones;
      uniform float highlights;
      uniform float evolution;
      uniform int seed;
      uniform int monochromatic;
      uniform int mapping;
      uniform int bands;
      uniform int4 tileLattice;      // tiledGrain: the first band's cell period lattice
      uniform float4 cellLinear;     // tiledGrain: raster pixels to grain cells
      uniform float2 cellTranslation;

      // Seamless grain wraps cell indices on the band's period lattice {Px,Py,Sx,Sy},
      // spanned by (Px,Sy) and (Sx,Py), as the shared Seamless noise does. A zero
      // period leaves that axis unwrapped (one axis of a seamless artboard).
      int4 wrapLattice = int4(0);

      int floorDivide(int value, int period) {
        return value >= 0 ? value / period : -((period - 1 - value) / period);
      }

      float2 wrapCell(float2 cell) {
        if (!tiledGrain || (wrapLattice.x <= 0 && wrapLattice.y <= 0)) return cell;
        int2 c = int2(cell);
        if (wrapLattice.y <= 0) {
          c.x -= floorDivide(c.x, wrapLattice.x) * wrapLattice.x;
          return float2(c);
        }
        if (wrapLattice.x <= 0) {
          c.y -= floorDivide(c.y, wrapLattice.y) * wrapLattice.y;
          return float2(c);
        }
        int k = floorDivide(c.y, wrapLattice.y);
        c.y -= k * wrapLattice.y;
        c.x -= k * wrapLattice.z;
        k = floorDivide(c.x, wrapLattice.x);
        c.x -= k * wrapLattice.x;
        c.y -= k * wrapLattice.w;
        k = floorDivide(c.y, wrapLattice.y);
        c.y -= k * wrapLattice.y;
        return float2(c);
      }

      float hashValue(float2 cell, float salt) {
        cell = wrapCell(cell);
        int seedHigh = seed / 4096;
        int seedLow = seed - seedHigh * 4096;
        // Mix coordinates independently, without a large sine argument whose
        // limited GPU precision creates correlated diagonal bands.
        float3 p = fract(float3(cell, salt) * float3(0.1031, 0.1030, 0.0973)
            + float3(float(seedLow), float(seedHigh), float(seedLow)) * 0.00137);
        p += dot(p, p.yzx + 33.33);
        return fract((p.x + p.y) * p.z);
      }

      float valueNoise(float2 coordinate, float salt) {
        float2 cell = floor(coordinate);
        float2 fraction = fract(coordinate);
        float2 smoothFraction = fraction * fraction * (3.0 - 2.0 * fraction);
        // Keep hard grain continuous too: nearest-cell steps make square blocks.
        // Softness broadens the sharper quintic transition to a cubic one.
        float2 sharpFraction = fraction * fraction * fraction *
            (fraction * (fraction * 6.0 - 15.0) + 10.0);
        float2 interpolation = mix(sharpFraction, smoothFraction, softness);
        float lowerLeft = hashValue(cell, salt);
        float lowerRight = hashValue(cell + float2(1.0, 0.0), salt);
        float upperLeft = hashValue(cell + float2(0.0, 1.0), salt);
        float upperRight = hashValue(cell + float2(1.0, 1.0), salt);
        return mix(mix(lowerLeft, lowerRight, interpolation.x),
                   mix(upperLeft, upperRight, interpolation.x), interpolation.y);
      }

      float evolvingNoise(float2 coordinate, float salt) {
        float frame = floor(evolution);
        float phase = fract(evolution);
        float blendPhase = phase * phase * (3.0 - 2.0 * phase);
        return mix(valueNoise(coordinate, salt + frame * 19.19),
                   valueNoise(coordinate, salt + (frame + 1.0) * 19.19),
                   blendPhase);
      }

      float fractalNoise(float2 coordinate, float salt) {
        float total = 0.0;
        float normalization = 0.0;
        float weight = 1.0;
        float frequency = 1.0;
        int lattice = 1;
        for (int band = 0; band < 4; ++band) {
          if (band < bands) {
            // Seamless bands double exactly, so each one still spans whole cells.
            if (tiledGrain) wrapLattice = tileLattice * lattice;
            total += evolvingNoise(coordinate * frequency, salt + float(band) * 7.13) * weight;
            normalization += weight;
            frequency *= tiledGrain ? 2.0 : 2.03;
            lattice *= 2;
            weight *= mix(0.15, 0.72, roughness);
          }
        }
        float signal = total / max(normalization, 0.0001);
        return clamp(0.5 + (signal - 0.5) * mix(0.75, 1.45, roughness), 0.0, 1.0);
      }

      half4 main(float2 p) {
        half4 original = inputImage.eval(p);
        float w = lightWeight(float4(original));
        if (w <= 0.0 || amount <= 0.0) return original;
        float2 coordinate;
        if (tiledGrain) {
          coordinate = float2(cellLinear.x * p.x + cellLinear.z * p.y,
                              cellLinear.y * p.x + cellLinear.w * p.y) + cellTranslation;
        } else {
          float2 local = p / max(rasterScale, 0.0001) + boundsOrigin;
          coordinate = local;
          if (mapping == 1) {
            coordinate = float2(worldLinear.x * local.x + worldLinear.z * local.y,
                                worldLinear.y * local.x + worldLinear.w * local.y) +
                         worldTranslation;
          }
          coordinate /= max(grainSize, 0.25);
        }

        float mono = fractalNoise(coordinate, 0.0);
        float3 grain = float3(mono);
        if (monochromatic == 0) {
          float3 chroma = float3(fractalNoise(coordinate + float2(17.0, 3.0), 11.0),
                                 fractalNoise(coordinate + float2(-5.0, 23.0), 37.0),
                                 fractalNoise(coordinate + float2(13.0, -19.0), 71.0));
          grain = mix(grain, chroma, colorAmount);
        }

        float3 straightOriginal = float3(original.rgb) / w;
        // Tonal controls are endpoint weights; HDR must not extrapolate them.
        float luma = clamp(dot(straightOriginal, float3(0.2126, 0.7152, 0.0722)), 0.0, 1.0);
        float tonalWeight = luma < 0.5
            ? mix(shadows, midtones, luma * 2.0)
            : mix(midtones, highlights, (luma - 0.5) * 2.0);
        float grainAlpha = clamp(amount * tonalWeight, 0.0, 1.0);
        half4 grainLayer = half4(half3(grain * grainAlpha), half(grainAlpha));
        half4 composited = grainBlend.eval(grainLayer, half4(original.rgb, half(w)));

        // Blend modes operate on premultiplied colors. Restore the exact input
        // alpha after compositing so Film Grain cannot grow translucent edges.
        float3 straightResult = composited.a > 0.0
            ? float3(composited.rgb) / float(composited.a) : float3(0);
        return half4(half3(straightResult * w), original.a);
      }
    )";
    const std::string variant = tiled ? "const bool tiledGrain = true;\n" : "const bool tiledGrain = false;\n";
    auto compiled = SkRuntimeEffect::MakeForShader(SkString((std::string(kLightAlphaSksl) + variant + source).c_str()));
    if (!compiled.effect)
      std::fprintf(stderr, "Film Grain shader compilation failed: %s\n",
                   compiled.errorText.c_str());
    return std::move(compiled.effect);
  };

  // Seamless grain inside a Pattern repeats with the tile: whole grain cells span the
  // tile, as for a Seamless noise whose cell is Size wide. Mapping no longer applies.
  std::optional<core::ScalarNoiseTiling> tiling;
  core::AffineTransform pixels_to_cells{};
  if (effect.film_grain_seamless) {
    const auto frame = seamless_effect_frame(bounds, raster_scale, world_matrix,
                                             effect.film_grain_object_mapping);
    if (frame) {
      core::ScalarNoiseSettings cells;
      cells.seamless = true;
      cells.frequency = core::kScalarNoiseObjectUnit / std::max(effect.film_grain_size, 0.25);
      tiling = core::scalar_noise_tiling(cells, frame->area->basis, noise_tile_axes(*frame->area));
      if (tiling) {
        const core::AffineTransform domain_to_cells{cells.frequency, 0.0, 0.0, cells.frequency, 0.0, 0.0};
        pixels_to_cells = core::compose(
            domain_to_cells, core::compose(tiling->pattern_to_domain, frame->pixels_to_pattern));
      }
    }
  }
  static const sk_sp<SkRuntimeEffect> free_runtime = make_runtime(false);
  static const sk_sp<SkRuntimeEffect> tiled_runtime = make_runtime(true);
  const auto& runtime = tiling ? tiled_runtime : free_runtime;
  if (!runtime) return nullptr;

  SkRuntimeEffectBuilder builder(runtime);
  const std::array<float, 2> origin{
      static_cast<float>(bounds.x), static_cast<float>(bounds.y)};
  // Only noise coordinates change; input pixels stay in the scope raster's
  // world-space frame. Canvas mapping retains its normal document anchoring.
  const bool canvas_mapping = effect.film_grain_mapping == core::FilmGrainMapping::canvas;
  const auto mapping = canvas_mapping ? world_matrix
      : effect.film_grain_object_mapping.value_or(core::AffineTransform{});
  const std::array<float, 4> linear{
      static_cast<float>(mapping.a), static_cast<float>(mapping.b),
      static_cast<float>(mapping.c), static_cast<float>(mapping.d)};
  const std::array<float, 2> translation{
      static_cast<float>(mapping.tx), static_cast<float>(mapping.ty)};
  builder.uniform("boundsOrigin").set(origin.data(), static_cast<int>(origin.size()));
  builder.uniform("rasterScale") = static_cast<float>(raster_scale);
  builder.uniform("worldLinear").set(linear.data(), static_cast<int>(linear.size()));
  builder.uniform("worldTranslation").set(
      translation.data(), static_cast<int>(translation.size()));
  builder.uniform("grainSize") = static_cast<float>(effect.film_grain_size);
  builder.uniform("amount") = static_cast<float>(effect.film_grain_amount);
  builder.uniform("roughness") = static_cast<float>(effect.film_grain_roughness);
  builder.uniform("softness") = static_cast<float>(effect.film_grain_softness);
  builder.uniform("colorAmount") = static_cast<float>(effect.film_grain_color_amount);
  builder.uniform("shadows") = static_cast<float>(effect.film_grain_shadows);
  builder.uniform("midtones") = static_cast<float>(effect.film_grain_midtones);
  builder.uniform("highlights") = static_cast<float>(effect.film_grain_highlights);
  builder.uniform("evolution") = static_cast<float>(effect.film_grain_evolution);
  builder.uniform("seed") = effect.film_grain_seed;
  builder.uniform("monochromatic") = effect.film_grain_monochromatic ? 1 : 0;
  builder.uniform("mapping") =
      canvas_mapping || effect.film_grain_object_mapping.has_value() ? 1 : 0;
  builder.uniform("bands") = quality == core::EvaluationQuality::interactive
      ? 2 : quality == core::EvaluationQuality::preview ? 3 : 4;
  const auto lattice = tiling ? tiling->lattice : std::array<int, 4>{};
  builder.uniform("tileLattice") = lattice;
  builder.uniform("cellLinear") = std::array<float, 4>{
      static_cast<float>(pixels_to_cells.a), static_cast<float>(pixels_to_cells.b),
      static_cast<float>(pixels_to_cells.c), static_cast<float>(pixels_to_cells.d)};
  builder.uniform("cellTranslation") = std::array<float, 2>{
      static_cast<float>(pixels_to_cells.tx), static_cast<float>(pixels_to_cells.ty)};
  builder.child("inputImage") = input_image->makeShader(
      SkTileMode::kDecal, SkTileMode::kDecal,
      SkSamplingOptions(SkFilterMode::kLinear));
  builder.child("grainBlend") = blend_mode_blender(effect.blend_mode);
  return builder.makeShader();
}

}  // namespace vecto::renderer::detail
