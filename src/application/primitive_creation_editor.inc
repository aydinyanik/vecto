namespace vecto::core {
namespace {

template <typename Set>
std::optional<Rect> size_drawn_primitive(PrimitiveIntent& value, const PrimitiveIntent& initial,
                                       Rect bounds, double width, double height, const Set& set) {
  const auto scale = [&](std::string_view property, double& target,
                         double baseline, double factor) {
    set(property, target, baseline * factor);
  };
  switch (value.kind) {
    case PrimitiveKind::barcode: {
      auto barcode = value.barcode.read();
      const double factor = std::min(width / std::max(0.001, bounds.width),
                                    height / std::max(0.001, bounds.height));
      set("primitive.barcode.module_size", barcode.module_size,
          std::clamp(initial.barcode.read().module_size * factor, 0.01, 10000.0));
      value.barcode.assign(std::move(barcode));
      return Rect{-bounds.width * factor / 2, -bounds.height * factor / 2,
          bounds.width * factor, bounds.height * factor};
    }
    case PrimitiveKind::qr_code: {
      const double extent = std::min(width, height);
      set("primitive.qr.size", value.qr_code.size, extent);
      return Rect{-extent / 2, -extent / 2, extent, extent};
    }
    case PrimitiveKind::arc: case PrimitiveKind::pie:
    case PrimitiveKind::star: case PrimitiveKind::polygon:
    case PrimitiveKind::donut: case PrimitiveKind::spiral:
    case PrimitiveKind::gear: case PrimitiveKind::crescent:
    case PrimitiveKind::rose: case PrimitiveKind::maurer_rose:
    case PrimitiveKind::hypocycloid: case PrimitiveKind::tetromino: {
      // A single native radius (or cell size) preserves the shape's proportions.
      const double factor = std::min(width / std::max(0.001, bounds.width),
                                     height / std::max(0.001, bounds.height));
      if (value.kind == PrimitiveKind::tetromino)
        scale(kPrimitiveSize, value.size, initial.size, factor);
      else scale(kPrimitiveRadius, value.radius, initial.radius, factor);
      switch (value.kind) {
        case PrimitiveKind::star: case PrimitiveKind::donut:
        case PrimitiveKind::spiral: case PrimitiveKind::gear:
        case PrimitiveKind::crescent:
          scale(kPrimitiveInnerRadius, value.inner_radius, initial.inner_radius, factor);
          break;
        default: break;
      }
      if (value.kind == PrimitiveKind::gear)
        scale(kPrimitiveHoleRadius, value.hole_radius, initial.hole_radius, factor);
      if (value.kind == PrimitiveKind::crescent)
        scale(kPrimitiveSkew, value.skew, initial.skew, factor);
      if (value.kind == PrimitiveKind::star) {
        scale(kPrimitiveInnerCornerRadius, value.inner_corner_radius,
              initial.inner_corner_radius, factor);
      }
      if (value.kind == PrimitiveKind::star || value.kind == PrimitiveKind::polygon ||
          value.kind == PrimitiveKind::gear || value.kind == PrimitiveKind::tetromino)
        scale(kPrimitiveCornerRadius, value.corner_radius, initial.corner_radius, factor);
      return Rect{bounds.x * factor, bounds.y * factor,
                  bounds.width * factor, bounds.height * factor};
    }
    default: break;
  }

  set(kPrimitiveWidth, value.width, width);
  set(kPrimitiveHeight, value.height, height);
  const double sx = width / initial.width, sy = height / initial.height;
  const double uniform = std::min(sx, sy);
  // Derive companion lengths from the initial intent, never the previous sample.
  // Dimensionless settings such as Cloud irregularity remain unchanged.
  switch (value.kind) {
    case PrimitiveKind::arrow:
      scale(kPrimitiveThickness, value.thickness, initial.thickness, sy);
      scale(kPrimitiveHeadLength, value.head_length, initial.head_length, sx);
      break;
    case PrimitiveKind::cross:
      scale(kPrimitiveThickness, value.thickness, initial.thickness, uniform); break;
    case PrimitiveKind::trapezoid:
      scale(kPrimitiveTopWidth, value.top_width, initial.top_width, sx); break;
    case PrimitiveKind::parallelogram: case PrimitiveKind::teardrop:
      scale(kPrimitiveSkew, value.skew, initial.skew, sx); break;
    case PrimitiveKind::speech_bubble:
      scale(kPrimitiveSkew, value.skew, initial.skew, sx);
      scale(kPrimitiveTopWidth, value.top_width, initial.top_width, sx);
      scale(kPrimitiveStartAngle, value.start_angle, initial.start_angle, sx);
      scale(kPrimitiveHeadLength, value.head_length, initial.head_length, sy);
      break;
    case PrimitiveKind::heart:
      scale(kPrimitiveInnerRadius, value.inner_radius, initial.inner_radius, sy); break;
    default: break;
  }
  if (value.kind == PrimitiveKind::capsule)
    scale(kPrimitiveCornerRadius, value.corner_radius, initial.corner_radius,
          std::min(width, height) / std::min(initial.width, initial.height));
  else if (initial.corner_radius != 0.0)
    scale(kPrimitiveCornerRadius, value.corner_radius, initial.corner_radius, uniform);
  return std::nullopt;
}

}  // namespace

ActionResult CreationCommands::begin_primitive_creation(NodeKind kind, Point world_start) {
  if (!editor_.session_.document_open || editor_.session_.transaction)
    return {false, "finish the active edit before drawing a primitive"};
  if (kind < NodeKind::rectangle || kind > NodeKind::grid)
    return {false, "the selected object is not a drawable primitive"};
  const auto history_before = editor_.snapshot();
  auto target = editor_.perspective.drawing_target();
  DrawingLayerCommands::VectorCelSlot slot;
  if (target)  // on a Drawing Layer: the shown cel, a new cel or a cel taking a Group
    if (const auto prepared = editor_.drawing_layers.prepare_vector_target(editor_.session_.document, *target, slot); !prepared.ok) return prepared;
  const auto start = target ? editor_.perspective.target_local_point(*target, world_start) : std::nullopt;
  if (!target || !start || !std::isfinite(start->x) || !std::isfinite(start->y)) {
    editor_.session_.document = history_before.document;
    return {false, "the active artboard has no usable drawing space"};
  }

  TransformIntent transform;
  transform.position = *start;
  const auto created = editor_.session_.document.create_primitive(static_cast<PrimitiveKind>(
      static_cast<unsigned>(kind) - static_cast<unsigned>(NodeKind::rectangle)), *target, transform);
  if (created.text().empty() || !editor_.drawing_layers.place_vector_drawing(editor_.session_.document, created, slot).ok) {
    editor_.session_.document = history_before.document;
    return {false, "primitive creation was rejected"};
  }
  Rect source_bounds;
  if (const auto* primitive = editor_.session_.document.find_primitive(created)) {
    source_bounds = make_primitive_path(*primitive).bounds;
    // Without encoded geometry a drag has nothing to scale; report the encoder
    // or loader failure instead of rejecting every drag sample.
    if (primitive->kind == PrimitiveKind::barcode && !(source_bounds.width > 0 && source_bounds.height > 0)) {
      auto detail = barcode_diagnostic(primitive->barcode.read());
      editor_.session_.document = history_before.document;
      return {false, detail.empty() ? std::string("the barcode could not be encoded") : std::move(detail)};
    }
  }
  editor_.session_.selection.ordered = {created};
  editor_.session_.selection.primary = created;
  editor_.session_.selection.range_anchor = created;
  editor_.session_.transaction = Transaction{"Draw Primitive", editor_.snapshot(), {created}, history_before};
  editor_.session_.transaction->primitive_creation = Transaction::PrimitiveCreation{*start, source_bounds};
  editor_.session_.transaction->position_feedback_excluded = true;
  editor_.evaluation_.set_quality(EvaluationQuality::interactive);
  const auto result = update_primitive_creation(world_start);
  if (!result.ok) (void)editor_.session.cancel_transaction();
  return result;
}

ActionResult CreationCommands::update_primitive_creation(Point world_end, bool constrain, bool from_center) {
  if (!editor_.session_.transaction || !editor_.session_.transaction->primitive_creation)
    return {false, "no primitive drawing gesture is active"};
  const auto& gesture = *editor_.session_.transaction->primitive_creation;
  const auto& owner = editor_.session_.transaction->captured_targets.front();
  const auto* board = editor_.session_.document.owning_artboard(owner);
  const auto end = board ? editor_.perspective.target_local_point({board->id, editor_.session_.document.parent_of(owner)}, world_end)
                         : std::nullopt;
  if (!end || !std::isfinite(end->x) || !std::isfinite(end->y))
    return {false, "the drawing endpoint is invalid"};
  const auto* primitive_source = editor_.session_.document.find_primitive(owner);
  if (!primitive_source) return {false, "the drawn primitive is missing"};
  auto primitive = *primitive_source;
  const bool line = primitive.kind == PrimitiveKind::line;
  const Point endpoint = constrain ? constrained_primitive_endpoint(gesture.start, *end, line) : *end;
  const double dx = endpoint.x - gesture.start.x, dy = endpoint.y - gesture.start.y;
  const double pi = std::acos(-1.0);
  const double diameter = from_center ? 2.0 : 1.0;
  const double width = std::max(0.001, std::abs(dx) * diameter);
  const double height = std::max(0.001, std::abs(dy) * diameter);
  Point position = from_center ? gesture.start
      : Point{gesture.start.x + dx * 0.5, gesture.start.y + dy * 0.5};
  // Static creation replaces only its owner. Copy the document only when a
  // typed animation edit needs atomic staging alongside base properties.
  std::optional<Document> candidate;
  auto& transform = primitive.transform;
  bool accepted = true, static_changes = false;
  const auto set = [&](std::string_view property, double& base, double value) {
    const auto* track = editor_.session_.document.find_container_animation_track(owner, property);
    if (!track && base == value) return;
    if (track ? track->enabled : editor_.timeline_.auto_key) {
      if (!candidate) candidate = editor_.session_.document;
      accepted &= candidate->upsert_animation_key(
          owner, std::string(property), editor_.timeline_.current_frame, value, editor_.timeline_.default_interpolation).has_value();
    } else if (base != value) {
      base = value;
      static_changes = true;
    }
  };
  if (line) {
    set(kPrimitiveWidth, primitive.width, std::hypot(dx, dy) * diameter);
    set(kTransformRotation, transform.rotation, std::atan2(dy, dx) * 180.0 / pi);
  } else {
    const auto* initial = editor_.session_.transaction->before.document.find_primitive(owner);
    if (const auto fitted = size_drawn_primitive(primitive, *initial, gesture.source_bounds,
                                                width, height, set)) {
      // Anchor the actual fitted bounds, not the unused space in the pointer's
      // rectangle. Alt pins the native origin even for asymmetric radial paths.
      position = from_center ? gesture.start : Point{
          gesture.start.x - fitted->x - (dx < 0 ? fitted->width : 0),
          gesture.start.y - fitted->y - (dy < 0 ? fitted->height : 0)};
    }
  }
  set(kTransformPositionX, transform.position.x, position.x);
  set(kTransformPositionY, transform.position.y, position.y);
  if (!accepted) return {false, "primitive drawing properties were rejected"};
  const auto revision = editor_.session_.document.mutation_revision();
  auto& destination = candidate ? *candidate : editor_.session_.document;
  if (static_changes) accepted = destination.replace_primitive(owner, std::move(primitive));
  if (!accepted) return {false, "primitive drawing properties were rejected"};
  // The shared typed key writer preserves base intent; disabled tracks edit
  // static values. Publish the complete owner mutation for incremental preview.
  if (candidate) publish_component_edit(editor_.session_.document, std::move(*candidate), {owner});
  if (editor_.session_.document.mutation_revision() != revision) editor_.evaluate();
  return {true, {}};
}

}  // namespace vecto::core
