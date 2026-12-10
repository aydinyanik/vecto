#include "vecto/core/spectral_refraction.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace vecto::core {
namespace {
constexpr SpectralNumberProperty globals[]{
    {"spectral_refraction.ior", &SpectralRefractionSettings::ior, &SpectralRefractionPatch::ior, 1., 3., 1.5},
    {"spectral_refraction.dispersion", &SpectralRefractionSettings::dispersion, &SpectralRefractionPatch::dispersion, 0., 1., .08},
    {"spectral_refraction.distance", &SpectralRefractionSettings::distance, &SpectralRefractionPatch::distance, 0., 1000000., 1000.},
    {"spectral_refraction.alpha_threshold", &SpectralRefractionSettings::alpha_threshold, &SpectralRefractionPatch::alpha_threshold, 0., 1., .5}};
constexpr SpectralLightNumberProperty numbers[]{
    {"x", &SpectralLight::x, &SpectralLightPatch::x, -1000000., 1000000., -200.},
    {"y", &SpectralLight::y, &SpectralLightPatch::y, -1000000., 1000000., 0.},
    {"direction", &SpectralLight::direction, &SpectralLightPatch::direction, -36000., 36000., 0.},
    {"width", &SpectralLight::width, &SpectralLightPatch::width, 0., 1000000., 8.},
    {"spread", &SpectralLight::spread, &SpectralLightPatch::spread, 0., 180., 0.},
    {"intensity", &SpectralLight::intensity, &SpectralLightPatch::intensity, 0., 100., 1.},
    {"travel", &SpectralLight::travel, &SpectralLightPatch::travel, -1000000., 1000000., 0.},
    {"length", &SpectralLight::length, &SpectralLightPatch::length, 0., 1000000., 100.},
    {"fade", &SpectralLight::fade, &SpectralLightPatch::fade, 0., 1000000., 20.}};
bool within(double value, double low, double high) noexcept {
  return std::isfinite(value) && value >= low && value <= high;
}
} // namespace

std::span<const SpectralNumberProperty> spectral_refraction_properties() noexcept { return globals; }
std::span<const SpectralLightNumberProperty> spectral_light_properties() noexcept { return numbers; }

std::string_view spectral_interaction_name(SpectralInteraction mode) noexcept {
  switch (mode) {
    case SpectralInteraction::refraction: return "refraction";
    case SpectralInteraction::reflection: return "reflection";
  }
  return {};
}
std::optional<SpectralInteraction> parse_spectral_interaction(std::string_view name) noexcept {
  if (name == "refraction") return SpectralInteraction::refraction;
  if (name == "reflection") return SpectralInteraction::reflection;
  return std::nullopt;
}

bool valid_spectral_refraction(const SpectralRefractionSettings& settings) noexcept {
  if (spectral_interaction_name(settings.mode).empty()) return false;
  for (const auto& property : globals)
    if (!within(settings.*property.member, property.minimum, property.maximum)) return false;
  if (settings.lights.size() > kMaximumSpectralLights) return false;
  for (std::size_t i = 0; i < settings.lights.size(); ++i) {
    const auto& light = settings.lights[i];
    if (!is_uuid_v7(light.id.text()) || !valid_color(light.color)) return false;
    for (std::size_t j = 0; j < i; ++j) if (settings.lights[j].id == light.id) return false;
    for (const auto& property : numbers)
      if (!within(light.*property.member, property.minimum, property.maximum)) return false;
  }
  return true;
}

bool apply_spectral_refraction_patch(SpectralRefractionSettings& settings, const SpectralRefractionPatch& patch) {
  auto next = settings;
  if (patch.mode) next.mode = *patch.mode;
  for (const auto& property : globals)
    if (const auto& value = patch.*property.patch) next.*property.member = *value;
  if (patch.lights) {
    next.lights = *patch.lights;
    // Structural edits never bake the sampled values of surviving components.
    for (auto& light : next.lights)
      if (const auto old = std::ranges::find(settings.lights, light.id, &SpectralLight::id); old != settings.lights.end())
        light = *old;
  }
  if (patch.light) {
    const auto& edit = *patch.light;
    const auto light = std::ranges::find(next.lights, edit.light, &SpectralLight::id);
    if (light == next.lights.end()) return false;
    for (const auto& property : numbers)
      if (const auto& value = edit.*property.patch) (*light).*property.member = *value;
    if (edit.enabled) light->enabled = *edit.enabled;
    if (edit.show_incoming) light->show_incoming = *edit.show_incoming;
    if (edit.pulse_enabled) light->pulse_enabled = *edit.pulse_enabled;
    if (edit.color) light->color = *edit.color;
  }
  if (!valid_spectral_refraction(next)) return false;
  settings = std::move(next);
  return true;
}

std::string spectral_light_field(const Uuid& light, std::string_view field) {
  return "spectral_refraction.light." + light.text() + "." + std::string(field);
}
} // namespace vecto::core
