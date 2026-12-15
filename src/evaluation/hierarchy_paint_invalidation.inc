// Paint-only edits keep geometry caches. A branch re-evaluates only when its
// compositing scope appears, disappears or changes, when a deformer changed,
// or when a blend interpolates the changed paint.
for (const auto& id : changed) {
  bool compositing_changed = false;
  if (const auto* object = document.object_of(id)) {
    const auto* group = document.find_group(id);
    const bool linear = group && group->blend_math == GroupBlendMath::linear;
    const bool expected_scope = object->opacity != 1.0 ||
        (object->blend_mode != BlendMode::normal && object->blend_mode != BlendMode::pass_through) ||
        (object->blend_mode == BlendMode::normal && group != nullptr) || linear;
    const auto existing = std::ranges::find_if(scene_.items.view(), [&](const DrawItem& item) {
      return std::ranges::any_of(item.composite_scopes,
          [&](const ObjectCompositeScope& scope) { return scope.object == id; });
    });
    const bool has_scope = existing != scene_.items.view().end();
    compositing_changed = expected_scope != has_scope;
    if (expected_scope && has_scope) {
      const auto scope = std::ranges::find(existing->composite_scopes, id, &ObjectCompositeScope::object);
      // A generated image's scope also carries Effector opacity, so it cannot be compared.
      compositing_changed = scope == existing->composite_scopes.end() ||
          (existing->generated_instance && composites_effector_opacity(*existing)) ||
          scope->opacity != object->opacity || scope->linear_blend != linear ||
          (scope->blend_mode != object->blend_mode &&
           !(linear && object->blend_mode == BlendMode::pass_through && scope->blend_mode == BlendMode::normal));
    }
  }
  bool blended = false;
  for (std::optional<Uuid> cursor{id}; cursor && !blended; cursor = document.parent_of(*cursor))
    blended = document.find_blend(*cursor) != nullptr;
  if (compositing_changed || blended || document.find_bend(id)) mark_branch(id);
}
