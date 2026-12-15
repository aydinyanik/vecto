#include "vecto/core/object_constraint.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/node_graph_groups.hpp"
#include "vecto/core/node_graph_tracking.hpp"
#include "vecto/core/attachment.hpp"
#include "vecto/core/fluid_intent.hpp"
#include "vecto/core/physics.hpp"
#include "vecto/core/physics_bake_intent.hpp"
#include "vecto/core/proof_setup.hpp"
#include "vecto/core/rope.hpp"
#include "vecto/core/plane_intent.hpp"
#include "vecto/core/area_light_intent.hpp"
#include "vecto/core/layer_3d_intent.hpp"
#include "vecto/core/solid_intent.hpp"
#include "vecto/core/swatch.hpp"
#include "vecto/core/surface_material.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/paint_layer.hpp"
#include "vecto/core/physics_force.hpp"
#include "vecto/core/mask_object.hpp"
#include "vecto/core/unrendered_objects.hpp"
#include <algorithm>

namespace vecto::core {

const Uuid& Document::id() const noexcept { return id_; }
const ArtboardIntent& Document::artboard() const noexcept { return artboards_.front(); }
const std::vector<ArtboardIntent>& Document::artboards() const noexcept { return artboards_; }
const std::vector<TextIntent>& Document::texts() const noexcept { return texts_; }
const std::vector<GroupIntent>& Document::groups() const noexcept { return groups_; }
const std::vector<InstanceIntent>& Document::instances() const noexcept { return instances_; }

std::uint64_t Document::mutation_revision() const noexcept { return mutation_revision_; }
std::uint64_t Document::render_revision() const noexcept { return render_revision_; }
bool Document::validation_required() const noexcept { return validation_required_; }
std::uint64_t Document::structural_revision() const noexcept { return structural_revision_; }
const std::vector<Uuid>& Document::last_changed_nodes() const noexcept {
  return last_changed_nodes_;
}
bool Document::last_change_affects_geometry() const noexcept {
  return last_change_affects_geometry_;
}

void Document::record_change(std::vector<Uuid> nodes, bool structural, bool geometry, bool rendered) noexcept {
  // A change named by a Node Group definition (the fills or FX settings of a node inside it)
  // is a change to every object whose graph places that group: the log names those objects.
  if (!node_groups_.empty() &&
      std::ranges::any_of(nodes, [&](const Uuid& id) { return find_node_group(id) != nullptr; })) {
    std::vector<Uuid> objects;
    const auto add = [&](Uuid id) {
      if (std::ranges::find(objects, id) == objects.end()) objects.push_back(std::move(id));
    };
    for (auto& id : nodes) {
      if (!find_node_group(id)) {
        add(std::move(id));
        continue;
      }
      for (auto& user : graph_group_owners(*this, id)) add(std::move(user));
    }
    nodes = std::move(objects);
  }
  // Layer control tracks name a layer. The change belongs to the objects it moves.
  if (animation_layers_)
    for (std::size_t index = nodes.size(); index-- > 0;)
      if (const auto* layer = find_animation_layer(nodes[index])) {
        auto owners = animation_layer_channel_owners(*layer);
        nodes.erase(nodes.begin() + static_cast<std::ptrdiff_t>(index));
        nodes.insert(nodes.end(), owners.begin(), owners.end());
      }
  ++mutation_revision_;
  if (rendered) render_revision_ = mutation_revision_;
  swatch_links_resolved_ = false;
  if (structural) { ++structural_revision_; rebuild_artboard_roots(); }
  change_log_.advance(mutation_revision_ - 1, mutation_revision_, std::move(last_changed_nodes_),
                      last_change_affects_geometry_);
  last_changed_nodes_ = std::move(nodes);
  last_change_affects_geometry_ = geometry;
}

void Document::mark_changed(std::vector<Uuid> nodes, bool structural) noexcept {
  physics_bakes_.erase_if([&](const auto& bake){return !physics.rigid_body(bake.owner);});
  for (auto& bake : physics_bakes_) bake.stale = true;
  record_change(std::move(nodes), structural, true, true);
}

void Document::mark_paint_changed(std::vector<Uuid> nodes) noexcept {
  record_change(std::move(nodes), false, false, true);
}

// Creating, moving, keying or restyling an object nothing reads keeps rendered frames,
// simulations and bakes.
void Document::mark_object_changed(std::vector<Uuid> nodes, bool structural) noexcept {
  const auto edit = structural ? UnrenderedEdit::placement : UnrenderedEdit::values;
  const bool unrendered = !rendered_edits_.active && !nodes.empty() && std::ranges::all_of(nodes, [&](const Uuid& id) {
    return unrendered_object(*this, id, edit) != UnrenderedObject::none;
  });
  if (unrendered) record_change(std::move(nodes), structural, true, false);
  else mark_changed(std::move(nodes), structural);
}

// Evaluation sees an ordinary change; only cached rendered frames stay valid, unless a Track or
// Stabilize constraint or a graph's Track Sample follows one of the trackers: then the frames of
// what follows them change too.
void Document::mark_unrendered_changed(std::vector<Uuid> nodes) noexcept {
  const bool followed = std::ranges::any_of(object_constraints.all(), [&](const ObjectConstraints& stack) {
    return std::ranges::any_of(stack.tags, [&](const ConstraintTag& tag) {
      return constraint_kind_follows_tracks(tag.kind) && std::ranges::any_of(tag.targets, [&](const ConstraintTarget& target) {
        return target.track && std::ranges::find(nodes, target.object) != nodes.end();
      });
    });
  });
  const bool sampled = !followed && graph_samples_tracker(*this, nodes);
  if (followed || sampled) mark_changed(std::move(nodes), false);
  else record_change(std::move(nodes), false, true, false);
}

void Document::mark_animation_changed(std::vector<Uuid> owners, bool tracker_channels_only) noexcept {
  if (tracker_channels_only) mark_unrendered_changed(std::move(owners)); else mark_object_changed(std::move(owners));
}

std::optional<RevisionChanges> Document::changes_since(std::uint64_t revision) const {
  return change_log_.since(revision, mutation_revision_, last_changed_nodes_, last_change_affects_geometry_);
}

bool ColorFamily::set_color_profile(ColorProfile profile) noexcept {
  if (doc().color_profile_ == profile || !parse_color_profile(color_profile_name(profile))) return false;
  doc().color_profile_ = profile;
  // Interpretation of existing colors is unchanged: no evaluation input moves.
  doc().mark_paint_changed({});
  return true;
}

bool ColorFamily::set_proof_setup(ProofSetup setup) {
  if (doc().proof_setup_.get() == setup || !valid_proof_setup(setup)) return false;
  doc().proof_setup_ = std::move(setup);  // View configuration: no evaluation input moves.
  return true;
}

bool ColorFamily::set_cmyk_profile(IccProfileRef profile) {
  if (doc().cmyk_profile_.get() == profile || (profile && !valid_icc_reference(profile))) return false;
  doc().cmyk_profile_ = std::move(profile);
  doc().mark_paint_changed({});
  return true;
}

bool ColorFamily::set_blend_mode_space(BlendModeSpace space) noexcept {
  if (doc().blend_mode_space_ == space || !parse_blend_mode_space(blend_mode_space_name(space))) return false;
  doc().blend_mode_space_ = space;
  doc().mark_paint_changed({});
  return true;
}

bool ColorFamily::set_compositing_precision(CompositingPrecision value) noexcept {
  if (doc().compositing_precision_ == value || !parse_compositing_precision(compositing_precision_name(value)))
    return false;
  doc().compositing_precision_ = value;
  doc().mark_paint_changed({});
  return true;
}

bool operator==(const Document& left, const Document& right) noexcept {
  return left.motion_trackers_ == right.motion_trackers_ && left.id_ == right.id_ && left.artboards_ == right.artboards_ &&
      left.texts_ == right.texts_ &&
      left.groups_ == right.groups_ && left.instances_ == right.instances_ && left.node_groups_ == right.node_groups_ &&
      left.bends_ == right.bends_ && left.booleans_ == right.booleans_ &&
      left.blends_ == right.blends_ &&
      left.generate_modifiers_ == right.generate_modifiers_ &&
      left.effectors_ == right.effectors_ && left.fields_ == right.fields_ &&
      left.primitives_ == right.primitives_ && left.paths_ == right.paths_ &&
      left.point_generators_ == right.point_generators_ && left.point_clouds_ == right.point_clouds_ && left.images_ == right.images_ && left.paint_layers_ == right.paint_layers_ &&
      left.color_profile_ == right.color_profile_ && left.proof_setup_ == right.proof_setup_ &&
      left.cmyk_profile_ == right.cmyk_profile_ && left.blend_mode_space_ == right.blend_mode_space_ &&
      left.compositing_precision_ == right.compositing_precision_ &&
      left.overwrite_sequences_without_asking_ == right.overwrite_sequences_without_asking_ &&
      left.artboard_columns_ == right.artboard_columns_ &&
      (left.animation_tracks_ == right.animation_tracks_ ||
       left.base_animation_tracks() == right.base_animation_tracks()) &&
      (left.animation_layers_ == right.animation_layers_ || left.animation_layers() == right.animation_layers()) &&
      (left.animation_clips_ == right.animation_clips_ ||
       (left.animation_sources() == right.animation_sources() && left.animation_clips() == right.animation_clips())) &&
      left.fluids_ == right.fluids_ && left.ropes_ == right.ropes_ && left.rigid_bodies_ == right.rigid_bodies_ && left.solids_ == right.solids_ && left.planes_ == right.planes_ && left.area_lights_ == right.area_lights_ && left.layers_3d_ == right.layers_3d_ && left.object_constraints_ == right.object_constraints_ && left.custom_properties_ == right.custom_properties_ && left.rig_symmetry_ == right.rig_symmetry_ && left.characters_ == right.characters_ && left.character_templates_ == right.character_templates_ && left.rendering_space_ == right.rendering_space_ && left.physics_worlds_ == right.physics_worlds_ &&
      left.attachment_roles_ == right.attachment_roles_ && left.attachment_tags_ == right.attachment_tags_ &&
      left.physics_forces_ == right.physics_forces_ && left.masks_ == right.masks_ &&
      left.splines_3d_ == right.splines_3d_ && left.physics_bakes_ == right.physics_bakes_ && left.physics_constraints_ == right.physics_constraints_ &&
      left.appearances_ == right.appearances_ &&
      // Tag records are stored globally, but their authored order belongs to
      // each appearance (compared above). Serialization groups records by owner.
      (left.style_tags_ == right.style_tags_ || std::ranges::is_permutation(left.style_tags_, right.style_tags_)) &&
      left.style_definitions_ == right.style_definitions_ && left.fx_branch_sources_ == right.fx_branch_sources_ &&
      // Recent colors are session metadata outside undo/redo and intent equality.
      left.surface_materials_.get() == right.surface_materials_.get() && left.data_sources_ == right.data_sources_ &&
      left.swatches_->groups == right.swatches_->groups && left.swatches_->swatches == right.swatches_->swatches &&
      left.swatches_->links == right.swatches_->links &&
       left.swatches_->gradient_links == right.swatches_->gradient_links &&
       left.reference_organization_ == right.reference_organization_ &&
       left.saved_pixel_selections_ == right.saved_pixel_selections_ &&
      left.next_id_ == right.next_id_ && left.legacy_nodes_ == right.legacy_nodes_;
}


DocumentColorIntent ColorFamily::color_intent() const noexcept {
    DocumentColorIntent intent;
    intent.authored_space = color_profile_name(doc().color_profile_);
    return intent;
  }

ColorProfile ColorFamily::color_profile() const noexcept { return doc().color_profile_; }

const ProofSetup& ColorFamily::proof_setup() const noexcept { return doc().proof_setup_.get(); }

const IccProfileRef& ColorFamily::cmyk_profile() const noexcept { return doc().cmyk_profile_.get(); }

BlendModeSpace ColorFamily::blend_mode_space() const noexcept { return doc().blend_mode_space_; }
CompositingPrecision ColorFamily::compositing_precision() const noexcept { return doc().compositing_precision_; }

ProofSetup& ColorFamily::mutable_proof_setup() { return doc().proof_setup_.write(); }

}  // namespace vecto::core
