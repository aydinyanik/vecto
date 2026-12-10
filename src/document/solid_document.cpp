#include "vecto/core/document.hpp"
#include "vecto/core/solid_color.hpp"
#include "vecto/core/solid_intent.hpp"

#include <algorithm>
#include <utility>

namespace vecto::core {

const std::vector<SolidIntent>& SolidFamily::solids() const noexcept { return doc().solids_; }

const SolidIntent* SolidFamily::solid(const Uuid& owner) const noexcept {
  const auto found = std::ranges::find(doc().solids_, owner, &SolidIntent::owner);
  return found == doc().solids_.end() ? nullptr : &*found;
}

bool SolidFamily::set_solid(SolidIntent value) {
  // The base color must lie inside the document's 3D rendering space (solid_color.hpp).
  if (!valid_solid(value) || !valid_solid_color(value.material.base_color, doc().rendering_space_) ||
      !doc().object_of(value.owner) || doc().planes.plane(value.owner) || doc().area_lights.area_light(value.owner) || doc().layers_3d.find(value.owner))
    return false;
  const auto owner = value.owner;
  const auto& current = std::as_const(doc().solids_).values();
  const auto found = std::ranges::find(current, owner, &SolidIntent::owner);
  if (found != current.end() && *found == value) return true;
  if (found != current.end())
    doc().solids_[static_cast<std::size_t>(found - current.begin())] = std::move(value);
  else
    doc().solids_.push_back(std::move(value));
  doc().mark_changed({owner}, false);
  return true;
}

bool SolidFamily::remove_solid(const Uuid& owner) {
  if (!doc().solids_.erase_if([&](const SolidIntent& value) { return value.owner == owner; })) return false;
  std::erase_if(doc().mutable_animation_tracks(), [&](const auto& track) {
    return track.owner == owner && solid_property(track.property);
  });
  doc().mark_changed({owner}, false);
  return true;
}

}  // namespace vecto::core
