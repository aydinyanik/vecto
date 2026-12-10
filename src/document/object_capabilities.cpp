#include "vecto/core/object_capabilities.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/group_intent.hpp"
#include "vecto/core/image_intent.hpp"

namespace vecto::core {
ObjectCapabilities object_capabilities(const Document& document, const Uuid& owner) {
  ObjectCapabilities result;
  result.physics_settings = document.physics.rigid_body(owner) || document.physics.rope(owner) ||
      document.physics.fluid(owner);
  if (const auto* group = document.find_group(owner)) {
    // A hierarchy container is not itself a geometry producer. These components
    // explicitly produce vector output; plain Nulls only composite their children.
    result.geometry_output = group->pattern.has_value() || group->live_paint.has_value() ||
        group->dimension.has_value();
    result.image_effects = result.geometry_output || plain_null(*group) || group->layout ||
        group->filter_layer || group->recording || group->perspective || group->editorial ||
        group->composition || group->alembic || group->alembic_proxy || group->drawing_sheet || group->bone;
    if (group->particles_3d)
      result.image_effects = group->particles_3d->role == Particle3DRole::system;
    return result;
  }
  // A 3D Spline draws no artwork of its own: it takes no geometry output and no image effects,
  // even while it keeps the stroke and fill of the Path it was converted from.
  if (document.splines_3d.find(owner)) return result;
  result.geometry_output = document.find_primitive(owner) || document.find_path(owner) ||
      document.find_text(owner) || document.find_bend(owner) || document.find_generate_modifier(owner) ||
      document.find_boolean(owner) || document.find_blend(owner) || document.find_instance(owner);
  result.image_effects = document.appearance.appearance_of(owner) ||
      document.find_generate_modifier(owner) || document.masks.find(owner);
  if (const auto* image = document.raster.find_image(owner); image && is_editorial_audio(*image))
    result.image_effects = false;
  return result;
}
} // namespace vecto::core
