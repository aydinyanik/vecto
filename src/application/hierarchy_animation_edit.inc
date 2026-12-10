bool HierarchyCommands::stage_hierarchy_move(Document& candidate, const std::vector<Uuid>& ids,
    const HierarchyTarget& target, bool new_parent, bool completed_gesture) {
  if (!editor_.session_.document_open || editor_.session_.text_edit) return false;
  const auto roots = candidate.hierarchy_roots(ids);
  const auto outer = target.parent ? candidate.parent_of(*target.parent) : std::nullopt;
  const bool transfer_layout = new_parent && target.parent && outer && roots.size() == 1 &&
      layout_of(candidate, *outer) && !layout_of(candidate, *target.parent) &&
      candidate.parent_of(roots.front()) == outer;
  Rect measurement;
  if (transfer_layout) {
    // The just-created empty wrapper must not take a second flow slot before
    // replacing the source. This also avoids fitting its empty enrollment box.
    if (!candidate.set_layout_property(*target.parent, "layout_item.managed", false)) return false;
    const auto layout = evaluate_layout(candidate, *outer);
    const auto* item = layout.item(roots.front());
    measurement = item ? item->measurement : capture_layout_frame(candidate, roots.front());
  }
  const auto finish = [&](bool moved, HierarchyAnimationMode mode) {
    if (!moved) return false;
    return !transfer_layout || candidate.transfer_layout_item(roots.front(), *target.parent,
        measurement, editor_.timeline_.current_frame, mode == HierarchyAnimationMode::preserve_current ||
        mode == HierarchyAnimationMode::preserve_world);
  };
  prepare_layout_enrollment(candidate, ids, target);
  const auto choices = candidate.hierarchy.hierarchy_animation_choices(ids, target, new_parent, editor_.timeline_.current_frame);
  if (!choices.affected) return finish(transfer_layout
      ? candidate.hierarchy.move_hierarchy_animated(ids, target, HierarchyAnimationMode::preserve_current, editor_.timeline_.current_frame, new_parent)
      : candidate.hierarchy.move_hierarchy(ids, target), HierarchyAnimationMode::preserve_current);
  if (editor_.session_.transaction && !completed_gesture) return false; // Only a completed drop may ask during a gesture.
  const bool had_transaction=editor_.session_.transaction.has_value();
  // Validate structure before asking. The probe and wrapper are never published.
  auto probe = candidate;
  if (!probe.hierarchy.move_hierarchy(ids, target, false)) return false;
  const auto revision = editor_.session_.document.mutation_revision();
  const auto session = editor_.session_.document_session_generation;
  const auto selection = editor_.session_.selection;
  const auto frame = editor_.timeline_.current_frame;
  const auto history = editor_.session_.history_revision;
  std::optional<HierarchyAnimationMode> choice = HierarchyAnimationMode::preserve_current;
  if (hierarchy_animation_prompt) choice = hierarchy_animation_prompt(choices);
  if (!choice || !editor_.session_.document_open || editor_.session_.transaction.has_value()!=had_transaction || editor_.session_.text_edit ||
      session != editor_.session_.document_session_generation || revision != editor_.session_.document.mutation_revision() ||
      selection != editor_.session_.selection || frame != editor_.timeline_.current_frame || history != editor_.session_.history_revision) return false;
  return finish(candidate.hierarchy.move_hierarchy_animated(ids, target, *choice, frame, new_parent), *choice);
}
