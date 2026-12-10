#include "common_property_subset.hpp"
#include "vecto/core/authored_property.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/rope.hpp"
#include "vecto/core/spatial.hpp"

#include <algorithm>

namespace vecto::core {

bool partial_selection_property(std::string_view id) noexcept {
  return id.starts_with("gltf.") || id.starts_with("splat.") || id.starts_with("particles3d.") || id.starts_with("selection.") || id.starts_with("layer_3d.") || id.starts_with("layer_3d_export.") || id.starts_with("particle.") ||
      spatial_property(id) || bone_property(id) || id == kBoneLength || id.starts_with("recording.") || id.starts_with("video.") || id.starts_with("retime.") ||
      id.starts_with("output.") || id.starts_with("dimension.") || id.starts_with("primitive3d.") ||
      id == kRopeStretchiness || id.starts_with("fluid.") || id.starts_with("solid.") || id.starts_with("plane.") || id.starts_with("area_light.") || id.starts_with("null.") ||
      id.starts_with("text.") ||
      id.starts_with("bend.") ||
      id.starts_with("deformer.") ||
      id.starts_with("envelope.") ||
      id.starts_with("perspective.") ||
      id.starts_with("warp.") ||
      id.starts_with("noise.") ||
      id.starts_with("spline.") ||
      id.starts_with("curl.") ||
      id.starts_with("radial.") ||
      id.starts_with("boolean.") ||
      id.starts_with("blend.") ||
      id.starts_with("packing.") || id.starts_with("circle_packing.") || id.starts_with("puzzle.") || id.starts_with("halftone.") || id.starts_with("speed_lines.") || id.starts_with("point_generator.") || id.starts_with("point_cloud.") ||
      id.starts_with("automata.") || id.starts_with("image_trace.") || id.starts_with("generate.") || id.starts_with("growth.") || id.starts_with("loom.") ||
      id.starts_with("outline.") ||
      id.starts_with("extrude.") ||
      id.starts_with("grid.") ||
      id.starts_with("resampler.") ||
      id.starts_with("rounding.") ||
      id.starts_with("trim.") ||
      id.starts_with("extend.") ||
      id.starts_with("symmetry.") ||
      id.starts_with("subdivide.") ||
      id.starts_with("segmentize.") ||
      id.starts_with("interpolate.") ||
      id.starts_with("weld.") ||
      id.starts_with("bridge.") ||
      id.starts_with("close_gaps.") ||
      id.starts_with("triangulate.") ||
      id.starts_with("delaunay.") ||
      id.starts_with("flow.") ||
      id.starts_with("cloner.") ||
      id.starts_with("effector.") ||
      id.starts_with("field.") ||
      id.starts_with("scalar_noise.") ||
      id.starts_with("primitive.") ||
      id.starts_with("appearance.base.stroke") ||
      id == kNodeEnabled || id == kNodeClipChildren ||
      id == kNodeIgnoreClip || id == kNodeOpacity ||
      id == kNodeBlendMode ||
      id == kNodeDrawOrder;  // GAME-035: parts inside a defined character only
}

std::optional<PropertyValue> presented_property_value(const PropertyDefinition& definition,
                                                      const AnimationValue& value) {
  if (const auto* index = std::get_if<std::int64_t>(&value)) {
    if (definition.type == PropertyType::number) return static_cast<double>(*index);
    if (definition.type == PropertyType::visibility) return static_cast<Visibility>(*index);
    if (definition.options.empty()) return std::to_string(*index);
    const auto choice = std::ranges::find(definition.options, *index, &PropertyChoice::index);
    if (choice == definition.options.end()) return std::nullopt;
    return choice->value;
  }
  return std::visit([](const auto& v) -> std::optional<PropertyValue> {
    if constexpr (std::is_same_v<std::remove_cvref_t<decltype(v)>, std::int64_t>) return std::nullopt;
    else return v;
  }, value);
}

}  // namespace vecto::core
