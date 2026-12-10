#include "vecto/core/document.hpp"
#include "vecto/core/maze_solution_space.hpp"
#include "vecto/core/layout.hpp"
#include "vecto/core/alembic_hierarchy.hpp"
#include "vecto/core/attachment.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/fluid_intent.hpp"
#include "vecto/core/physics.hpp"
#include "vecto/core/physics_constraint.hpp"
#include "vecto/core/rope.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/point_population.hpp"
#include "vecto/core/hierarchy_animation.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace vecto::core {

std::vector<Uuid> HierarchyFamily::duplicate_hierarchy(const std::vector<Uuid>& ids,
                                                       const HierarchyTarget& target, std::string* error, bool link_audio_chains) {
  if (error) error->clear();
  Document candidate = doc();
  Document::CopyIds copied;
  auto result = doc().copy_hierarchy_into(candidate, ids, target, nullptr, link_audio_chains, nullptr, &copied);
  if (result.empty()) return {};
  // A copied character keeps playing its clips, sharing their sources.
  candidate.copy_animation_clips(copied);
  doc() = std::move(candidate);
  return result;
}

namespace {

// A Bone's captured rest is expressed in its own Transform channels: Reset Pose and the
// retarget pose write it there. When a hierarchy move rewrites those channels for a new
// parent, the rest moves with them; a move that keeps the channels (adding an
// animation-space prefix instead) keeps it.
struct BoneRestRecord final {
  Uuid id;
  TransformIntent transform;
  BoneRest rest;
};

std::vector<BoneRestRecord> bone_rest_records(const Document& document, const std::vector<Uuid>& roots) {
  std::vector<BoneRestRecord> records;
  for (const auto& root : roots) {
    const auto* bone = bone_of(document, root);
    const auto* transform = document.transform_of(root);
    if (bone && transform) records.push_back({root, *transform, bone->rest});
  }
  return records;
}

AffineTransform channel_frame(TransformIntent value) {
  value.animation_space.reset();
  value.prefixes.clear();
  return affine_from(value);
}

void carry_bone_rest(Document& document, const std::vector<BoneRestRecord>& records) {
  for (const auto& record : records) {
    auto* bone = mutable_bone_of(document, record.id);
    const auto* transform = document.transform_of(record.id);
    const auto old_inverse = inverse(channel_frame(record.transform));
    if (!bone || !transform || !old_inverse) continue;
    auto rest_frame = record.transform;
    rest_frame.position = record.rest.position;
    rest_frame.rotation = record.rest.rotation;
    rest_frame.affine.reset();
    const auto change = compose(channel_frame(*transform), *old_inverse);
    const auto moved = decompose(compose(change, channel_frame(rest_frame)), transform->origin);
    if (!moved) continue;
    // Keep the rest's turns beside the Bone's own rotation, so limits measured from rest do not jump.
    const double expected = record.rest.rotation + transform->rotation - record.transform.rotation;
    const double rotation = moved->rotation + 360.0 * std::round((expected - moved->rotation) / 360.0);
    bone->rest = {moved->position, rotation};
  }
}

}  // namespace

