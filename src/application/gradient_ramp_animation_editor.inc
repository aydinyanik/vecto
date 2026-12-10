namespace {
const std::vector<GradientStop>* gradient_edit_stops(const Document& document,
    const AppearanceEntrySelection& selection, bool path) {
  const auto* entries = document.appearance.appearance_entries(selection.target);
  if (!entries) return nullptr;
  const auto found = std::ranges::find(*entries, selection.entry, &AppearanceEntry::id);
  if (found == entries->end()) return nullptr;
  if (path) return found->path_length_material ? &found->path_length_material->stops : nullptr;
  return found->kind == AppearanceEntryKind::fill &&
      found->material.type != FillMaterialType::solid &&
      found->material.type != FillMaterialType::unknown ? &found->material.stops : nullptr;
}
}

ActionResult AppearanceCommands::edit_gradient_ramp(const std::vector<AppearanceEntrySelection>& entries,
    bool path, std::string label, const std::function<bool(Document&)>& edit, bool offsets_only) {
  if (!editor_.session_.document_open || entries.empty()) return failure("select an editable gradient first");
  if (auto routed = editor_.swatches.route_linked_gradient(entries, path, label,
          [&](Document& scratch, const AppearanceEntrySelection&) { return edit(scratch); }))
    return *routed;
  Document candidate = editor_.session_.document;
  if (!edit(candidate)) return failure("gradient edit rejected: check locks or removed animated stops");
  std::vector<AnimationPropertyAddress> addresses;
  std::vector<Uuid> owners;
  for (const auto& entry : entries) {
    const auto* stops = gradient_edit_stops(candidate, entry, path);
    if (!stops) return failure("gradient entry is missing");
    owners.push_back(entry.target.id);
    for (const auto& stop : *stops) {
      addresses.push_back({entry.target.id, gradient_stop_animation_property(entry.entry, stop.id, "offset", path)});
      // Arrangements can move section shapes between stops (Reverse) or stage displayed
      // shape values; key a shape only where it changed an existing stop's base, so
      // Auto Key does not add unchanged shape tracks.
      for (const auto field : {"interpolation", "midpoint"}) {
        AnimationPropertyAddress shape{entry.target.id, gradient_stop_animation_property(entry.entry, stop.id, field, path)};
        const auto previous = animation_base_value(editor_.session_.document, shape.owner, shape.property);
        if (previous && previous != animation_base_value(candidate, shape.owner, shape.property))
          addresses.push_back(std::move(shape));
      }
      if (!offsets_only)
        addresses.push_back({entry.target.id, gradient_stop_animation_property(entry.entry, stop.id, "color", path)});
    }
  }
  if (!editor_.key_component_edits(candidate, addresses)) return failure("gradient animation edit rejected atomically");
  if (candidate == editor_.session_.document) return success();
  const auto before = editor_.session_.transaction ? std::optional<Snapshot>{} : std::optional<Snapshot>{editor_.snapshot()};
  publish_component_edit(editor_.session_.document, std::move(candidate), owners);
  editor_.evaluation_.set_quality(editor_.session_.transaction ? EvaluationQuality::interactive : EvaluationQuality::preview);
  editor_.evaluate();
  if (before) editor_.push_history(std::move(label), *before);
  return success();
}

ActionResult AppearanceCommands::arrange_gradient_components(const AppearanceEntrySelection& entry,
    GradientStopArrangement arrangement, bool path) {
  if (arrangement != GradientStopArrangement::even && arrangement != GradientStopArrangement::reverse &&
      arrangement != GradientStopArrangement::double_cycle) return failure("unknown gradient arrangement");
  if (auto routed = editor_.swatches.route_linked_gradient({entry}, path, "Arrange Gradient Stops",
          [&](Document& scratch, const AppearanceEntrySelection& staged) {
            return path ? scratch.appearance.arrange_path_gradient_stops(staged, arrangement)
                        : scratch.appearance.arrange_gradient_stops(staged, arrangement);
          }))
    return *routed;
  return edit_gradient_ramp({entry}, path, "Arrange Gradient Stops", [&](Document& candidate) {
    const auto* stops = gradient_edit_stops(editor_.session.evaluated_document(), entry, path);
    if (!stops || stops->size() < 2 ||
        (arrangement == GradientStopArrangement::double_cycle && stops->size() > 128)) return false;
    // Stage only the channel being edited. Color stays authored, with its track.
    for (const auto& stop : *stops) {
      const AnimationPropertyAddress address{entry.target.id,
          gradient_stop_animation_property(entry.entry, stop.id, "offset", path)};
      if (!animation_component_editable(candidate, address)) return false;
      if (path) (void)candidate.appearance.move_path_gradient_stops({{entry, stop.id}}, stop.offset);
      else (void)candidate.appearance.move_gradient_stop(entry, stop.id, stop.offset);
      // Reverse moves section shapes; stage their displayed values too.
      for (const auto field : {"interpolation", "midpoint"}) {
        const auto property = gradient_stop_animation_property(entry.entry, stop.id, field, path);
        const auto binding = bind_authored_property(property);
        const auto value = binding.property ? bound_value(binding, editor_.session.evaluated_document(), entry.target.id)
                                            : std::nullopt;
        if (!value || !animation_component_editable(candidate, {entry.target.id, property}) ||
            !assign_bound(binding, candidate, entry.target.id, *value)) return false;
      }
    }
    // An already-even ramp is still a valid Auto Key edit at a new frame.
    if (path) (void)candidate.appearance.arrange_path_gradient_stops(entry, arrangement);
    else (void)candidate.appearance.arrange_gradient_stops(entry, arrangement);
    return true;
  }, true);
}
