#include "vecto/core/editor_core.hpp"
#include "vecto/core/solid_commands.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/plane_intent.hpp"
#include "vecto/core/solid_color.hpp"
#include "vecto/core/solid_intent.hpp"
#include "vecto/core/solid_scene.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "layer_3d_authoring.hpp"

#include <optional>
#include <string>

namespace vecto::core {
namespace {

std::string solid_eligibility(const Document& document, const FrameSnapshot& frame,
                               const Uuid& id, SolidSourceCache& cache, std::optional<Color>* color = nullptr) {
  if (document.layers_3d.find(id)) return "3D Layers cannot be made 3D";
  if (document.planes.plane(id)) return "Shadow catchers cannot be made 3D";
  if (camera_of(document, id)) return "Cameras cannot be made 3D";
  if (document.area_lights.area_light(id)) return "Lights cannot be made 3D";
  if (document.raster.find_image(id)) return "Images cannot be made 3D";
  if (document.raster.find_paint_layer(id)) return "Paint layers cannot be made 3D";
  if (const auto* generator = document.find_generate_modifier(id);
      generator && generator->kind == GenerateModifierKind::particle_system)
    return "Particle output cannot be made 3D yet";
  const auto& sampled = frame.sampled ? *frame.sampled : document;
  const auto output = evaluated_solid_output(sampled, frame.scene, id, cache);
  if (output.color) {
    if (color) *color = output.color;
    return {};
  }
  if (output.particles) return "Particle output cannot be made 3D yet";
  return "No visible filled area to make 3D; open, stroke-only or empty output needs a nonempty Fill";
}

bool locked(const Document& document, const Uuid& id) {
  return document.effective_lock(id, LockScope::full_branch) || document.effective_lock(id, LockScope::transform);
}

}  // namespace

std::string SolidCommands::eligibility(const Uuid& owner) const {
  return solid_eligibility(editor_.session_.document, editor_.evaluation_.frame(), owner, sources_);
}

bool SolidCommands::can_make_3d() const {
  const auto& document = editor_.session_.document;
  for (const auto& id : editor_.session_.selection.ordered)
    if (!locked(document, id) && !document.solids.solid(id) && eligibility(id).empty()) return true;
  return false;
}

bool SolidCommands::can_remove_3d() const {
  const auto& document = editor_.session_.document;
  for (const auto& id : editor_.session_.selection.ordered)
    if (!locked(document, id) && document.solids.solid(id)) {
      const auto* primitive = document.find_primitive(id);
      if (!primitive || primitive->kind != PrimitiveKind::parametric_3d) return true;
    }
  return false;
}

ActionResult SolidCommands::make_3d() {
  const auto& selection = editor_.session_.selection.ordered;
  Document candidate = editor_.session_.document;
  std::size_t eligible{};
  std::vector<Uuid> eligible_owners;
  std::string reason;
  for (const auto& owner : selection) {
    if (locked(candidate, owner)) { reason = "Locked objects cannot be made 3D"; continue; }
    if (candidate.solids.solid(owner)) { ++eligible; eligible_owners.push_back(owner); continue; }
    std::optional<Color> color;
    if (auto problem = solid_eligibility(editor_.session_.document, editor_.evaluation_.frame(),
                                        owner, sources_, &color); !problem.empty()) {
      reason = std::move(problem); continue;
    }
    SolidIntent solid;
    solid.owner = owner;
    if (color && valid_color(*color)) {
      // The seed is authored once; a fill outside the 3D rendering space is refused, not clipped.
      if (!valid_solid_color(*color, candidate.color.rendering_space()))
        return {false, "The fill color lies outside the 3D rendering space (" +
                           std::string(rendering_space_label(candidate.color.rendering_space())) +
                           "); nothing was made 3D"};
      solid.material.base_color = *color;
    }
    if (!candidate.solids.set_solid(solid)) return {false, "Make 3D failed atomically"};
    ++eligible;
    eligible_owners.push_back(owner);
  }
  if (!eligible) return {false, reason.empty() ? "Select a filled shape to make it 3D" : reason};
  const auto normalization = plan_layer_3d_normalization(editor_.session_.document, candidate, eligible_owners,
      Layer3DNormalizationPolicy::target_layer, {}, &editor_.evaluation_.evaluator().scene());
  if (const auto result = Layer3DAuthoring(editor_.hierarchy).apply(candidate, normalization); !result.ok) return result;
  // Wrapping converts local transforms. Enable each source card afterward so
  // the new wrapper neither absorbs nor clears Make 3D's spatial placement.
  for (const auto& owner : eligible_owners)
    if (!editor_.session_.document.solids.solid(owner) && camera_property_value(candidate, owner, kSpatialEnabled) &&
        !set_camera_property(candidate, owner, kSpatialEnabled, AnimationValue{true}))
      return {false, "Cannot enable 3D placement"};
  if (candidate == editor_.session_.document) return {true, "The selected objects are already 3D"};
  if (std::string error; !valid_camera_scene(candidate, &error)) return {false, error};
  const auto result = editor_.structural_action("Make 3D", [&] {
    editor_.session_.document = std::move(candidate);
    return true;
  });
  if (!result.ok) return result;
  return {true, std::to_string(eligible) + " of " + std::to_string(selection.size()) + " selected object(s) are 3D" +
                    (eligible < selection.size() && !reason.empty() ? "; " + reason : std::string{})};
}

ActionResult SolidCommands::remove_3d() {
  if (!can_remove_3d()) return {false, "No unlocked 3D object is selected"};
  return editor_.structural_action("Remove 3D", [&] {
    bool changed = false;
    for (const auto& owner : editor_.session_.selection.ordered) {
      const auto* primitive = editor_.session_.document.find_primitive(owner);
      if (primitive && primitive->kind == PrimitiveKind::parametric_3d) continue;
      if (!locked(editor_.session_.document, owner))
        changed = editor_.session_.document.solids.remove_solid(owner) || changed;
    }
    return changed;
  });
}

}  // namespace vecto::core
