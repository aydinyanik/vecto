#include "vecto/core/document.hpp"
#include "vecto/core/property_address_remap.hpp"
#include "vecto/core/reference_animation.hpp"
#include "vecto/core/swatch_exchange.hpp"
#include "layer_3d_document.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace vecto::core {
std::string remap_property_address(std::string property, const std::unordered_map<std::string, Uuid>& ids) {
  // Canonical addresses contain UUID components; names and other authored strings
  // are never searched/replaced. Retain prefixes such as swatch-link: verbatim.
  for (std::size_t at = 0; at < property.size();) {
    const auto end = property.find('.', at);
    const auto token = property.substr(at, end - at);
    if (const auto found = ids.find(token); found != ids.end()) property.replace(at, token.size(), found->second.text());
    if (end == std::string::npos) break;
    at = end + 1;
  }
  return property;
}
namespace {
std::string mapped_property(std::string property, const std::unordered_map<std::string, Uuid>& ids) {
  return remap_property_address(std::move(property), ids);
}
bool retime(Document& document, const std::vector<Uuid>& tracks, double scale) {
  if (scale == 1.0) return true;
  const auto baseline = document;
  std::vector<AnimationKeyEdit> edits;
  for (const auto& id : tracks) for (const auto& key : baseline.find_base_animation_track(id)->keys) {
    auto tangents = key.tangents;
    if (tangents.mode != AnimationTangentMode::automatic) {
      tangents.incoming /= scale; tangents.outgoing /= scale;
    }
    edits.push_back({{id, key.id}, key.frame * scale, key.value, tangents});
  }
  return edits.empty() || document.edit_animation_keys(edits, false, nullptr, &baseline);
}
}  // namespace

std::vector<Uuid> Document::import_hierarchy(const Document& source,
    const std::vector<Uuid>& ids, const HierarchyTarget& target, std::string& error,
    const CopyIds* bindings, CopyIds* copied, bool retain_bound_sources) {
  error.clear();
  const auto roots = source.hierarchy_roots(ids);
  if (roots.empty()) { error = "Select an object hierarchy first"; return {}; }
  const auto* board = source.owning_artboard(roots.front());
  const auto* destination = find_artboard(target.artboard);
  if (!board || !destination) { error = "The source or destination artboard is unavailable"; return {}; }
  if (source.color.cmyk_profile() != color.cmyk_profile() || source.color.blend_mode_space() != color.blend_mode_space()) {
    error = "Match the source and destination CMYK profile and blending space before inserting this asset"; return {};
  }
  for (const auto& root : roots) {
    if (source.owning_artboard(root) != board) {
      error = "Save selections from different artboards as separate assets"; return {};
    }
    if (const auto parent = source.parent_of(root); parent && !target.preserve_artboard_coordinates) {
      error = "Include parent '" + std::string(source.name_of(*parent)) + "' to preserve inherited appearance and animation"; return {};
    }
  }
  const auto validate = [&](auto&& self, const Uuid& id) -> bool {
    const auto unsupported = [&] {
      error = "'" + std::string(source.name_of(id)) + "' needs document-level simulation, composition or recording context; save its document instead";
      return false;
    };
    if (source.physics.rigid_body(id) || source.physics.rope(id) || source.physics.fluid(id) || source.physics.physics_bake(id) ||
        source.attachments.attachment_tag(id) || source.physics.find_physics_force(id) || source.physics.find_physics_constraint(id)) return unsupported();
    if (const auto* group = source.find_group(id); group &&
        (group->composition || group->alembic_proxy || group->recording)) return unsupported();
    if (source.find_generate_modifier(id) && board->timeline.fps != destination->timeline.fps) {
      error = "Match frame rates before transferring generators with frame-based procedural timing"; return false;
    }
    if (const auto* children = source.children_of(id))
      for (const auto& child : *children) if (!self(self, child)) return false;
    return true;
  };
  for (const auto& root : roots) if (!validate(validate, root)) return {};
  auto candidate = *this;
  auto result = source.copy_hierarchy_into(candidate, roots, target, &error, false, bindings, copied, nullptr, retain_bound_sources);
  // A Drawing Layer's dialogue outside the copied hierarchy stays behind (Stage 12c assets).
  std::vector<Uuid> unheard;
  for (const auto& group : candidate.groups())
    if (group.drawing_sheet && group.drawing_sheet->mouth_chart && !group.drawing_sheet->mouth_chart->dialogue.empty() &&
        !is_dialogue_source(candidate, group.drawing_sheet->mouth_chart->dialogue))
      unheard.push_back(group.id);
  for (const auto& id : unheard) candidate.mutable_find<GroupIntent>(id)->drawing_sheet->mouth_chart->dialogue = {};
  if (!result.empty()) *this = std::move(candidate);
  if (result.empty() && error.empty()) error = "The authored hierarchy cannot be transferred to this destination";
  return result;
}

std::vector<Uuid> Document::external_references(const std::vector<Uuid>& ids) const {
  const auto roots = hierarchy_roots(ids);
  const auto* board = roots.empty() ? nullptr : owning_artboard(roots.front());
  if (!board) return {};
  auto scratch = *this;
  CopyIds copied;
  std::vector<Uuid> missing;
  (void)copy_hierarchy_into(scratch, roots, {board->id, {}, board->children.size(), true}, nullptr, false, nullptr,
      &copied, &missing);
  for (const auto& track : base_animation_tracks()) {
    if (!reference_animation_type(track.value_type) || !copied.contains(track.owner.text())) continue;
    for (const auto& key : track.keys)
      if (const auto* value = std::get_if<std::string>(&key.value); value && !value->empty() && !copied.contains(*value))
        if (const Uuid id{*value}; contains_node(id)) missing.push_back(id);
  }
  std::vector<Uuid> result;
  for (const auto& id : missing)
    if (std::ranges::find(result, id) == result.end()) result.push_back(id);
  return result;
}

