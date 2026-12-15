#include "clone_space_sources.hpp"

#include "dependency_index.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/selection_object.hpp"
#include "vecto/core/field_layers.hpp"
#include "vecto/core/particle_output.hpp"

#include <algorithm>

namespace vecto::core {

bool clone_space_owner(const Document& document, const Uuid& owner) {
  // Text Content and typography per copy (data-sources.md 9.6).
  if (document.find_text(owner)) return true;
  // Image Source per copy (6.4).
  if (const auto* image = document.raster.find_image(owner)) return image_source_target(*image);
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

// A nested Cloner whose Effectors read a Data Source Field over every enclosing copy (Final
// Clone, 9.2) differs per outer copy: its flattened ordinal includes the outer one.
static bool flattened_data_rows(const Document& document, const Uuid& id) {
  const auto* generate = document.find_generate_modifier(id);
  if (!generate || !clones_child_sources(generate->kind)) return false;
  for (const auto& assignment : generate->cloner_effectors) {
    const auto* effector = document.find_effector(assignment.effector_id);
    if (!effector || !effector->enabled) continue;
    for (const auto& layer : effector->fields) {
      const auto* field = layer.kind == FieldLayerKind::source && layer.enabled ? document.find_field(layer.field_id) : nullptr;
      if (field && field->kind == FieldKind::data_source && layer.clone_space == FieldCloneSpace::final_clone) return true;
    }
  }
  return false;
}

bool clone_space_reaches(const Document& document, const Uuid& cloner, const Uuid& root) {
  std::vector<Uuid> pending{root};
  while (!pending.empty()) {
    const auto id = pending.back();
    pending.pop_back();
    if (flattened_data_rows(document, id)) return true;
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

// Whether every Clone-space layer under `root` reads a Data Source Field. Such a source's copies
// differ only by the row their ordinal picks, never by where they are placed (data-sources.md 9.7).
// Nested Cloners reading flattened rows keep their per-copy walk, and so do subtrees reading
// other objects (a path binding, Effectors): only their own nodes and Fields decide a copy.
static bool clone_space_reads_rows_only(const Document& document, const Uuid& root) {
  std::vector<Uuid> pending{root};
  while (!pending.empty()) {
    const auto id = pending.back();
    pending.pop_back();
    if (flattened_data_rows(document, id)) return false;
    for (const auto& target : node_dependencies(document, id))
      if (target != id && !document.find_field(target)) return false;
    if (const auto* layers = clone_space_owner(document, id) ? field_layers(document, id) : nullptr)
      for (const auto& layer : *layers) {
        if (layer.kind != FieldLayerKind::source || !layer.enabled || layer.clone_space == FieldCloneSpace::document)
          continue;
        const auto* field = document.find_field(layer.field_id);
        if (!field || field->kind != FieldKind::data_source) return false;
      }
    if (const auto* children = document.children_of(id)) pending.insert(pending.end(), children->begin(), children->end());
  }
  return true;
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
    if (reaches && clone_space_reads_rows_only(document, child)) plan.rows_only_children.push_back(child);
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
  sources.push_back({child, parent, found != child_reaches.end() && found->second,
                     std::ranges::find(rows_only_children, child) != rows_only_children.end()});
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

std::vector<DrawItem> RectangleEvaluator::clone_member_items(const CloneMemberRequest& request,
    const std::function<std::vector<DrawItem>(bool& storable)>& walk) {
  bool storable{};
  if (!request.link) return walk(storable);
  const auto same_walk = [&](const CloneMemberCacheEntry& entry) {
    return entry.parent_matrix == request.parent_matrix && entry.owner_override == request.owner_override &&
        entry.include_hidden == request.include_hidden && entry.paint_visible == request.paint_visible;
  };
  // The final ordinal names the copy under every enclosing Cloner; the nearest one follows from it.
  const auto final_ordinal = clone_space_ordinal(*request.link, true);
  {
    const std::scoped_lock lock(clone_member_lock_.mutex);
    if (const auto entry = clone_member_cache_.find(request.source);
        entry != clone_member_cache_.end() && same_walk(entry->second))
      if (const auto found = entry->second.members.find(final_ordinal);
          found != entry->second.members.end() && found->second.ordinal == request.link->ordinal)
        return found->second.items;
  }
  // Walked unlocked: a nested Cloner inside the source uses the cache too.
  auto items = walk(storable);
  if (!storable) return items;
  const std::scoped_lock lock(clone_member_lock_.mutex);
  auto& entry = clone_member_cache_[request.source];
  if (!same_walk(entry)) {
    entry.members.clear();
    entry.parent_matrix = request.parent_matrix;
    entry.owner_override = request.owner_override;
    entry.include_hidden = request.include_hidden;
    entry.paint_visible = request.paint_visible;
  }
  if (entry.members.size() >= kMaxCloneSpaceMembers) entry.members.clear();
  entry.members[final_ordinal] = {request.link->ordinal, items};
  return items;
}

void RectangleEvaluator::prune_clone_members(const Document& document,
    const std::function<bool(const Uuid&)>& changed, bool any_field_changed) {
  std::erase_if(clone_member_cache_, [&](const auto& item) {
    std::vector<Uuid> pending{item.first};
    while (!pending.empty()) {
      const auto id = pending.back();
      pending.pop_back();
      if (!document.contains_node(id) || changed(id)) return true;
      if (any_field_changed)
        for (const auto& target : node_dependencies(document, id))
          if (target != id && changed(target)) return true;
      if (const auto* children = document.children_of(id)) pending.insert(pending.end(), children->begin(), children->end());
    }
    return false;
  });
}

AffineTransform clone_space_to_source(const CloneSpaceChain& chain, FieldCloneSpace space) noexcept {
  if (space != FieldCloneSpace::final_clone) return chain.to_source;
  // An inner Cloner's copy lands at outer * inner, so its inverse composes inner first.
  AffineTransform result;
  for (const auto* link = &chain; link; link = link->outer) result = compose(result, link->to_source);
  return result;
}

}  // namespace vecto::core
