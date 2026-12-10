namespace {
bool hierarchy_transform_track(const Document& doc, const Uuid& owner) {
  return std::ranges::any_of(doc.composed_read_animation_tracks(), [&](const auto& track) {
    return track.owner == owner && track.property.starts_with("transform.") && !track.keys.empty();
  });
}
std::vector<Uuid> hierarchy_parent_chain(const Document& doc, const HierarchyTarget& target) {
  std::vector<Uuid> chain;
  for (auto parent = target.parent; parent; parent = doc.parent_of(*parent)) chain.push_back(*parent);
  chain.push_back(target.artboard);
  return chain;
}
bool hierarchy_external_motion(const Document& doc, const Uuid& owner) {
  return alembic_ancestor(doc, owner) || doc.physics.rigid_body(owner) || doc.physics.rope(owner) || doc.physics.physics_bake(owner) || doc.attachments.attachment_tag(owner);
}
std::optional<AffineTransform> hierarchy_parent_matrix(const Document& doc, const HierarchyTarget& target) {
  if (target.parent) return doc.world_matrix(*target.parent);
  const auto* board = doc.find_artboard(target.artboard);
  return board ? std::optional{affine_from(board->transform)} : std::nullopt;
}
} // namespace

HierarchyAnimationChoices HierarchyFamily::hierarchy_animation_choices(
    const std::vector<Uuid>& ids, const HierarchyTarget& target, bool new_parent, double frame) const {
  HierarchyAnimationChoices result;
  const auto roots = doc().hierarchy_roots(ids);
  if (roots.empty() || !doc().find_artboard(target.artboard) ||
      (target.parent && !doc().contains_node(*target.parent))) {
    result.disabled_reason.fill("The hierarchy target is unavailable");
    return result;
  }
  result.disabled_reason[2] = "Requires one animated child and a new compatible parent in the same space";
  const auto destination = hierarchy_parent_chain(doc(), target);
  // A freshly created, empty, static wrapper beside a single root. PHY-005:
  // such an organizational wrapper may preserve the pose of a physics root.
  const bool fresh_static_wrapper = new_parent && roots.size() == 1 && target.parent &&
      !layout_of(doc(), *target.parent) && doc().parent_of(*target.parent) == doc().parent_of(roots.front()) &&
      doc().owning_artboard(roots.front()) && doc().owning_artboard(roots.front())->id == target.artboard &&
      doc().children_of(*target.parent) && doc().children_of(*target.parent)->empty() &&
      !hierarchy_transform_track(doc(), *target.parent) &&
      !hierarchy_external_motion(doc(), *target.parent);
  bool wrapped_physics_root = false;
  for (const auto& root : roots) {
    if (maze_solution_transform_source(doc(),root)) continue;
    const auto* board = doc().owning_artboard(root);
    if (!board) continue;
    if (board->id == target.artboard && doc().parent_of(root) == target.parent) continue;
    const auto source = hierarchy_parent_chain(doc(), {board->id, doc().parent_of(root), 0});
    const auto divergent_animation = [&](const auto& chain, const auto& other) {
      return std::ranges::any_of(chain, [&](const auto& id) {
        return std::ranges::find(other, id) == other.end() && hierarchy_transform_track(doc(), id);
      });
    };
    const bool moving_space = divergent_animation(source, destination) ||
                              divergent_animation(destination, source);
    // Inherited motion on divergent branches changes the input space even for
    // unkeyed children. Shared-ancestor motion cancels and alone needs no choice.
    result.affected |= hierarchy_transform_track(doc(), root) || moving_space;
    if (layout_has_dynamic_input(doc(), root) || (target.parent &&
        (layout_of(doc(), *target.parent) || layout_has_dynamic_input(doc(), *target.parent))))
      result.disabled_reason[3] = "Responsive Layout inputs require time-varying compensation";
    if (moving_space)
      result.disabled_reason[3] = "Animated source/destination parent branches require time-varying compensation";
    if (board->id != target.artboard && doc().timeline(board->id).fps != doc().timeline(target.artboard).fps)
      result.disabled_reason[3] = "Different artboard frame rates require animation time conversion";
    const bool external_space =
        std::ranges::any_of(source, [&](const auto& id) { return hierarchy_external_motion(doc(), id); }) ||
        std::ranges::any_of(destination, [&](const auto& id) { return hierarchy_external_motion(doc(), id); });
    // Only the rigid-body root itself is physics-driven and its new parent is a
    // static fresh wrapper: static compensation preserves its start pose exactly.
    const bool preservable_physics_root = fresh_static_wrapper && !external_space &&
        doc().physics.rigid_body(root) && !doc().physics.rope(root) && !doc().physics.physics_bake(root) && !doc().attachments.attachment_tag(root);
    const bool external = hierarchy_external_motion(doc(), root) || external_space;
    if (preservable_physics_root) {
      wrapped_physics_root = true;
      result.disabled_reason[3] = "World-motion compensation is unavailable for physics or attachment-driven spaces";
    } else if (external) {
      result.affected = true;
      result.disabled_reason[0] = "Current-pose compensation is unavailable for physics or attachment-driven spaces";
      result.disabled_reason[3] = "World-motion compensation is unavailable for physics or attachment-driven spaces";
      if (alembic_parenting(doc(), roots, target)) {
        result.disabled_reason[0] = alembic_parenting_reason(doc(), roots, target, frame);
        result.disabled_reason[2] = "External Alembic motion cannot be transferred to a native parent";
        result.disabled_reason[3] = "Alembic motion requires time-varying 3D compensation; use Keep Local Animation or Bake";
      }
    }
    if (doc().effective_lock(root, LockScope::transform)) {
      result.disabled_reason[0] = "A selected transform is locked";
      result.disabled_reason[3] = result.disabled_reason[0];
    }
  }
  if (new_parent && roots.size() == 1 && target.parent &&
      !layout_of(doc(), *target.parent) && doc().parent_of(*target.parent) == doc().parent_of(roots.front()) &&
      doc().owning_artboard(roots.front())->id == target.artboard &&
      doc().children_of(*target.parent) && doc().children_of(*target.parent)->empty() &&
      hierarchy_transform_track(doc(), roots.front()) &&
      !hierarchy_transform_track(doc(), *target.parent) &&
      !doc().effective_lock(roots.front(), LockScope::transform) &&
      !wrapped_physics_root && result.disabled_reason[0].empty())
    result.disabled_reason[2].clear();
  return result;
}

