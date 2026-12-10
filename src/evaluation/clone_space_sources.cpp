#include "clone_space_sources.hpp"

#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/selection_object.hpp"
#include "vecto/core/field_layers.hpp"
#include "vecto/core/particle_output.hpp"

#include <algorithm>

namespace vecto::core {

bool clone_space_owner(const Document& document, const Uuid& owner) {
  if (const auto* generate = document.find_generate_modifier(owner))
    return !clones_child_sources(generate->kind) && generate->kind != GenerateModifierKind::particle_system;
  const auto* primitive = document.find_primitive(owner);
  return document.find_bend(owner) ||
      (primitive && primitive->kind != PrimitiveKind::qr_code &&
      primitive->kind != PrimitiveKind::barcode);
}

std::optional<Uuid> nearest_cloner(const Document& document, const Uuid& node) {
  for (auto parent = document.parent_of(node); parent; parent = document.parent_of(*parent))
    if (const auto* generate = document.find_generate_modifier(*parent);
        generate && clones_child_sources(generate->kind))
      return parent;
  return std::nullopt;
}

bool clone_space_reaches(const Document& document, const Uuid& cloner, const Uuid& root) {
  std::vector<Uuid> pending{root};
  while (!pending.empty()) {
    const auto id = pending.back();
    pending.pop_back();
    if (const auto* layers = clone_space_owner(document, id) ? field_layers(document, id) : nullptr)
      for (const auto& layer : *layers) {
        if (layer.kind != FieldLayerKind::source || !layer.enabled || layer.clone_space == FieldCloneSpace::document)
          continue;
        if (layer.clone_space == FieldCloneSpace::final_clone || nearest_cloner(document, id) == cloner) return true;
      }
    if (const auto* children = document.children_of(id)) pending.insert(pending.end(), children->begin(), children->end());
  }
  return false;
}

CloneSpaceScope::CloneSpaceScope(const EvalContext*& slot, const CloneSpaceChain* chain,
                                 const CloneMemberSources* sources)
    : context_([&] {
        auto context = slot ? *slot : EvalContext{};
        context.clone_space = chain;
        context.clone_sources = sources;
        return context;
      }()),
      binding_(slot, context_) {}

std::optional<CloneSourcePlan> clone_source_plan(const Document& document, const Uuid& cloner,
                                                 const CloneSpaceChain* outer) {
  const auto children = selection_generator_sources(document, cloner);
  if (children.empty()) return std::nullopt;
  CloneSourcePlan plan;
  plan.shared_link = {outer, cloner, {}};
  bool any{};
  for (const auto& child : children) {
    const bool reaches = clone_space_reaches(document, cloner, child);
    plan.child_reaches.emplace_back(child, reaches);
    any = any || reaches;
    // Leaf modifiers act on every source; they are not sources themselves.
    const auto* grandchildren = document.children_of(child);
    if (reaches && (document.find_bend(child) || document.find_generate_modifier(child)) &&
        (!grandchildren || grandchildren->empty()))
      plan.leaf_reaches = true;
  }
  if (!any) return std::nullopt;
  return plan;
}

void CloneSourcePlan::add_source(const Uuid& child, AffineTransform parent, bool hidden) {
  const auto found = std::ranges::find(child_reaches, child, &std::pair<Uuid, bool>::first);
  sources.push_back({child, parent, found != child_reaches.end() && found->second});
  include_hidden = hidden;
}

std::vector<Uuid> CloneSourcePlan::roots() const {
  std::vector<Uuid> result;
  result.reserve(sources.size());
  for (const auto& source : sources) result.push_back(source.reaches ? source.id : Uuid{});
  return result;
}

std::optional<std::vector<DrawItem>> CloneSourcePlan::member(std::uint32_t index, const Walk& walk, const Leaf& leaf) const {
  const bool rewalk = index < sources.size() && sources[index].reaches;
  if (!rewalk && !leaf_reaches) return std::nullopt;
  std::vector<DrawItem> rebuilt;
  if (rewalk) {
    rebuilt = walk(sources[index].id, sources[index].parent);
    expand_particle_batches(rebuilt);
    for (auto& item : rebuilt) {
      item.instance_source_index = index;
      item.instance_source_root = sources[index].id;
    }
  }
  if (!leaf) return rewalk ? std::optional{std::move(rebuilt)} : std::nullopt;
  std::vector<DrawItem> input;
  input.reserve(shared.size() + rebuilt.size());
  for (const auto& item : shared)
    if (!rewalk || item.instance_source_index != index) input.push_back(item);
  input.insert(input.end(), std::make_move_iterator(rebuilt.begin()), std::make_move_iterator(rebuilt.end()));
  return leaf(std::move(input));
}

AffineTransform clone_space_to_source(const CloneSpaceChain& chain, FieldCloneSpace space) noexcept {
  if (space != FieldCloneSpace::final_clone) return chain.to_source;
  // An inner Cloner's copy lands at outer * inner, so its inverse composes inner first.
  AffineTransform result;
  for (const auto* link = &chain; link; link = link->outer) result = compose(result, link->to_source);
  return result;
}

}  // namespace vecto::core
