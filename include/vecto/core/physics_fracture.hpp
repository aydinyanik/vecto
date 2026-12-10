#pragma once

#include "vecto/core/animation_value.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>

namespace vecto::core {

// Breakable Rigid Bodies shatter at impact time; nothing is cut in advance. The
// pattern only shapes the cells generated around each impact point.
enum class FracturePattern : std::uint8_t { voronoi, radial, splinter };

// Authored on the Rigid Body tag. Every value is sampled at the tick a body breaks.
// Integral channels (pieces, generations, seed) are stored as whole doubles.
struct FractureSettings final {
  bool enabled{};
  double threshold{4};        // relative impact speed, m/s
  double radius{80};          // document units around the hit; harder impacts reach up to twice as far
  double pieces{12};          // debris cells inside the impact radius; harder impacts add up to twice as many
  double focus{50};           // %, how tightly cells cluster around the impact point
  FracturePattern pattern{FracturePattern::voronoi};
  double grain_angle{};       // degrees, Splinter grain direction in artboard space
  double generations{1};      // how many more times a fragment may break
  double min_size{8};         // document units, smallest fragment diameter
  double scatter{30};         // %, outward speed as a share of the impact speed
  double seed{};
  friend bool operator==(const FractureSettings&, const FractureSettings&) = default;
};

struct FractureNumber final {
  std::string_view id, label, units;
  double minimum, maximum, step;
  bool integral;
  double FractureSettings::*member;
};
inline constexpr std::array<FractureNumber, 9> kFractureNumbers{{
  {"physics.fracture.threshold", "Break speed", "m/s", .05, 1000, .1, false, &FractureSettings::threshold},
  {"physics.fracture.radius", "Impact radius", "document units", 1, 100000, 1, false, &FractureSettings::radius},
  {"physics.fracture.pieces", "Pieces", "", 2, 64, 1, true, &FractureSettings::pieces},
  {"physics.fracture.focus", "Impact focus", "%", 0, 100, 1, false, &FractureSettings::focus},
  {"physics.fracture.grain_angle", "Grain angle", "°", -360, 360, 1, false, &FractureSettings::grain_angle},
  {"physics.fracture.generations", "Re-breaks", "", 0, 3, 1, true, &FractureSettings::generations},
  {"physics.fracture.min_size", "Min piece size", "document units", .5, 10000, 1, false, &FractureSettings::min_size},
  {"physics.fracture.scatter", "Scatter", "%", 0, 200, 1, false, &FractureSettings::scatter},
  {"physics.fracture.seed", "Seed", "", 0, 65535, 1, true, &FractureSettings::seed},
}};
inline constexpr std::string_view kFractureEnabled = "physics.fracture.enabled";
inline constexpr std::string_view kFracturePattern = "physics.fracture.pattern";
inline constexpr std::size_t kFracturePropertyCount = kFractureNumbers.size() + 2;
// Track slots of a compiled body: the numbers in table order, then enabled and pattern.
inline constexpr std::size_t kFractureEnabledSlot = kFractureNumbers.size();
inline constexpr std::size_t kFracturePatternSlot = kFractureNumbers.size() + 1;

[[nodiscard]] constexpr const FractureNumber* fracture_number(std::string_view property) noexcept {
  for (const auto& number : kFractureNumbers)
    if (number.id == property) return &number;
  return nullptr;
}
[[nodiscard]] constexpr bool fracture_property(std::string_view property) noexcept {
  return property == kFractureEnabled || property == kFracturePattern || fracture_number(property);
}
[[nodiscard]] inline bool valid_fracture(const FractureSettings& settings) noexcept {
  if (static_cast<std::uint8_t>(settings.pattern) > static_cast<std::uint8_t>(FracturePattern::splinter)) return false;
  for (const auto& number : kFractureNumbers) {
    const double value = settings.*number.member;
    if (!std::isfinite(value) || value < number.minimum || value > number.maximum) return false;
    if (number.integral && std::floor(value) != value) return false;
  }
  return true;
}

[[nodiscard]] constexpr std::string_view fracture_pattern_name(FracturePattern pattern) noexcept {
  return pattern == FracturePattern::radial ? "radial" : pattern == FracturePattern::splinter ? "splinter" : "voronoi";
}
[[nodiscard]] constexpr std::optional<FracturePattern> parse_fracture_pattern(std::string_view name) noexcept {
  if (name == "voronoi") return FracturePattern::voronoi;
  if (name == "radial") return FracturePattern::radial;
  if (name == "splinter") return FracturePattern::splinter;
  return std::nullopt;
}
// The typed value of a physics.fracture.* channel: integer counts, Boolean Breakable,
// text Pattern and numbers otherwise; nullopt for another property.
[[nodiscard]] inline std::optional<AnimationValue> fracture_value(const FractureSettings& settings,
                                                                  std::string_view property) {
  if (property == kFractureEnabled) return settings.enabled;
  if (property == kFracturePattern) return std::string(fracture_pattern_name(settings.pattern));
  const auto* number = fracture_number(property);
  if (!number) return std::nullopt;
  const double value = settings.*number->member;
  if (number->integral) return static_cast<std::int64_t>(value);
  return value;
}
// Stores a value of the channel's type, clamping numbers; false for a mismatched type.
inline bool set_fracture_value(FractureSettings& settings, std::string_view property, const AnimationValue& value) {
  if (property == kFractureEnabled) {
    const auto* flag = std::get_if<bool>(&value);
    if (flag) settings.enabled = *flag;
    return flag != nullptr;
  }
  if (property == kFracturePattern) {
    const auto* name = std::get_if<std::string>(&value);
    const auto pattern = name ? parse_fracture_pattern(*name) : std::nullopt;
    if (pattern) settings.pattern = *pattern;
    return pattern.has_value();
  }
  const auto* number = fracture_number(property);
  if (!number) return false;
  double stored{};
  if (const auto* integer = std::get_if<std::int64_t>(&value); integer && number->integral) stored = double(*integer);
  else if (const auto* real = std::get_if<double>(&value); real && !number->integral && std::isfinite(*real)) stored = *real;
  else return false;
  settings.*number->member = std::clamp(stored, number->minimum, number->maximum);
  return true;
}

}  // namespace vecto::core
