namespace {
const std::vector<FreeformGradientPoint>* freeform_edit_points(
    const Document& document, const AppearanceEntrySelection& selection) {
  const auto* entries = document.appearance.appearance_entries(selection.target);
  if (!entries) return nullptr;
  const auto entry = std::ranges::find(*entries, selection.entry, &AppearanceEntry::id);
  return entry != entries->end() && entry->kind == AppearanceEntryKind::fill
      ? &entry->material.freeform_points : nullptr;
}
}

ActionResult AppearanceCommands::add_freeform_gradient_point(const AppearanceEntrySelection& entry,
    Point uv, Color color, double opacity) {
  if (!editor_.session_.document_open) return failure("cannot edit a closed document");
  const auto* current = freeform_edit_points(editor_.session_.document, entry);
  if (!current) return failure("free-form fill is missing");
  auto points = *current;
  const auto id = make_uuid_v7();
  points.push_back({id, uv, color, opacity});
  const auto before = editor_.session_.transaction ? std::optional<Snapshot>{} : std::optional<Snapshot>{editor_.snapshot()};
  if (!editor_.session_.document.appearance.set_freeform_gradient_points(entry, points))
    return failure("free-form gradients support 4–16 editable points");
  select_freeform_points(entry, {id});
  editor_.evaluation_.set_quality(editor_.session_.transaction ? EvaluationQuality::interactive : EvaluationQuality::preview);
  editor_.evaluate();
  if (before) editor_.push_history("Add Gradient Point", *before);
  return success();
}

ActionResult AppearanceCommands::clone_freeform_gradient_point(const AppearanceEntrySelection& entry, const Uuid& point) {
  if (!editor_.session_.document_open) return failure("cannot edit a closed document");
  const auto before = editor_.session_.transaction ? std::optional<Snapshot>{} : std::optional<Snapshot>{editor_.snapshot()};
  const auto id = editor_.session_.document.appearance.clone_freeform_gradient_point(entry, point);
  if (id.text().empty()) return failure("gradient point cannot be cloned (maximum 16 points)");
  select_freeform_points(entry, {id});
  editor_.evaluation_.set_quality(editor_.session_.transaction ? EvaluationQuality::interactive : EvaluationQuality::preview);
  editor_.evaluate();
  if (before) editor_.push_history("Clone Gradient Point", *before);
  return success();
}

ActionResult AppearanceCommands::delete_freeform_gradient_points(const AppearanceEntrySelection& entry, const std::vector<Uuid>& ids) {
  if (!editor_.session_.document_open) return failure("cannot edit a closed document");
  const auto* current = freeform_edit_points(editor_.session_.document, entry);
  if (!current || ids.empty()) return failure("select gradient points first");
  auto points = *current;
  std::erase_if(points, [&](const auto& p) { return std::ranges::find(ids, p.id) != ids.end(); });
  const auto before = editor_.session_.transaction ? std::optional<Snapshot>{} : std::optional<Snapshot>{editor_.snapshot()};
  if (!editor_.session_.document.appearance.set_freeform_gradient_points(entry, points)) return failure("keep at least four gradient points");
  select_freeform_points(entry, {});
  editor_.evaluation_.set_quality(editor_.session_.transaction ? EvaluationQuality::interactive : EvaluationQuality::preview);
  editor_.evaluate();
  if (before) editor_.push_history("Delete Gradient Points", *before);
  return success();
}

ActionResult AppearanceCommands::edit_freeform_gradient_points(const AppearanceEntrySelection& entry,
    const std::vector<FreeformGradientPoint>& values, std::string_view field) {
  if (!editor_.session_.document_open || values.empty()) return failure("select gradient points first");
  if (field == "color") {
    std::vector<AnimationSample> colors;
    for (const auto& point : values) colors.push_back({{}, entry.target.id,
        freeform_point_animation_property(entry.entry, point.id, "color"), point.color});
    return editor_.colors.edit_color_values(colors, "Set Gradient Point Color");
  }
  if (field != "u" && field != "v" && field != "uv" && field != "opacity")
    return failure("unknown gradient point channel");
  const auto* current = freeform_edit_points(editor_.session_.document, entry);
  if (!current) return failure("free-form fill is missing");
  auto points = *current;
  std::vector<AnimationPropertyAddress> addresses;
  for (const auto& value : values) {
    const auto found = std::ranges::find(points, value.id, &FreeformGradientPoint::id);
    if (found == points.end()) return failure("gradient point is missing");
    const auto edit = [&](std::string_view channel, double& target, double next) {
      target = next;
      addresses.push_back({entry.target.id, freeform_point_animation_property(entry.entry, value.id, channel)});
    };
    if (field == "u" || field == "uv") edit("u", found->uv.x, value.uv.x);
    if (field == "v" || field == "uv") edit("v", found->uv.y, value.uv.y);
    if (field == "opacity") edit("opacity", found->opacity, value.opacity);
  }
  Document candidate = editor_.session_.document;
  if (!candidate.appearance.set_freeform_gradient_points(entry, points) || !editor_.key_component_edits(candidate, addresses))
    return failure("gradient point edit rejected atomically");
  if (candidate == editor_.session_.document) return success();
  const auto before = editor_.session_.transaction ? std::optional<Snapshot>{} : std::optional<Snapshot>{editor_.snapshot()};
  publish_component_edit(editor_.session_.document, std::move(candidate), {entry.target.id});
  editor_.evaluation_.set_quality(editor_.session_.transaction ? EvaluationQuality::interactive : EvaluationQuality::preview);
  editor_.evaluate();
  if (before) editor_.push_history("Edit Gradient Points", *before);
  return success();
}
