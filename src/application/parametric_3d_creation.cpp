#include "vecto/core/creation_commands.hpp"

#include "vecto/core/parametric_3d.hpp"

namespace vecto::core {

ActionResult CreationCommands::create_primitive_3d(Parametric3DKind kind, CreationMode mode) {
  if (!parametric_3d_type(kind)) return {false, "Unknown parametric 3D shape"};
  const auto value = default_parametric_3d(kind);
  return create_node(NodeKind::parametric_3d, mode, ConstraintKind::hinge, nullptr,
      ForceKind::directional, false, nullptr, nullptr, nullptr, false, false,
      nullptr, nullptr, false, nullptr, nullptr, nullptr, false, nullptr, nullptr, &value);
}

}  // namespace vecto::core
