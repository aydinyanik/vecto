#include "vecto/core/document.hpp"
#include "vecto/core/fluid_intent.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/physics.hpp"
#include "vecto/core/particle_physics.hpp"
#include <algorithm>

namespace vecto::core {
const FluidIntent* PhysicsFamily::fluid(const Uuid& owner) const noexcept {
  const auto found = std::ranges::find(doc().fluids_, owner, &FluidIntent::owner);
  return found == doc().fluids_.end() ? nullptr : &*found;
}
bool PhysicsFamily::fluid_shape_source(const Uuid& id) const noexcept {
  return doc().find_path(id) || doc().find_primitive(id);
}
bool PhysicsFamily::fluid_owner_kind(const Uuid& id) const noexcept {
  return doc().point_source(id) || doc().find_group(id) || fluid_shape_source(id) || particle_physics_owner(doc(), id);
}
bool PhysicsFamily::set_fluid(FluidIntent value) {
  const auto* board = doc().owning_artboard(value.owner);
  if (!board || !fluid_owner_kind(value.owner) ||
      !valid_fluid_intent(value) || rigid_body(value.owner) || rope(value.owner)) return false;
  if (value.source && (*value.source==value.owner || !doc().point_source(*value.source) || doc().owning_artboard(*value.source) != board)) return false;
  auto found = std::ranges::find(doc().fluids_, value.owner, &FluidIntent::owner);
  if (found != doc().fluids_.end()) {
    value.id = found->id;
    if (value == *found) return true;
    *found = value;
  } else {
    value.id = make_uuid_v7();
    doc().fluids_.push_back(value);
    // Shapes keep their own paint and particle systems paint their prototypes.
    if (!doc().appearance.appearance_of(value.owner) && !fluid_shape_source(value.owner) &&
        !particle_physics_owner(doc(), value.owner)) {
      FillIntent fill; fill.id = make_uuid_v7();
      fill.color = value.material == FluidMaterial::granular ? Color{214, 178, 116, 255} : Color{67, 155, 214, 255};
      doc().appearance.add_default_appearance(value.owner, fill);
    }
  }
  if (!physics_world(board->id)) {
    PhysicsWorldIntent world; world.artboard = board->id;
    world.origin = {board->width * .5, board->height * .5};
    world.start_frame = doc().timeline(board->id).playback_start;
    (void)set_physics_world(world);
  }
  doc().mark_changed({value.owner}, false);
  return true;
}
bool PhysicsFamily::remove_fluid(const Uuid& owner) {
  if (!doc().fluids_.erase_if([&](const auto& value) { return value.owner == owner; })) return false;
  std::erase_if(doc().mutable_animation_tracks(),[&](const auto& track){return track.owner==owner&&track.property.starts_with("fluid.");});
  doc().mark_changed({owner}, false);
  return true;
}
} // namespace vecto::core
