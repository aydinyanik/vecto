bool prepare_field_source(const EvalContext& eval, const Document& document, const Document& selection_document,
    AffineTransform owner_inverse, const FieldAssignment& assignment,
    PreparedField& item, bool snapshot, double frame, std::size_t depth = 0) {
  item.assignment = assignment;
  if (assignment.kind != FieldLayerKind::source) return true;
  if (depth > kMaxTimeFieldDepth) return false;
  const auto* field = document.find_field(assignment.field_id);
  const auto authored_world = field ? document.world_matrix(field->id) : std::nullopt;
  if (!field || !authored_world) return false;
  // A Field inside an Instance's source is placed with that Instance, like the rest of its source.
  const auto instance_placement = instance_field_placement(document, eval.instance_placements.get(), field->id);
  const std::optional<AffineTransform> world =
      instance_placement ? compose(*instance_placement, *authored_world) : *authored_world;
  // Clone space samples as if the consumer were authored where its copy is placed. Nested
  // Time Field layers inherit the owner frame, so only the outermost layer applies it.
  std::optional<AffineTransform> clone_to_source;
  if (depth == 0 && eval.clone_space && assignment.clone_space != FieldCloneSpace::document) {
    clone_to_source = clone_space_to_source(*eval.clone_space, assignment.clone_space);
    owner_inverse = compose(owner_inverse, *clone_to_source);
  }
  item.intent = field;
  if (depth == 0) item.point_sampling = assignment.point_sampling;
  item.repeat = eval.repeat;
  item.transform = compose(owner_inverse, *world);
  item.document = &selection_document;
  item.world = *world;
  item.inverse_transform = inverse(item.transform);
  if (field->kind != FieldKind::selection_set && field->kind != FieldKind::index &&
      field->kind != FieldKind::time && field->kind != FieldKind::sound && field->kind != FieldKind::point &&
      field->kind != FieldKind::particle_property && field->kind != FieldKind::object &&
      field->kind != FieldKind::curvature && field->kind != FieldKind::growth &&
      field->kind != FieldKind::automata_data && field->kind != FieldKind::data_source && !item.inverse_transform) return false;
  if (field->kind == FieldKind::selection_set)
    item.selection = std::make_shared<const InputRestriction>(InputRestriction::compile_rows(
        selection_document, field->id, field->input, document_selection_sets(selection_document)));
  if (field->kind == FieldKind::path && field->path_reference &&
      field->path_data.output != PathFieldOutput::influence) {
    // Curve data has its own world-space reference; Influence below is untouched.
    const auto owner_world = inverse(owner_inverse);
    if (!owner_world) return false;
    item.path_data = PreparedPathField::prepare(eval, document, *field, *owner_world, owner_inverse);
    item.path_frame = spatial_path_frame(document, *field->path_reference, *world);
    if (!item.path_data) return false;
  } else if (field->kind == FieldKind::path && field->path_reference) {
    const auto field_inverse = inverse(*world);
    if (!field_inverse) return false;
    const auto path = path_field_curve_reference(eval, document, *field->path_reference, *field_inverse);
    if (!path) return false;
    item.reference = path_field_reference(*path, {}, *field);
    item.path_frame = spatial_path_frame(document, *field->path_reference, *world);
    if (item.path_frame)
      item.path_spline = PathFieldSpline3D::prepare(document, *field->path_reference, *item.path_frame);
    // Radius driven per pixel: an untrimmed Influence reads the same on the GPU as curve data does.
    // Influence keeps its CPU map everywhere else, including a trimmed or remapped curve.
    if (depth <= kMaximumGpuParameterDepth && field_drives_parameter(*field, kFieldPathRadius) && field->path_start <= 0.0 &&
        field->path_end >= 1.0 && field->path_offset == 0.0 && identity_field_remap(field->path_along_remap)) {
      const auto owner_world = inverse(owner_inverse);
      if (owner_world) item.path_influence = PreparedPathField::prepare_influence(eval, document, *field, *owner_world, owner_inverse);
    }
  }
  if (field->kind == FieldKind::image || field->kind == FieldKind::color_range || field->kind == FieldKind::depth_ai) item.image = prepare_image_field(eval, document, owner_inverse, *field, frame);
  if (field->kind == FieldKind::data_source) {
    item.data_source = prepare_data_source_field(eval, document, *field);
    item.clone_final = assignment.clone_space == FieldCloneSpace::final_clone;
    if (clone_to_source) item.clone_ordinal = clone_space_ordinal(*eval.clone_space, item.clone_final);
  }
  if (field->kind == FieldKind::optical_flow) item.optical_flow = prepare_optical_flow_field(eval, document, owner_inverse, *field, frame);
  const auto* board = document.owning_artboard(field->id);
  if (field->kind == FieldKind::object) {
    // Sampled in world space, independent of the Field's own placement.
    const auto owner_world = inverse(owner_inverse);
    if (!owner_world) return false;
    item.object = PreparedObjectField::prepare(eval, document, *field, *owner_world,
        board ? affine_from(board->transform) : AffineTransform{}, frame, snapshot);
  }
  if (field->kind == FieldKind::growth) {
    const auto owner_world = inverse(owner_inverse);
    if (!owner_world) return false;
    item.growth = PreparedGrowthField::prepare(eval, document, *field, *owner_world);
  }
  if (field->kind == FieldKind::curvature) {
    // Sampled in world space, independent of the Field's own placement.
    const auto owner_world = inverse(owner_inverse);
    if (!owner_world) return false;
    item.curvature = PreparedCurvatureField::prepare(eval, document, *field, *owner_world,
        board ? affine_from(board->transform) : AffineTransform{});
  }
  if (field->kind == FieldKind::point) {
    if (!field->point_reference) return false;
    const auto owner_world = inverse(owner_inverse);
    const auto board_inverse = inverse(board ? affine_from(board->transform) : AffineTransform{});
    if (!owner_world || !board_inverse) return false;
    item.point_to_artboard = compose(*board_inverse, *owner_world);
    const auto* source = document.find_generate_modifier(*field->point_reference);
    const bool population = eval.particle_owner && source && source->kind == GenerateModifierKind::particle_system;
    if (!population) item.points = prepare_point_field(eval, document, *field->point_reference, field->population.include_handles);
    if (!item.points && !population) {
      eval.warn("Point Field source is unavailable or contains a dependency cycle");
      return false;
    }
  }
  if (field->kind == FieldKind::particle_property && !eval.particle_owner)
    eval.warn("Particle Property Field requires a Particle Emitter receiver");
  if (auto placement = spatial_world(document, field->id)) {
    const auto board_matrix = board ? affine_from(board->transform) : AffineTransform{};
    const auto board_inverse = instance_placement || clone_to_source ? inverse(board_matrix) : std::nullopt;
    const auto place = [&](AffineTransform mapping) {
      placement = compose(spatial_matrix(compose(*board_inverse, compose(mapping, board_matrix))), *placement);
    };
    if (board_inverse && instance_placement) place(*instance_placement);
    if (board_inverse && clone_to_source) place(*clone_to_source);
    item.spatial = spatial_field_frame(*placement, board_matrix);
  }
  item.seconds = frame / (board ? board->timeline.fps : document.timeline().fps);
  if (field->kind == FieldKind::sound) {
    std::optional<std::string> warning;
    const auto prepared = prepare_sound_audio_influence(*field, eval.audio, item.seconds, 1, warning, true);
    item.sound_value = sound_channel_influences(*field, prepared, item.seconds, 0, 1, true).back();
    if (warning) eval.warn(*warning);
  }
  if ((field->kind == FieldKind::time || field_accepts_parameter_inputs(field->kind)) && !field->fields.empty()) {
    item.parameters = prepare_field_stack_at(eval, document, selection_document, owner_inverse,
        field->fields, snapshot, frame, depth + 1);
    if (!item.parameters) return false;
  }
  if (snapshot) { item.snapshot = std::make_shared<FieldIntent>(*field); item.intent = item.snapshot.get(); }
  return true;
}

