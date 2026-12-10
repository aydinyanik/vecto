#include "lens_flare_codec.hpp"
#include "serialization_json_value.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {
namespace {
bool read_id(const Json& item, Uuid& id, std::set<std::string>& identities) {
  const auto* text = item.member("id");
  if (item.kind != Json::Kind::object || !text || text->kind != Json::Kind::string || !is_uuid_v7(text->string) ||
      !identities.insert(text->string).second) return false;
  id = Uuid{text->string};
  return true;
}
} // namespace

bool read_lens_flare_structure(const Json& effect, LensFlareSettings& settings, std::set<std::string>& identities) {
  // The Library surface's variant and size: never keyed, so not authored records.
  if (const auto* seed = effect.member("lens_flare_surface_seed")) {
    if (seed->kind != Json::Kind::number || seed->number != std::floor(seed->number) ||
        seed->number < kLensFlareSurfaceSeedMin || seed->number > kLensFlareSurfaceSeedMax) return false;
    settings.surface_seed = std::int32_t(seed->number);
  }
  if (const auto* scale = effect.member("lens_flare_surface_scale")) {
    if (scale->kind != Json::Kind::number || scale->number < kLensFlareSurfaceScaleMin ||
        scale->number > kLensFlareSurfaceScaleMax) return false;
    settings.surface_scale = scale->number;
  }
  const auto* elements = effect.member("lens_flare_elements");
  if (!elements || elements->kind != Json::Kind::array || elements->array.size() > kLensFlareMaxElements) return false;
  settings.elements.clear();
  settings.elements.reserve(elements->array.size());
  for (const auto& item : elements->array) {
    LensFlareElement element;
    if (!read_id(item, element.id, identities)) return false;
    const auto* kind = item.member("kind");
    const auto* name = item.member("name");
    const auto* ramp = item.member("ramp");
    if (!kind || kind->kind != Json::Kind::string || !name || name->kind != Json::Kind::string ||
        name->string.size() > kLensFlareMaxNameLength || !ramp || ramp->kind != Json::Kind::array ||
        ramp->array.size() > kLensFlareMaxRampStops) return false;
    const auto parsed = parse_lens_flare_enum<LensFlareElementKind>(kind->string);
    if (!parsed) return false;
    element.kind = *parsed;
    element.name = name->string;
    // Group membership (LF-2b): absent when ungrouped.
    if (const auto* group = item.member("group")) {
      if (group->kind != Json::Kind::string || !is_uuid_v7(group->string)) return false;
      element.group = Uuid{group->string};
    }
    // A Textured element's document image (LF-5): absent uses its built-in Texture.
    if (const auto* image = item.member("image")) {
      if (image->kind != Json::Kind::string || !is_uuid_v7(image->string)) return false;
      element.image = Uuid{image->string};
    }
    for (const auto& stop_json : ramp->array) {
      GradientStop stop;
      if (!read_id(stop_json, stop.id, identities)) return false;
      element.ramp.push_back(stop);
    }
    settings.elements.push_back(std::move(element));
  }
  // Element groups (LF-2b): identity and name; a file without them has none.
  settings.groups.clear();
  if (const auto* groups = effect.member("lens_flare_groups")) {
    if (groups->kind != Json::Kind::array || groups->array.size() > kLensFlareMaxGroups) return false;
    for (const auto& item : groups->array) {
      LensFlareGroup group;
      if (!read_id(item, group.id, identities)) return false;
      const auto* name = item.member("name");
      if (!name || name->kind != Json::Kind::string || name->string.size() > kLensFlareMaxNameLength) return false;
      group.name = name->string;
      settings.groups.push_back(std::move(group));
    }
  }
  return std::ranges::all_of(settings.elements, [&](const LensFlareElement& element) {
    return !element.group || find_lens_flare_group(settings, *element.group);
  });
}

std::string lens_flare_curve_pattern(const LensFlareCurve& curve) {
  return "effect.*.lens_flare.element.*." + std::string(curve.field) + ".point.*.";
}

bool read_lens_flare_occluders(const Json& effect, std::vector<LensFlareOccluder>& occluders,
                               std::set<std::string>& identities) {
  const auto* list = effect.member("lens_flare_occluders");
  if (!list || list->kind != Json::Kind::array || list->array.size() > kLensFlareMaxOccluders) return false;
  occluders.clear();
  for (const auto& item : list->array) {
    LensFlareOccluder occluder;
    if (!read_id(item, occluder.id, identities)) return false;
    const auto* object = item.member("object");
    if (!object || object->kind != Json::Kind::string) return false;
    if (!object->string.empty()) {
      if (!is_uuid_v7(object->string)) return false;
      occluder.object = Uuid{object->string};
    }
    occluders.push_back(std::move(occluder));
  }
  return valid_lens_flare_occluders(occluders);
}
} // namespace vecto::core
