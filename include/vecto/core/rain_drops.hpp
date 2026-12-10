#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace vecto::core {
// Rain Drops: water running down a window pane, output as a greyscale height
// map only (0 = dry glass, 1 = the tallest water), clipped to the incoming
// coverage. Surface Map refraction and other height consumers read it. A Surface
// Map after it also reads the fog directly, so Fog Blur can frost the artwork behind
// without a second output in the image.
// Lengths are owner-local units and angles use the shared convention: 0 degrees
// points right, positive turns clockwise on screen, so 90 degrees is down.
// Field targets are sampled per drop at the drop's position, except Condensation,
// Condensation Size and Fog Blur, which are per pixel (rain_drop_is_pixel_target).

// MEMBER, DEFAULT, MINIMUM, MAXIMUM, LABEL, DISPLAY SCALE, SUFFIX, STEP, FIELD TARGET, NEUTRAL
#define VECTO_RAIN_DROPS_PROPERTIES(V) \
  V(amount, 22., 0., 2000., "Rain Amount", 1., " /s", 1., true, 0.) \
  V(drop_size, 8., .5, 200., "Drop Size", 1., " px", 1., true, .5) \
  V(size_variation, .6, 0., 1., "Size Variation", 100., " %", 1., true, 0.) \
  V(max_size, 30., 1., 400., "Max Size", 1., " px", 1., true, 1.) \
  V(splatter, .25, 0., 1., "Splatter", 100., " %", 1., true, 0.) \
  V(mist, .35, 0., 1., "Mist", 100., " %", 1., true, 0.) \
  V(mist_size, 3.2, .25, 20., "Mist Size", 1., " px", .1, true, .25) \
  V(condensation, .7, 0., 1., "Condensation", 100., " %", 1., true, 0.) \
  V(condensation_size, 3., .5, 40., "Condensation Size", 1., " px", .1, true, .5) \
  V(regrow, 12., .1, 600., "Regrow Time", 1., " s", .1, true, .1) \
  V(fog_blur, 14., 0., 1000., "Fog Blur", 1., " px", 1., true, 0.) \
  V(gravity, 900., 0., 10000., "Gravity", 1., " px/s\xC2\xB2", 10., true, 0.) \
  V(gravity_angle, 90., -3600., 3600., "Gravity Angle", 1., "\xC2\xB0", 1., true, 90.) \
  V(wind_strength, 120., 0., 10000., "Wind Strength", 1., " px/s\xC2\xB2", 10., true, 0.) \
  V(wind_direction, 0., -3600., 3600., "Wind Direction", 1., "\xC2\xB0", 1., true, 0.) \
  V(gust, .35, 0., 1., "Gust", 100., " %", 1., true, 0.) \
  V(gust_speed, .6, 0., 10., "Gust Speed", 1., " Hz", .1, true, 0.) \
  V(slide_speed, 1., 0., 8., "Slide Speed", 100., " %", 1., true, 0.) \
  V(heavy_speed, .65, 0., 1., "Heavy Speed", 100., " %", 1., true, 0.) \
  V(split, .35, 0., 1., "Split", 100., " %", 1., true, 0.) \
  V(trail_merge, .7, 0., 1., "Trail Merge", 100., " %", 1., true, 0.) \
  V(stickiness, .5, 0., 1., "Stickiness", 100., " %", 1., true, 0.) \
  V(stutter, .5, 0., 1., "Stutter", 100., " %", 1., true, 0.) \
  V(wander, .35, 0., 1., "Wander", 100., " %", 1., true, 0.) \
  V(wander_scale, 70., 2., 5000., "Wander Scale", 1., " px", 1., true, 2.) \
  V(attraction, .6, 0., 1., "Attraction", 100., " %", 1., true, 0.) \
  V(attraction_range, 1.6, 1., 8., "Attraction Range", 100., " %", 1., true, 1.) \
  V(neck, .5, 0., 1., "Merge Neck", 100., " %", 1., true, 0.) \
  V(jiggle, .5, 0., 1., "Jiggle", 100., " %", 1., true, 0.) \
  V(trail_width, .35, 0., 1., "Trail Width", 100., " %", 1., true, 0.) \
  V(trail_time, 8., 0., 60., "Trail Time", 1., " s", .1, true, 0.) \
  V(thinning, .5, 0., 1., "Thinning", 100., " %", 1., true, 0.) \
  V(trail_beads, .6, 0., 1., "Trail Beads", 100., " %", 1., true, 0.) \
  V(bead_spacing, 14., 1., 1000., "Bead Spacing", 1., " px", 1., true, 1.) \
  V(bead_size, .18, .02, .8, "Bead Size", 100., " %", 1., true, .02) \
  V(film, .3, 0., 1., "Trail Film", 100., " %", 1., true, 0.) \
  V(film_width, .7, .05, 2., "Track Width", 100., " %", 1., true, .05) \
  V(film_fade, 40., 0., 600., "Film Fade", 1., " s", .1, true, 0.) \
  V(evaporation, .03, 0., 10., "Evaporation", 1., " px/s", .01, true, 0.) \
  V(stretch, .5, 0., 1., "Stretch", 100., " %", 1., true, 0.) \
  V(irregularity, .5, 0., 1., "Irregularity", 100., " %", 1., true, 0.) \
  V(height, 1., 0., 1., "Height", 100., " %", 1., true, 0.) \
  V(flatten, .5, 0., 1., "Flatten", 100., " %", 1., true, 0.) \
  V(roundness, .6, 0., 1., "Roundness", 100., " %", 1., true, 0.)

