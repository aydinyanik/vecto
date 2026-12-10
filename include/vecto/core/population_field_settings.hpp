#pragma once
#include <array>
#include <cmath>
#include <optional>
#include <string_view>

namespace vecto::core {
enum class ParticleFieldAttribute {
  age, normalized_age, lifetime, remaining_life, position, velocity, acceleration,
  size, rotation, angular_velocity, color, opacity, mass, inertia, stable_random
};
enum class ParticleFieldComponent { magnitude, x, y, z, red, green, blue, alpha, hue, saturation, lightness, luminance };
enum class ParticleFieldState { initial, previous_tick };

template<class T> inline constexpr auto population_field_names = std::array<std::string_view, 0>{};
template<> inline constexpr auto population_field_names<ParticleFieldAttribute> = std::array<std::string_view, 15>{
    "age", "normalized_age", "lifetime", "remaining_life", "position", "velocity", "acceleration",
    "size", "rotation", "angular_velocity", "color", "opacity", "mass", "inertia", "stable_random"};
template<> inline constexpr auto population_field_names<ParticleFieldComponent> = std::array<std::string_view, 12>{
    "magnitude", "x", "y", "z", "red", "green", "blue", "alpha", "hue", "saturation", "lightness", "luminance"};
template<> inline constexpr auto population_field_names<ParticleFieldState> = std::array<std::string_view, 2>{"initial", "previous_tick"};
template<class T> constexpr std::string_view population_field_name(T value) noexcept {
  const auto index = static_cast<std::size_t>(value);
  return index < population_field_names<T>.size() ? population_field_names<T>[index] : std::string_view{};
}
template<class T> constexpr std::optional<T> parse_population_field(std::string_view name) noexcept {
  for (std::size_t i = 0; i < population_field_names<T>.size(); ++i)
    if (population_field_names<T>[i] == name) return static_cast<T>(i);
  return {};
}
struct PopulationFieldSettings final {
  double radius{50.0};
  bool use_source_radius{};
  bool exclude_self{true};
  bool include_handles{};
  ParticleFieldAttribute attribute{ParticleFieldAttribute::normalized_age};
  ParticleFieldComponent component{ParticleFieldComponent::magnitude};
  ParticleFieldState state{ParticleFieldState::initial};
  double input_low{};
  double input_high{1.0};
  friend bool operator==(const PopulationFieldSettings&, const PopulationFieldSettings&) = default;
};
inline bool valid_population_field(const PopulationFieldSettings& value) noexcept {
  return std::isfinite(value.radius) && value.radius > 0 && value.radius <= 1e6 &&
      !population_field_name(value.attribute).empty() && !population_field_name(value.component).empty() &&
      !population_field_name(value.state).empty() && std::isfinite(value.input_low) &&
      std::isfinite(value.input_high) && std::abs(value.input_low) <= 1e9 && std::abs(value.input_high) <= 1e9;
}
} // namespace vecto::core
