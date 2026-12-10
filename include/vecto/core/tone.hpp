#pragma once

#include "vecto/core/color.hpp"
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace vecto::core {
// Tone / Highlight: cel shading from a matte. The matte is an explicit source
// (drawn object, Drawing Layer or spatial Field) or an automatic form shadow from
// a light direction. The incoming artwork is recolored only where the matte
// covers it and always keeps its own coverage. Shade Map pairs give each paint
// color its designated shade; other colors use Color Mode and the HSL offsets.
enum class ToneMode : std::uint8_t { shade, highlight };
enum class ToneMatte : std::uint8_t { source, light_direction };
enum class ToneMatteChannel : std::uint8_t { alpha, luminance };
enum class ToneColorMode : std::uint8_t { blend, replace };
enum class ToneLightDirection : std::uint8_t { angle, toward_point };
inline constexpr std::array<std::string_view, 2> tone_mode_names{"shade", "highlight"};
inline constexpr std::array<std::string_view, 2> tone_mode_labels{"Shade", "Highlight"};
inline constexpr std::array<std::string_view, 2> tone_matte_names{"source", "light_direction"};
inline constexpr std::array<std::string_view, 2> tone_matte_labels{"Matte Source", "Light Direction"};
inline constexpr std::array<std::string_view, 2> tone_channel_names{"alpha", "luminance"};
inline constexpr std::array<std::string_view, 2> tone_channel_labels{"Alpha", "Luminance"};
inline constexpr std::array<std::string_view, 2> tone_color_mode_names{"blend", "replace"};
inline constexpr std::array<std::string_view, 2> tone_color_mode_labels{"Blend", "Replace"};
inline constexpr std::array<std::string_view, 2> tone_direction_names{"angle", "toward_point"};
inline constexpr std::array<std::string_view, 2> tone_direction_labels{"Angle", "Toward Point"};
[[nodiscard]] std::string_view tone_enum_name(ToneMode) noexcept;
[[nodiscard]] std::string_view tone_enum_name(ToneMatte) noexcept;
[[nodiscard]] std::string_view tone_enum_name(ToneMatteChannel) noexcept;
[[nodiscard]] std::string_view tone_enum_name(ToneColorMode) noexcept;
[[nodiscard]] std::string_view tone_enum_name(ToneLightDirection) noexcept;
template <class T> [[nodiscard]] std::optional<T> parse_tone_enum(std::string_view) noexcept;
template <> std::optional<ToneMode> parse_tone_enum(std::string_view) noexcept;
template <> std::optional<ToneMatte> parse_tone_enum(std::string_view) noexcept;
template <> std::optional<ToneMatteChannel> parse_tone_enum(std::string_view) noexcept;
template <> std::optional<ToneColorMode> parse_tone_enum(std::string_view) noexcept;
template <> std::optional<ToneLightDirection> parse_tone_enum(std::string_view) noexcept;

// MEMBER, DEFAULT, MINIMUM, MAXIMUM, LABEL, DISPLAY SCALE, SUFFIX, FIELD TARGET, NEUTRAL
#define VECTO_TONE_PROPERTIES(V) \
  V(amount, 1., 0., 1., "Amount", 100., " %", true, 0.) \
  V(expand, 0., -1000., 1000., "Expand", 1., " px", false, 0.) \
  V(softness, 0., 0., 1000., "Softness", 1., " px", false, 0.) \
  V(depth, 24., 0., 10000., "Depth", 1., " px", true, 0.) \
  V(angle, 135., -3600., 3600., "Angle", 1., "\xC2\xB0", true, 0.) \
  V(hue_shift, 0., -180., 180., "Hue Shift", 1., "\xC2\xB0", true, 0.) \
  V(saturation, 0., -1., 1., "Saturation", 100., " %", true, 0.) \
  V(lightness, 0., -1., 1., "Lightness", 100., " %", true, 0.) \
  V(line_protection, 0., 0., 1., "Protect Lines", 100., " %", true, 0.) \
  V(map_tolerance, .06, 0., 1., "Tolerance", 100., " %", false, 0.)
inline constexpr std::size_t kToneShadePairs = 8;
// Fixed Shade Map slots keep stable animation addresses: tone.base_color<i>, tone.shade_color<i>.
#define VECTO_TONE_PAIRS(V) V(0) V(1) V(2) V(3) V(4) V(5) V(6) V(7)

struct ToneSettings final {
  ToneMode mode{ToneMode::shade};
  ToneMatte matte{ToneMatte::source};
  ToneMatteChannel channel{ToneMatteChannel::alpha};
  ToneColorMode color_mode{ToneColorMode::blend};
  ToneLightDirection direction{ToneLightDirection::angle};
  bool invert_matte{};
  std::int32_t shade_pairs{};
#define VECTO_TONE_MEMBER(MEMBER, DEFAULT, ...) double MEMBER{DEFAULT};
  VECTO_TONE_PROPERTIES(VECTO_TONE_MEMBER)
#undef VECTO_TONE_MEMBER
  // Multiplied in Shade, screened in Highlight, or the replacement color.
  Color color{168, 156, 214, 255};
#define VECTO_TONE_PAIR_MEMBER(I) Color base_color##I{255, 255, 255, 255}; Color shade_color##I{128, 128, 160, 255};
  VECTO_TONE_PAIRS(VECTO_TONE_PAIR_MEMBER)
#undef VECTO_TONE_PAIR_MEMBER
  friend bool operator==(const ToneSettings&, const ToneSettings&) = default;
};
struct TonePatch final {
  std::optional<ToneMode> mode;
  std::optional<ToneMatte> matte;
  std::optional<ToneMatteChannel> channel;
  std::optional<ToneColorMode> color_mode;
  std::optional<ToneLightDirection> direction;
  std::optional<bool> invert_matte;
  std::optional<std::int32_t> shade_pairs;
#define VECTO_TONE_MEMBER(MEMBER, ...) std::optional<double> MEMBER;
  VECTO_TONE_PROPERTIES(VECTO_TONE_MEMBER)
#undef VECTO_TONE_MEMBER
  std::optional<Color> color;
#define VECTO_TONE_PAIR_MEMBER(I) std::optional<Color> base_color##I, shade_color##I;
  VECTO_TONE_PAIRS(VECTO_TONE_PAIR_MEMBER)
#undef VECTO_TONE_PAIR_MEMBER
  friend bool operator==(const TonePatch&, const TonePatch&) = default;
};
struct ToneProperty final {
  std::string_view id, label;
  double minimum, maximum, default_value, display_scale;
  std::string_view suffix;
  bool field_target;
  double neutral;
  double ToneSettings::*member;
  std::optional<double> TonePatch::*patch;
};
struct ToneColorSlot final {
  std::string_view id;
  Color ToneSettings::*member;
  std::optional<Color> TonePatch::*patch;
};
[[nodiscard]] std::span<const ToneProperty> tone_properties() noexcept;
// Color, then base/shade pairs in slot order.
[[nodiscard]] std::span<const ToneColorSlot> tone_color_slots() noexcept;
// Matte Source settings, Light Direction settings and Color only where they act.
[[nodiscard]] bool tone_property_applies(const ToneSettings&, std::string_view property) noexcept;
[[nodiscard]] bool valid_tone(const ToneSettings&) noexcept;
void apply_tone_patch(ToneSettings&, const TonePatch&);
[[nodiscard]] Color tone_pair_color(const ToneSettings&, std::size_t index, bool shade) noexcept;
} // namespace vecto::core
