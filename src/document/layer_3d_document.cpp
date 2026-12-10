#include "layer_3d_document.hpp"
#include "solid_tags.hpp"

#include "vecto/core/animation.hpp"
#include "vecto/core/area_light_intent.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/layer_3d_scene.hpp"
#include "vecto/core/plane_intent.hpp"
#include "vecto/core/image_intent.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_set>
#include <utility>

namespace vecto::core {
bool valid_layer_3d(const Layer3DIntent& settings) noexcept {
  if (settings.owner.empty() || environment_source_name(settings.environment).empty()) return false;
  if (static_cast<std::size_t>(settings.shadow_quality) >= kLayer3DShadowQualities.size()) return false;
  if (!valid_layer_3d_export(settings.export_settings)) return false;
  for (std::size_t index = 0; index < kLayer3DNumbers.size(); ++index) {
    const double value = *layer_3d_number_member(settings, index);
    if (!std::isfinite(value) || value < kLayer3DNumbers[index].minimum ||
        value > kLayer3DNumbers[index].maximum) return false;
  }
  return true;
}

bool valid_layer_3d_owner(const Document& document, const Uuid& owner) noexcept {
  // valid_plane_owner owns the complete specialized-Group exclusion list.
  return valid_plane_owner(document, owner) && !document.solids.solid(owner) &&
         !document.planes.plane(owner) && !document.area_lights.area_light(owner);
}

std::optional<Uuid> enclosing_layer_3d(const Document& document, const Uuid& owner) {
  std::unordered_set<Uuid> visited;
  for (auto cursor = std::optional{owner}; cursor && visited.insert(*cursor).second;
       cursor = document.parent_of(*cursor))
    if (document.layers_3d.find(*cursor)) return cursor;
  return std::nullopt;
}

bool supports_object_blend_mode(const Document& document, const Uuid& owner, BlendMode mode) noexcept {
  return document.contains_node(owner) &&
         (mode == BlendMode::pass_through ? document.find_group(owner) && !document.layers_3d.find(owner)
                                           : is_public_blend_mode(mode));
}

const std::vector<Layer3DIntent>& Layer3DFamily::all() const noexcept { return doc().layers_3d_; }

const Layer3DIntent* Layer3DFamily::find(const Uuid& owner) const noexcept {
  const auto found = std::ranges::find(doc().layers_3d_, owner, &Layer3DIntent::owner);
  return found == doc().layers_3d_.end() ? nullptr : &*found;
}

bool Layer3DFamily::set(Layer3DIntent value) {
  if (!valid_layer_3d(value) || !valid_layer_3d_owner(doc(), value.owner)) return false;
  const auto owner = value.owner;
  for (const auto& track : doc().base_animation_tracks())
    if (track.owner == owner && track.property == kNodeBlendMode)
      for (const auto& key : track.keys) {
        const auto* name = std::get_if<std::string>(&key.value);
        const auto mode = name ? parse_blend_mode(*name) : std::nullopt;
        if (!mode || !is_public_blend_mode(*mode)) return false;
      }
  const auto& current = std::as_const(doc().layers_3d_).values();
  const auto found = std::ranges::find(current, owner, &Layer3DIntent::owner);
  if (found != current.end() && *found == value) return true;
  const bool added = found == current.end();
  if (added && doc().blend_mode_of(owner) == BlendMode::pass_through)
    doc().mutable_object_of(owner)->blend_mode = BlendMode::normal;
  if (added) doc().layers_3d_.push_back(std::move(value));
  else doc().layers_3d_[static_cast<std::size_t>(found - current.begin())] = std::move(value);
  doc().mark_changed({owner}, added);
  return true;
}

bool Layer3DFamily::remove(const Uuid& owner) {
  if (!doc().layers_3d_.erase_if([&](const auto& value) { return value.owner == owner; })) return false;
  std::erase_if(doc().mutable_animation_tracks(), [&](const auto& track) {
    return track.owner == owner && layer_3d_property(track.property);
  });
  doc().mark_changed({owner}, true);
  return true;
}

bool valid_layer_3d_state(const Document& document) {
  std::unordered_set<Uuid> owners;
  for (const auto& layer : document.layers_3d.all())
    if (!valid_layer_3d(layer) || !valid_layer_3d_owner(document, layer.owner) ||
        !supports_object_blend_mode(document, layer.owner, *document.blend_mode_of(layer.owner)) ||
        (layer.environment_image && !document.raster.find_image(*layer.environment_image)) ||
        !owners.insert(layer.owner).second) return false;
  return true;
}

bool valid_layer_3d_scene_intent(const Document& document, std::string* error) {
  if (error) error->clear();
  if (!valid_3d_state(document)) {
    if (error) *error = "A 3D Layer requires an ordinary Group with isolated appearance";
    return false;
  }
  const auto owned = [&](const auto& roles) {
    return std::ranges::all_of(roles, [&](const auto& role) {
      return enclosing_layer_3d(document, role.owner).has_value();
    });
  };
  if (!owned(document.solids.solids()) || !owned(document.planes.planes()) ||
      !owned(document.area_lights.area_lights())) {
    if (error) *error = "Every 3D object, catcher and area light requires a 3D Layer";
    return false;
  }
  return true;
}

bool copy_layer_3d_intent_and_tracks(const Document& source, Document& destination,
                                   const Uuid& source_owner, const Uuid& destination_owner) {
  const auto* settings = source.layers_3d.find(source_owner);
  if (!settings) return false;
  auto copy = *settings;
  copy.owner = destination_owner;
  Document candidate = destination;
  if (!candidate.layers_3d.set(copy)) return false;
  auto& tracks = candidate.mutable_animation_tracks();
  std::erase_if(tracks, [&](const auto& track) {
    return track.owner == destination_owner && layer_3d_property(track.property);
  });
  for (const auto& track : source.base_animation_tracks()) {
    if (track.owner != source_owner || !layer_3d_property(track.property)) continue;
    auto copied = track;
    copied.owner = destination_owner;
    copied.id = make_uuid_v7();
    for (auto& key : copied.keys) key.id = make_uuid_v7();
    tracks.push_back(std::move(copied));
  }
  publish_component_edit(destination, std::move(candidate), {destination_owner});
  return true;
}

bool valid_object_blend_key(const Document& document, const Uuid& owner,
                            std::string_view property, const AnimationValue& value) {
  if (property != kNodeBlendMode) return true;
  const auto* text = std::get_if<std::string>(&value);
  const auto mode = text ? parse_blend_mode(*text) : std::nullopt;
  return mode && supports_object_blend_mode(document, owner, *mode);
}
}  // namespace vecto::core
