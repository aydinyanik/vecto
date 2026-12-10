#include "property_presentation.hpp"
#include "vecto/core/document.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <initializer_list>
#include <optional>
#include "vecto/core/fluid_intent.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/puzzle_properties.hpp"

namespace vecto::core {
namespace {

constexpr std::array<std::string_view, 40> kGeneratePrefixes{
    "automata.",
    "particle.", "image_trace.", "trail.", "fluid.", kKnifeOutlineCutEdges, kMorphProgress,
    "circle_packing.", "halftone.", "speed_lines.", "growth.", "loom.", "packing.", "generate.", "outline.",
    "highlight.", "extrude.", "maze.", "grid.", "resampler.", "rounding.", "trim.", "cross_cut.",
    "extend.", "symmetry.", "subdivide.", "segmentize.", "weld.", "bridge.", "close_gaps.",
    "triangulate.", "delaunay.", "flow.", "connect.", "vertex_bevel.", "repeat.", "transform_modifier.",
    "interpolate.", "bezier_handles.", "puzzle."};

bool interpolation_mode_property(std::string_view id) noexcept {
  return id == kInterpolateMode || id == kResampleInterpolation || id == kSubdivideInterpolation ||
      id == kSegmentizeInterpolation;
}

// Interpolation Tension and Strength are percentages.
bool interpolation_percent_property(std::string_view id) noexcept {
  return id == kInterpolateTension || id == kInterpolateStrength || id == kResampleTension ||
      id == kSubdivideTension || id == kSegmentizeTension;
}

struct Number final {
  double minimum{-1.0e9};
  double maximum{1.0e9};
  int decimals{4};
  bool integral{};
};

Number generate_number(std::string_view id) {
  for (const auto& spec : kAutomataNumbers)
    if (spec.id == id) return {spec.minimum, spec.maximum, spec.discrete ? 0 : 3, spec.discrete};
  if (id == kOverlapTrimGap) return {0.0, 1.0e9, 4, false};
  if (id == "repeat.iterations") return {1., double(kMaximumRepeatIterations), 0, true};
#define VECTO_TRANSFORM_MODIFIER_NUMBER(M, L, LOW, HIGH, D) \
  if (id == "transform_modifier." #M) return {LOW, HIGH, 4, false};
  VECTO_TRANSFORM_MODIFIER_NUMBERS(VECTO_TRANSFORM_MODIFIER_NUMBER)
#undef VECTO_TRANSFORM_MODIFIER_NUMBER
  if (id == "fluid.data_detail") return {1., 4., 0, true}; // Data Gradient texels per cell
  if (id == "fluid.data_smoothing") return {0., 4., 0, true}; // whole cells
#define VECTO_FLUID_NUMBER(M, L, LOW, HIGH, D) if (id == "fluid." #M) return {LOW, HIGH, 3, false};
#include "vecto/core/fluid_numbers.inc"
#undef VECTO_FLUID_NUMBER
#define VECTO_TRAIL_NUMBER(M, L, LOW, HIGH, D) if (id == "trail." #M) return {LOW, HIGH, 3, false};
#include "vecto/core/trail_numbers.inc"
#undef VECTO_TRAIL_NUMBER
#define VECTO_MAZE_NUMBER(M, L, LOW, HIGH, D, I) if (id == "maze." #M) return {LOW, HIGH, I ? 0 : 3, I};
#include "vecto/core/maze_numbers.inc"
#undef VECTO_MAZE_NUMBER
#define VECTO_PUZZLE_NUMBER(M, L, LOW, HIGH, I) if (id == "puzzle." #M) return {LOW, HIGH, I ? 0 : 3, I};
  VECTO_PUZZLE_NUMBERS(VECTO_PUZZLE_NUMBER)
#undef VECTO_PUZZLE_NUMBER
#define VECTO_CIRCLE_NUMBER(M, L, LOW, HIGH, D, I) if (id == "circle_packing." #M) return {LOW, HIGH, I ? 0 : 3, I};
#include "vecto/core/circle_packing_numbers.inc"
#undef VECTO_CIRCLE_NUMBER
#define VECTO_HIGHLIGHT_NUMBER(M, L, LOW, HIGH, D) if (id == "highlight." #M) return {LOW, HIGH, 3, false};
#include "vecto/core/edge_highlight_properties.inc"
#undef VECTO_HIGHLIGHT_NUMBER
#define VECTO_HALFTONE_NUMBER(M, L, LOW, HIGH, D, I) if (id == "halftone." #M) return {LOW, HIGH, I ? 0 : 3, I};
#include "vecto/core/halftone_properties.inc"
#undef VECTO_HALFTONE_NUMBER
  if (id == "speed_lines.frame_width" || id == "speed_lines.frame_height") return {1, kSpeedLinesMaximumFrame, 2, false};
  if (const auto* p = find_speed_lines_property(id)) return {p->minimum, p->maximum, 2, false};
  if (const auto* p = find_speed_lines_integer(id)) return {double(p->minimum), double(p->maximum), 0, true};
#define VECTO_TRACE_NUMBER(M, L, LOW, HIGH, D, I) if (id == "image_trace." #M) return {LOW, HIGH, I ? 0 : 3, I};
#include "vecto/core/image_trace_properties.inc"
#undef VECTO_TRACE_NUMBER
  if (id == kCrossCutGapSize) return {0, 1e6, 3, false};
  if (id == kVertexBevelRadius) return {0, 1e6, 3, false};
  if (id == kVertexBevelMinimumAngle || id == kVertexBevelMaximumAngle) return {0, 180, 2, false};
  if (id == kVertexBevelPatchBias) return {-1, 1, 3, false};
  if (id == kBezierHandlesAnchorSize || id == kBezierHandlesHandleSize) return {0, kBezierHandlesMaximumSize, 2, false};
  if (id == kBezierHandlesTangentLength) return {0, kBezierHandlesMaximumLength, 1, false};
  if (id == kBezierHandlesRotation) return {-1e6, 1e6, 2, false};
  if (id == kMorphProgress) return {0, 1, 2, false};
  if (id == kGridDepth) return {0, kMaximumGridDepth, 0, true};
  if (id == kGridMinCellSize) return {1, 1e9, 3, false};
  if (id == kGridDetail || id == kGridSplitBias || id == kGridSplitProgress) return {0, 1, 3, false};
#define VECTO_GROWTH_NUMBER(M, L, S, LOW, HIGH, D, I, F, K) if (id == "growth." #M) return {LOW, HIGH, I ? 0 : 3, I};
#define VECTO_GROWTH_BOOL(M, L, S, D, K)
#include "vecto/core/growth_properties.inc"
#undef VECTO_GROWTH_NUMBER
#undef VECTO_GROWTH_BOOL
#define VECTO_TRIM_PROPERTY(ID, MEMBER, LABEL, LOW, HIGH, DEFAULT, INTEGER) \
  if (id == "trim." ID) return {LOW, HIGH, INTEGER ? 0 : 3, INTEGER};
#include "vecto/core/trim_properties.inc"
#undef VECTO_TRIM_PROPERTY
#define VECTO_PARTICLE_NUMBER(M, L, LOW, HIGH, D, I) if (id == "particle." #M) return {LOW, HIGH, I ? 0 : 4, I};
#include "vecto/core/particle_numbers.inc"
#undef VECTO_PARTICLE_NUMBER
#define VECTO_PACK_NUMBER(ID, MEMBER, LABEL, LOW, HIGH, DEFAULT, INTEGER) \
  if (id == "packing." ID) return {LOW, HIGH, INTEGER ? 0 : 3, INTEGER};
#include "vecto/core/packing_properties.inc"
#undef VECTO_PACK_NUMBER
  Number result;
  if (id == kExtendFramesBack || id == kExtendFramesForward)
    return {0.0, kMaximumExtendStabilizationFrames, 0, true};
  if (id == kGridSeed || id == kFlowSeed) return {0.0, 4294967295.0, 0, true};
  if (id == kGenerateDrawOrderSeed) return {0.0, double(kGeneratedDrawOrderSeedMaximum), 0, true};
  if (id == kGridColumns || id == kGridRows || id == kSymmetryAxes || id == kSubdivideDivisions ||
      id == kTriangulateTargetCount || id == kFlowCopies || id == kFlowWarpDetail ||
      id == kConnectLinks)
    return {id == kSubdivideDivisions ? 2.0 : 1.0,
            id == kSymmetryAxes ? 16.0 : id == kFlowWarpDetail ? 32.0
                : id == kConnectLinks ? kMaximumConnectNearestLinks : 256.0,
            0, true};
  if (id == kGenerateStrength || interpolation_percent_property(id)) {
    result.minimum = 0.0; result.maximum = 100.0; result.decimals = 2;
  } else if (id == kGridRandomScaleBias || id == kBridgeCurvature) {
    result.minimum = -1.0; result.maximum = 1.0;
  } else if (id == kTrimStart || id == kTrimEnd || id == kFlowProfileStart ||
             id == kFlowProfileMiddle || id == kFlowProfileEnd) {
    result.minimum = 0.0; result.maximum = 1.0;
  } else if (id == kDelaunayDensity) {
    result.minimum = 0.01; result.maximum = 1.0;
  } else if (id == kOutlineWidth || id == kGridRandomScale || id == kRoundingRadius ||
             id == kExtendDistance || id == kFlowStrength) {
    result.minimum = 0.0;
  } else if (id == kExtrudeFocalLength || id == kGridWidth || id == kGridHeight ||
             id == kResampleTolerance || id == kResampleSpacing || id == kSegmentizeLength ||
             id == kWeldDistance || id == kBridgeMaximumDistance || id == kCloseGapsDistance ||
             id == kConnectMaximumDistance) {
    result.minimum = id == kConnectMaximumDistance ? 1.0 : 0.0001;
    if (id == kConnectMaximumDistance) result.maximum = kMaximumConnectNearestDistance;
  }
  return result;
}

std::vector<std::string> generate_choices(std::string_view id) {
  using List = std::vector<std::string>;
#define VECTO_PARTICLE_CHOICE(M, L, T, D, ...) \
  if (id == "particle." #M) return {kParticle_##M.begin(), kParticle_##M.end()};
#include "vecto/core/particle_choices.inc"
#undef VECTO_PARTICLE_CHOICE
  if (id == "fluid.display") return List{"surface", "particles", "both"};
  if (id == "trail.trace") return List{"pivot", "points"};
  if (id == "trail.length_mode") return List{"time", "speed", "distance"};
  if (id == "trail.remap_by") return List{"distance", "age"};
  if (id == "image_trace.mode") return List{"color", "monochrome"};
  if (id == "maze.algorithm") return List{"recursive-backtracker", "aldous-broder", "kruskal", "prim", "wilson"};
  if (id == "maze.layout") return List{"square-grid", "input-cells"};
  if (id == "maze.cut_mode") return List{"subtract", "keep-inside"};
  if (id == "repeat.mode") return List{kRepeatModes.begin(), kRepeatModes.end()};
  if (id == "repeat.output") return List{kRepeatOutputs.begin(), kRepeatOutputs.end()};
  if (id == "repeat.draw_order") return List{kRepeatDrawOrders.begin(), kRepeatDrawOrders.end()};
  if (id == kGenerateDrawOrder) return List{kGeneratedDrawOrders.begin(), kGeneratedDrawOrders.end()};
  if (id == "transform_modifier.pivot_mode")
    return List{kTransformModifierPivots.begin(), kTransformModifierPivots.end()};
#define VECTO_PUZZLE_CHOICE(M, L, N) if (id == "puzzle." #M) return List{N.begin(), N.end()};
  VECTO_PUZZLE_CHOICES(VECTO_PUZZLE_CHOICE)
#undef VECTO_PUZZLE_CHOICE
  if (id.starts_with("circle_packing.")) {
    List names;
    const CirclePackingIntent defaults;
    visit_circle_packing_choice(defaults, id, [&](auto, const auto& values) {
      for (const auto value : values) names.emplace_back(value);
    });
    return names;
  }
  if (id == kFlowAlignment) return List{"inside", "center", "outside"};
  if (id == kVertexBevelStyle) return List{"chamfer", "rounded"};
  if (id == kBezierHandlesAnchorShape || id == kBezierHandlesHandleShape)
    return List{kMarkerShapeNames.begin(), kMarkerShapeNames.end()};
  if (id == "halftone.shape") return List(kHalftoneShapes.begin(), kHalftoneShapes.end());
  if (id == "halftone.order")
    return List(halftone_mark_names<HalftoneGlyphOrder>.begin(), halftone_mark_names<HalftoneGlyphOrder>.end());
  if (id == "halftone.fit")
    return List(halftone_mark_names<HalftoneGlyphFit>.begin(), halftone_mark_names<HalftoneGlyphFit>.end());
  if (id == "speed_lines.layout") return List(speed_lines_layout_names.begin(), speed_lines_layout_names.end());
  if (id == "speed_lines.style") return List(speed_lines_style_names.begin(), speed_lines_style_names.end());
  if (id == "speed_lines.grow_from") return List(speed_lines_grow_from_names.begin(), speed_lines_grow_from_names.end());
  if (id == "halftone.channel") return List{"luminosity", "hue", "saturation", "red", "green", "blue", "alpha"};
  if (id == kLoomConnection) return List{"point-ids", "pivots", "nearest-edges"};
  if (id == kLoomSpline) return List{kBlendSplineNames.begin(), kBlendSplineNames.end()};
  if (id == kGeometryOutput) return List{"curves", "points-only"};
  if (id == kGenerateKind)
    return List{"path-offset", "path-outline", "edge-highlight", "sdf-blend", "extrude", "grid-split",
                "resampler", "rounding", "vertex-bevel", "trim", "overlap-trim", "cross-cut", "extend-curve", "symmetry", "subdivide",
                "segmentize", "interpolate", "weld", "bridge", "close-gaps", "triangulate", "delaunay", "flow-trails",
                "convex-hull", "connect-nearest"};
  if (id == kGenerateLineJoin) return List{"miter", "round", "bevel"};
  if (id == kOutlineMode) return List{"band", "contour"};
  if (id == kOutlineAlignment) return List{"inside", "center", "outside"};
  if (id == kExtrudeProjection) return List{"parallel", "perspective"};
  if (id == kGridPattern) return List{"uniform", "nested"};
  if (id == kGridOutput) return List{"clipped", "whole-cells"};
  if (id == kGridFit) return List{"fully-inside", "center-inside", "bounding-box"};
  if (id == kResampleMode) return List{"adaptive", "uniform", "smooth-uniform"};
  if (interpolation_mode_property(id)) return {kCurveInterpolationNames.begin(), kCurveInterpolationNames.end()};
  if (id == kTrimDistribution) return List{"simultaneous", "sequential"};
  if (id == "trim.units") return List{"percentage", "distance"};
  if (id == kExtendMode) return List{"natural", "linear", "soft", "reflective", "arc"};
  if (id == kSymmetryPattern) return List{"repeat", "alternating"};
  return {};
}

std::string title_words(std::string text) {
  std::ranges::replace(text, '_', ' ');
  for (std::size_t index = 0; index < text.size(); ++index)
    if (index == 0 || text[index - 1] == ' ')
      text[index] = static_cast<char>(std::toupper(static_cast<unsigned char>(text[index])));
  return text;
}

std::string particle_label(const std::string& value) {
  if (value == "2d") return "2D";
  if (value == "3d") return "3D";
  if (value == "random") return "Seeded Random";
  if (value == "weighted") return "Weighted Random";
  if (value == "camera") return "Camera Facing";
  if (value == "velocity") return "Velocity Aligned";
  return title_words(value);
}

std::string maze_label(const std::string& value) {
  if (value == "recursive-backtracker") return "Recursive Backtracker (Random DFS)";
  if (value == "aldous-broder") return "Aldous–Broder";
  if (value == "square-grid") return "Square Grid";
  if (value == "input-cells") return "Input Cells";
  if (value == "keep-inside") return "Keep Inside";
  auto label = value;
  if (!label.empty()) label[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(label[0])));
  return label;
}

std::string circle_label(const std::string& value) {
  constexpr std::pair<std::string_view, std::string_view> labels[]{
      {"packing", "Circle Packing"}, {"nested-apollonian", "Nested Apollonian"},
      {"dense", "Dense (Repack)"}, {"stable", "Stable (Animate Size)"},
      {"uniform", "Uniform"}, {"mixed", "Mixed"}, {"iterate", "Iterate"}, {"random", "Random"},
      {"size-bands", "Size Bands"}, {"diameter", "Match Diameter"}, {"contain", "Contain in Circle"},
      {"unchanged", "Keep Source Rotation"}, {"boundary-tangent", "Follow Boundary"},
      {"large-first", "Large → Small"}, {"center-out", "Center → Edge"},
      {"edge-in", "Edge → Center"}, {"left-right", "Left → Right"}};
  for (const auto& [key, label] : labels) if (value == key) return std::string(label);
  return value;
}

std::string choice_label(std::string_view id, const std::string& value) {
  if (id == kGeometryOutput) return value == "curves" ? "Output Curves" : "Output Points Only";
  if (id == kGenerateDrawOrder)
    if (const auto order = parse_generated_draw_order(value))
      return std::string(kGeneratedDrawOrderLabels[static_cast<std::size_t>(*order)]);
  if (id.starts_with("particle.")) return particle_label(value);
  if (id.starts_with("maze.")) return maze_label(value);
  if (id == kBezierHandlesAnchorShape || id == kBezierHandlesHandleShape) return title_words(value);
  if (id.starts_with("repeat.")) {
    constexpr std::pair<std::string_view, std::string_view> labels[]{
        {"from-source", "From Source"}, {"accumulate", "Accumulate"}, {"all", "All Iterations"},
        {"last", "Last Only"}, {"last-behind", "Last Behind"}, {"last-on-top", "Last on Top"}};
    for (const auto& [key, label] : labels) if (value == key) return std::string(label);
  }
  if (id == kLoomConnection)
    return value == "point-ids" ? "Point IDs" : value == "pivots" ? "Pivots" : "Nearest Edges";
  if (interpolation_mode_property(id))
    if (const auto mode = parse_curve_interpolation(value))
      return std::string(kCurveInterpolationLabels[static_cast<std::size_t>(*mode)]);
  if (id == kLoomSpline)
    if (const auto spline = parse_blend_spline(value))
      return std::string(kBlendSplineLabels[static_cast<std::size_t>(*spline)]);
  if (id == kFlowAlignment)
    return value == "center" ? "Centered" : value == "inside" ? "Inside" : "Outside";
  if (id.starts_with("circle_packing.")) return circle_label(value);
  if (id.starts_with("puzzle.")) {
    // Saved names are kebab-case ("bounding-box", "cut-lines"); labels are title case.
    auto label = value;
    std::ranges::replace(label, '-', '_');
    return title_words(std::move(label));
  }
  if (id == "speed_lines.layout" || id == "speed_lines.style" || id == "speed_lines.grow_from") {
    const auto& names = id == "speed_lines.layout" ? speed_lines_layout_names
        : id == "speed_lines.style" ? speed_lines_style_names : speed_lines_grow_from_names;
    const auto& labels = id == "speed_lines.layout" ? speed_lines_layout_labels
        : id == "speed_lines.style" ? speed_lines_style_labels : speed_lines_grow_from_labels;
    for (std::size_t i = 0; i < names.size(); ++i) if (names[i] == value) return std::string(labels[i]);
  }
  if (id == "halftone.shape")
    if (const auto shape = halftone_choice<HalftoneShape>(value, kHalftoneShapes))
      return std::string(kHalftoneShapeLabels[static_cast<std::size_t>(*shape)]);
  if (id == "halftone.order")
    if (const auto order = parse_halftone_mark<HalftoneGlyphOrder>(value))
      return std::string(halftone_mark_labels<HalftoneGlyphOrder>[static_cast<std::size_t>(*order)]);
  if (id == "halftone.fit")
    if (const auto fit = parse_halftone_mark<HalftoneGlyphFit>(value))
      return std::string(halftone_mark_labels<HalftoneGlyphFit>[static_cast<std::size_t>(*fit)]);
  if (id == kGridPattern) return value == "nested" ? "Nested" : "Uniform";
  if (id == kGridOutput) return value == "whole-cells" ? "Whole Cells" : "Clipped";
  if (id == kGridFit)
    return value == "fully-inside" ? "Fully Inside" : value == "center-inside" ? "Center Inside" : "Bounding Box";
  return value == "smooth-uniform" ? "Smooth Uniform" : value;
}

}  // namespace

std::span<const std::string_view> generate_inspector_prefixes() noexcept { return kGeneratePrefixes; }

bool generate_inspector_property(std::string_view id) noexcept {
  return std::ranges::any_of(kGeneratePrefixes, [&](std::string_view prefix) { return id.starts_with(prefix); });
}

void present_generate_properties(std::vector<PropertyDefinition>& definitions) {
  for (auto& definition : definitions) {
    const auto id = definition.id;
    if (id == "automata.rule" || id == "automata.neighborhood" || id == "automata.boundary") {
      definition.type = PropertyType::string;
      const std::span<const std::string_view> choices = id == "automata.rule" ? kAutomataRules
          : id == "automata.neighborhood" ? std::span<const std::string_view>{kAutomataNeighborhoods}
          : std::span<const std::string_view>{kAutomataBoundaries};
      definition.options.clear();
      for (const auto choice : choices)
        definition.options.push_back({static_cast<std::int64_t>(definition.options.size()), std::string(choice), std::string(choice)});
      continue;
    }
    if (!generate_inspector_property(id) && id != kGeometryOutput) continue;
    if (definition.type == PropertyType::number) {
      const auto number = generate_number(id);
      definition.minimum = number.minimum;
      definition.maximum = number.maximum;
      definition.decimals = number.decimals;
      const bool cleanup_tolerance = id == "growth.fuse_distance" || id == "growth.simplify_error";
      definition.step = cleanup_tolerance ? 0.01 : number.integral ? 1.0 : number.maximum <= 1.0 ? 0.01 : 1.0;
      if (id == "automata.density" || id == "automata.probability" || id == "automata.bias") {
        definition.display_scale = 100.0; definition.unit = "%";
      }
      if (id == "automata.speed") definition.unit = "steps/s";
      if (id == "automata.start") definition.unit = "s";
      if (id == kMorphProgress) definition.display_scale = 100.0;
      if (id == "halftone.cycle") {
        definition.display_scale = 100.0;
        definition.unit = "%";
      }
      if (id == "halftone.cycle_rate") definition.unit = "/s";
      if (id == kMorphProgress || id == "halftone.row_offset" || interpolation_percent_property(id))
        definition.unit = "%";
      // Transform modifier scales display as percent and rotation in degrees, as on the Transform FX.
      if (id == "transform_modifier.scale_x" || id == "transform_modifier.scale_y") {
        definition.display_scale = 100.0;
        definition.step = 0.01;
        definition.unit = "%";
      }
      if (id == "transform_modifier.rotation" || id == kBezierHandlesRotation) definition.unit = "\xC2\xB0";
      if (id == kBezierHandlesTangentLength) definition.unit = "%";
      // Puzzle fractions (Jitter, Flow Strength, tab proportions) read as percentages.
      if (id.starts_with("puzzle.") && !number.integral && number.maximum <= 3.0) {
        definition.display_scale = 100.0;
        definition.step = 0.01;
        definition.unit = "%";
      }
      if (const auto* p = find_speed_lines_property(id)) {
        // Percent and degree displays share the FX scrub increments.
        definition.display_scale = p->display_scale;
        definition.step = 1.0 / p->display_scale;
        if (p->suffix == " %") definition.unit = "%";
        else if (p->suffix == "\xC2\xB0") definition.unit = "\xC2\xB0";
        else if (p->suffix == " px/s") definition.unit = "px/s";
        if (id == "speed_lines.taper_curve") definition.step = 0.05;
      }
    } else if (definition.type == PropertyType::string) {
      definition.options.clear();
      for (auto& value : generate_choices(id)) {
        auto label = choice_label(id, value);
        definition.options.push_back({static_cast<std::int64_t>(definition.options.size()),
                                      std::move(value), std::move(label)});
      }
    }
  }
}

}  // namespace vecto::core
