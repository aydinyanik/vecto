#include "vecto/core/graph_effects.hpp"
#include "vecto/core/automation_appearance.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/noise.hpp"
#include "vecto/core/object_capabilities.hpp"

#include <algorithm>
#include <cstdint>
#include <type_traits>
#include <unordered_map>

// API-014: which objects carry an editable appearance, the noise settings as named values and a
// side-effect free describe of base appearance entries (docs/slices/API-014-appearance.md). Edits are
// in automation_appearance_edits.cpp.
namespace vecto::core {
namespace {
template <typename T>
AppearanceFieldValue noise_value(const T& value) {
  if constexpr (std::is_same_v<T, ScalarNoiseFamily>) return std::string(scalar_noise_family_name(value));
  else if constexpr (std::is_same_v<T, ScalarNoiseCellularOutput>) return std::string(scalar_noise_cellular_output_name(value));
  else if constexpr (std::is_same_v<T, ScalarNoiseCellularMetric>) return std::string(scalar_noise_cellular_metric_name(value));
  else if constexpr (std::is_same_v<T, bool>) return value;
  else return static_cast<double>(value);
}
}  // namespace

bool appearance_editable(const Document& document, const Uuid& id) {
  return object_capabilities(document, id).image_effects && !document.raster.find_paint_layer(id) && !bone_of(document, id);
}

std::vector<AppearanceField> appearance_noise_fields(const ScalarNoiseSettings& noise) {
  std::vector<AppearanceField> fields;
#define NOISE_SIGNAL_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) fields.emplace_back("noise." #MEMBER, noise_value(noise.MEMBER));
#include "vecto/core/noise_signal_fields.inc"
#undef NOISE_SIGNAL_FIELD
  fields.emplace_back("noise.mapping", std::string(scalar_noise_mapping_name(noise.mapping)));
  fields.emplace_back("noise.seamless", noise.seamless);
  return fields;
}

AppearanceDescribeResult AutomationCommands::describe_appearance(std::span<const std::string> targets) const {
  AppearanceDescribeResult result;
  result.state = state();
  const auto& session = editor_.session_;
  if (!session.document_open) { result.refusal = LifecycleRefusal{"document_closed", "No document is open"}; return result; }
  if (targets.empty() || targets.size() > kAppearanceTargets) {
    result.refusal = LifecycleRefusal{"limit_exceeded", "Name 1 to 16 targets"};
    return result;
  }
  const auto& document = session.document;
  std::unordered_map<std::string_view, Uuid> nodes;  // existing nodes only: untrusted text is never interned
  for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
  // An object, or "<object>:<Rasterize node>" for that node's fills (procedural-materials.md 4.1).
  std::vector<AppearanceTarget> ids;
  // Each target as it was named: the object, and the node as given (a node inside a Node Group
  // is "<placement>/<node>" and its target names the group's definition instead).
  std::vector<std::pair<Uuid, Uuid>> named;
  for (const auto& name : targets) {
    const auto colon = name.find(':');
    const auto object = name.substr(0, colon);
    const auto found = nodes.find(object);
    std::optional<AppearanceTarget> target;
    if (found != nodes.end()) {
      target = AppearanceTarget{AppearanceOwnerKind::base, found->second};
      if (colon != std::string::npos) {
        // A node inside a Node Group is "<placement>/<node>"; its fills belong to the definition.
        target = graph_appearance_target(document, found->second, name.substr(colon + 1));
      }
    }
    if (!target) result.refused.push_back({name, {}, "not_found"});
    else if (!appearance_editable(document, found->second)) result.refused.push_back({name, {}, "not_applicable"});
    else if (std::ranges::find(ids, *target) != ids.end()) result.refused.push_back({name, {}, "duplicate"});
    else {
      ids.push_back(*target);
      named.emplace_back(found->second, colon == std::string::npos ? Uuid{} : Uuid{std::string(name.substr(colon + 1))});
    }
  }
  if (!result.refused.empty()) {
    result.refusal = LifecycleRefusal{"refused_targets", "Unknown targets or targets without an appearance; nothing was described"};
    return result;
  }
  for (std::size_t index = 0; index < ids.size(); ++index) {
    const auto& target = ids[index];
    const auto& id = target.id;
    AppearanceTargetDescription item;
    item.id = named[index].first;
    item.node = named[index].second;
    if (const auto* appearance = document.appearance.appearance_of(id))
      item.style_tags = target.kind == AppearanceOwnerKind::base ? appearance->style_tags.size() : 0;
    const auto* listed = document.appearance.appearance_entries(target);
    if (listed) {
      item.entry_count = listed->size();
      const auto shown = std::min(listed->size(), kAppearanceEntries);
      item.entries.assign(listed->begin(), listed->begin() + static_cast<std::ptrdiff_t>(shown));
    }
    // Tracks of the listed entries only: an object's own and its Rasterize fills share an owner.
    const auto listed_entry = [&](std::string_view property) {
      return listed && std::ranges::any_of(*listed, [&](const AppearanceEntry& entry) {
        return property.starts_with("appearance.entry." + entry.id.text() + ".");
      });
    };
    for (const auto& track : document.container_animation_tracks()) {
      if (track.owner != id || !track.property.starts_with("appearance.entry.")) continue;
      if (target.kind == AppearanceOwnerKind::graph_node && !listed_entry(track.property)) continue;
      ++item.track_count;
      if (item.tracks.size() < kAppearanceDescribedTracks) item.tracks.push_back({track.property, track.enabled, track.keys.size()});
    }
    result.targets.push_back(std::move(item));
  }
  return result;
}

}  // namespace vecto::core
