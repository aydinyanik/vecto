#include "vecto/core/document.hpp"
#include "vecto/core/transform_prefix.hpp"
#include "vecto/core/knife.hpp"
#include <algorithm>
#include <unordered_map>

namespace vecto::core {
bool HierarchyFamily::is_releasable_modifier(const Uuid& id) const noexcept {
  return doc().find_group(id) || doc().find_bend(id) || doc().find_generate_modifier(id) || doc().find_boolean(id) ||
      doc().find_blend(id) || doc().find_point_generator(id);
}

bool HierarchyFamily::release_has_animation(const std::vector<Uuid>& ids) const {
  return std::ranges::any_of(doc().base_animation_tracks(), [&](const auto& track) {
    if (track.keys.empty() || !track.property.starts_with("transform.")) return false;
    return is_releasable_modifier(track.owner) && std::ranges::find(ids, track.owner) != ids.end();
  });
}

bool HierarchyFamily::release_modifiers(const std::vector<Uuid>& ids, bool preserve_animation,
    double frame, std::vector<Uuid>* promoted) {
  if (!is_finite(frame)) return false;
  std::vector<Uuid> selected;
  for (const auto& id : ids)
    if (is_releasable_modifier(id) && std::ranges::find(selected, id) == selected.end()) selected.push_back(id);
  if (selected.empty()) return false;
  std::vector<Uuid> cutter_branches;
  for (const auto& knife : selected) if (is_knife(doc(), knife))
    if (const auto* children = doc().children_of(knife); children && !children->empty())
      cutter_branches.push_back(children->back());
  // Inner-first means selected descendants are released too, without losing or
  // applying an ancestor mapping twice. No matrix inverse or decomposition.
  const auto depth = [&](Uuid id) {
    std::size_t result{};
    for (auto p = doc().parent_of(id); p; p = doc().parent_of(*p)) ++result;
    return result;
  };
  std::stable_sort(selected.begin(), selected.end(), [&](const auto& a, const auto& b) { return depth(a) > depth(b); });
  Document candidate = doc();
  for (const auto& branch : cutter_branches) if (candidate.contains_node(branch)) {
    if (!candidate.erase_nodes({branch})) return false;
  }
  std::vector<Uuid> output, affected;
  for (const auto& id : selected) {
    if (!candidate.contains_node(id)) continue;
    const auto* board = candidate.owning_artboard(id);
    const auto parent = candidate.parent_of(id);
    if (!board || candidate.effective_lock(id, LockScope::hierarchy) ||
        candidate.effective_lock(id, LockScope::transform) || candidate.physics.rigid_body(id) ||
        candidate.physics.rope(id) || candidate.physics.physics_bake(id) || candidate.attachments.attachment_tag(id)) return false;
    const auto board_id = board->id;
    const auto children = *candidate.children_of(id);
    const auto local = *candidate.transform_of(id);
    const auto sampled = preserve_animation ? TransformIntent{} :
        *sampled_document_at_frame(candidate, frame, candidate.mutation_revision(), {})->transform_of(id);
    const auto parent_tracks = candidate.base_animation_tracks();
    auto* siblings = candidate.mutable_children({board_id, parent, 0});
    if (!siblings) return false;
    const auto at = std::ranges::find(*siblings, id);
    if (at == siblings->end()) return false;
    const auto insertion = static_cast<std::size_t>(at - siblings->begin());
    for (std::size_t index = 0; index < children.size(); ++index) {
      const auto child = children[index];
      if (candidate.effective_lock(child, LockScope::hierarchy) ||
          candidate.effective_lock(child, LockScope::transform) || candidate.physics.rigid_body(child) ||
          candidate.physics.rope(child) || candidate.physics.physics_bake(child) || candidate.attachments.attachment_tag(child)) return false;
      if (parent && candidate.find_instance(*parent) &&
          !candidate.find_bend(child) && !candidate.find_generate_modifier(child)) return false;
      auto next = *candidate.transform_of(child);
      std::vector<TransformPrefix> factors;
      const auto append_affine = [&](const std::array<double, 6>& affine) {
        TransformPrefix factor; factor.id = make_uuid_v7(); factor.animation_space = affine;
        factors.push_back(std::move(factor));
      };
      std::unordered_map<std::string, Uuid> remap;
      Uuid local_id;
      if (preserve_animation) {
        if (local.animation_space) append_affine(*local.animation_space);
        for (auto factor : local.prefixes) {
          const auto old = factor.id;
          factor.id = make_uuid_v7(); remap.emplace(old.text(), factor.id);
          factors.push_back(std::move(factor));
        }
        auto editable_local = local;
        if (std::ranges::any_of(parent_tracks, [&](const auto& track) {
              return track.owner == id && track.enabled && !track.keys.empty() &&
                  std::ranges::any_of(kTransformPrefixChannels, [&](auto channel) {
                    return track.property == "transform." + std::string(channel);
                  });
            })) editable_local.affine.reset();
        auto factor = make_transform_prefix(editable_local); local_id = factor.id;
        factors.push_back(std::move(factor));
      } else {
        const auto m = affine_from(sampled);
        append_affine({m.a, m.b, m.c, m.d, m.tx, m.ty});
      }
      if (next.animation_space) append_affine(*next.animation_space);
      next.animation_space.reset();
      factors.insert(factors.end(), next.prefixes.begin(), next.prefixes.end());
      next.prefixes = std::move(factors);
      if (!valid_transform_prefixes(next)) return false;
      *candidate.mutable_transform(child) = std::move(next);
      if (preserve_animation) for (const auto& track : parent_tracks) {
        if (track.owner != id || !track.property.starts_with("transform.")) continue;
        std::string property;
        if (track.property.starts_with(kTransformPrefix)) {
          const auto tail = std::string_view(track.property).substr(kTransformPrefix.size());
          const auto found = remap.find(std::string(tail.substr(0, 36)));
          if (found == remap.end() || tail.size() <= 37) return false;
          property = transform_prefix_property(found->second, tail.substr(37));
        } else {
          const auto channel = std::string_view(track.property).substr(10);
          if (std::ranges::find(kTransformPrefixChannels, channel) == kTransformPrefixChannels.end()) return false;
          property = transform_prefix_property(local_id, channel);
        }
        auto copy = track; copy.id = make_uuid_v7(); copy.owner = child; copy.property = std::move(property);
        for (auto& key : copy.keys) key.id = make_uuid_v7();
        candidate.mutable_animation_tracks().push_back(std::move(copy));
      }
      candidate.detach(child);
      if (!candidate.attach(child, {board_id, parent, insertion + index})) return false;
      output.push_back(child); affected.push_back(child);
    }
    for (auto p = parent; p; p = candidate.parent_of(*p)) affected.push_back(*p);
    affected.push_back(id);
    if (!candidate.erase_nodes({id})) return false;
  }
  if (!candidate.finite()) return false;
  std::erase_if(output, [&](const auto& id) { return !candidate.contains_node(id); });
  output = candidate.hierarchy_roots(output);
  candidate.mutation_revision_ = doc().mutation_revision_;
  candidate.mark_changed(std::move(affected), true);
  doc() = std::move(candidate);
  if (promoted) *promoted = std::move(output);
  return true;
}
} // namespace vecto::core