bool HierarchyFamily::move_hierarchy_animated(const std::vector<Uuid>& ids,
    const HierarchyTarget& target, HierarchyAnimationMode mode, double frame, bool new_parent) {
  const auto option = static_cast<std::size_t>(mode);
  if (option >= 4 || !is_finite(frame)) return false;
  const auto choices = hierarchy_animation_choices(ids, target, new_parent, frame);
  if (!choices.disabled_reason[option].empty()) return false;
  const auto roots = doc().hierarchy_roots(ids);
  const auto bone_rests = bone_rest_records(doc(), roots);
  Document candidate = doc();
  if (alembic_parenting(doc(), roots, target)) {
    const auto sampled = sampled_document_at_frame(doc(), frame, doc().mutation_revision_, {});
    if (!candidate.hierarchy.move_hierarchy(roots, target, false)) return false;
    if (mode != HierarchyAnimationMode::keep_local) for (const auto& root : roots) {
      if (doc().parent_of(root) == target.parent && doc().owning_artboard(root)->id == target.artboard) continue;
      const auto local = alembic_reparent_local(sampled, root, target);
      if (!local) return false;
      *candidate.mutable_transform(root) = *local;
    }
    carry_bone_rest(candidate, bone_rests);
    if (!candidate.finite()) return false;
    doc() = std::move(candidate); return true;
  }
  if (new_parent && roots.size() == 1 && target.parent &&
      *doc().transform_of(*target.parent) == *doc().transform_of(roots.front())) {
    const auto current = sampled_document_at_frame(doc(), frame, doc().mutation_revision_, {});
    *candidate.mutable_transform(*target.parent) = *current->transform_of(roots.front());
  }
  const auto spaces = candidate;
  if (!candidate.hierarchy.move_hierarchy(roots, target)) return false;
  if (mode == HierarchyAnimationMode::move_to_parent) {
    *candidate.mutable_transform(*target.parent) = *doc().transform_of(roots.front());
    *candidate.mutable_transform(roots.front()) = {};
    for (auto& track : candidate.mutable_animation_tracks())
      if (track.owner == roots.front() && track.property.starts_with("transform."))
        track.owner = *target.parent;
  } else {
    const auto sampled = sampled_document_at_frame(spaces, frame, doc().mutation_revision_, {});
    const auto parent_matrix = hierarchy_parent_matrix(sampled, target);
    const auto destination_sampled = sampled_document_at_frame(candidate, frame, doc().mutation_revision_, {});
    const auto parent_inverse = parent_matrix ? inverse(*parent_matrix) : std::nullopt;
    if (mode != HierarchyAnimationMode::keep_local && !parent_inverse) return false;
    for (const auto& root : roots) {
      if (maze_solution_transform_source(doc(),root)) continue;
      const auto* board = doc().owning_artboard(root);
      if (board->id == target.artboard && doc().parent_of(root) == target.parent) continue;
      auto local = *doc().transform_of(root);
      if (mode != HierarchyAnimationMode::keep_local) {
        auto old_parent = hierarchy_parent_matrix(sampled, {board->id, doc().parent_of(root), 0});
        if (!old_parent) return false;
        if(board->id!=target.artboard && target.preserve_artboard_coordinates) {
          const auto from=inverse(affine_from(sampled->find_artboard(board->id)->transform));
          if(!from) return false;
          old_parent=compose(affine_from(sampled->find_artboard(target.artboard)->transform),compose(*from,*old_parent));
        }
        const auto layout_inverse = inverse(layout_input_matrix(destination_sampled, root));
        if (!layout_inverse) return false;
        auto prefix = compose(*layout_inverse, compose(*parent_inverse, compose(*old_parent, layout_input_matrix(sampled, root))));
        if (local.animation_space) {
          const auto& p = *local.animation_space;
          prefix = compose(prefix, {p[0], p[1], p[2], p[3], p[4], p[5]});
        }
        local.animation_space = std::array<double, 6>{prefix.a, prefix.b, prefix.c,
                                                     prefix.d, prefix.tx, prefix.ty};
      }
      *candidate.mutable_transform(root) = local;
    }
  }
  // The inner move converted each Bone's rest for the channels it wrote; convert again from
  // the original rest for the channels this mode finally keeps.
  carry_bone_rest(candidate, bone_rests);
  if (!candidate.finite()) return false;
  doc() = std::move(candidate);
  return true;
}
