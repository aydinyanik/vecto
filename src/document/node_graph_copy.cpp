#include "vecto/core/node_graph.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/lens_flare_edit.hpp"
#include "vecto/core/graph_node_fields.hpp"
#include "vecto/core/node_graph_loops.hpp"
#include <algorithm>
#include <unordered_map>

namespace vecto::core {
void renew_graph_identities(NodeGraphTag& graph, std::vector<AnimationTrack>& tracks, const Uuid& owner, bool renew_tag,
                            bool keep_external_inputs) {
  std::unordered_map<std::string, Uuid> ids;
  if (renew_tag) { const auto id = graph.id; graph.id = make_uuid_v7(); ids.emplace(id.text(), graph.id); }
  for (auto& node : graph.nodes) {
    const auto id = node.id; node.id = make_uuid_v7(); ids.emplace(id.text(), node.id);
    for (auto& point : node.noise.remap) { const auto old = point.id; point.id = make_uuid_v7(); ids.emplace(old.text(), point.id); }
    for (auto& point : node.shape_profile) { const auto old = point.id; point.id = make_uuid_v7(); ids.emplace(old.text(), point.id); }
    for (auto& profile : node.field_profiles) for (auto& point : profile) {
      const auto old = point.id; point.id = make_uuid_v7(); ids.emplace(old.text(), point.id);
    }
    for (auto& profile : node.trim_profiles) for (auto& point : profile) {
      const auto old = point.id; point.id = make_uuid_v7(); ids.emplace(old.text(), point.id);
    }
  }
  for (auto& node : graph.nodes) {
    if (const auto at = ids.find(node.settings_source.text()); at != ids.end()) node.settings_source = at->second;
    if (const auto at = ids.find(node.loop_partner.text()); at != ids.end()) node.loop_partner = at->second;
    for (auto& input : node.inputs) if (input) {
      const auto at = ids.find(input->text());
      if (at != ids.end()) input = at->second;
      else if (!keep_external_inputs) input.reset();
    }
  }
  // FX node members carry nested identities (Spectral lights, ramp stops, Lens Flare
  // elements) that must be unique within a graph: copies get fresh ones, and the
  // track addresses below follow them.
  if (!graph_effects(graph).empty())
    for (auto& effect : graph.effects.write()) {
      if (!ids.contains(effect.id.text())) continue;
      const auto renew = [&](Uuid& value) {
        const auto old = value;
        value = make_uuid_v7();
        ids.emplace(old.text(), value);
      };
      if (effect.type == EffectType::spectral_refraction)
        for (auto& light : effect.spectral_refraction.lights) renew(light.id);
      for (auto& stop : effect.noise_texture.stops) renew(stop.id);
      for (auto& stop : effect.contour.stops) renew(stop.id);
      renew_lens_flare_ids(effect, renew);
      // A Rasterize or Set Appearance node's fills and strokes are appearance entries, whose
      // ids are unique in the document and name their tracks.
      renew_graph_appearance_ids(effect, renew);
    }
  remap_graph_effects(graph, ids);
  for (auto& track : tracks) {
    track.owner = owner;
    for (const auto& [old, id] : ids)
      if (const auto at = track.property.find(old); at != std::string::npos) track.property.replace(at, old.size(), id.text());
  }
}
NodeGraphTag copy_graph_nodes(const NodeGraphTag& graph, std::span<const Uuid> ids, const Uuid& owner,
                             std::span<const AnimationTrack> tracks, std::vector<AnimationTrack>& copied_tracks) {
  auto fragment = resolved_graph_settings(graph);
  const auto selection = graph_loop_selection(graph, ids, false);
  std::erase_if(fragment.nodes, [&](const auto& node) { return std::ranges::find(selection, node.id) == selection.end(); });
  copied_tracks.clear();
  for (auto& node : fragment.nodes) {
    const auto* settings = graph_node_settings(graph, node.id);
    if (!settings) { fragment.nodes.clear(); copied_tracks.clear(); return fragment; }
    const auto from = graph_parameter_property(graph.id, settings->id, "");
    const auto to = graph_parameter_property(graph.id, node.id, "");
    std::unordered_map<std::string, Uuid> points;
    for (auto& point : node.shape_profile) {
      const auto old = point.id; point.id = make_uuid_v7(); points.emplace(old.text(), point.id);
    }
    for (auto& point : node.noise.remap) {
      const auto old = point.id; point.id = make_uuid_v7(); points.emplace(old.text(), point.id);
    }
    for (auto& profile : node.field_profiles) for (auto& point : profile) {
      const auto old = point.id; point.id = make_uuid_v7(); points.emplace(old.text(), point.id);
    }
    for (auto& profile : node.trim_profiles) for (auto& point : profile) {
      const auto old = point.id; point.id = make_uuid_v7(); points.emplace(old.text(), point.id);
    }
    for (const auto& track : tracks) if (track.owner == owner && track.property.starts_with(from)) {
      auto copy = track; copy.property.replace(0, from.size(), to);
      for (const auto& [old, id] : points) if (const auto at = copy.property.find(old); at != std::string::npos)
        copy.property.replace(at, old.size(), id.text());
      copied_tracks.push_back(std::move(copy));
    }
    node.settings_source = {};
  }
  // FX nodes carry their settings and keys (graph_effects.hpp): the copied nodes' members.
  if (!graph_effects(fragment).empty()) {
    std::erase_if(fragment.effects.write(), [&](const EffectEntry& effect) {
      return std::ranges::none_of(fragment.nodes, [&](const PropertyGraphNode& node) { return node.id == effect.id; });
    });
    for (const auto& effect : graph_effects(fragment)) {
      const auto prefix = "effect." + effect.id.text() + '.';
      for (const auto& track : tracks)
        if (track.owner == owner && track.property.starts_with(prefix)) copied_tracks.push_back(track);
      // A Rasterize or Set Appearance node's fills and strokes are keyed on the object.
      for (const auto& entry : effect.rasterize_appearance) {
        const auto entry_prefix = "appearance.entry." + entry.id.text() + '.';
        for (const auto& track : tracks)
          if (track.owner == owner && track.property.starts_with(entry_prefix)) copied_tracks.push_back(track);
      }
    }
  }
  // A Primitive node carries its Field layers and their keys (graph_node_fields.hpp).
  // A linked placement's layers and keys are its settings source's, as for its parameters.
  for (const auto& node : fragment.nodes) {
    if (node.field_layers.get().empty()) continue;
    const auto* settings = graph_node_settings(graph, node.id);
    const auto from = graph_node_field_property(settings ? settings->id : node.id, "");
    const auto to = graph_node_field_property(node.id, "");
    for (const auto& track : tracks)
      if (track.owner == owner && track.property.starts_with(from)) {
        auto copy = track;
        copy.property.replace(0, from.size(), to);
        copied_tracks.push_back(std::move(copy));
      }
  }
  return fragment;
}
std::optional<NodeGraphRef> Document::transfer_node_graph(const NodeGraphRef& ref, const Uuid& destination, bool copy) {
  const auto* source = node_graph(*this, ref);
  const auto* target = object_of(destination);
  if (!source || !target || (!copy && ref.owner == destination) ||
      effective_lock(ref.owner, LockScope::full_branch) || effective_lock(ref.owner, LockScope::transform)) return {};
  auto graph = *source;
  std::vector<AnimationTrack> tracks;
  const auto prefix = "graph." + graph.id.text() + '.';
  // Its FX members' keys (effect.<member>.*, graph_effects.hpp).
  std::vector<std::string> effect_prefixes;
  for (const auto& effect : graph_effects(graph)) effect_prefixes.push_back("effect." + effect.id.text() + '.');
  // Its parameters' keys and its Primitive nodes' Field layer keys (graph_node_fields.hpp).
  const auto carried = [&, nodes = graph.nodes](const AnimationTrack& track) {
    if (track.owner != ref.owner) return false;
    if (track.property.starts_with(prefix)) return true;
    if (std::ranges::any_of(effect_prefixes, [&](const std::string& member) { return track.property.starts_with(member); }))
      return true;
    return track.property.starts_with(kGraphNodeFieldPrefix) && std::ranges::any_of(nodes, [&](const PropertyGraphNode& node) {
      return !node.field_layers.get().empty() && track.property.starts_with(graph_node_field_property(node.id, ""));
    });
  };
  for (const auto& track : base_animation_tracks()) if (carried(track)) tracks.push_back(track);
  if (copy) { renew_graph_identities(graph, tracks, destination); graph.name += " Copy"; }
  auto candidate = *this;
  auto graphs = target->node_graphs; graphs.push_back(graph);
  if (!candidate.replace_node_graphs(destination, std::move(graphs))) return {};
  if (copy) {
    for (const auto& track : tracks) if (!candidate.paste_animation_track(track, {destination, track.property})) return {};
  } else {
    for (auto& track : candidate.mutable_animation_tracks()) if (carried(track)) track.owner = destination;
    auto remaining = candidate.object_of(ref.owner)->node_graphs;
    std::erase_if(remaining, [&](const auto& g) { return g.id == ref.tag; });
    if (!candidate.replace_node_graphs(ref.owner, std::move(remaining))) return {};
    // Linked instances follow their moved source.
    for (const auto& owner : graph_objects(candidate)) {
      auto owner_graphs = candidate.object_of(owner)->node_graphs;
      bool relinked{};
      for (auto& linked : owner_graphs) {
        if (linked.instance_owner == ref.owner && linked.instance_tag == ref.tag) {
          linked.instance_owner = destination;
          relinked = true;
        }
      }
      if (relinked && !candidate.replace_node_graphs(owner, std::move(owner_graphs))) return {};
    }
  }
  *this = std::move(candidate);
  return NodeGraphRef{destination, graph.id};
}
} // namespace vecto::core
