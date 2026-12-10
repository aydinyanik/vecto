ActionResult FieldCommands::drop_field_object(const Uuid& source, std::vector<FieldLayerInsertion> destinations,
                                              std::vector<std::string> targets) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit) return failure("Cannot drop a Field during an active edit");
  const bool curve = editor_.session_.document.find_path(source) || editor_.session_.document.find_primitive(source) ||
      editor_.session_.document.splines_3d.find(source);
  const bool image = is_image_field_source(editor_.session_.document, source);
  if ((!curve && !image && !editor_.session_.document.find_field(source)) || destinations.empty())
    return failure("Drop a Field, path, primitive, Image, Paint Layer or Drawing Layer");
  Document candidate = editor_.session_.document; std::vector<Uuid> owners;
  for (const auto& destination : destinations) {
    const auto& owner = destination.owner;
    if (std::ranges::find(owners, owner) != owners.end() || !field_owner_editable(candidate, owner))
      return failure("The Field list belongs to a locked or unavailable owner");
    const auto* original = field_layers(candidate, owner);
    if (!original) return failure("The Field list is unavailable");
    if (destination.parent) {
      const auto* parent = find_field_layer(*original, *destination.parent);
      if (!parent || parent->kind != FieldLayerKind::group) return failure("The Field group is unavailable");
    }
    const auto siblings = std::ranges::count(*original, destination.parent, &FieldAssignment::parent_id);
    if (destination.index > static_cast<std::size_t>(siblings)) return failure("The Field insertion gap is unavailable");
    Uuid field = source;
    if (curve || image) {
      const bool fx = candidate.surface_materials.find_tag(owner) || field_effect_definition(candidate, owner).has_value();
      const auto* board = candidate.owning_artboard(fx ? source : owner);
      const auto* children = fx && board ? &board->children : candidate.children_of(owner);
      if (!board || !children) return failure("The Field host is unavailable");
      field = candidate.create_field(image ? FieldKind::image : FieldKind::path,
          {board->id, fx ? std::nullopt : std::optional{owner}, children->size()});
      const auto* created = candidate.find_field(field);
      if (!created) return failure("Could not create the Field");
      auto replacement = *created;
      if (image) replacement.image_reference = source;
      else replacement.path_reference = source;
      if (!candidate.replace_field(field, std::move(replacement))) return failure("Could not set the Field input");
    }
    if (!candidate.assign_field(owner, field)) return failure("The Field could not be assigned");
    auto* layers = mutable_field_layers(candidate, owner);
    auto added = std::move(layers->back()); layers->pop_back();
    added.parent_id = destination.parent;
    if (!candidate.find_field(owner) || !targets.empty()) added.target_properties = material_field_targets(candidate, owner, targets);
    if (candidate.find_field(owner) && added.target_properties != std::vector<std::string>{"field.time.phase"}) added.high = 1;
    auto insertion = layers->end(); std::size_t sibling = 0;
    for (auto it = layers->begin(); it != layers->end(); ++it)
      if (it->parent_id == destination.parent && sibling++ == destination.index) { insertion = it; break; }
    layers->insert(insertion, std::move(added));
    // Canonical preorder keeps layer order identical to the visible tree even
    // when an earlier append left descendants interleaved with other branches.
    std::vector<FieldAssignment> ordered; ordered.reserve(layers->size());
    const auto append = [&](auto&& self, const std::optional<Uuid>& parent) -> void {
      for (const auto& layer : *layers) if (layer.parent_id == parent) {
        ordered.push_back(layer); if (layer.kind == FieldLayerKind::group) self(self, layer.id);
      }
    }; append(append, std::nullopt); *layers = std::move(ordered);
    owners.push_back(owner);
  }
  if (!candidate.finite()) return failure("The Field drop would create an invalid reference or hierarchy");
  const auto before = editor_.snapshot(); editor_.session_.document = std::move(candidate);
  if (!editor_.session_.document.surface_materials.find_tag(owners.front()) && !field_effect_definition(editor_.session_.document, owners.front())) (void)editor_.session.set_selection(owners, owners.front(), false);
  editor_.evaluate();
  for (const auto& owner : owners)
    if (editor_.session_.document.physics.find_physics_force(owner) || editor_.session_.document.physics.find_physics_constraint(owner)) editor_.timeline_.playing = false;
  editor_.push_history(image ? "Create and assign Image Field" : curve ? "Create and assign Path Field" : "Assign Field", before);
  return success();
}
