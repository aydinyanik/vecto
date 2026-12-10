#include "vecto/core/tracking_plate_warp.hpp"

#include "vecto/core/appearance.hpp"
#include "vecto/core/corner_pin.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/surface_stabilize.hpp"
#include "vecto/core/tracking_surface.hpp"

#include <algorithm>
#include <unordered_set>

namespace vecto::core {
TrackingPlateWarp tracking_plate_warp(const Document& doc, const Uuid& footage, std::span<const AnimationSample> writes) {
  TrackingPlateWarp result;
  const auto stabilizes = surface_stabilizes(doc, footage);
  if (stabilizes.empty()) return result;
  std::unordered_set<Uuid> pins;
  for (const auto& entry : stabilizes) pins.insert(entry.second.effect);
  const auto* appearance = doc.appearance.appearance_of(footage);
  const auto* image = doc.raster.find_image(footage);
  if (!appearance || !image || !(image->width > 0) || !(image->height > 0)) return result;
  // The footage's effects in stack order: the stabilizing pin must come first among the enabled ones.
  const EffectEntry* pin = nullptr;
  Uuid definition;
  bool before{};
  for (const auto& tag_id : appearance->style_tags) {
    const auto* tag = doc.appearance.find_style_tag(tag_id);
    const auto* entries = tag ? doc.effects.effect_entries(tag->definition) : nullptr;
    if (!entries) continue;
    for (const auto& entry : *entries) {
      if (!entry.enabled || effect_container(entry.type)) { if (entry.enabled) before = true; continue; }
      if (!pins.contains(entry.id) || entry.type != EffectType::corner_pin) { before = true; continue; }
      if (pin || before) {
        result.problem = "Objects cannot follow this perspective-stabilized footage: its stabilizing Corner Pin must be the "
                         "footage's first effect (move the other effects after it)";
        return result;
      }
      pin = &entry;
      definition = tag->definition;
    }
  }
  if (!pin) return result;
  if (pin->group) { result.problem = "Objects cannot follow a stabilizing Corner Pin inside an FX group"; return result; }
  if (!pin->fields.empty()) {  // a Corner Pin's Field layers vary its Strength over the plate
    result.problem = "Objects cannot follow a stabilizing Corner Pin whose Strength has Field layers";
    return result;
  }
  // The pin as this frame evaluates it: its sampled values, overlaid with the frame's graph writes
  // (an FX parameter publishes on its Style definition).
  auto settings = pin->corner_pin;
  const auto prefix = "effect." + pin->id.text() + ".";
  for (const auto& write : writes) {
    if (write.owner != definition || !write.property.starts_with(prefix)) continue;
    const auto leaf = std::string_view(write.property).substr(prefix.size());
    if (leaf == kCornerPinCoordinateMode) {
      if (const auto* text = std::get_if<std::string>(&write.value))
        if (const auto mode = parse_corner_pin_enum<CornerPinCoordinateMode>(*text)) settings.coordinate_mode = *mode;
      continue;
    }
    const auto* number = std::get_if<double>(&write.value);
    const auto at = std::ranges::find(corner_pin_property_names, leaf);
    if (!number || at == corner_pin_property_names.end()) continue;
    const auto index = std::size_t(at - corner_pin_property_names.begin());
    (index < corner_pin_coordinates.size() ? settings.*corner_pin_coordinates[index] : settings.strength) = *number;
  }
  if (!lens_identity(settings.lens_model, {settings.lens_k1, settings.lens_k2, settings.lens_k3, settings.lens_p1, settings.lens_p2})) {
    result.problem = "Objects cannot follow a stabilizing Corner Pin with a lens";
    return result;
  }
  // The plate rectangle (footage local, centred) onto the pin's quad on this frame.
  const Rect plate{-image->width * .5, -image->height * .5, image->width, image->height};
  const auto quad = corner_pin_quad(settings, plate, std::clamp(settings.strength, 0.0, 1.0));
  const auto unit_to_quad = surface_homography(quad);
  if (!unit_to_quad) {
    result.problem = "The stabilizing Corner Pin's corners do not form a plane on this frame";
    return result;
  }
  const ProjectiveTransform to_unit{{1 / plate.width, 0, -plate.x / plate.width, 0, 1 / plate.height, -plate.y / plate.height, 0, 0, 1}};
  result.warp = compose(*unit_to_quad, to_unit);
  result.inverse = result.warp->inverted();
  if (!result.inverse) {
    result.warp.reset();
    result.problem = "The stabilizing Corner Pin's corners do not form a plane on this frame";
  }
  return result;
}
}  // namespace vecto::core
