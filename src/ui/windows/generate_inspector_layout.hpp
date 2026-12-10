#pragma once
#include "vecto/core/document_intents.hpp"

#include <algorithm>
#include <array>
#include <span>
#include <string_view>

namespace vecto::ui::windows {
// Descriptor-driven generator groups. Related numbers share a row (X/Y,
// Width/Height, Start/End, a value and its variation); other rows listed as a
// pair keep one row each. Ids the selection does not expose are skipped, and a
// group without visible rows hides. Folded groups hold low-frequency settings.
// Slot ids place an existing editor in its group.
struct GenerateInspectorRow { std::string_view first, second{}; };
struct GenerateInspectorSection { std::string_view title; bool folded; std::span<const GenerateInspectorRow> rows; };
struct GenerateInspectorLayout {
  core::GenerateModifierKind kind;
  std::span<const GenerateInspectorSection> sections;
};

inline constexpr std::string_view kGenerateNoiseSlot = "@flow-noise";
inline constexpr std::string_view kGenerateNoiseRemapSlot = "@flow-noise-remap";
inline constexpr std::string_view kGenerateProfilesSlot = "@profiles";
inline constexpr std::string_view kGenerateTracePreviewSlot = "@image-trace-preview";
inline constexpr std::string_view kGenerateHalftoneShapesSlot = "@halftone-shapes";

namespace generate_inspector {
using Row = GenerateInspectorRow;
using Section = GenerateInspectorSection;

inline constexpr Row offset[]{{"generate.distance"}, {"generate.line_join"}};
inline constexpr Section path_offset[]{{"Offset", false, offset}};
inline constexpr Row overlap_gap[]{{"generate.overlap_gap"}};
inline constexpr Section overlap_trim[]{{"Overlap Trim", false, overlap_gap}};

inline constexpr Row outline[]{{"outline.mode"}, {"outline.alignment"}, {"outline.offset", "outline.width"},
                               {"generate.line_join"}, {"outline.separated"}};
inline constexpr Section path_outline[]{{"Outline", false, outline}};

inline constexpr Row fusion[]{{"generate.distance", "generate.strength"}};
inline constexpr Section sdf_blend[]{{"Fusion", false, fusion}};

inline constexpr Row extrusion[]{{"generate.distance", "extrude.direction"}, {"extrude.show_sides", "extrude.show_rear"}};
inline constexpr Row projection[]{{"extrude.projection"}, {"extrude.vanishing.x", "extrude.vanishing.y"},
                                  {"extrude.focal_length"}};
inline constexpr Section extrude[]{{"Extrusion", false, extrusion}, {"Projection", false, projection}};

inline constexpr Row grid[]{{"grid.pattern"}, {"grid.output"}, {"grid.fit"}, {"grid.columns", "grid.rows"},
                            {"grid.width", "grid.height"}};
inline constexpr Row subdivision[]{{"grid.depth", "grid.min_cell_size"}, {"grid.detail", "grid.split_bias"},
                                   {"grid.split_progress"}};
inline constexpr Row grid_variation[]{{"grid.random_offset.x", "grid.random_offset.y"},
                                      {"grid.random_scale", "grid.random_scale_bias"},
                                      {"grid.random_rotation", "grid.seed"}};
inline constexpr Section grid_split[]{{"Grid", false, grid}, {"Subdivision", false, subdivision},
                                      {"Variation", true, grid_variation}};

inline constexpr Row sampling[]{{"resampler.mode"}, {"resampler.tolerance", "resampler.spacing"}};
inline constexpr Row resampler_curve[]{{"resampler.interpolation"}, {"resampler.tension"}};
inline constexpr Section resampler[]{{"Sampling", false, sampling}, {"Curve", false, resampler_curve}};

inline constexpr Row corners[]{{"rounding.radius"}, {"rounding.shared_limit"}};
inline constexpr Section rounding[]{{"Corners", false, corners}};

inline constexpr Row bevel[]{{"vertex_bevel.style"}, {"vertex_bevel.radius", "vertex_bevel.patch_bias"}};
inline constexpr Row angle_range[]{{"vertex_bevel.minimum_angle", "vertex_bevel.maximum_angle"}};
inline constexpr Section vertex_bevel[]{{"Bevel", false, bevel}, {"Angle Range", false, angle_range}};

inline constexpr Row bezier_markers[]{{"bezier_handles.anchor_shape", "bezier_handles.anchor_size"},
                                      {"bezier_handles.handle_shape", "bezier_handles.handle_size"},
                                      {"bezier_handles.rotation"},
                                      {"bezier_handles.align_to_path", "bezier_handles.flip_direction"}};
inline constexpr Row bezier_lines[]{{"bezier_handles.tangent_length"}, {"bezier_handles.show_source"}};
inline constexpr Section bezier_handles[]{{"Markers", false, bezier_markers}, {"Handles", false, bezier_lines}};

// Percentage and Distance units expose one of each Start/End/Offset/Speed set.
inline constexpr Row trim_rows[]{{"trim.units"}, {"trim.distribution"}, {"trim.connected_network"},
                                 {"trim.start", "trim.end"}, {"trim.distance_start", "trim.distance_end"},
                                 {"trim.offset", "trim.speed"}, {"trim.distance_offset", "trim.distance_speed"},
                                 {"trim.iterations"}, {"trim.reverse"}, {kGenerateProfilesSlot}};
inline constexpr Row trim_variation[]{{"trim.start_variation", "trim.end_variation"},
                                      {"trim.offset_variation", "trim.speed_variation"}, {"trim.seed"}};
inline constexpr Section trim[]{{"Trim", false, trim_rows}, {"Variation", true, trim_variation}};

inline constexpr Row cut[]{{"cross_cut.gap_size"}, {"cross_cut.trim_by_gap"},
                           {"cross_cut.reverse_objects", "cross_cut.reverse_path"}};
inline constexpr Section cross_cut[]{{"Cut", false, cut}};

inline constexpr Row extension[]{{"extend.mode"}, {"extend.distance"}, {"extend.start", "extend.end"}};
inline constexpr Row stabilization[]{{"extend.stabilize"}, {"extend.frames_back", "extend.frames_forward"}};
inline constexpr Section extend_curve[]{{"Extension", false, extension},
                                        {"Temporal Stabilization", true, stabilization}};

inline constexpr Row symmetry_rows[]{{"symmetry.pattern"}, {"symmetry.axes", "symmetry.angle"},
                                     {"symmetry.center.x", "symmetry.center.y"}, {"symmetry.trim_overlap"}};
inline constexpr Section symmetry[]{{"Symmetry", false, symmetry_rows}};

inline constexpr Row bridge_rows[]{{"bridge.maximum_distance", "bridge.curvature"}};
inline constexpr Section bridge[]{{"Bridge", false, bridge_rows}};

inline constexpr Row gaps[]{{"close_gaps.distance"}, {"close_gaps.smooth"}};
inline constexpr Section close_gaps[]{{"Gaps", false, gaps}};

// Normal Path Offset keeps its combined scrub/slider row.
inline constexpr Row flow[]{{"flow.copies", "flow.strength"}, {"flow.normal_offset"}, {"flow.alignment"},
                            {"generate.line_join"}};
inline constexpr Row flow_noise[]{{"flow.noise_enabled"}, {kGenerateNoiseSlot}, {kGenerateNoiseRemapSlot}};
inline constexpr Row flow_profile[]{{"flow.profile.start", "flow.profile.middle"}, {"flow.profile.end"}};
inline constexpr Row flow_advanced[]{{"flow.seed", "flow.warp_detail"}};
inline constexpr Section flow_trails[]{{"Flow", false, flow}, {"Noise", false, flow_noise},
                                       {"Profile", false, flow_profile}, {"Advanced", true, flow_advanced}};

inline constexpr Row connections[]{{"connect.maximum_distance", "connect.links"}};
inline constexpr Section connect_nearest[]{{"Connections", false, connections}};

inline constexpr Row packing_domain[]{{"packing.mask_field"}, {"packing.fixed_layout"},
                                      {"packing.width", "packing.height"}, {"packing.count", "packing.seed"},
                                      {"generate.draw_order"}, {"generate.draw_order_seed"}};
inline constexpr Row packing_scale[]{{"packing.minimum_scale", "packing.maximum_scale"}, {"packing.scale_field"},
                                     {"packing.padding"}};
inline constexpr Row packing_rotation[]{{"packing.rotation_min", "packing.rotation_max"}, {"packing.rotation_step"}};
inline constexpr Section packing[]{{"Domain", false, packing_domain}, {"Scale and Spacing", false, packing_scale},
                                   {"Rotation", true, packing_rotation}};

// Row Offset keeps its combined scrub/slider row.
inline constexpr Row halftone_source[]{{"halftone.source"}, {"halftone.channel"}, {"halftone.invert"}};
inline constexpr Row halftone_grid[]{{"halftone.width", "halftone.height"}, {"halftone.spacing"},
                                     {"halftone.row_offset"}};
// Glyph rows show only for the Shape that uses them (refresh_halftone_visibility).
inline constexpr Row halftone_marks[]{{"halftone.shape"}, {"halftone.custom_shape"},
                                      {"halftone.characters"}, {"halftone.font_family"}, {"halftone.font_style"},
                                      {kGenerateHalftoneShapesSlot}, {"halftone.order"}, {"halftone.fit"},
                                      {"halftone.cycle", "halftone.cycle_rate"}, {"halftone.seed"},
                                      {"halftone.size", "halftone.rotation"}, {"halftone.preserve_colors"},
                                      {"generate.draw_order"}, {"generate.draw_order_seed"}, {kGenerateProfilesSlot}};
inline constexpr Section halftone[]{{"Source", false, halftone_source}, {"Grid", false, halftone_grid},
                                    {"Marks", false, halftone_marks}};

inline constexpr Row trace[]{{"image_trace.mode"}, {"image_trace.ignore_white"},
                             {"image_trace.colors", "image_trace.threshold"}, {"generate.draw_order"}, {"generate.draw_order_seed"}};
inline constexpr Row trace_curves[]{{"image_trace.tolerance", "image_trace.corner_angle"},
                                    {"image_trace.min_island_area"}};
inline constexpr Row trace_preview[]{{kGenerateTracePreviewSlot}};
inline constexpr Section image_trace[]{{"Trace", false, trace}, {"Curves", false, trace_curves},
                                       {"Preview", false, trace_preview}};

// Length Mode keeps showing only its applicable rows.
inline constexpr Row trail_rows[]{{"trail.trace"}, {"trail.length_mode"}, {"trail.lifetime", "trail.distance"},
                                  {"trail.smoothing", "trail.thickness"}, {"generate.draw_order"}, {"generate.draw_order_seed"}};
inline constexpr Row trail_speed[]{{"trail.response", "trail.speed_smoothing"},
                                   {"trail.reference_speed", "trail.stop_threshold"}, {"trail.retraction_time"},
                                   {"trail.limit_speed_distance"}};
inline constexpr Row trail_profile[]{{"trail.remap_by"}, {kGenerateProfilesSlot}};
inline constexpr Row trail_continuity[]{{"trail.teleport_distance"}, {"trail.retract_at_rest"}};
inline constexpr Section trail[]{{"Trail", false, trail_rows}, {"Speed Response", true, trail_speed},
                                 {"Profile", false, trail_profile}, {"Continuity", true, trail_continuity}};

inline constexpr Row highlight[]{{"highlight.width", "highlight.inset"}, {"highlight.direction", "highlight.falloff"},
                                 {"highlight.smoothing"}};
inline constexpr Section edge_highlight[]{{"Highlight", false, highlight}};

inline constexpr Row maze_domain[]{{"maze.algorithm"}, {"maze.layout"}, {"maze.cutters"}, {"maze.cut_mode"},
                                   {"maze.width", "maze.height"}, {"maze.cell_size", "maze.seed"}};
inline constexpr Row maze_openings[]{{"maze.automatic_openings"}, {"maze.entrance_x", "maze.entrance_y"},
                                     {"maze.exit_x", "maze.exit_y"}};
inline constexpr Row maze_solution[]{{"maze.solution_smoothing"}, {"maze.border_stub_length"},
                                     {"maze.show_solution"}};
inline constexpr Row puzzle_outline[]{{"puzzle.outline"}, {"puzzle.outline_shape"}};
inline constexpr Row puzzle_layout[]{{"puzzle.layout"}, {"puzzle.cut_lines"}, {"puzzle.columns", "puzzle.rows"},
                                     {"puzzle.piece_count"}, {"puzzle.flow_strength"}, {"puzzle.jitter", "puzzle.seed"}};
inline constexpr Row puzzle_border[]{{"puzzle.inset_border"}, {"puzzle.border_width"}, {"puzzle.border_cuts"},
                                     {"puzzle.border_pieces"}};
inline constexpr Row puzzle_tabs[]{{"puzzle.tab_style"}, {"puzzle.tab_profile"}, {"puzzle.tab_size", "puzzle.tab_neck"},
                                   {"puzzle.tab_height", "puzzle.tab_position"}, {"puzzle.tab_variation"},
                                   {"puzzle.minimum_edge"}};
inline constexpr Row puzzle_output[]{{"puzzle.gap"}, {"puzzle.output"}};
inline constexpr Section puzzle[]{{"Outline", false, puzzle_outline}, {"Layout", false, puzzle_layout},
                                  {"Border", false, puzzle_border}, {"Tabs", false, puzzle_tabs},
                                  {"Output", false, puzzle_output}};
inline constexpr Section maze[]{{"Domain", false, maze_domain}, {"Entrance and Exit", false, maze_openings},
                                {"Solution and Cleanup", true, maze_solution}};

inline constexpr Row automata_simulation[]{{"automata.rule"}, {"automata.states", "automata.threshold"},
                                          {"automata.speed", "automata.start"}, {"automata.probability", "automata.bias"}};
inline constexpr Row automata_initial[]{{"automata.density", "automata.seed"}};
inline constexpr Row automata_neighborhood[]{{"automata.neighborhood"}, {"automata.boundary"},
                                            {"automata.radius", "automata.neighbors"}};
inline constexpr Section automata[]{{"Simulation", false, automata_simulation},
                                    {"Initial State", false, automata_initial},
                                    {"Neighbourhood", false, automata_neighborhood}};

inline constexpr Row repeat_loop[]{{"repeat.iterations"}, {"repeat.mode"}};
inline constexpr Row repeat_output[]{{"repeat.output"}, {"repeat.draw_order"}, {"generate.draw_order"}, {"generate.draw_order_seed"},
                                     {"repeat.include_source"}};
inline constexpr Section repeat[]{{"Repeat", false, repeat_loop}, {"Output", false, repeat_output}};

inline constexpr Row transform_rows[]{{"transform_modifier.position_x", "transform_modifier.position_y"},
                                      {"transform_modifier.rotation"}, {"transform_modifier.uniform_scale"},
                                      {"transform_modifier.scale_x", "transform_modifier.scale_y"}};
inline constexpr Row transform_pivot[]{{"transform_modifier.pivot_mode"},
                                       {"transform_modifier.pivot_x", "transform_modifier.pivot_y"}};
inline constexpr Section transform[]{{"Transform", false, transform_rows}, {"Pivot", false, transform_pivot}};
}  // namespace generate_inspector

inline constexpr std::array<GenerateInspectorLayout, 28> generate_inspector_layouts{{
    {core::GenerateModifierKind::path_offset, generate_inspector::path_offset},
    {core::GenerateModifierKind::path_outline, generate_inspector::path_outline},
    {core::GenerateModifierKind::sdf_blend, generate_inspector::sdf_blend},
    {core::GenerateModifierKind::extrude, generate_inspector::extrude},
    {core::GenerateModifierKind::grid_split, generate_inspector::grid_split},
    {core::GenerateModifierKind::resampler, generate_inspector::resampler},
    {core::GenerateModifierKind::rounding, generate_inspector::rounding},
    {core::GenerateModifierKind::vertex_bevel, generate_inspector::vertex_bevel},
    {core::GenerateModifierKind::bezier_handles, generate_inspector::bezier_handles},
    {core::GenerateModifierKind::trim, generate_inspector::trim},
    {core::GenerateModifierKind::overlap_trim, generate_inspector::overlap_trim},
    {core::GenerateModifierKind::cross_cut, generate_inspector::cross_cut},
    {core::GenerateModifierKind::extend_curve, generate_inspector::extend_curve},
    {core::GenerateModifierKind::symmetry, generate_inspector::symmetry},
    {core::GenerateModifierKind::bridge, generate_inspector::bridge},
    {core::GenerateModifierKind::close_gaps, generate_inspector::close_gaps},
    {core::GenerateModifierKind::flow_trails, generate_inspector::flow_trails},
    {core::GenerateModifierKind::connect_nearest, generate_inspector::connect_nearest},
    {core::GenerateModifierKind::packing, generate_inspector::packing},
    {core::GenerateModifierKind::halftone, generate_inspector::halftone},
    {core::GenerateModifierKind::image_trace, generate_inspector::image_trace},
    {core::GenerateModifierKind::trail, generate_inspector::trail},
    {core::GenerateModifierKind::edge_highlight, generate_inspector::edge_highlight},
    {core::GenerateModifierKind::maze, generate_inspector::maze},
    {core::GenerateModifierKind::puzzle, generate_inspector::puzzle},
    {core::GenerateModifierKind::automata, generate_inspector::automata},
    {core::GenerateModifierKind::repeat, generate_inspector::repeat},
    {core::GenerateModifierKind::transform, generate_inspector::transform}}};

inline const GenerateInspectorLayout* find_generate_inspector_layout(core::GenerateModifierKind kind) {
  const auto found = std::ranges::find(generate_inspector_layouts, kind, &GenerateInspectorLayout::kind);
  return found == generate_inspector_layouts.end() ? nullptr : &*found;
}
}  // namespace vecto::ui::windows