std::string_view spatial_field_source_warning(const PreparedField& field) {
  if (!field.intent || !field.assignment.enabled || !field.intent->enabled) return {};
  if (!spatial_field_nonpositional(field.intent->kind) && !field.spatial)
    return "Spatial Field assignment disabled: the Field's spatial transform is singular.";
  if (!field.parameters.spatial_warning.empty()) return field.parameters.spatial_warning;
  return {};
}

bool field_source_constant(const PreparedField& field) {
  return !field.intent || field.intent->kind == FieldKind::index || field.intent->kind == FieldKind::random ||
      field.intent->kind == FieldKind::sound || field.intent->kind == FieldKind::particle_property ||
      field.intent->kind == FieldKind::data_source ||
      (field.intent->kind == FieldKind::time && (!field.parameters || field.parameters.constant_per_member));
}
bool field_source_components(const PreparedField& field) {
  return field.intent && (field.intent->kind == FieldKind::selection_set ||
      (field.parameters && field.parameters.depends_on_components));
}
std::size_t field_source_work(const PreparedField& field) {
  if (!field.intent) return 1;
  const auto& intent = *field.intent;
  std::size_t work = intent.kind == FieldKind::noise ? scalar_noise_sample_work(intent.noise) : 1U;
  if (field.reference) for (const auto& contour : field.reference->contours()) work += contour.pieces.size();
  return work + (field.parameters ? field.parameters.sample_work : 0U);
}
