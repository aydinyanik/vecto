#pragma once
#include <array>
#include <span>
#include <string_view>

namespace vecto::ui::windows {
// FLIP Fluid and Granular inspector grouping. Related values share one row
// (X/Y, a size and its companion); rows of the other material or of switched-off
// data are filtered out before layout, and a group with no rows is omitted. The
// untitled first section stays unfolded above the collapsible groups.
struct FluidInspectorRow { std::string_view first, second{}; };
struct FluidInspectorSection { std::string_view title; std::span<const FluidInspectorRow> rows; };

namespace fluid_inspector {
inline constexpr FluidInspectorRow general[]{{"fluid.enabled"}, {"fluid.display"}, {"fluid.source"}};
inline constexpr FluidInspectorRow sources[]{
    {"fluid.seed_radius", "fluid.release"}, {"fluid.velocity_x", "fluid.velocity_y"}};
inline constexpr FluidInspectorRow simulation[]{
    {"fluid.cell_size", "fluid.density"}, {"fluid.flip_ratio"}};
inline constexpr FluidInspectorRow grains[]{{"fluid.friction_angle", "fluid.cohesion"}};
inline constexpr FluidInspectorRow surface[]{
    {"fluid.surface_smoothing", "fluid.surface_tolerance"}, {"fluid.grain_scale"}};
inline constexpr FluidInspectorRow data[]{
    {"fluid.record_data"}, {"fluid.foam_speed", "fluid.foam_lifetime"}, {"fluid.data_detail"},
    {"fluid.data_smoothing", "fluid.data_time_smoothing"}};
} // namespace fluid_inspector

inline constexpr std::array<FluidInspectorSection, 6> fluid_inspector_sections{{
    {"", fluid_inspector::general},
    {"Sources", fluid_inspector::sources},
    {"Simulation", fluid_inspector::simulation},
    {"Grains", fluid_inspector::grains},
    {"Surface", fluid_inspector::surface},
    {"Data Gradient", fluid_inspector::data}}};
} // namespace vecto::ui::windows
