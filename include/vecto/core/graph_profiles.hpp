#pragma once
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_groups.hpp"
#include "vecto/core/trim_intent.hpp"
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
inline constexpr std::array<std::string_view, 3> kGraphTrimProfiles{"trim-count", "trim-length", "trim-speed"};
inline constexpr std::array<std::string_view, 5> kGraphFieldProfiles{"field-remap", "field-path-along", "sound-envelope", "sound-response", "noise-remap"};
inline std::string_view profile_kind(std::string_view name) {
  return name.starts_with(kNodeGraphPrefix) ? name.substr(name.rfind('.') + 1) : name;
}
// A graph profile name is graph.<tag>.<settings node>.<native profile name>.
// Its point properties stay under graph.<tag>.<node>.profile.* so existing
// graph duplication, track transfer and deletion retain their ownership rules.
template <class D> [[nodiscard]] match_const_t<D, std::vector<SplineProfilePoint>>* graph_profile_in(D& doc, const Uuid& owner, std::string_view name) {
  constexpr std::size_t kId = 36;
  if (!name.starts_with(kNodeGraphPrefix) || name.size() < kNodeGraphPrefix.size() + kId) return nullptr;
  // The owner's graph named by the address: attached, a Node Group or an FX Graph.
  const NodeGraphRef ref{owner, Uuid{name.substr(kNodeGraphPrefix.size(), kId)}};
  match_const_t<D, NodeGraphTag>* found{};
  if constexpr (std::is_const_v<D>) found = node_graph(doc, ref);
  else found = mutable_node_graph(doc, ref);
  if (!found) return nullptr;
  auto& graph = *found;
  for (auto& node : graph.nodes) {
    const auto prefix = graph_parameter_property(graph.id, node.id, "");
    if (!node.settings_source.empty() || !name.starts_with(prefix)) continue;
    if (node.kind == PropertyGraphNodeKind::blend_geometry && name.substr(prefix.size()) == "blend-shape") return &node.shape_profile;
    if (node.kind == PropertyGraphNodeKind::curve_map && name.substr(prefix.size()) == "curve-map") return &node.shape_profile;
    if (node.kind == PropertyGraphNodeKind::field)
      for (std::size_t i = 0; i < kGraphFieldProfiles.size(); ++i)
        if (name.substr(prefix.size()) == kGraphFieldProfiles[i]) return &node.field_profiles[i];
    if (node.kind == PropertyGraphNodeKind::trim_curve)
      for (std::size_t i = 0; i < kGraphTrimProfiles.size(); ++i)
        if (name.substr(prefix.size()) == kGraphTrimProfiles[i]) return &node.trim_profiles[i];
  }
  return nullptr;
}
[[nodiscard]] inline const std::vector<SplineProfilePoint>* graph_profile(const Document& doc, const Uuid& owner, std::string_view name) { return graph_profile_in(doc, owner, name); }
[[nodiscard]] inline std::vector<SplineProfilePoint>* mutable_graph_profile(Document& doc, const Uuid& owner, std::string_view name) { return graph_profile_in(doc, owner, name); }
// Identity response for Curve Map: output follows input until the curve is edited.
inline std::vector<SplineProfilePoint> default_curve_map_profile() {
  return {{make_uuid_v7(), 0.0, 0.0, {}, {1.0 / 3.0, 1.0 / 3.0}}, {make_uuid_v7(), 1.0, 1.0, {-1.0 / 3.0, -1.0 / 3.0}, {}}};
}
inline std::string graph_profile_property(std::string_view name, const Uuid& point, std::string_view field) {
  const auto split = name.rfind('.') + 1;
  return std::string(name.substr(0, split)) + "profile." + std::string(name.substr(split)) + ".point." + point.text() + '.' + std::string(field);
}
inline void bound_graph_profiles(PropertyGraphNode& node) {
  if (node.kind == PropertyGraphNodeKind::field)
    for (std::size_t i = 0; i < node.field_profiles.size(); ++i)
      bound_sampled_profile(node.field_profiles[i], kGraphFieldProfiles[i] == "noise-remap" ? -1. : 0., 1., false, -1.);
  if (node.kind == PropertyGraphNodeKind::blend_geometry || node.kind == PropertyGraphNodeKind::curve_map)
    bound_sampled_profile(node.shape_profile, 0., 1., false, 0.);
  if (node.kind == PropertyGraphNodeKind::trim_curve)
    for (std::size_t i = 0; i < node.trim_profiles.size(); ++i)
      bound_sampled_profile(node.trim_profiles[i], 0., i ? 1. : kMaximumTrimsPerIteration, false, 0.);
}
} // namespace vecto::core
