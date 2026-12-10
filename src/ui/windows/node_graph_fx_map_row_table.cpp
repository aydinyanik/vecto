#include "node_graph_fx_map_row_table.hpp"

#include "vecto/core/appearance.hpp"
#include "vecto/core/bevel.hpp"
#include "vecto/core/blend_mode.hpp"
#include "vecto/core/coordinate_space.hpp"
#include "vecto/core/corner_pin.hpp"
#include "vecto/core/curvature_fx.hpp"
#include "vecto/core/distance_fx.hpp"
#include "vecto/core/flood_fill_fx.hpp"
#include "vecto/core/lens_model.hpp"
#include "vecto/core/neighborhood_filter.hpp"
#include "vecto/core/normal_map.hpp"
#include "vecto/core/procedural_texture.hpp"
#include "vecto/core/projected_shadow_edge.hpp"
#include "vecto/core/raster_transform.hpp"
#include "vecto/core/spectral_refraction.hpp"
#include "vecto/core/st_map.hpp"
#include "vecto/core/surface_map.hpp"

#include <algorithm>
#include <array>
#include <span>
#include <string_view>
#include <vector>

namespace vecto::ui::windows {
namespace {
using T = core::EffectType;
using FxSetting = NodeGraphFxSetting;
using Shown = NodeGraphFxShown;
constexpr auto& kNone = kNodeGraphFxNone;

constexpr FxSetting when(FxSetting setting, Shown shown) {
  return node_graph_fx_when(setting, shown);
}

// Mode rows, as each FX's inspector shows them.
constexpr auto kProjectedShape = [](const core::EffectEntry& effect, std::string_view) {
  return !effect.projected_silhouette;
};
constexpr auto kSpectralRefraction = [](const core::EffectEntry& effect, std::string_view) {
  return effect.spectral_refraction.mode == core::SpectralInteraction::refraction;
};
constexpr auto kNeighborhoodCustom = [](const core::EffectEntry& effect, std::string_view) {
  return effect.neighborhood.normalize == core::NeighborhoodNormalize::custom;
};
constexpr auto kNeighborhoodWeighted = [](const core::EffectEntry& effect, std::string_view) {
  return effect.neighborhood.combine == core::NeighborhoodCombine::weighted_sum;
};
constexpr auto kTextureHeight = [](const core::EffectEntry& effect, std::string_view) {
  return effect.texture_blend.mode == core::TextureBlendMode::height;
};
constexpr auto kCurvatureHeight = [](const core::EffectEntry& effect, std::string_view) {
  return effect.curvature.input == core::CurvatureFxInput::height;
};
constexpr auto kFloodFillShown = [](const core::EffectEntry& effect, std::string_view field) {
  return core::flood_fill_parameter_applies(effect.flood_fill, field);
};
constexpr auto kCurvatureNormal = [](const core::EffectEntry& effect, std::string_view) {
  return effect.curvature.input == core::CurvatureFxInput::normal;
};
constexpr auto kTextureNormal = [](const core::EffectEntry& effect, std::string_view) {
  return effect.texture_blend.mode == core::TextureBlendMode::normal;
};
constexpr auto kTextureSoftness = [](const core::EffectEntry& effect, std::string_view) {
  return effect.texture_blend.mode == core::TextureBlendMode::height &&
      effect.texture_blend.operation == core::HeightBlendOperation::height;
};
constexpr auto kSurfaceRefraction = [](const core::EffectEntry& effect, std::string_view) {
  return effect.surface_map.mode == core::SurfaceMapMode::refraction;
};
constexpr auto kSurfaceReflection = [](const core::EffectEntry& effect, std::string_view) {
  return effect.surface_map.mode == core::SurfaceMapMode::reflection;
};
constexpr auto kSurfaceAssigned = [](const core::EffectEntry& effect, std::string_view) {
  return effect.surface_map.source == core::SurfaceMapSource::object;
};
constexpr bool bevel_outer(const core::BevelSettings& bevel) {
  return core::bevel_spans_outline(bevel.mode) && bevel.separate_outer;
}
constexpr auto kBevelSpansOutline = [](const core::EffectEntry& effect, std::string_view) {
  return core::bevel_spans_outline(effect.bevel.mode);
};
constexpr auto kBevelOuter = [](const core::EffectEntry& effect, std::string_view) {
  return bevel_outer(effect.bevel);
};
constexpr auto kBevelSteps = [](const core::EffectEntry& effect, std::string_view) {
  const auto& bevel = effect.bevel;
  return bevel.profile == core::BevelProfile::stepped ||
      (bevel_outer(bevel) && bevel.outer_profile == core::BevelProfile::stepped);
};
constexpr auto kBevelHasOuter = [](const core::EffectEntry& effect, std::string_view) {
  return core::bevel_has_outer(effect.bevel.mode);
};
constexpr auto kBevelMiter = [](const core::EffectEntry& effect, std::string_view) {
  return core::bevel_has_outer(effect.bevel.mode) && effect.bevel.corner == core::BevelCorner::miter;
};
constexpr auto kBevelFace = [](const core::EffectEntry& effect, std::string_view) {
  return effect.bevel.mode != core::BevelMode::outer;
};
constexpr auto kBevelSecond = [](const core::EffectEntry& effect, std::string_view) {
  return effect.bevel.second_light;
};
constexpr auto kBevelTexture = [](const core::EffectEntry& effect, std::string_view) {
  return effect.bevel.texture_enabled;
};
// Coordinate Space rows follow its property table's own visibility rule.
constexpr auto kCoordinateShown = [](const core::EffectEntry& effect, std::string_view field) {
  const auto properties = core::coordinate_properties();
  const auto property = std::ranges::find(properties, field, &core::CoordinateProperty::id);
  return property == properties.end() || core::coordinate_property_visible(*property, effect.coordinate_space);
};

// The inspectors' mode names where core has none in a public table.
constexpr std::array<std::string_view, 4> kProjectedEdges{"bottom", "top", "left", "right"};
constexpr std::array<std::string_view, 4> kProjectedEdgeLabels{"Bottom", "Top", "Left", "Right"};
constexpr std::array<std::string_view, 2> kSpectralModes{"refraction", "reflection"};
constexpr std::array<std::string_view, 2> kSpectralModeLabels{"Refraction", "Reflection"};
constexpr std::array<std::string_view, 4> kNeighborhoodSizeLabels{"3×3", "5×5", "7×7", "9×9"};
constexpr std::array<std::string_view, 9> kNeighborhoodCombineLabels{
    "Weighted Sum", "Average", "Minimum", "Maximum", "Median", "Range", "Difference", "Absolute Difference",
    "Product"};
constexpr std::array<std::string_view, 3> kNeighborhoodNormalizeLabels{"Auto", "None", "Custom"};
constexpr std::array<std::string_view, 9> kNormalSourceLabels{
    "Luma", "Alpha", "Red", "Green", "Blue", "Hue", "Saturation", "Lightness", "Value"};
constexpr std::array<std::string_view, 2> kNormalConventionLabels{"OpenGL (+Y)", "DirectX (-Y)"};
constexpr std::array<std::string_view, 4> kEdgeLabels{"Transparent", "Clamp", "Repeat", "Mirror"};
constexpr std::array<std::string_view, 2> kTextureModes{"height", "normal"};
constexpr std::array<std::string_view, 2> kTextureModeLabels{"Height", "Normal"};
constexpr std::array<std::string_view, 15> kTextureOperations{
    "height", "normal", "max", "min", "multiply", "divide", "add", "subtract", "power", "screen", "overlay",
    "soft_light", "hard_light", "difference", "exclusion"};
constexpr std::array<std::string_view, 15> kTextureOperationLabels{
    "Height Aware", "Normal / Mix", "Max", "Min", "Multiply", "Divide", "Add", "Subtract", "Power", "Screen",
    "Overlay", "Soft Light", "Hard Light", "Difference", "Exclusion"};
constexpr std::array<std::string_view, 2> kTextureConventionLabels{"OpenGL", "DirectX"};
constexpr std::array<std::string_view, 2> kSurfaceModeLabels{"Refraction", "Reflection"};
constexpr std::array<std::string_view, 2> kSurfaceSourceLabels{"Artwork Behind", "Image / Live Object"};
constexpr std::array<std::string_view, 5> kBevelModeLabels{
    "Inner Bevel", "Outer Bevel", "Emboss", "Pillow Emboss", "Stroke Emboss"};
constexpr std::array<std::string_view, 8> kBevelProfileLabels{
    "Round", "Chamfer", "Concave", "Knife Ridge", "Stepped", "Double Ridge", "Groove", "Custom"};
constexpr std::array<std::string_view, 3> kBevelTechniqueLabels{"Smooth", "Chisel Hard", "Chisel Soft"};
constexpr std::array<std::string_view, 3> kBevelCornerLabels{"Miter", "Bevel", "Round"};

template <class E>
constexpr std::span<const std::string_view> neighborhood_names() {
  return core::neighborhood_enum_names<E>;
}
template <class E>
constexpr std::span<const std::string_view> normal_names() {
  return core::normal_map_enum_names<E>;
}
template <class E>
constexpr std::span<const std::string_view> surface_names() {
  return core::surface_map_enum_names<E>;
}
template <class E>
constexpr std::span<const std::string_view> bevel_names() {
  return core::bevel_enum_names<E>;
}

// Shorthands for the per-kind number rows.
constexpr FxSetting projected(std::string_view field, std::string_view label, std::string_view section,
                              double scale = 1, std::string_view suffix = {}, double step = 1) {
  return {T::projected_shadow, field, label, section, kNone, kNone, scale, suffix, step};
}
constexpr FxSetting spectral(std::string_view field, std::string_view label, double step) {
  return {T::spectral_refraction, field, label, "Optics", kNone, kNone, 1, {}, step, 3};
}
constexpr FxSetting kernel(std::string_view field, std::string_view label, std::string_view section,
                           std::string_view suffix = {}, double step = .01) {
  return {T::neighborhood_filter, field, label, section, kNone, kNone, 1, suffix, step, 3};
}
constexpr FxSetting pin(std::string_view field, std::string_view label, std::string_view section,
                        double step = 1, int decimals = 2) {
  return {T::corner_pin, field, label, section, kNone, kNone, 1, {}, step, decimals};
}
constexpr FxSetting uv(std::string_view field, std::string_view label, double scale = 1,
                       std::string_view suffix = {}) {
  return {T::st_map, field, label, "UV Mapping", kNone, kNone, scale, suffix, 1, 1};
}
constexpr FxSetting texture(std::string_view field, std::string_view label) {
  return {T::texture_blend, field, label, "Texture Blend", kNone, kNone, 100, " %", 1, 1};
}
constexpr FxSetting surface(std::string_view field, std::string_view label, std::string_view section,
                            double step = 1) {
  return {T::surface_map, field, label, section, kNone, kNone, 1, {}, step, 3};
}
constexpr FxSetting bevel(std::string_view field, std::string_view label, std::string_view section,
                          double scale = 1, std::string_view suffix = {}, double step = 1) {
  return {T::bevel_emboss, field, label, section, kNone, kNone, scale, suffix, step};
}

// Card order follows each inspector; the first section is its page title. Spectral lights,
// the Neighborhood matrix, Corner Pin's coordinate mode (switching it converts the corners),
// object sources, and the response, profile and gloss curves stay in Attributes.
constexpr std::array kSettings{
    // Projected Shadow: the shared shadow rows keep their Drop Shadow form.
    FxSetting{T::projected_shadow, "shadow_color", "Color", "Shadow"},
    FxSetting{T::projected_shadow, "shadow_opacity", "Opacity", "Shadow", kNone, kNone, 100, " %"},
    FxSetting{T::projected_shadow, "shadow_x", "Offset X", "Shadow"},
    FxSetting{T::projected_shadow, "shadow_y", "Offset Y", "Shadow"},
    FxSetting{T::projected_shadow, "blur_radius", "Radius", "Shadow"},
    FxSetting{T::projected_shadow, "projected_silhouette", "Silhouette", "Shadow"},
    when({T::projected_shadow, "projected_edge", "Edge", "Shadow", kProjectedEdges, kProjectedEdgeLabels},
         kProjectedShape),
    projected("projected_length", "Shadow Reach", "Shadow"),
    projected("projected_rotation", "Rotation", "Shadow", 1, "°"),
    projected("projected_spread_angle", "Spread Angle", "Shadow", 1, "°", .1),
    projected("projected_separation", "Surface Distance", "Shadow"),
    projected("projected_light_x", "Light X", "Light and Anchor"),
    projected("projected_light_y", "Light Y", "Light and Anchor"),
    when(projected("projected_anchor_x", "Anchor X", "Light and Anchor", 100, " %"), kProjectedShape),
    when(projected("projected_anchor_y", "Anchor Y", "Light and Anchor", 100, " %"), kProjectedShape),
    projected("projected_fade", "Distance Fade", "Finish", 100, " %"),
    projected("projected_perspective", "Perspective", "Finish"),
    projected("projected_flip_x", "Flip X", "Advanced"),
    projected("projected_flip_y", "Flip Y", "Advanced"),

    // Spectral Refraction
    FxSetting{T::spectral_refraction, "spectral_refraction.mode", "Mode", "Optics", kSpectralModes,
              kSpectralModeLabels, 1, {}, 1, 3},
    when(spectral("spectral_refraction.ior", "IOR", .01), kSpectralRefraction),
    spectral("spectral_refraction.dispersion", "Dispersion", .01),
    spectral("spectral_refraction.distance", "Distance", 1),
    spectral("spectral_refraction.alpha_threshold", "Alpha Threshold", .01),

    // Neighborhood Filter
    FxSetting{T::neighborhood_filter, "neighborhood.size", "Size", "Kernel",
              neighborhood_names<core::NeighborhoodSize>(), kNeighborhoodSizeLabels, 1, {}, 1, 3},
    FxSetting{T::neighborhood_filter, "neighborhood.combine", "Combine", "Kernel",
              neighborhood_names<core::NeighborhoodCombine>(), kNeighborhoodCombineLabels, 1, {}, 1, 3},
    FxSetting{T::neighborhood_filter, "neighborhood.normalize", "Normalize", "Kernel",
              neighborhood_names<core::NeighborhoodNormalize>(), kNeighborhoodNormalizeLabels, 1, {}, 1, 3},
    when(kernel("neighborhood.divisor", "Divisor", "Kernel", {}, .1), kNeighborhoodCustom),
    when(kernel("neighborhood.offset", "Offset", "Kernel"), kNeighborhoodCustom),
    kernel("neighborhood.direction", "Direction", "Kernel", "°", 1),
    kernel("neighborhood.distance", "Distance", "Kernel", {}, .1),
    when(kernel("neighborhood.depth", "Depth", "Kernel", {}, .1), kNeighborhoodWeighted),
    kernel("neighborhood.strength", "Strength", "Result"),
    kernel("neighborhood.gain", "Result Gain", "Result"),
    kernel("neighborhood.result_offset", "Result Offset", "Result"),
    kernel("neighborhood.clamp", "Clamp Result", "Result", {}, 1),

    // Corner Pin
    FxSetting{T::corner_pin, "corner_pin.strength", "Strength", "Corners", kNone, kNone, 100, " %"},
    pin("corner_pin.top_left_x", "Top Left X", "Corners"),
    pin("corner_pin.top_left_y", "Top Left Y", "Corners"),
    pin("corner_pin.top_right_x", "Top Right X", "Corners"),
    pin("corner_pin.top_right_y", "Top Right Y", "Corners"),
    pin("corner_pin.bottom_right_x", "Bottom Right X", "Corners"),
    pin("corner_pin.bottom_right_y", "Bottom Right Y", "Corners"),
    pin("corner_pin.bottom_left_x", "Bottom Left X", "Corners"),
    pin("corner_pin.bottom_left_y", "Bottom Left Y", "Corners"),
    FxSetting{T::corner_pin, "corner_pin.lens_model", "Lens Model", "Lens", core::kLensModelIds,
              core::kLensModelLabels},
    pin("corner_pin.lens_k1", "Lens K1", "Lens", .001, 4),
    pin("corner_pin.lens_k2", "Lens K2", "Lens", .001, 4),
    pin("corner_pin.lens_k3", "Lens K3", "Lens", .001, 4),
    pin("corner_pin.lens_p1", "Lens P1", "Lens", .0001, 5),
    pin("corner_pin.lens_p2", "Lens P2", "Lens", .0001, 5),
    pin("corner_pin.lens_focal", "Lens Focal", "Lens"),
    pin("corner_pin.lens_center_x", "Lens Center X", "Lens"),
    pin("corner_pin.lens_center_y", "Lens Center Y", "Lens"),
    pin("corner_pin.lens_aspect", "Lens Aspect", "Lens", .01),
    pin("corner_pin.lens_skew", "Lens Skew", "Lens", .01),

    // Normal Map
    FxSetting{T::normal_map, "normal_map.source", "Source Channel", "Normals", normal_names<core::NormalMapSource>(),
              kNormalSourceLabels},
    FxSetting{T::normal_map, "normal_map.convention", "Normal Type", "Normals",
              normal_names<core::NormalMapConvention>(), kNormalConventionLabels},
    FxSetting{T::normal_map, "normal_map.strength", "Strength", "Normals", kNone, kNone, 1, {}, .1},
    FxSetting{T::normal_map, "normal_map.radius", "Radius", "Normals", kNone, kNone, 1, {}, .1},
    FxSetting{T::normal_map, "normal_map.normalize", "Normalize", "Normals"},

    // Distance
    FxSetting{T::distance, "distance.source", "Source Channel", "Edge", normal_names<core::NormalMapSource>(),
              kNormalSourceLabels},
    FxSetting{T::distance, "distance.threshold", "Threshold", "Edge", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::distance, "distance.side", "Side", "Ramp", core::distance_fx_enum_names<core::DistanceSide>,
              core::kDistanceSideLabels},
    FxSetting{T::distance, "distance.distance", "Distance", "Ramp", kNone, kNone, 1, {}, 1, 1},
    FxSetting{T::distance, "distance.bands", "Bands", "Ramp", kNone, kNone, 1, {}, 1, 0},

    // Curvature
    FxSetting{T::curvature, "curvature.input", "Input", "Surface", core::curvature_fx_enum_names<core::CurvatureFxInput>,
              core::kCurvatureFxInputLabels},
    when({T::curvature, "curvature.source", "Source Channel", "Surface", normal_names<core::NormalMapSource>(),
          kNormalSourceLabels}, kCurvatureHeight),
    when({T::curvature, "curvature.convention", "Normal Type", "Surface", normal_names<core::NormalMapConvention>(),
          kNormalConventionLabels}, kCurvatureNormal),
    when({T::curvature, "curvature.depth", "Depth", "Surface", kNone, kNone, 1, {}, .1, 2}, kCurvatureHeight),
    FxSetting{T::curvature, "curvature.radius", "Radius", "Surface", kNone, kNone, 1, {}, .1, 2},
    FxSetting{T::curvature, "curvature.output", "Output", "Result",
              core::curvature_fx_enum_names<core::CurvatureFxOutput>, core::kCurvatureFxOutputLabels},
    FxSetting{T::curvature, "curvature.intensity", "Intensity", "Result", kNone, kNone, 100, " %", 1, 1},

    // Ambient Occlusion
    FxSetting{T::ambient_occlusion, "ambient_occlusion.source", "Source Channel", "Height",
              normal_names<core::NormalMapSource>(), kNormalSourceLabels},
    FxSetting{T::ambient_occlusion, "ambient_occlusion.depth", "Depth", "Height", kNone, kNone, 1, {}, .1, 1},
    FxSetting{T::ambient_occlusion, "ambient_occlusion.distance", "Distance", "Occlusion", kNone, kNone, 1, {}, 1, 1},
    FxSetting{T::ambient_occlusion, "ambient_occlusion.directions", "Directions", "Occlusion", kNone, kNone, 1, {}, 1,
              0},
    FxSetting{T::ambient_occlusion, "ambient_occlusion.falloff", "Falloff", "Occlusion", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::ambient_occlusion, "ambient_occlusion.intensity", "Intensity", "Occlusion", kNone, kNone, 100, " %", 1,
              1},

    // Flood Fill
    FxSetting{T::flood_fill, "flood_fill.islands", "Islands", "Islands", core::flood_fill_enum_names<core::FloodFillIslands>,
              core::kFloodFillIslandsLabels},
    when({T::flood_fill, "flood_fill.source", "Source Channel", "Islands", normal_names<core::NormalMapSource>(),
          kNormalSourceLabels}, kFloodFillShown),
    when({T::flood_fill, "flood_fill.threshold", "Threshold", "Islands", kNone, kNone, 100, " %", 1, 1}, kFloodFillShown),
    when({T::flood_fill, "flood_fill.color_tolerance", "Color Tolerance", "Islands", kNone, kNone, 100, " %", 1, 1},
         kFloodFillShown),
    FxSetting{T::flood_fill, "flood_fill.minimum_area", "Minimum Area", "Islands", kNone, kNone, 1, {}, 1, 1},
    FxSetting{T::flood_fill, "flood_fill.output", "Output", "Output", core::flood_fill_enum_names<core::FloodFillOutput>,
              core::kFloodFillOutputLabels},
    when({T::flood_fill, "flood_fill.angle", "Angle", "Output", kNone, kNone, 1, "°", 1, 1}, kFloodFillShown),
    when({T::flood_fill, "flood_fill.angle_variation", "Angle Variation", "Output", kNone, kNone, 1, "°", 1, 1},
         kFloodFillShown),
    FxSetting{T::flood_fill, "flood_fill.seed", "Seed", "Output", kNone, kNone, 1, {}, 1, 0},

    // ST Map
    node_graph_fx_source(T::st_map, "st_map.source_object", "UV Source", "UV Mapping", &core::EffectProperties::st_map_source,
                         "Input image"),
    FxSetting{T::st_map, "st_map.u_channel", "U Channel", "UV Mapping", core::st_map_channel_names,
              core::st_map_channel_labels, 1, {}, 1, 1},
    FxSetting{T::st_map, "st_map.v_channel", "V Channel", "UV Mapping", core::st_map_channel_names,
              core::st_map_channel_labels, 1, {}, 1, 1},
    FxSetting{T::st_map, "st_map.edge", "Image Edges", "UV Mapping", core::raster_transform_edge_names, kEdgeLabels,
              1, {}, 1, 1},
    uv("st_map.flip_v", "Flip V"),
    uv("st_map.amount", "Amount", 100, " %"),
    uv("st_map.offset_x", "Offset U", 100, " %"),
    uv("st_map.offset_y", "Offset V", 100, " %"),
    uv("st_map.rotation", "Rotation"),
    uv("st_map.scale_x", "Scale U", 100, " %"),
    uv("st_map.scale_y", "Scale V", 100, " %"),
    uv("st_map.frame_width", "UV Frame Width"),
    uv("st_map.frame_height", "UV Frame Height"),

    // Texture Blend
    node_graph_fx_source(T::texture_blend, "texture_blend.source", "Detail Source", "Texture Blend",
                         &core::EffectProperties::texture_source, "None (bypassed)"),
    FxSetting{T::texture_blend, "texture_blend.mode", "Mode", "Texture Blend", kTextureModes, kTextureModeLabels, 1,
              {}, 1, 1},
    when({T::texture_blend, "texture_blend.operation", "Operation", "Texture Blend", kTextureOperations,
          kTextureOperationLabels, 1, {}, 1, 1},
         kTextureHeight),
    when({T::texture_blend, "texture_blend.convention", "Normal Format", "Texture Blend",
          normal_names<core::NormalMapConvention>(), kTextureConventionLabels, 1, {}, 1, 1},
         kTextureNormal),
    texture("texture_blend.amount", "Amount"),
    when(texture("texture_blend.height_offset", "Height Offset"), kTextureHeight),
    when(texture("texture_blend.softness", "Softness"), kTextureSoftness),
    when(texture("texture_blend.base_strength", "Base Strength"), kTextureNormal),
    when(texture("texture_blend.detail_strength", "Detail Strength"), kTextureNormal),

    // Surface Map
    FxSetting{T::surface_map, "surface_map.mode", "Mode", "Surface", surface_names<core::SurfaceMapMode>(),
              kSurfaceModeLabels, 1, {}, 1, 3},
    when({T::surface_map, "surface_map.convention", "Normal Type", "Surface",
          surface_names<core::NormalMapConvention>(), kNormalConventionLabels, 1, {}, 1, 3},
         kSurfaceReflection),
    FxSetting{T::surface_map, "surface_map.source", "Source", "Surface", surface_names<core::SurfaceMapSource>(),
              kSurfaceSourceLabels, 1, {}, 1, 3},
    when(node_graph_fx_source(T::surface_map, "surface_map.source_object", "Image / Object", "Surface",
                              &core::EffectProperties::surface_source, "None (bypassed)"), kSurfaceAssigned),
    FxSetting{T::surface_map, "surface_map.edge", "Image Edges", "Surface", core::raster_transform_edge_names,
              kEdgeLabels, 1, {}, 1, 3},
    when(surface("surface_map.ior", "IOR", "Surface", .01), kSurfaceRefraction),
    when(surface("surface_map.thickness", "Thickness", "Surface"), kSurfaceRefraction),
    when(surface("surface_map.height_strength", "Height Strength", "Surface", .1), kSurfaceRefraction),
    when(surface("surface_map.smoothing", "Smoothing", "Surface", .1), kSurfaceRefraction),
    when(surface("surface_map.dispersion", "Dispersion", "Surface", .01), kSurfaceRefraction),
    surface("surface_map.roughness", "Roughness", "Surface", .1),
    surface("surface_map.rotation", "Source Rotation", "Mapping"),
    surface("surface_map.scale", "Source Scale", "Mapping", .01),
    surface("surface_map.offset_x", "Source Offset X", "Mapping"),
    surface("surface_map.offset_y", "Source Offset Y", "Mapping"),
    surface("surface_map.flip_x", "Flip X", "Mapping"),
    surface("surface_map.flip_y", "Flip Y", "Mapping"),
    when(surface("surface_map.frame_width", "Frame Width", "Mapping"), kSurfaceAssigned),
    when(surface("surface_map.frame_height", "Frame Height", "Mapping"), kSurfaceAssigned),
    when(node_graph_fx_source(T::surface_map, "surface_map.reflection_object", "Reflection", "Reflection",
                              &core::EffectProperties::surface_reflection_source, "None"), kSurfaceRefraction),
    surface("surface_map.reflection_amount", "Amount", "Reflection", .01),
    when(surface("surface_map.reflection_rotation", "Rotation", "Reflection"), kSurfaceRefraction),
    when(surface("surface_map.reflection_scale", "Scale", "Reflection", .01), kSurfaceRefraction),
    when(surface("surface_map.reflection_offset_x", "Offset X", "Reflection"), kSurfaceRefraction),
    when(surface("surface_map.reflection_offset_y", "Offset Y", "Reflection"), kSurfaceRefraction),
    when(surface("surface_map.reflection_frame_width", "Frame Width", "Reflection"), kSurfaceRefraction),
    when(surface("surface_map.reflection_frame_height", "Frame Height", "Reflection"), kSurfaceRefraction),

    // Bevel / Emboss (the two blend mode rows are added at run time, below)
    FxSetting{T::bevel_emboss, "bevel.mode", "Mode", "Bevel", bevel_names<core::BevelMode>(), kBevelModeLabels},
    FxSetting{T::bevel_emboss, "bevel.profile", "Profile", "Bevel", bevel_names<core::BevelProfile>(),
              kBevelProfileLabels},
    bevel("bevel.width", "Width", "Bevel"),
    bevel("bevel.depth", "Depth", "Bevel"),
    bevel("bevel.recessed", "Recessed", "Bevel"),
    bevel("bevel.azimuth", "Light Angle", "Light"),
    bevel("bevel.elevation", "Elevation", "Light"),
    FxSetting{T::bevel_emboss, "bevel.technique", "Technique", "Profile Shaping",
              bevel_names<core::BevelTechnique>(), kBevelTechniqueLabels},
    bevel("bevel.soften", "Soften", "Profile Shaping"),
    bevel("bevel.profile_range", "Range", "Profile Shaping", 100, " %"),
    when(bevel("bevel.steps", "Steps", "Profile Shaping"), kBevelSteps),
    when(bevel("bevel.separate_outer", "Separate Outer", "Outer Edge"), kBevelSpansOutline),
    when(bevel("bevel.outer_width", "Outer Width", "Outer Edge"), kBevelOuter),
    when(bevel("bevel.outer_depth", "Outer Depth", "Outer Edge"), kBevelOuter),
    when({T::bevel_emboss, "bevel.outer_profile", "Outer Profile", "Outer Edge", bevel_names<core::BevelProfile>(),
          kBevelProfileLabels},
         kBevelOuter),
    when({T::bevel_emboss, "bevel.corner", "Outer Joins", "Corners", bevel_names<core::BevelCorner>(),
          kBevelCornerLabels},
         kBevelHasOuter),
    when(bevel("bevel.miter_limit", "Miter Limit", "Corners", 1, {}, .1), kBevelMiter),
    when(bevel("bevel.preserve_face", "Preserve Faces", "Corners"), kBevelFace),
};

// Bevel's Edge Lighting and Edge Texture rows; Highlight Blend and Shadow Blend go after
// their opacity rows at run time.
constexpr std::array kBevelLighting{
    bevel("bevel.gloss", "Gloss", "Edge Lighting"),
    bevel("bevel.use_gloss_profile", "Gloss Contour", "Edge Lighting"),
    bevel("bevel.highlight_color", "Highlight", "Edge Lighting"),
    bevel("bevel.highlight_opacity", "Highlight Opacity", "Edge Lighting", 100, " %"),
};
constexpr std::array kBevelShadow{
    bevel("bevel.shadow_color", "Shadow", "Edge Lighting"),
    bevel("bevel.shadow_opacity", "Shadow Opacity", "Edge Lighting", 100, " %"),
    bevel("bevel.shadow_strength", "Shadow Strength", "Edge Lighting", 1, {}, .1),
};
constexpr std::array kBevelSecondLight{
    bevel("bevel.second_light", "Second Light", "Edge Lighting"),
    when(bevel("bevel.second_azimuth", "Second Angle", "Edge Lighting"), kBevelSecond),
    when(bevel("bevel.second_elevation", "Second Elevation", "Edge Lighting"), kBevelSecond),
    when(bevel("bevel.second_color", "Second Color", "Edge Lighting"), kBevelSecond),
    when(bevel("bevel.second_intensity", "Second Intensity", "Edge Lighting", 100, " %"), kBevelSecond),
    bevel("bevel.texture_enabled", "Height Texture", "Edge Texture"),
    when(bevel("bevel.texture_amount", "Texture Depth", "Edge Texture", 100, " %"), kBevelTexture),
    when(bevel("bevel.texture_scale", "Texture Scale", "Edge Texture"), kBevelTexture),
    when(bevel("bevel.texture_seed", "Texture Seed", "Edge Texture"), kBevelTexture),
    when(bevel("bevel.texture_evolution", "Texture Evolution", "Edge Texture", 1, {}, .1), kBevelTexture),
};

// Coordinate Space's enum names by property; its labels come from the property table.
std::span<const std::string_view> coordinate_names(std::string_view id) {
  if (id == "coordinate_space.space") return core::coordinate_enum_names<core::CoordinateSpace>;
  if (id == "coordinate_space.artwork") return core::coordinate_enum_names<core::CoordinateArtwork>;
  if (id == "coordinate_space.sampling") return core::coordinate_enum_names<core::CoordinateSampling>;
  if (id == "coordinate_space.transition") return core::coordinate_enum_names<core::CoordinateTransition>;
  if (id == "coordinate_space.direction") return core::coordinate_enum_names<core::CoordinateDirection>;
  if (id == "coordinate_space.pattern") return core::coordinate_enum_names<core::CoordinatePattern>;
  if (id == "coordinate_space.content") return core::coordinate_enum_names<core::CoordinateContent>;
  return {};
}

std::string_view coordinate_section(core::CoordinateSection section) {
  switch (section) {
    case core::CoordinateSection::mapping: return "Mapping";
    case core::CoordinateSection::transition: return "Transition";
    case core::CoordinateSection::pieces: return "Pieces";
  }
  return "Mapping";
}

// The public blend modes (no Pass Through), as Bevel's blend buttons offer them.
std::vector<std::string_view> blend_mode_strings(std::string_view (*text)(core::BlendMode) noexcept) {
  std::vector<std::string_view> result;
  for (const auto mode : core::kBlendModes) result.push_back(text(mode));
  return result;
}
}  // namespace

std::span<const NodeGraphFxSetting> node_graph_fx_map_settings() {
  // Built on first use: Coordinate Space's rows and the blend mode lists come from run-time
  // core tables, never from another file's static initialization.
  static const auto blend_names = blend_mode_strings(core::blend_mode_name);
  static const auto blend_labels = blend_mode_strings(core::blend_mode_display_name);
  static const auto settings = [] {
    std::vector<NodeGraphFxSetting> result(kSettings.begin(), kSettings.end());
    const auto blend = [&](std::string_view field, std::string_view label) {
      result.push_back({T::bevel_emboss, field, label, "Edge Lighting", blend_names, blend_labels});
    };
    result.insert(result.end(), kBevelLighting.begin(), kBevelLighting.end());
    blend("bevel.highlight_blend", "Highlight Blend");
    result.insert(result.end(), kBevelShadow.begin(), kBevelShadow.end());
    blend("bevel.shadow_blend", "Shadow Blend");
    result.insert(result.end(), kBevelSecondLight.begin(), kBevelSecondLight.end());
    for (const auto& property : core::coordinate_properties()) {
      const bool percent = property.display_scale == 100;
      FxSetting setting{T::coordinate_space, property.id, property.label, coordinate_section(property.section)};
      setting.values = coordinate_names(property.id);
      if (!setting.values.empty()) setting.labels = property.choices;
      setting.scale = property.display_scale;
      setting.suffix = percent ? std::string_view{" %"} : std::string_view{};
      setting.step = property.step;
      setting.decimals = property.integral || property.boolean ? 0 : 2;
      setting.shown = kCoordinateShown;
      result.push_back(setting);
    }
    return result;
  }();
  return settings;
}
}  // namespace vecto::ui::windows
