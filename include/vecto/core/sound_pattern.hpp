#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace vecto::core {
enum class SoundPatternMode : std::uint8_t { regular, steps, euclidean };
enum class SoundRetrigger : std::uint8_t { restart, add, ignore };
enum class SoundRandomMode : std::uint8_t { off, hold, blend };

struct SoundPatternIntent final {
  SoundPatternMode mode{SoundPatternMode::regular};
  SoundRetrigger retrigger{SoundRetrigger::restart};
  SoundRandomMode random{SoundRandomMode::off};
  std::int64_t steps{16}, pulses{4}, rotation{}, seed{};
  double swing{}, random_amount{1.0};
  std::array<double, 16> accents{1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1};
  friend bool operator==(const SoundPatternIntent&, const SoundPatternIntent&) = default;
};
struct SoundPatternInteger final {
  std::string_view id; const char* label; std::int64_t SoundPatternIntent::*member;
  std::int64_t minimum, maximum;
};
inline constexpr std::array kSoundPatternIntegers{
    SoundPatternInteger{"effector.sound.pattern.steps", "Steps", &SoundPatternIntent::steps, 1, 16},
    SoundPatternInteger{"effector.sound.pattern.pulses", "Pulses", &SoundPatternIntent::pulses, 0, 16},
    SoundPatternInteger{"effector.sound.pattern.rotation", "Pattern Rotation", &SoundPatternIntent::rotation, 0, 15},
    SoundPatternInteger{"effector.sound.pattern.seed", "Rhythm Seed", &SoundPatternIntent::seed, 0, 2147483647}};
struct SoundPatternNumber final {
  std::string_view id; const char* label; double SoundPatternIntent::*member;
  double minimum, maximum;
};
inline constexpr std::array kSoundPatternNumbers{
    SoundPatternNumber{"effector.sound.pattern.swing", "Swing", &SoundPatternIntent::swing, 0, .95},
    SoundPatternNumber{"effector.sound.pattern.random_amount", "Random Amount", &SoundPatternIntent::random_amount, 0, 1}};
inline constexpr std::array<std::string_view, 3> kSoundPatternChoices{
    "effector.sound.pattern.mode", "effector.sound.pattern.retrigger", "effector.sound.pattern.random"};
inline constexpr std::array<std::string_view, 16> kSoundAccentProperties{
    "effector.sound.pattern.accent1", "effector.sound.pattern.accent2", "effector.sound.pattern.accent3", "effector.sound.pattern.accent4",
    "effector.sound.pattern.accent5", "effector.sound.pattern.accent6", "effector.sound.pattern.accent7", "effector.sound.pattern.accent8",
    "effector.sound.pattern.accent9", "effector.sound.pattern.accent10", "effector.sound.pattern.accent11", "effector.sound.pattern.accent12",
    "effector.sound.pattern.accent13", "effector.sound.pattern.accent14", "effector.sound.pattern.accent15", "effector.sound.pattern.accent16"};
template<class Pattern, class Visitor>
bool visit_sound_pattern(Pattern& value, std::string_view property, Visitor&& visit) {
  for (const auto& number : kSoundPatternIntegers) if (number.id == property) return visit(value.*number.member);
  for (const auto& number : kSoundPatternNumbers) if (number.id == property) return visit(value.*number.member);
  for (std::size_t i = 0; i < kSoundAccentProperties.size(); ++i) if (kSoundAccentProperties[i] == property) return visit(value.accents[i]);
  if (property == kSoundPatternChoices[0]) return visit(value.mode);
  if (property == kSoundPatternChoices[1]) return visit(value.retrigger);
  if (property == kSoundPatternChoices[2]) return visit(value.random);
  return false;
}
inline bool valid_sound_pattern(const SoundPatternIntent& value) noexcept {
  if (value.mode > SoundPatternMode::euclidean || value.retrigger > SoundRetrigger::ignore || value.random > SoundRandomMode::blend) return false;
  for (const auto& p : kSoundPatternIntegers) if (value.*p.member < p.minimum || value.*p.member > p.maximum) return false;
  for (const auto& p : kSoundPatternNumbers) if (!std::isfinite(value.*p.member) || value.*p.member < p.minimum || value.*p.member > p.maximum) return false;
  for (double accent : value.accents) if (!std::isfinite(accent) || accent < 0 || accent > 1) return false;
  return true;
}
} // namespace vecto::core
