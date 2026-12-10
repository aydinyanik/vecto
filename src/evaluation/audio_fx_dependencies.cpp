#include "audio_fx_dependencies.hpp"
#include "dependency_index.hpp"
#include "vecto/core/audio_probe.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/field_layers.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/paint_layer.hpp"
#include <type_traits>

namespace vecto::core {
namespace {
bool tracks_match(const Document& a, const Document& b, const Uuid& owner, std::string_view prefix = {}) {
  for (const auto* document : {&a, &b}) for (const auto& track : document->raw_only_animation_tracks()) {
    if (!track.enabled || track.owner != owner || !track.property.starts_with(prefix)) continue;
    const auto* other = (document == &a ? b : a).find_raw_only_animation_track(owner, track.property);
    if (!other || !other->enabled || track != *other) return false;
  }
  return true;
}
bool node_matches(const Document& a, const Document& b, const Uuid& id) {
  // Constraint/rig history is evaluated by a separate pass, outside the spatial
  // edge declarations. Keep its existing conservative correctness fallback.
  if (a.object_constraints.find(id) || b.object_constraints.find(id)) return a == b;
  bool equal = true;
  const bool found = a.visit_node(id, [&](const auto& node) {
    using T = std::remove_cvref_t<decltype(node)>;
    const auto* other = b.find_node<T>(id);
    equal = other && node == *other;
  });
  return equal && (found || !b.object_of(id)) && tracks_match(a, b, id);
}
}
bool audio_fx_inputs_match(const Document& a, const Document& b, const Uuid& clip) {
  const auto* left = a.raster.find_image(clip);
  const auto* right = b.raster.find_image(clip);
  if (!left || !right || left->audio_probes != right->audio_probes || left->audio_source != right->audio_source ||
      !tracks_match(a, b, clip, "audio_probe.")) return false;
  const auto chains = audio_fx_chains(a, clip);
  if (chains != audio_fx_chains(b, clip)) return false;
  NodeSet roots;
  for (const auto& probe : left->audio_probes) {
    if (probe.curve) roots.insert(*probe.curve);
    if (probe.beat_source && *probe.beat_source != clip) roots.insert(*probe.beat_source);
  }
  for (const auto& tag : chains) {
    const auto* x = a.appearance.find_style_tag(tag);
    const auto* y = b.appearance.find_style_tag(tag);
    const auto* xd = audio_fx_definition(a, tag);
    const auto* yd = audio_fx_definition(b, tag);
    if (!x || !y || !xd || !yd || *x != *y || *xd != *yd ||
        !tracks_match(a, b, clip, audio_chain_address(tag)) || !tracks_match(a, b, x->definition, "audio_fx.")) return false;
    for (const auto& effect : xd->audio_fx->effects) {
      if (!tracks_match(a, b, x->definition, "effect." + effect.id.text() + ".field.")) return false;
      for (const auto& field : effect.fields) if (field.kind == FieldLayerKind::source) roots.insert(field.field_id);
    }
  }
  // Traverse evaluated branches and forward reference edges. Ancestors contribute
  // transforms/modifiers but their unrelated sibling artwork is not a dependency.
  NodeSet ancestors;
  for (std::size_t i = 0; i < roots.size(); ++i) {
    const auto id = roots[i];
    if (!node_matches(a, b, id)) return false;
    for (const auto& dependency : node_dependencies(a, id)) roots.insert(dependency);
    if (const auto* children = a.children_of(id)) for (const auto& child : *children) roots.insert(child);
    auto parent = a.parent_of(id);
    while (parent && !a.find_artboard(*parent) && ancestors.insert(*parent)) {
      if (!node_matches(a, b, *parent)) return false;
      for (const auto& dependency : node_dependencies(a, *parent)) if (dependency != *parent) roots.insert(dependency);
      if (const auto* children = a.children_of(*parent)) for (const auto& child : *children)
        if (const auto* bend = a.find_bend(child); bend && bend->children.empty()) roots.insert(child);
      parent = a.parent_of(*parent);
    }
  }
  return true;
}
}
