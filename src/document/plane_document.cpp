#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/plane_intent.hpp"
#include "vecto/core/solid_color.hpp"

#include <algorithm>
#include <utility>

namespace vecto::core {
namespace {

// A plane needs a plain Null: a Group without any other role.
bool plain_null(const Document& document, const Uuid& owner) noexcept {
  const auto* group = document.find_group(owner);
  return group && !group->particles_3d && !group->layout && !group->filter_layer && !group->recording && !group->perspective &&
         !group->editorial && !group->composition && !group->camera && !group->alembic && !group->alembic_proxy &&
         !group->drawing_sheet && !group->bone && !group->pattern;
}

}  // namespace

const std::vector<PlaneIntent>& PlaneFamily::planes() const noexcept { return doc().planes_; }

const PlaneIntent* PlaneFamily::plane(const Uuid& owner) const noexcept {
  const auto found = std::ranges::find(doc().planes_, owner, &PlaneIntent::owner);
  return found == doc().planes_.end() ? nullptr : &*found;
}

bool PlaneFamily::set_plane(PlaneIntent value) {
  if (!valid_plane(value) || !valid_solid_color(value.material.base_color, doc().rendering_space_) ||
      !plain_null(doc(), value.owner) || doc().solids.solid(value.owner) || doc().area_lights.area_light(value.owner) || doc().layers_3d.find(value.owner))
    return false;
  const auto owner = value.owner;
  const auto& current = std::as_const(doc().planes_).values();
  const auto found = std::ranges::find(current, owner, &PlaneIntent::owner);
  if (found != current.end() && *found == value) return true;
  if (found != current.end())
    doc().planes_[static_cast<std::size_t>(found - current.begin())] = std::move(value);
  else
    doc().planes_.push_back(std::move(value));
  doc().mark_changed({owner}, false);
  return true;
}

bool PlaneFamily::remove_plane(const Uuid& owner) {
  if (!doc().planes_.erase_if([&](const PlaneIntent& value) { return value.owner == owner; })) return false;
  std::erase_if(doc().mutable_animation_tracks(), [&](const auto& track) {
    return track.owner == owner && plane_property(track.property);
  });
  doc().mark_changed({owner}, false);
  return true;
}

bool valid_plane_owner(const Document& document, const Uuid& owner) noexcept { return plain_null(document, owner); }

}  // namespace vecto::core
