#include "vecto/core/tone.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::core {
namespace {
#define VECTO_TONE_DESCRIPTOR(MEMBER, DEFAULT, LOW, HIGH, LABEL, SCALE, SUFFIX, FIELD, NEUTRAL) \
  ToneProperty{"tone." #MEMBER, LABEL, LOW, HIGH, DEFAULT, SCALE, SUFFIX, FIELD, NEUTRAL, \
      &ToneSettings::MEMBER, &TonePatch::MEMBER},
constexpr std::array properties{VECTO_TONE_PROPERTIES(VECTO_TONE_DESCRIPTOR)};
#undef VECTO_TONE_DESCRIPTOR
#define VECTO_TONE_PAIR_SLOTS(I) \
  ToneColorSlot{"tone.base_color" #I, &ToneSettings::base_color##I, &TonePatch::base_color##I}, \
  ToneColorSlot{"tone.shade_color" #I, &ToneSettings::shade_color##I, &TonePatch::shade_color##I},
constexpr std::array colors{ToneColorSlot{"tone.color", &ToneSettings::color, &TonePatch::color},
    VECTO_TONE_PAIRS(VECTO_TONE_PAIR_SLOTS)};
#undef VECTO_TONE_PAIR_SLOTS
template <std::size_t N>
std::string_view name(const std::array<std::string_view, N>& names, std::size_t index) noexcept {
  return index < N ? names[index] : std::string_view{};
}
template <class T, std::size_t N>
std::optional<T> parse(const std::array<std::string_view, N>& names, std::string_view value) noexcept {
  for (std::size_t i = 0; i < N; ++i) if (names[i] == value) return static_cast<T>(i);
  return std::nullopt;
}
} // namespace
std::string_view tone_enum_name(ToneMode value) noexcept { return name(tone_mode_names, std::size_t(value)); }
std::string_view tone_enum_name(ToneMatte value) noexcept { return name(tone_matte_names, std::size_t(value)); }
std::string_view tone_enum_name(ToneMatteChannel value) noexcept { return name(tone_channel_names, std::size_t(value)); }
std::string_view tone_enum_name(ToneColorMode value) noexcept { return name(tone_color_mode_names, std::size_t(value)); }
std::string_view tone_enum_name(ToneLightDirection value) noexcept { return name(tone_direction_names, std::size_t(value)); }
template <> std::optional<ToneMode> parse_tone_enum(std::string_view value) noexcept { return parse<ToneMode>(tone_mode_names, value); }
template <> std::optional<ToneMatte> parse_tone_enum(std::string_view value) noexcept { return parse<ToneMatte>(tone_matte_names, value); }
template <> std::optional<ToneMatteChannel> parse_tone_enum(std::string_view value) noexcept {
  return parse<ToneMatteChannel>(tone_channel_names, value);
}
template <> std::optional<ToneColorMode> parse_tone_enum(std::string_view value) noexcept {
  return parse<ToneColorMode>(tone_color_mode_names, value);
}
template <> std::optional<ToneLightDirection> parse_tone_enum(std::string_view value) noexcept {
  return parse<ToneLightDirection>(tone_direction_names, value);
}
std::span<const ToneProperty> tone_properties() noexcept { return properties; }
std::span<const ToneColorSlot> tone_color_slots() noexcept { return colors; }
bool tone_property_applies(const ToneSettings& settings, std::string_view property) noexcept {
  const bool source = settings.matte == ToneMatte::source;
  if (property == "tone.expand" || property == "tone.channel" || property == "tone.invert_matte") return source;
  if (property == "tone.depth" || property == "tone.direction") return !source;
  if (property == "tone.angle") return !source && settings.direction == ToneLightDirection::angle;
  return true;
}
bool valid_tone(const ToneSettings& settings) noexcept {
  if (tone_enum_name(settings.mode).empty() || tone_enum_name(settings.matte).empty() ||
      tone_enum_name(settings.channel).empty() || tone_enum_name(settings.color_mode).empty() ||
      tone_enum_name(settings.direction).empty() || settings.shade_pairs < 0 ||
      settings.shade_pairs > std::int32_t(kToneShadePairs)) return false;
  for (const auto& p : properties) {
    const double value = settings.*p.member;
    if (!std::isfinite(value) || value < p.minimum || value > p.maximum) return false;
  }
  for (const auto& slot : colors) if (!valid_color(settings.*slot.member)) return false;
  return true;
}
void apply_tone_patch(ToneSettings& settings, const TonePatch& patch) {
  if (patch.mode) settings.mode = *patch.mode;
  if (patch.matte) settings.matte = *patch.matte;
  if (patch.channel) settings.channel = *patch.channel;
  if (patch.color_mode) settings.color_mode = *patch.color_mode;
  if (patch.direction) settings.direction = *patch.direction;
  if (patch.invert_matte) settings.invert_matte = *patch.invert_matte;
  if (patch.shade_pairs) settings.shade_pairs = *patch.shade_pairs;
  for (const auto& p : properties) if (patch.*p.patch) settings.*p.member = *(patch.*p.patch);
  for (const auto& slot : colors) if (patch.*slot.patch) settings.*slot.member = *(patch.*slot.patch);
}
Color tone_pair_color(const ToneSettings& settings, std::size_t index, bool shade) noexcept {
  const auto slot = 1 + 2 * std::min(index, kToneShadePairs - 1) + (shade ? 1 : 0);
  return settings.*colors[slot].member;
}
} // namespace vecto::core