bool HierarchyFamily::move_hierarchy(const std::vector<Uuid>& ids,
                                     const HierarchyTarget& target, bool preserve_current) {
  const auto roots = doc().hierarchy_roots(ids);
  const auto* target_board = doc().find_artboard(target.artboard);
  auto* destination = doc().mutable_children(target);
  if (roots.empty() || !target_board || !destination ||
      target.index > destination->size()) return false;
  if (target_board->locks.contains(LockScope::hierarchy)) return false;
  const auto bone_rests = bone_rest_records(doc(), roots);
  const auto resulting_board = [&](Uuid id) -> std::optional<Uuid> {
    auto cursor=std::optional{id};
    while(cursor) {
      if(std::ranges::find(roots,*cursor)!=roots.end()) return target.artboard;
      cursor=doc().parent_of(*cursor);
    }
    const auto* board=doc().owning_artboard(id);return board?std::optional{board->id}:std::nullopt;
  };
  for(const auto& hinge:doc().physics_constraints_) if(hinge.enabled) {
    const auto board=resulting_board(hinge.id);
    for(const auto* endpoint:{&hinge.a,&hinge.b}) if(endpoint->owner) {
      const auto other=resulting_board(*endpoint->owner);
      if(board&&other&&board!=other)return false;
    }
  }
  for(const auto& r:doc().ropes_)if(r.enabled)for(const auto& a:r.attachments)if(a.target.owner) {
    const auto board=resulting_board(r.owner),other=resulting_board(*a.target.owner);
    if(board&&other&&board!=other)return false;
  }
  std::vector<PhysicsConstraintIntent> moved_world_pivots;
  for(const auto& hinge:doc().physics_constraints_) {
    const auto* old_board=doc().owning_artboard(hinge.id);
    const auto next=resulting_board(hinge.id);
    if(!old_board||!next||old_board->id==*next)continue;
    const auto* new_board=doc().find_artboard(*next);if(!new_board)return false;
    const auto inv=inverse(affine_from(new_board->transform));if(!inv)return false;
    auto copy=hinge;
    const auto conversion=target.preserve_artboard_coordinates ? AffineTransform{} :
        compose(*inv,affine_from(old_board->transform));
    for(auto* e:{&copy.a,&copy.b})if(!e->owner)e->offset=transform_point(conversion,e->offset);
    if(!valid_constraint(copy))return false;
    moved_world_pivots.push_back(std::move(copy));
  }
  if (target.parent) {
    if (const auto* group = doc().find_group(*target.parent); group && group->composition) return false;
    if (doc().find_instance(*target.parent) &&
        std::ranges::any_of(roots, [&](const Uuid& root) {
          return !doc().find_bend(root) && !doc().find_generate_modifier(root);
        }))
      return false;
  }
  if (target.parent && doc().effective_lock(*target.parent, LockScope::hierarchy, true)) return false;
  for (const auto& root : roots) {
    if (doc().effective_lock(root, LockScope::hierarchy)) return false;
    // Refuse before any root is detached: attach() failing later would orphan the roots.
    if (!doc().can_attach(root, target.parent)) return false;
    auto cursor = target.parent;
    while (cursor) {
      if (*cursor == root) return false;
      cursor = doc().parent_of(*cursor);
    }
    for (const auto& blend : doc().blends_) {
      if (blend.spine != root) continue;
      cursor = target.parent;
      while (cursor) {
        if (*cursor == blend.id) return false;
        cursor = doc().parent_of(*cursor);
      }
    }
  }
  AffineTransform parent_world = affine_from(target_board->transform);
  if (target.parent) {
    const auto value = doc().world_matrix(*target.parent);
    if (!value) return false;
    parent_world = *value;
  }
  const auto parent_inverse = inverse(parent_world);
  std::vector<std::optional<TransformIntent>> converted;
  const bool external_spatial = alembic_parenting(doc(), roots, target);
  for (const auto& root : roots) {
    if (!preserve_current) { converted.push_back(std::nullopt); continue; }
    if (maze_solution_transform_source(doc(),root)) {
      converted.push_back(std::nullopt);
      continue; // Reparenting does not change the referenced Maze input space.
    }
    const auto* source_board = doc().owning_artboard(root);
    if (source_board && source_board->id == target.artboard &&
        doc().parent_of(root) == target.parent) {
      // Reordering does not change spaces. Preserve authored TRS/affine exactly,
      // including keyed base values and non-invertible parent transforms.
      converted.push_back(std::nullopt);
      continue;
    }
    if (external_spatial) {
      auto local = alembic_reparent_local(doc(), root, target);
      if (!local) return false;
      converted.push_back(std::move(local)); continue;
    }
    if (!parent_inverse) return false;
    auto world = doc().world_matrix(root);
    if (world && source_board && source_board->id!=target.artboard && target.preserve_artboard_coordinates) {
      const auto from=inverse(affine_from(source_board->transform));
      if(!from) return false;
      world=compose(affine_from(target_board->transform),compose(*from,*world));
    }
    const auto* old = doc().transform_of(root);
    if (!world || !old) return false;
    const auto local_matrix = compose(*parent_inverse, *world);
    auto local = decompose(local_matrix, old->origin);
    if (!local) return false;
    // Reparenting is structural and must preserve the exact affine mapping.
    // Keeping only a trigonometric decomposition introduced tiny visible jumps
    // when objects were wrapped by procedural modifiers.
    local->affine = std::array<double, 6>{
        local_matrix.a, local_matrix.b, local_matrix.c,
        local_matrix.d, local_matrix.tx, local_matrix.ty};
    converted.push_back(*local);
  }
  std::size_t insertion = target.index;
  std::size_t removed_before{};
  for (const auto& root : roots) {
    if (doc().parent_of(root) == target.parent) {
      const auto* siblings = target.parent ? doc().children_of(*target.parent)
                                           : &doc().find_artboard(target.artboard)->children;
      const auto found = std::ranges::find(*siblings, root);
      if (found != siblings->end() &&
          static_cast<std::size_t>(found - siblings->begin()) < target.index)
        ++removed_before;
    }
  }
  insertion -= std::min(insertion, removed_before);
  std::vector<Uuid> affected = roots;
  const auto append_ancestor_chain = [&](std::optional<Uuid> cursor) {
    while (cursor) {
      if (std::ranges::find(affected, *cursor) == affected.end())
        affected.push_back(*cursor);
      cursor = doc().parent_of(*cursor);
    }
  };
  for (const auto& root : roots) append_ancestor_chain(doc().parent_of(root));
  append_ancestor_chain(target.parent);
  std::optional<Document> layout_before;
  if ((target.parent && layout_of(doc(), *target.parent)) ||
      std::ranges::any_of(doc().groups_, [](const auto& g) { return g.composition.has_value(); })) layout_before = doc();
  const auto rollback_layout = [&] { if (layout_before) doc() = std::move(*layout_before); return false; };
  for (const auto& root : roots) doc().detach(root);
  for(const auto& root:roots)if(auto* tag=doc().mutable_find<AttachmentTag>(root))tag->parent_bounds.reset();
  for (std::size_t index = 0; index < roots.size(); ++index) {
    if (converted[index]) {
      auto* transform = doc().mutable_transform(roots[index]);
      if (!transform) return rollback_layout();
      *transform = *converted[index];
    }
    if (!doc().attach(roots[index],
                {target.artboard, target.parent, insertion + index}))
      return rollback_layout();
  }
  for (std::size_t index = 0; index < roots.size(); ++index) if (converted[index] && layout_managed(doc(), roots[index])) {
    const auto input_inverse = inverse(layout_input_matrix(doc(), roots[index]));
    if (!input_inverse) return rollback_layout();
    const auto local = compose(*input_inverse, affine_from(*converted[index]));
    auto* transform = doc().mutable_transform(roots[index]);
    const auto decomposed = decompose(local, transform->origin);
    if (!decomposed) return rollback_layout();
    *transform = *decomposed;
    transform->affine = std::array<double,6>{local.a,local.b,local.c,local.d,local.tx,local.ty};
  }
  const auto physics_tags = doc().rigid_bodies_;
  for(const auto& copy:moved_world_pivots) {
    auto* current=doc().mutable_find<PhysicsConstraintIntent>(copy.id);
    current->a=copy.a;current->b=copy.b;
  }
  for (const auto& body : physics_tags) {
    const auto* board = doc().owning_artboard(body.owner);
    if (board && !doc().physics.physics_world(board->id)) (void)doc().physics.set_rigid_body(body);
  }
  for(const auto& r:doc().ropes_)if(const auto* b=doc().owning_artboard(r.owner);b&&!doc().physics.physics_world(b->id)) {
    PhysicsWorldIntent w;w.artboard=b->id;w.start_frame=doc().timeline(b->id).playback_start;(void)doc().physics.set_physics_world(w);
  }
  for(const auto& f:doc().fluids_)if(const auto* b=doc().owning_artboard(f.owner);b&&!doc().physics.physics_world(b->id)) {
    PhysicsWorldIntent w;w.artboard=b->id;w.origin={b->width*.5,b->height*.5};w.start_frame=doc().timeline(b->id).playback_start;(void)doc().physics.set_physics_world(w);
  }
  carry_bone_rest(doc(), bone_rests);
  doc().mark_changed(std::move(affected), true);
  if (layout_before && !doc().finite()) return rollback_layout();
  return true;
}

#include "hierarchy_animation.inc"

}  // namespace vecto::core