bool Document::finish_hierarchy_transfer(const Document& source, const CopyIds& ids,
    double source_fps, double target_fps, std::string& error, const CopyIds* bindings) {
  // Bound sources are retarget-only: they own no copied tracks.
  CopyIds merged;
  if (bindings) {
    merged = *bindings;
    for (const auto& [from, to] : ids) merged[from] = to;
    // Supplied object identities override temporary copied shells; renewed
    // component identities always belong to this import, including extra inputs.
    for (const auto& [from, to] : *bindings)
      if (source.contains_node(Uuid{from})) merged[from] = to;
  }
  const CopyIds& lookup = bindings ? merged : ids;
  std::unordered_set<std::string> owners;
  for (const auto& [from, to] : ids) { (void)from; owners.insert(to.text()); }
  // The ordinary duplicate path copies supported channels incrementally. Native
  // transfer must additionally preserve every dormant channel or reject it.
  auto& tracks = mutable_animation_tracks();
  std::erase_if(tracks, [&](const auto& track) { return owners.contains(track.owner.text()); });
  std::vector<Uuid> copied_tracks;
  for (const auto& track : source.base_animation_tracks()) {
    const auto owner = ids.find(track.owner.text());
    if (owner == ids.end()) continue;
    auto copy = track;
    copy.id = make_uuid_v7(); copy.owner = owner->second;
    copy.property = mapped_property(track.property, lookup);
    for (auto& key : copy.keys) {
      key.id = make_uuid_v7();
      if (reference_animation_type(copy.value_type)) {
        auto* value = std::get_if<std::string>(&key.value);
        if (!value) { error = "Invalid authored reference key"; return false; }
        if (!value->empty()) {
          const auto mapped = lookup.find(*value);
          if (mapped == lookup.end()) { error = "Include the dependency referenced by animation channel '" + track.property + "'"; return false; }
          *value = mapped->second.text();
        }
      }
    }
    copied_tracks.push_back(copy.id);
    tracks.push_back(std::move(copy));
  }
  std::vector<Uuid> used_swatches;
  const auto collect = [&](const auto& links) {
    for (const auto& link : links) if (ids.contains(link.target.owner.text())) used_swatches.push_back(link.swatch);
  };
  collect(source.swatches.swatches().links); collect(source.swatches.swatches().gradient_links);
  if (!used_swatches.empty()) {
    // Shared swatch exchange preserves stops, links, tracks and collision naming.
    // Normalize time before collision comparison: equal frame numbers at different
    // frame rates are not the same animation and must not reuse an existing swatch.
    auto normalized = Document::make_new();
    const auto normalized_ids = transfer_swatches(source, normalized, used_swatches, source.artboard().name);
    std::vector<Uuid> swatch_tracks, requested;
    for (const auto& track : normalized.base_animation_tracks()) swatch_tracks.push_back(track.id);
    if (!retime(normalized, swatch_tracks, target_fps / source_fps)) {
      error = "Swatch animation exceeds the destination time range"; return false;
    }
    for (const auto& id : used_swatches) if (const auto mapped = normalized_ids.target_of(id)) requested.push_back(*mapped);
    const auto transferred = transfer_swatches(normalized, *this, requested, source.artboard().name);
    const auto copy_links = [&](const auto& from, auto& to) {
      for (const auto& link : from) {
        const auto owner = ids.find(link.target.owner.text());
        if (owner == ids.end()) continue;
        const auto normalized_swatch = normalized_ids.target_of(link.swatch);
        const auto swatch = normalized_swatch ? transferred.target_of(*normalized_swatch) : std::nullopt;
        if (!swatch) return false;
        auto copy = link; copy.target.owner = owner->second;
        copy.target.property = mapped_property(copy.target.property, ids); copy.swatch = *swatch;
        to.push_back(std::move(copy));
      }
      return true;
    };
    if (!copy_links(source.swatches.swatches().links, swatches_->links) ||
        !copy_links(source.swatches.swatches().gradient_links, swatches_->gradient_links)) {
      error = "An authored swatch dependency could not be transferred"; return false;
    }
  }
  // Data Sources travel with the objects whose graphs read them, matched by path or URL (12).
  if (&source != this && !source.data.sources().empty()) {
    std::vector<Uuid> copied;
    for (const auto& [from, to] : ids) { (void)from; copied.push_back(to); }
    if (!transfer_data_sources(source, *this, copied)) {
      error = "A Data Source could not be transferred"; return false;
    }
  }
  for (const auto& track_id : copied_tracks) {
    const auto* track = find_base_animation_track(track_id);
    if (!track || animatable_property_type(*this, track->owner, track->property) != track->value_type) {
      error = "Unsupported animation channel: " + (track ? track->property : track_id.text()); return false;
    }
  }
  if (!retime(*this, copied_tracks, target_fps / source_fps)) {
    error = "Frame-rate conversion exceeds the supported animation time range"; return false;
  }
  return true;
}
}  // namespace vecto::core
