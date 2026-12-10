#pragma once
// Owner-keyed path tracer intent for an ordinary Group. An absent record is not a layer.
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/layer_3d_export.hpp"
#include "vecto/core/solid_intent.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>

namespace vecto::core {
inline constexpr std::string_view kLayer3DPrefix = "layer_3d.";
inline constexpr std::string_view kLayer3DSamples = "layer_3d.samples";
inline constexpr std::string_view kLayer3DAdaptiveThreshold = "layer_3d.adaptive_threshold";
inline constexpr std::string_view kLayer3DAdaptiveMinSamples = "layer_3d.adaptive_min_samples";
inline constexpr std::string_view kLayer3DDiffuseBounces = "layer_3d.bounces.diffuse";
inline constexpr std::string_view kLayer3DReflectionBounces = "layer_3d.bounces.reflection";
inline constexpr std::string_view kLayer3DRefractionBounces = "layer_3d.bounces.refraction";
inline constexpr std::string_view kLayer3DVolumeBounces = "layer_3d.bounces.volume";
inline constexpr std::string_view kLayer3DDenoise = "layer_3d.denoise";
inline constexpr std::string_view kLayer3DEnvironment = "layer_3d.environment";
inline constexpr std::string_view kLayer3DEnvironmentExposure = "layer_3d.environment.exposure";
inline constexpr std::string_view kLayer3DEnvironmentRotation = "layer_3d.environment.rotation";
inline constexpr std::string_view kLayer3DShadowQuality = "layer_3d.shadow_quality";
inline constexpr std::string_view kLayer3DDicingRate = "layer_3d.dicing_rate";

// The columns per side of the layer's light-space shadow grids, which Gaussian Splats and 3D
// particles cast into (particles-3d.md 8.6, gaussian-splats.md 7). They live in GPU memory.
enum class Layer3DShadowQuality : std::uint8_t { standard, high, very_high };
inline constexpr std::array<std::string_view, 3> kLayer3DShadowQualities{"standard", "high", "very_high"};
[[nodiscard]] constexpr std::uint32_t layer_3d_shadow_columns(Layer3DShadowQuality quality) noexcept {
  return quality == Layer3DShadowQuality::standard ? 128U : quality == Layer3DShadowQuality::high ? 256U : 512U;
}

// Where the environment light comes from: nothing (only area lights light the scene),
// one of the bundled studio panoramas, or an image of the document (a linked Radiance
// HDR or OpenEXR lat-long panorama, usually hidden).
enum class EnvironmentSource : std::uint8_t {
  none,
  fly_studio,
  machinery_room,
  church_exterior,
  rock_theatre,
  image,
};
inline constexpr std::array kEnvironmentSources{
    EnvironmentSource::none,         EnvironmentSource::fly_studio,   EnvironmentSource::machinery_room,
    EnvironmentSource::church_exterior, EnvironmentSource::rock_theatre, EnvironmentSource::image,
};
[[nodiscard]] constexpr std::string_view environment_source_name(EnvironmentSource source) noexcept {
  switch (source) {
    case EnvironmentSource::none: return "none";
    case EnvironmentSource::fly_studio: return "fly-studio-03";
    case EnvironmentSource::machinery_room: return "fluorescent-machinery-room";
    case EnvironmentSource::church_exterior: return "neogothic-church-exterior";
    case EnvironmentSource::rock_theatre: return "rock-theatre-viewpoint";
    case EnvironmentSource::image: return "image";
  }
  return {};
}
[[nodiscard]] constexpr std::optional<EnvironmentSource> parse_environment_source(std::string_view name) noexcept {
  for (const auto source : kEnvironmentSources)
    if (environment_source_name(source) == name) return source;
  return std::nullopt;
}
// The bundled panorama of a preset source (index into the renderer's presets), else nullopt.
[[nodiscard]] constexpr std::optional<std::size_t> environment_preset_index(EnvironmentSource source) noexcept {
  if (source == EnvironmentSource::none || source == EnvironmentSource::image) return std::nullopt;
  return static_cast<std::size_t>(source) - 1;
}

struct Layer3DIntent final {
  Uuid owner;
  // Interactive accumulation stops at this many samples per pixel.
  double samples{1024};
  // Adaptive sampling stops pixels whose relative noise falls below this (0 = off,
  // every pixel takes every sample), after at least the minimum samples.
  double adaptive_threshold{0.01};
  double adaptive_min_samples{32};
  // Bounce budgets per ray type (diffuse, reflection, refraction, volume).
  double diffuse_bounces{10}, reflection_bounces{10}, refraction_bounces{10}, volume_bounces{10};
  bool denoise{false}; // Off by default: no denoiser memory or passes until enabled.
  EnvironmentSource environment{EnvironmentSource::fly_studio};
  // The image of an Image source (a structural reference, not animated).
  std::optional<Uuid> environment_image{};
  double environment_exposure{};  // Stops: radiance multiplier 2^exposure.
  double environment_rotation{};  // Degrees about the page's up axis.
  Layer3DShadowQuality shadow_quality{Layer3DShadowQuality::high};
  // Displaced meshes are diced until each micro-edge spans about this many pixels on
  // screen (shader-graph.md SG-007); smaller = finer detail and more memory.
  double dicing_rate{1};
  // File > Export 3D Layer settings (the Export tab): not path tracer settings, not animated.
  Layer3DExportSettings export_settings{};
  friend bool operator==(const Layer3DIntent&, const Layer3DIntent&) = default;
};

// Bounce budgets are stored in bytes by the renderer (four of them per path).
inline constexpr double kMaxBouncesPerType = 32;
// The numeric properties, their inclusive ranges and their members.
inline constexpr std::array kLayer3DNumbers{
    SolidNumber{kLayer3DSamples, 1.0, 16384.0},
    SolidNumber{kLayer3DAdaptiveThreshold, 0.0, 1.0},
    SolidNumber{kLayer3DAdaptiveMinSamples, 1.0, 4096.0},
    SolidNumber{kLayer3DDiffuseBounces, 0.0, kMaxBouncesPerType},
    SolidNumber{kLayer3DReflectionBounces, 0.0, kMaxBouncesPerType},
    SolidNumber{kLayer3DRefractionBounces, 0.0, kMaxBouncesPerType},
    SolidNumber{kLayer3DVolumeBounces, 0.0, kMaxBouncesPerType},
    SolidNumber{kLayer3DEnvironmentExposure, -20.0, 20.0},
    SolidNumber{kLayer3DEnvironmentRotation, -36000.0, 36000.0},
    SolidNumber{kLayer3DDicingRate, 0.5, 64.0},
};
// The member of kLayer3DNumbers[index].
template <class Settings>
[[nodiscard]] constexpr auto* layer_3d_number_member(Settings& settings, std::size_t index) noexcept {
  switch (index) {
    case 0: return &settings.samples;
    case 1: return &settings.adaptive_threshold;
    case 2: return &settings.adaptive_min_samples;
    case 3: return &settings.diffuse_bounces;
    case 4: return &settings.reflection_bounces;
    case 5: return &settings.refraction_bounces;
    case 6: return &settings.volume_bounces;
    case 7: return &settings.environment_exposure;
    case 8: return &settings.environment_rotation;
    default: return &settings.dicing_rate;
  }
}

[[nodiscard]] constexpr bool layer_3d_property(std::string_view id) noexcept {
  return id.starts_with(kLayer3DPrefix);
}

[[nodiscard]] bool valid_layer_3d(const Layer3DIntent&) noexcept;
}  // namespace vecto::core
