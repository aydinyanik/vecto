#include "parametric_mesh.hpp"
#include "parametric_recipes.hpp"

#include <algorithm>
#include <stdexcept>

namespace vecto::solid {

Mesh make_parametric_mesh(const core::Parametric3DIntent& intent, bool textured) {
  if (!core::valid_parametric_3d(intent)) throw std::runtime_error("Invalid parametric 3D settings");
  const auto half = core::parametric_3d_half_extents(intent);
  parametric::Builder builder(std::max({half[0], half[1], half[2]}), textured);
  if (!parametric::build_revolution(builder, intent) && !parametric::build_curves(builder, intent) &&
      !parametric::build_solids(builder, intent))
    parametric::build_cluster(builder, intent);
  return builder.finish();
}

}  // namespace vecto::solid
