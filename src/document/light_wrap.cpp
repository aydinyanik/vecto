#include "vecto/core/light_wrap.hpp"
#include <cmath>

namespace vecto::core {
namespace {
#define VECTO_LIGHT_WRAP_DESCRIPTOR(MEMBER, DEFAULT, LOW, HIGH, LABEL, SCALE, SUFFIX, FIELD, NEUTRAL) \
  LightWrapProperty{"light_wrap." #MEMBER, LABEL, LOW, HIGH, DEFAULT, SCALE, SUFFIX, FIELD, NEUTRAL, \
      &LightWrapSettings::MEMBER, &LightWrapPatch::MEMBER},
constexpr std::array properties{VECTO_LIGHT_WRAP_PROPERTIES(VECTO_LIGHT_WRAP_DESCRIPTOR)};
#undef VECTO_LIGHT_WRAP_DESCRIPTOR
template <class T, std::size_t N>
std::optional<T> parse(const std::array<std::string_view, N>& names, std::string_view value) noexcept {
  for (std::size_t i = 0; i < N; ++i) if (names[i] == value) return static_cast<T>(i);
  return std::nullopt;
}
template <std::size_t N>
std::string_view name(const std::array<std::string_view, N>& names, std::size_t index) noexcept {
  return index < N ? names[index] : std::string_view{};
}
}
std::string_view light_wrap_enum_name(LightWrapSource value) noexcept {
  return name(light_wrap_source_names, std::size_t(value));
}
std::string_view light_wrap_enum_name(LightWrapDirection value) noexcept {
  return name(light_wrap_direction_names, std::size_t(value));
}
std::string_view light_wrap_enum_name(LightWrapShape value) noexcept {
  return name(light_wrap_shape_names, std::size_t(value));
}
std::optional<LightWrapShape> parse_light_wrap_shape(std::string_view value) noexcept {
  return parse<LightWrapShape>(light_wrap_shape_names, value);
}
std::optional<LightWrapSource> parse_light_wrap_source(std::string_view value) noexcept {
  return parse<LightWrapSource>(light_wrap_source_names, value);
}
std::optional<LightWrapDirection> parse_light_wrap_direction(std::string_view value) noexcept {
  return parse<LightWrapDirection>(light_wrap_direction_names, value);
}
std::span<const LightWrapProperty> light_wrap_properties() noexcept { return properties; }
bool light_wrap_property_applies(const LightWrapSettings& settings, std::string_view property) noexcept {
  if (property == "light_wrap.angle") return settings.direction == LightWrapDirection::angle;
  if (property == "light_wrap.spread")
    return settings.direction != LightWrapDirection::all_edges && settings.shape == LightWrapShape::edge_band;
  if (property == "light_wrap.softness" || property == "light_wrap.threshold" || property == "light_wrap.threshold_softness")
    return settings.source != LightWrapSource::solid_color;
  return true;
}
bool valid_light_wrap(const LightWrapSettings& settings) noexcept {
  if (light_wrap_enum_name(settings.source).empty() || light_wrap_enum_name(settings.direction).empty() ||
      light_wrap_enum_name(settings.shape).empty() ||
      settings.bands < 0 || settings.bands > kLightWrapMaxBands) return false;
  for (const auto& p : properties) {
    const double value = settings.*p.member;
    if (!std::isfinite(value) || value < p.minimum || value > p.maximum) return false;
  }
  return true;
}
void apply_light_wrap_patch(LightWrapSettings& settings, const LightWrapPatch& patch) {
  if (patch.source) settings.source = *patch.source;
  if (patch.direction) settings.direction = *patch.direction;
  if (patch.shape) settings.shape = *patch.shape;
  if (patch.full_backdrop) settings.full_backdrop = *patch.full_backdrop;
  if (patch.bands) settings.bands = *patch.bands;
  if (patch.tint) settings.tint = *patch.tint;
  for (const auto& p : properties)
    if (patch.*p.patch) settings.*p.member = *(patch.*p.patch);
}
std::vector<SplineProfilePoint> default_light_wrap_falloff() {
  // Full light at the edge, decaying quickly and settling to zero at Width.
  return {{make_uuid_v7(), 0., 1., {}, {.25, -.5}},
          {make_uuid_v7(), 1., 0., {-.4, 0.}, {}}};
}
std::string light_wrap_falloff_field(const Uuid& point, std::string_view field) {
  return "light_wrap.falloff.point." + point.text() + "." + std::string(field);
}
} // namespace vecto::core
