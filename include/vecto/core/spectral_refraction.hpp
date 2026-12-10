#pragma once

#include "vecto/core/color.hpp"

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {

enum class SpectralInteraction { refraction, reflection };
[[nodiscard]] std::string_view spectral_interaction_name(SpectralInteraction) noexcept;
[[nodiscard]] std::optional<SpectralInteraction> parse_spectral_interaction(std::string_view) noexcept;

// Emitters are components of an FX, in its stable owner-local frame. They are
// never scene nodes; changing the input bounds does not move the light rig.
struct SpectralLight final {
  Uuid id{make_uuid_v7()};
  bool enabled{true};
  bool show_incoming{true}; // Visibility before the first shape contact; never hides the rig or exiting light.
  bool pulse_enabled{false};
  double x{-200.0}, y{};
  double direction{}; // Degrees, clockwise in the stable effect-local frame.
  double width{8.0};  // Full emitter aperture in owner-local document units.
  double spread{};    // Full angular spread, in degrees.
  double intensity{1.0};
  double travel{};       // Pulse tail distance along the complete path, in FX input units.
  double length{100.0};  // Pulse length; the head is travel + length.
  double fade{20.0};     // Smooth end falloff, limited to half the sampled length.
  Color color{1.0, 1.0, 1.0, 1.0};
  friend bool operator==(const SpectralLight&, const SpectralLight&) = default;
};

struct SpectralRefractionSettings final {
  SpectralInteraction mode{SpectralInteraction::refraction};
  double ior{1.5}; // Index at 550 nm; dispersion varies it with wavelength.
  double dispersion{0.08};
  double distance{1000.0}; // Finite light travel envelope, in owner-local units.
  double alpha_threshold{0.5};
  std::vector<SpectralLight> lights{SpectralLight{}};
  friend bool operator==(const SpectralRefractionSettings&, const SpectralRefractionSettings&) = default;
};

struct SpectralLightPatch final {
  Uuid source_effect;
  Uuid light;
  std::optional<bool> enabled;
  std::optional<bool> show_incoming;
  std::optional<bool> pulse_enabled;
  std::optional<double> x, y, direction, width, spread, intensity, travel, length, fade;
  std::optional<Color> color;
  friend bool operator==(const SpectralLightPatch&, const SpectralLightPatch&) = default;
};

struct SpectralRefractionPatch final {
  std::optional<SpectralInteraction> mode;
  std::optional<double> ior, dispersion, distance, alpha_threshold;
  std::optional<SpectralLightPatch> light;
  // Structural list edits use authored values, never sampled companion values.
  std::optional<std::vector<SpectralLight>> lights;
  friend bool operator==(const SpectralRefractionPatch&, const SpectralRefractionPatch&) = default;
};

struct SpectralNumberProperty final {
  std::string_view id;
  double SpectralRefractionSettings::*member;
  std::optional<double> SpectralRefractionPatch::*patch;
  double minimum, maximum, default_value;
};
struct SpectralLightNumberProperty final {
  std::string_view field;
  double SpectralLight::*member;
  std::optional<double> SpectralLightPatch::*patch;
  double minimum, maximum, default_value;
};
inline constexpr std::size_t kMaximumSpectralLights = 64;
[[nodiscard]] std::span<const SpectralNumberProperty> spectral_refraction_properties() noexcept;
[[nodiscard]] std::span<const SpectralLightNumberProperty> spectral_light_properties() noexcept;
[[nodiscard]] bool valid_spectral_refraction(const SpectralRefractionSettings&) noexcept;
[[nodiscard]] bool apply_spectral_refraction_patch(SpectralRefractionSettings&, const SpectralRefractionPatch&);
[[nodiscard]] std::string spectral_light_field(const Uuid&, std::string_view);

} // namespace vecto::core