// Whole-simulation values; changing them restarts the history.
// MEMBER, DEFAULT, MINIMUM, MAXIMUM, LABEL, DISPLAY SCALE, SUFFIX, STEP
#define VECTO_RAIN_DROPS_SIMULATION_PROPERTIES(V) \
  V(pre_roll, 6., 0., 60., "Pre-Roll", 1., " s", .1)

// INT MEMBER, DEFAULT, MINIMUM, MAXIMUM, LABEL
#define VECTO_RAIN_DROPS_INTEGERS(V) \
  V(max_drops, 12000, 100, 40000, "Max Drops") \
  V(seed, 1, 0, 1000000, "Seed")

struct RainDropsSettings final {
#define VECTO_RAIN_DROPS_MEMBER(MEMBER, DEFAULT, ...) double MEMBER{DEFAULT};
  VECTO_RAIN_DROPS_PROPERTIES(VECTO_RAIN_DROPS_MEMBER)
  VECTO_RAIN_DROPS_SIMULATION_PROPERTIES(VECTO_RAIN_DROPS_MEMBER)
#undef VECTO_RAIN_DROPS_MEMBER
#define VECTO_RAIN_DROPS_INT_MEMBER(MEMBER, DEFAULT, ...) std::int32_t MEMBER{DEFAULT};
  VECTO_RAIN_DROPS_INTEGERS(VECTO_RAIN_DROPS_INT_MEMBER)
#undef VECTO_RAIN_DROPS_INT_MEMBER
  friend bool operator==(const RainDropsSettings&, const RainDropsSettings&) = default;
};

struct RainDropsPatch final {
#define VECTO_RAIN_DROPS_MEMBER(MEMBER, ...) std::optional<double> MEMBER;
  VECTO_RAIN_DROPS_PROPERTIES(VECTO_RAIN_DROPS_MEMBER)
  VECTO_RAIN_DROPS_SIMULATION_PROPERTIES(VECTO_RAIN_DROPS_MEMBER)
#undef VECTO_RAIN_DROPS_MEMBER
#define VECTO_RAIN_DROPS_INT_MEMBER(MEMBER, ...) std::optional<std::int32_t> MEMBER;
  VECTO_RAIN_DROPS_INTEGERS(VECTO_RAIN_DROPS_INT_MEMBER)
#undef VECTO_RAIN_DROPS_INT_MEMBER
  friend bool operator==(const RainDropsPatch&, const RainDropsPatch&) = default;
};

struct RainDropsProperty final {
  std::string_view id, label;
  double minimum, maximum, default_value, display_scale;
  std::string_view suffix;
  double step;
  bool field_target;
  double neutral;
  double RainDropsSettings::*member;
  std::optional<double> RainDropsPatch::*patch;
};

struct RainDropsInteger final {
  std::string_view id, label;
  std::int32_t minimum, maximum, default_value;
  std::int32_t RainDropsSettings::*member;
  std::optional<std::int32_t> RainDropsPatch::*patch;
};

// Ids are "rain_drops.<member>".
[[nodiscard]] std::span<const RainDropsProperty> rain_drops_properties() noexcept;
[[nodiscard]] std::span<const RainDropsInteger> rain_drops_integers() noexcept;
[[nodiscard]] const RainDropsProperty* find_rain_drops_property(std::string_view id) noexcept;
[[nodiscard]] const RainDropsInteger* find_rain_drops_integer(std::string_view id) noexcept;
[[nodiscard]] bool valid_rain_drops(const RainDropsSettings&) noexcept;
void apply_rain_drops_patch(RainDropsSettings&, const RainDropsPatch&);

// Read per pixel on the GPU instead of per drop.
[[nodiscard]] constexpr bool rain_drop_is_pixel_target(std::string_view id) noexcept {
  return id == "rain_drops.condensation" || id == "rain_drops.condensation_size" || id == "rain_drops.fog_blur";
}

// Ready-made weather; each keeps Seed, Pre-Roll and Max Drops.
enum class RainDropsPreset : std::uint8_t { drizzle, steady, downpour, side_wind, condensation };
inline constexpr std::array<std::string_view, 5> rain_drops_preset_labels{
    "Light Drizzle", "Steady Rain", "Downpour", "Side Wind", "Condensation"};
[[nodiscard]] RainDropsPatch rain_drops_preset(RainDropsPreset) noexcept;
} // namespace vecto::core
