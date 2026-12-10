// The 3D lighting state of a document: area lights (Document::area_lights), the
// per-artboard path tracer settings (Document::layer_3d) and the 3D rendering
// space with its gamut validation (solid_color.hpp).
#include "vecto/core/animation.hpp"
#include "vecto/core/area_light_intent.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/plane_intent.hpp"
#include "vecto/core/solid_color.hpp"
#include "solid_tags.hpp"
#include "layer_3d_document.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <unordered_set>
#include <utility>

namespace vecto::core {

const std::vector<AreaLightIntent>& AreaLightFamily::area_lights() const noexcept { return doc().area_lights_; }

const AreaLightIntent* AreaLightFamily::area_light(const Uuid& owner) const noexcept {
  const auto found = std::ranges::find(doc().area_lights_, owner, &AreaLightIntent::owner);
  return found == doc().area_lights_.end() ? nullptr : &*found;
}

bool AreaLightFamily::set_area_light(AreaLightIntent value) {
  if (!valid_area_light(value) || !valid_solid_color(value.color, doc().rendering_space_) ||
      !valid_plane_owner(doc(), value.owner) || doc().planes.plane(value.owner) || doc().solids.solid(value.owner) || doc().layers_3d.find(value.owner))
    return false;
  const auto owner = value.owner;
  const auto& current = std::as_const(doc().area_lights_).values();
  const auto found = std::ranges::find(current, owner, &AreaLightIntent::owner);
  if (found != current.end() && *found == value) return true;
  if (found != current.end())
    doc().area_lights_[static_cast<std::size_t>(found - current.begin())] = std::move(value);
  else
    doc().area_lights_.push_back(std::move(value));
  doc().mark_changed({owner}, false);
  return true;
}

bool AreaLightFamily::remove_area_light(const Uuid& owner) {
  if (!doc().area_lights_.erase_if([&](const AreaLightIntent& value) { return value.owner == owner; }))
    return false;
  std::erase_if(doc().mutable_animation_tracks(), [&](const auto& track) {
    return track.owner == owner && area_light_property(track.property);
  });
  doc().mark_changed({owner}, false);
  return true;
}

bool rendering_color_property(std::string_view property) noexcept {
  return property == kSolidBaseColor || property == kPlaneBaseColor || property == kAreaLightColor;
}

bool rendering_color_accepted(const Document& document, std::string_view property,
                              const AnimationValue& value) noexcept {
  const auto* color = std::get_if<Color>(&value);
  return !color || !rendering_color_property(property) || valid_solid_color(*color, document.color.rendering_space());
}

std::string_view rendering_color_of(std::string_view property) noexcept {
  if (rendering_color_property(property)) return property;
  if (const auto address = parse_color_component_property(property);
      address && rendering_color_property(address->color_property))
    return address->color_property;
  return {};
}

std::string_view rendering_space_label(RenderingSpace space) noexcept {
  return space == RenderingSpace::linear_rec2020 ? "Linear Rec.2020" : "ACEScg";
}

namespace {
// The authored base of `owner`'s transported color `property`, if it carries one.
std::optional<Color> transported_base(const Document& document, const Uuid& owner, std::string_view property) {
  if (property == kSolidBaseColor) {
    if (const auto* solid = document.solids.solid(owner)) return solid->material.base_color;
  } else if (property == kPlaneBaseColor) {
    if (const auto* plane = document.planes.plane(owner)) return plane->material.base_color;
  } else if (property == kAreaLightColor) {
    if (const auto* light = document.area_lights.area_light(owner)) return light->color;
  }
  return std::nullopt;
}

// The tracks of one transported color: the whole-color track and the enabled OKLCH
// component tracks (indexed by ColorAnimationComponent).
struct ColorTracks final {
  Uuid owner;
  std::string_view property;
  const AnimationTrack* whole{};
  std::array<const AnimationTrack*, kColorAnimationComponents.size()> components{};
};

// The color sampling assembles at `frame` (apply_color_component_samples): the enabled
// whole-color track, else the base, with the enabled component tracks applied.
Color assembled_color(const ColorTracks& tracks, Color base, double frame) {
  Color color = base;
  if (tracks.whole && tracks.whole->enabled)
    if (const auto value = sample_track(*tracks.whole, frame); value && std::holds_alternative<Color>(*value))
      color = std::get<Color>(*value);
  auto channels = animation_oklch(color);
  bool rgb = false;
  for (std::size_t index = 0; index < tracks.components.size(); ++index) {
    if (!tracks.components[index]) continue;
    const auto value = sample_track(*tracks.components[index], frame);
    const auto* number = value ? std::get_if<double>(&*value) : nullptr;
    if (!number || !std::isfinite(*number)) continue;
    const auto component = kColorAnimationComponents[index];
    double channel = *number;
    if (component == ColorAnimationComponent::alpha) channel = std::clamp(channel, 0.0, 1.0);
    else if (component == ColorAnimationComponent::chroma) channel = std::max(channel, 0.0);
    color_component(channels, component) = channel;
    rgb |= component != ColorAnimationComponent::alpha;
  }
  Color result = rgb ? color_in_space(animation_rgb(channels), color.space) : color;
  result.alpha = channels.alpha;
  return result;
}
}  // namespace

bool rendering_colors_fit(const Document& document, RenderingSpace space, const Uuid* owner) {
  const auto bases_fit = [&](const Uuid& id, std::string_view property) {
    const auto base = transported_base(document, id, property);
    return !base || valid_solid_color(*base, space);
  };
  if (owner) {
    for (const auto property : {kSolidBaseColor, kPlaneBaseColor, kAreaLightColor})
      if (!bases_fit(*owner, property)) return false;
  } else {
    for (const auto& solid : document.solids.solids())
      if (!valid_solid_color(solid.material.base_color, space)) return false;
    for (const auto& plane : document.planes.planes())
      if (!valid_solid_color(plane.material.base_color, space)) return false;
    for (const auto& light : document.area_lights.area_lights())
      if (!valid_solid_color(light.color, space)) return false;
    if (document.solids.solids().empty() && document.planes.planes().empty() &&
        document.area_lights.area_lights().empty())
      return true;  // No transported color, so no track can animate one.
  }
  // One pass over the tracks: whole-color keys stand alone; component tracks are
  // gathered per color and assembled afterwards.
  std::vector<ColorTracks> assembled;
  const auto entry = [&](const Uuid& id, std::string_view property) -> ColorTracks& {
    const auto found = std::ranges::find_if(assembled, [&](const ColorTracks& tracks) {
      return tracks.owner == id && tracks.property == property;
    });
    if (found != assembled.end()) return *found;
    return assembled.emplace_back(ColorTracks{id, property, nullptr, {}});
  };
  for (const auto& track : document.base_animation_tracks()) {
    if (owner && track.owner != *owner) continue;
    const auto color = rendering_color_of(track.property);
    if (color.empty()) continue;
    if (color.size() == track.property.size()) {
      for (const auto& key : track.keys)
        if (const auto* value = std::get_if<Color>(&key.value); value && !valid_solid_color(*value, space))
          return false;
      entry(track.owner, color).whole = &track;
    } else if (track.enabled && !track.keys.empty()) {
      const auto address = parse_color_component_property(track.property);
      entry(track.owner, color).components[static_cast<std::size_t>(address->component)] = &track;
    }
  }
  for (const auto& tracks : assembled) {
    const auto base = transported_base(document, tracks.owner, tracks.property);
    if (!base) continue;
    for (const auto* component : tracks.components) {
      if (!component) continue;
      for (const auto& key : component->keys)
        if (!valid_solid_color(assembled_color(tracks, *base, key.frame), space)) return false;
    }
  }
  return true;
}

bool rendering_colors_fit(const Document& document, const Uuid& owner, std::string_view property) {
  return rendering_color_of(property).empty() ||
         rendering_colors_fit(document, document.color.rendering_space(), &owner);
}

bool copy_3d_tags(const Document& from, const Uuid& source, Document& to, const Uuid& target) {
  if (const auto* solid = from.solids.solid(source)) {
    auto copy = *solid; copy.owner = target;
    if (!to.solids.set_solid(copy)) return false;
  }
  if (const auto* plane = from.planes.plane(source)) {
    auto copy = *plane; copy.owner = target;
    if (!to.planes.set_plane(copy)) return false;
  }
  if (const auto* light = from.area_lights.area_light(source)) {
    auto copy = *light; copy.owner = target;
    if (!to.area_lights.set_area_light(copy)) return false;
  }
  if (const auto* layer = from.layers_3d.find(source)) {
    auto copy = *layer; copy.owner = target;
    if (!to.layers_3d.set(copy)) return false;
  }
  return true;
}

bool valid_3d_state(const Document& document) {
  std::unordered_set<Uuid> solids, planes, lights;
  for (const auto& solid : document.solids.solids())
    if (!valid_solid(solid) || !document.object_of(solid.owner) || !solids.insert(solid.owner).second) return false;
  for (const auto& plane : document.planes.planes())
    if (!valid_plane(plane) || !valid_plane_owner(document, plane.owner) || solids.contains(plane.owner) ||
        !planes.insert(plane.owner).second) return false;
  for (const auto& light : document.area_lights.area_lights())
    if (!valid_area_light(light) || !valid_plane_owner(document, light.owner) || solids.contains(light.owner) ||
        planes.contains(light.owner) || !lights.insert(light.owner).second) return false;
  return valid_layer_3d_state(document) && !rendering_space_name(document.color.rendering_space()).empty();
}

RenderingSpace ColorFamily::rendering_space() const noexcept { return doc().rendering_space_; }

bool ColorFamily::convert_rendering_space(RenderingSpace space) noexcept {
  if (doc().rendering_space_ == space || rendering_space_name(space).empty()) return false;
  // Authored colors keep their own tags; validate the destination before publishing,
  // so a conversion never clips authored reflectance or light tints.
  if (!rendering_colors_fit(doc(), space)) return false;
  doc().rendering_space_ = space;
  doc().mark_paint_changed({});
  return true;
}

}  // namespace vecto::core
