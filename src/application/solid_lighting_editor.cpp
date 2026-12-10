// 3D lighting commands: Create Area Light and the selected layers' environment image
// (SolidCommands), and Convert 3D Rendering Space (ColorCommands).
#include "vecto/core/solid_commands.hpp"

#include "vecto/core/area_light_intent.hpp"
#include "vecto/core/layer_3d_intent.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/solid_color.hpp"

#include <string>
#include <utility>

namespace vecto::core {
namespace {
ActionResult failure(std::string message) { return {false, std::move(message)}; }
ActionResult success() { return {true, {}}; }
}  // namespace

ActionResult SolidCommands::create_area_light(CreationMode mode) {
  const AreaLightIntent light;
  return editor_.creation.create_node(NodeKind::group, mode, ConstraintKind::hinge, nullptr, ForceKind::directional,
                                      false, nullptr, nullptr, nullptr, false, false, nullptr, &light);
}

ActionResult SolidCommands::set_environment_image(std::optional<Uuid> image) {
  auto& document = editor_.session_.document;
  const auto owners = editor_.eligible_targets(kLayer3DEnvironment, editor_.session_.selection.ordered);
  if (owners.empty()) return failure("Select a 3D Layer to set its environment image");
  for (const auto& owner : owners)
    if (document.effective_lock(owner, LockScope::full_branch) || document.effective_lock(owner, LockScope::transform))
      return failure("The layer's 3D settings are locked");
  if (image) {
    const auto* source = document.raster.find_image(*image);
    if (!source || source->video) return failure("The environment image must be a still image of the document");
  }
  Document candidate = document;
  for (const auto& owner : owners) {
    auto settings = *candidate.layers_3d.find(owner);
    settings.environment_image = image;
    if (!candidate.layers_3d.set(settings)) return failure("Invalid layer environment image");
  }
  if (candidate == document) return success();
  return editor_.structural_action("Set Environment Image", [&] {
    editor_.session_.document = std::move(candidate);
    return true;
  });
}

ActionResult ColorCommands::convert_rendering_space(RenderingSpace space) {
  if (rendering_space_name(space).empty()) return failure("unsupported 3D rendering space");
  auto& document = editor_.session_.document;
  if (document.color.rendering_space() == space) return success();
  if (!rendering_colors_fit(document, space))
    return failure("A 3D material or light color, or one of its keys, lies outside " +
                   std::string(space == RenderingSpace::acescg ? "ACEScg" : "Linear Rec.2020") +
                   "; the rendering space was not converted");
  return editor_.structural_action("Convert 3D Rendering Space",
                                   [&] { return editor_.session_.document.color.convert_rendering_space(space); });
}

}  // namespace vecto::core
