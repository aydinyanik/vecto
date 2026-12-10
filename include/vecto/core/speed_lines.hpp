#pragma once

#include "vecto/core/color.hpp"
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace vecto::core {
// Speed Lines: anime focus lines (Radial), speed lines (Parallel) and curved
// streaks (Path). The same settings drive the live FX and the vector generator.
// Lengths are owner-local units (FX) or generator-local units (generator).
// Center is relative to the owner's/generator's frame center. Angles use the
// shared convention: 0 degrees points right, positive turns clockwise on screen.
// Radial lines start at the clear zone (a rotated superellipse around Center)
// and run outward; Parallel and Path lines are trimmed around it instead.
// Flash styles are Radial-only manga fills that paint the clear zone with Paper:
// Beta Flash fills outside the zone with Color and draws its spikes and extra
// streaks in Paper; Uni Flash draws Color spikes outlined in Paper.
enum class SpeedLinesLayout : std::uint8_t { radial, parallel, path };
enum class SpeedLinesStyle : std::uint8_t { lines, beta_flash, uni_flash };
// FX only: lines over the input, behind it (the input's alpha occludes them),
// or the lines alone.
enum class SpeedLinesPlacement : std::uint8_t { over, behind, lines_only };
// FX only: lines fill the whole artboard (so a character's FX can draw behind
// it across the shot) or only the FX owner's bounds. Center stays relative to
// the owner either way.
enum class SpeedLinesFrame : std::uint8_t { artboard, owner_bounds };
// Grow shrinks every line along its own length toward this point of its
// on-frame span (Start: the clear-zone/entry end, End: where it leaves the
// frame, Middle: the span's middle), re-tapering it so the tip stays sharp.
enum class SpeedLinesGrowFrom : std::uint8_t { start, end, middle };
inline constexpr std::array<std::string_view, 3> speed_lines_layout_names{"radial", "parallel", "path"};
inline constexpr std::array<std::string_view, 3> speed_lines_layout_labels{"Radial (Focus)", "Parallel (Speed)", "Along Path"};
inline constexpr std::array<std::string_view, 3> speed_lines_style_names{"lines", "beta_flash", "uni_flash"};
inline constexpr std::array<std::string_view, 3> speed_lines_style_labels{"Lines", "Beta Flash", "Uni Flash"};
inline constexpr std::array<std::string_view, 3> speed_lines_placement_names{"over", "behind", "lines_only"};
inline constexpr std::array<std::string_view, 3> speed_lines_placement_labels{"Over Input", "Behind Input", "Lines Only"};
inline constexpr std::array<std::string_view, 2> speed_lines_frame_names{"artboard", "owner_bounds"};
inline constexpr std::array<std::string_view, 2> speed_lines_frame_labels{"Artboard", "Owner Bounds"};
inline constexpr std::array<std::string_view, 3> speed_lines_grow_from_names{"start", "end", "middle"};
inline constexpr std::array<std::string_view, 3> speed_lines_grow_from_labels{"Start", "End", "Middle"};
[[nodiscard]] std::string_view speed_lines_enum_name(SpeedLinesLayout) noexcept;
[[nodiscard]] std::string_view speed_lines_enum_name(SpeedLinesStyle) noexcept;
[[nodiscard]] std::string_view speed_lines_enum_name(SpeedLinesPlacement) noexcept;
[[nodiscard]] std::string_view speed_lines_enum_name(SpeedLinesFrame) noexcept;
[[nodiscard]] std::string_view speed_lines_enum_name(SpeedLinesGrowFrom) noexcept;
template <class T> [[nodiscard]] std::optional<T> parse_speed_lines_enum(std::string_view) noexcept;
template <> std::optional<SpeedLinesLayout> parse_speed_lines_enum(std::string_view) noexcept;
template <> std::optional<SpeedLinesStyle> parse_speed_lines_enum(std::string_view) noexcept;
template <> std::optional<SpeedLinesPlacement> parse_speed_lines_enum(std::string_view) noexcept;
template <> std::optional<SpeedLinesFrame> parse_speed_lines_enum(std::string_view) noexcept;
template <> std::optional<SpeedLinesGrowFrom> parse_speed_lines_enum(std::string_view) noexcept;

// Grow (keyable, Field-driven per line) draws each line at that fraction of
// its length; Stagger gives every line a stable random delay within Grow's
// 0..1 range so one key pair reveals lines at different times.
// Line finish: Softness feathers both edges (and blunt ends) over that width.
// Roughness displaces each edge independently by up to that fraction of its
// half width with smooth noise of wavelength Roughness Scale; tips stay sharp
// and the noise boils with Boil Hold. Lines style only: Gradient mixes each
// line from Color toward End Color along its visible length, and Fade Start /
// Fade End ramp its opacity over the first / last fraction of that length.
// MEMBER, DEFAULT, MINIMUM, MAXIMUM, LABEL, DISPLAY SCALE, SUFFIX, FIELD TARGET, NEUTRAL
// Field targets are sampled once per line at its undisplaced anchor (see
// speed_lines_layout.hpp), so lines stay tapered and never feed back into
// their own sample positions.
#define VECTO_SPEED_LINES_PROPERTIES(V) \
  V(grow, 1., 0., 1., "Grow", 100., " %", true, 0.) \
  V(grow_stagger, 0., 0., 1., "Stagger", 100., " %", false, 0.) \
  V(center_x, 0., -100000., 100000., "Center X", 1., " px", false, 0.) \
  V(center_y, 0., -100000., 100000., "Center Y", 1., " px", false, 0.) \
  V(clear_width, 360., 0., 100000., "Clear Width", 1., " px", false, 0.) \
  V(clear_height, 240., 0., 100000., "Clear Height", 1., " px", false, 0.) \
  V(clear_roundness, 1., 0., 1., "Roundness", 100., " %", false, 1.) \
  V(clear_rotation, 0., -3600., 3600., "Clear Rotation", 1., "\xC2\xB0", false, 0.) \
  V(edge_jitter, .35, 0., 4., "Edge Jitter", 100., " %", true, 0.) \
  V(angle, 0., -3600., 3600., "Angle", 1., "\xC2\xB0", true, 0.) \
  V(angle_jitter, 0., 0., 90., "Angle Jitter", 1., "\xC2\xB0", false, 0.) \
  V(spacing_random, .7, 0., 1., "Spacing Random", 100., " %", false, 0.) \
  V(bundling, .35, 0., 1., "Bundling", 100., " %", false, 0.) \
  V(length, 1400., 0., 100000., "Length", 1., " px", true, 0.) \
  V(length_random, .6, 0., 1., "Length Random", 100., " %", false, 0.) \
  V(width, 7., 0., 10000., "Width", 1., " px", true, 0.) \
  V(width_random, .6, 0., 1., "Width Random", 100., " %", false, 0.) \
  V(taper_start, 1., 0., 1., "Taper Start", 100., " %", true, 0.) \
  V(taper_end, 0., 0., 1., "Taper End", 100., " %", true, 0.) \
  V(taper_curve, 1., .25, 4., "Taper Curve", 1., "", false, 1.) \
  V(bend, 0., -720., 720., "Bend", 1., "\xC2\xB0", true, 0.) \
  V(line_opacity, 1., 0., 1., "Line Opacity", 100., " %", true, 0.) \
  V(opacity_random, 0., 0., 1., "Opacity Random", 100., " %", false, 0.) \
  V(band_width, 600., 0., 100000., "Band Width", 1., " px", false, 0.) \
  V(fill_start, .3, 0., 1., "Fill Start", 100., " %", false, 0.) \
  V(outline_width, 2., 0., 1000., "Paper Outline", 1., " px", false, 0.) \
  V(streaks, .5, 0., 1., "Streaks", 100., " %", false, 0.) \
  V(boil_amount, 1., 0., 1., "Boil Amount", 100., " %", false, 0.) \
  V(travel, 0., -100000., 100000., "Travel", 1., " px/s", false, 0.) \
  V(softness, 0., 0., 1000., "Softness", 1., " px", true, 0.) \
  V(gradient, 0., 0., 1., "Gradient", 100., " %", true, 0.) \
  V(fade_start, 0., 0., 1., "Fade Start", 100., " %", false, 0.) \
  V(fade_end, 0., 0., 1., "Fade End", 100., " %", false, 0.) \
  V(roughness, .2, 0., 1., "Roughness", 100., " %", true, 0.) \
  V(roughness_scale, 40., 1., 100000., "Roughness Scale", 1., " px", false, 0.)

// INT MEMBER, DEFAULT, MINIMUM, MAXIMUM, LABEL
#define VECTO_SPEED_LINES_INTEGERS(V) \
  V(count, 240, 1, 20000, "Count") \
  V(bundle_size, 4, 1, 64, "Bundle Size") \
  V(seed, 1, 0, 1000000, "Seed") \
  V(boil_hold, 2, 0, 24, "Boil Hold")

inline constexpr std::int32_t kSpeedLinesMaxCount = 20000;

struct SpeedLinesSettings final {
  SpeedLinesLayout layout{SpeedLinesLayout::radial};
  SpeedLinesStyle style{SpeedLinesStyle::lines};
  SpeedLinesPlacement placement{SpeedLinesPlacement::over};
  SpeedLinesFrame frame{SpeedLinesFrame::artboard};
  SpeedLinesGrowFrom grow_from{SpeedLinesGrowFrom::end};
  bool sample_input_color{};
#define VECTO_SPEED_LINES_MEMBER(MEMBER, DEFAULT, ...) double MEMBER{DEFAULT};
  VECTO_SPEED_LINES_PROPERTIES(VECTO_SPEED_LINES_MEMBER)
#undef VECTO_SPEED_LINES_MEMBER
#define VECTO_SPEED_LINES_INT_MEMBER(MEMBER, DEFAULT, ...) std::int32_t MEMBER{DEFAULT};
  VECTO_SPEED_LINES_INTEGERS(VECTO_SPEED_LINES_INT_MEMBER)
#undef VECTO_SPEED_LINES_INT_MEMBER
  Color color{12, 12, 16, 255};
  Color paper_color{255, 255, 255, 255};
  Color end_color{255, 255, 255, 255};
  friend bool operator==(const SpeedLinesSettings&, const SpeedLinesSettings&) = default;
};
struct SpeedLinesPatch final {
  std::optional<SpeedLinesLayout> layout;
  std::optional<SpeedLinesStyle> style;
  std::optional<SpeedLinesPlacement> placement;
  std::optional<SpeedLinesFrame> frame;
  std::optional<SpeedLinesGrowFrom> grow_from;
  std::optional<bool> sample_input_color;
#define VECTO_SPEED_LINES_MEMBER(MEMBER, ...) std::optional<double> MEMBER;
  VECTO_SPEED_LINES_PROPERTIES(VECTO_SPEED_LINES_MEMBER)
#undef VECTO_SPEED_LINES_MEMBER
#define VECTO_SPEED_LINES_INT_MEMBER(MEMBER, ...) std::optional<std::int32_t> MEMBER;
  VECTO_SPEED_LINES_INTEGERS(VECTO_SPEED_LINES_INT_MEMBER)
#undef VECTO_SPEED_LINES_INT_MEMBER
  std::optional<Color> color, paper_color, end_color;
  friend bool operator==(const SpeedLinesPatch&, const SpeedLinesPatch&) = default;
};
struct SpeedLinesProperty final {
  std::string_view id, label;
  double minimum, maximum, default_value, display_scale;
  std::string_view suffix;
  bool field_target;
  double neutral;
  double SpeedLinesSettings::*member;
  std::optional<double> SpeedLinesPatch::*patch;
};
struct SpeedLinesInteger final {
  std::string_view id, label;
  std::int32_t minimum, maximum, default_value;
  std::int32_t SpeedLinesSettings::*member;
  std::optional<std::int32_t> SpeedLinesPatch::*patch;
};
struct SpeedLinesColorSlot final {
  std::string_view id, label;
  Color SpeedLinesSettings::*member;
  std::optional<Color> SpeedLinesPatch::*patch;
};
// Ids are "speed_lines.<member>"; the generator uses the same ids.
[[nodiscard]] std::span<const SpeedLinesProperty> speed_lines_properties() noexcept;
[[nodiscard]] std::span<const SpeedLinesInteger> speed_lines_integers() noexcept;
[[nodiscard]] std::span<const SpeedLinesColorSlot> speed_lines_color_slots() noexcept;
[[nodiscard]] const SpeedLinesProperty* find_speed_lines_property(std::string_view id) noexcept;
[[nodiscard]] const SpeedLinesInteger* find_speed_lines_integer(std::string_view id) noexcept;

// Field-only per-line targets with a fixed base of one (Mask mode fades them to
// zero): Presence removes lines whose stable hash exceeds it; Density weights
// line placement along the clear zone or band; Clear Zone trims lines wherever
// it reaches one half, re-tapering each remaining run.
inline constexpr std::string_view kSpeedLinesPresence = "speed_lines.presence";
inline constexpr std::string_view kSpeedLinesDensity = "speed_lines.density";
inline constexpr std::string_view kSpeedLinesClearZone = "speed_lines.clear_zone";

// Per-line Field targets: field-target properties plus Presence, Density and Clear Zone.
[[nodiscard]] inline bool speed_lines_field_target(std::string_view id) noexcept {
  if (id == kSpeedLinesPresence || id == kSpeedLinesDensity || id == kSpeedLinesClearZone) return true;
  const auto* p = find_speed_lines_property(id);
  return p && p->field_target;
}
// Settings the generator does not have: Softness feathers rendered edges, and
// generator lines are crisp vector shapes.
[[nodiscard]] inline bool speed_lines_fx_only(std::string_view id) noexcept {
  return id == "speed_lines.placement" || id == "speed_lines.frame" || id == "speed_lines.sample_input_color" ||
      id == "speed_lines.softness";
}
// Layout/style specific settings only where they act; `fx` hides FX-only ones
// (speed_lines_fx_only) from the generator.
[[nodiscard]] bool speed_lines_property_applies(const SpeedLinesSettings&, std::string_view property, bool fx = true) noexcept;
[[nodiscard]] bool valid_speed_lines(const SpeedLinesSettings&) noexcept;
void apply_speed_lines_patch(SpeedLinesSettings&, const SpeedLinesPatch&);
// Ready-made looks; they keep Center, clear-zone size, Seed and colors.
enum class SpeedLinesPreset : std::uint8_t { focus, impact, speed, streak, beta_flash, uni_flash, vortex };
inline constexpr std::array<std::string_view, 7> speed_lines_preset_labels{
    "Focus Lines", "Impact Burst", "Speed Lines", "Soft Streaks", "Beta Flash", "Uni Flash", "Vortex"};
[[nodiscard]] SpeedLinesPatch speed_lines_preset(SpeedLinesPreset) noexcept;
// Speed Lines generator: the same settings fill a generator-local frame
// centered on the generator's origin. Placement and Sample Input Color are FX-only.
struct SpeedLinesIntent final {
  double frame_width{1920.}, frame_height{1080.};
  SpeedLinesSettings lines;
  friend bool operator==(const SpeedLinesIntent&, const SpeedLinesIntent&) = default;
};
inline constexpr double kSpeedLinesMaximumFrame = 100000.;
[[nodiscard]] inline bool valid_speed_lines_intent(const SpeedLinesIntent& value) noexcept {
  return std::isfinite(value.frame_width) && std::isfinite(value.frame_height) && value.frame_width >= 1 &&
      value.frame_height >= 1 && value.frame_width <= kSpeedLinesMaximumFrame &&
      value.frame_height <= kSpeedLinesMaximumFrame && valid_speed_lines(value.lines);
}
// Visits a generator number: visit(target, minimum, maximum, integral).
template <class Intent, class Visitor>
bool visit_speed_lines_number(Intent& value, std::string_view property, Visitor&& visit) {
  if (property == "speed_lines.frame_width") { visit(value.frame_width, 1., kSpeedLinesMaximumFrame, false); return true; }
  if (property == "speed_lines.frame_height") { visit(value.frame_height, 1., kSpeedLinesMaximumFrame, false); return true; }
  if (const auto* p = find_speed_lines_property(property)) { visit(value.lines.*p->member, p->minimum, p->maximum, false); return true; }
  if (const auto* p = find_speed_lines_integer(property)) {
    visit(value.lines.*p->member, double(p->minimum), double(p->maximum), true);
    return true;
  }
  return false;
}
// Boil or Travel change the lines every frame without keys.
[[nodiscard]] inline bool speed_lines_time_driven(const SpeedLinesSettings& s) noexcept {
  return (s.boil_hold > 0 && s.boil_amount > 0) || s.travel != 0;
}
} // namespace vecto::core
