#pragma once
#include <array>
#include <span>
#include <string_view>

namespace vecto::ui::windows {
// Speed Lines inspector grouping shared by the FX and the generator. Related
// values share one row (X/Y, Width/Height, Start/End, a value and its
// randomness); an inspector skips ids it does not have. The untitled first
// section stays unfolded above the collapsible groups.
struct SpeedLinesInspectorRow { std::string_view first, second{}; };
struct SpeedLinesInspectorSection { std::string_view title; std::span<const SpeedLinesInspectorRow> rows; };

namespace speed_lines_inspector {
inline constexpr SpeedLinesInspectorRow general[]{
    {"speed_lines.grow", "speed_lines.grow_stagger"}, {"speed_lines.grow_from"}, {"speed_lines.preset"}, {"speed_lines.layout"}, {"speed_lines.style"},
    {"speed_lines.placement"}, {"speed_lines.frame"}, {"speed_lines.frame_width", "speed_lines.frame_height"},
    {"speed_lines.path_object"}, {"speed_lines.band_width"}};
inline constexpr SpeedLinesInspectorRow clear_zone[]{
    {"speed_lines.center_object"}, {"speed_lines.center_x", "speed_lines.center_y"},
    {"speed_lines.clear_width", "speed_lines.clear_height"}, {"speed_lines.clear_roundness", "speed_lines.clear_rotation"},
    {"speed_lines.edge_jitter"}};
inline constexpr SpeedLinesInspectorRow lines[]{
    {"speed_lines.count"}, {"speed_lines.angle", "speed_lines.angle_jitter"},
    {"speed_lines.length", "speed_lines.length_random"}, {"speed_lines.width", "speed_lines.width_random"},
    {"speed_lines.taper_start", "speed_lines.taper_end"}, {"speed_lines.taper_curve", "speed_lines.bend"},
    {"generate.draw_order"}, {"generate.draw_order_seed"}};
inline constexpr SpeedLinesInspectorRow spacing[]{
    {"speed_lines.spacing_random"}, {"speed_lines.bundling", "speed_lines.bundle_size"}};
inline constexpr SpeedLinesInspectorRow edges[]{
    {"speed_lines.softness"}, {"speed_lines.roughness", "speed_lines.roughness_scale"}};
inline constexpr SpeedLinesInspectorRow color[]{
    {"speed_lines.color"}, {"speed_lines.end_color"}, {"speed_lines.gradient"}, {"speed_lines.paper_color"},
    {"speed_lines.sample_input_color"}, {"speed_lines.line_opacity", "speed_lines.opacity_random"},
    {"speed_lines.fade_start", "speed_lines.fade_end"}, {"speed_lines.fill_start", "speed_lines.streaks"},
    {"speed_lines.outline_width"}};
inline constexpr SpeedLinesInspectorRow animation[]{
    {"speed_lines.boil_hold", "speed_lines.boil_amount"}, {"speed_lines.travel", "speed_lines.seed"}};
} // namespace speed_lines_inspector

inline constexpr std::array<SpeedLinesInspectorSection, 7> speed_lines_inspector_sections{{
    {"", speed_lines_inspector::general},
    {"Clear Zone", speed_lines_inspector::clear_zone},
    {"Lines", speed_lines_inspector::lines},
    {"Spacing", speed_lines_inspector::spacing},
    {"Edges", speed_lines_inspector::edges},
    {"Color", speed_lines_inspector::color},
    {"Animation", speed_lines_inspector::animation}}};
} // namespace vecto::ui::windows
