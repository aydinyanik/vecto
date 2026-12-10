// A5 Field handles share the production popup, pointer and history helpers.
{
  const auto field_position = [&](std::size_t index) {
    const auto bounds = canvas_->field_parameter_handle_geometry(index);
    check(bounds.has_value(), "sampled Field handle exists");
    return bounds ? QPointF(bounds->center()) : QPointF{};
  };
  if (!check(editor_.timeline.set_auto_key(false).ok && editor_.session.new_document().ok &&
      editor_.fields.create_field(FieldKind::ellipse).ok &&
      editor_.timeline.set_default_interpolation(AnimationInterpolation::linear).ok &&
      editor_.properties.set_properties({{std::string(kTransformPositionX), 600.0},
          {std::string(kTransformPositionY), 400.0}, {std::string(kFieldSizeX), 240.0},
          {std::string(kFieldSizeY), 160.0}}).ok, "Field handle fixture")) return false;
  prepare();
  const auto id = *editor_.session.selection().primary;
  const auto base = *editor_.session.document().find_field(id);
  const auto key_history = editor_.session.undo_size();
  alt_key(field_position(4));
  check(editor_.session.document().base_animation_tracks().size() == 2 && editor_.session.undo_size() == key_history + 1 &&
      editor_.session.document().find_base_animation_track(id, kFieldSizeX) &&
      editor_.session.document().find_base_animation_track(id, kFieldSizeY),
      "Field compound Alt-click keys exactly both dimensions in one history entry");
  if (!menu_command(field_position(4), "parameterHandleClearTrack", "key on current frame") ||
      !menu_command(field_position(2), "parameterHandleSetKey", "not animated")) return false;
  check(editor_.session.document().base_animation_tracks().size() == 1 &&
      editor_.session.document().find_base_animation_track(id, kFieldSizeX), "Field width context keys only X");
  alt_key(field_position(3));
  check(editor_.session.document().base_animation_tracks().size() == 2 &&
      editor_.session.document().find_base_animation_track(id, kFieldSizeY), "Field height Alt-click keys only Y");
  alt_key(field_position(0));
  if (!menu_command(field_position(1), "parameterHandleSetKey", "not animated")) return false;
  check(editor_.session.document().base_animation_tracks().size() == 5 &&
      editor_.session.document().find_base_animation_track(id, kTransformPositionX) &&
      editor_.session.document().find_base_animation_track(id, kTransformPositionY) &&
      editor_.session.document().find_base_animation_track(id, kTransformRotation),
      "Field position and rotation handles key exactly their transform channels");
  check(editor_.timeline.set_current_frame(10).ok, "Field active-track frame"); sync_panels();
  const auto keyed = editor_.session.document(); const auto drag_history = editor_.session.undo_size();
  drag(field_position(4), {24, -18});
  const auto resized = editor_.session.document();
  for (const auto property : {kFieldSizeX, kFieldSizeY}) {
    const auto* track = resized.find_base_animation_track(id, property);
    check(track && track->keys.size() == 2, "Field compound drag edits both active dimension tracks");
  }
  check(*resized.find_field(id) == base && editor_.session.displayed_document().find_field(id)->size != base.size &&
      editor_.session.undo_size() == drag_history + 1 && editor_.session.undo().ok && editor_.session.document() == keyed &&
      editor_.session.redo().ok && editor_.session.document() == resized,
      "Field drag preserves authored intent and restores exact atomic undo/redo");
  sync_panels(); drag(field_position(4), {18, -12}, true);
  check(editor_.session.document() == resized, "Field Escape restores the whole compound preview");
  drag(field_position(0), {30, 20});
  drag(field_position(1), {24, 8});
  const auto animated = editor_.session.document();
  check(*animated.find_field(id) == base &&
      editor_.session.displayed_document().find_field(id)->transform.position != base.transform.position &&
      editor_.session.displayed_document().find_field(id)->transform.rotation != base.transform.rotation,
      "Field transform handles key sampled pose without baking companion intent");
  const auto widgets = canvas_->findChildren<QWidget*>().size();
  const auto sample_history = editor_.session.undo_size();
  for (const int frame : {0, 5, 10, 5}) {
    check(editor_.timeline.set_current_frame(frame).ok, "Field sample frame"); sync_panels();
    const auto fresh = sampled_document_at_frame(animated, frame, 100, {id});
    const auto size = fresh->find_field(id)->size;
    const std::array<std::pair<std::size_t, Point>, 4> handles{{
        {0, {}}, {2, {size.x * .5, 0}}, {3, {0, size.y * .5}}, {4, {size.x * .5, -size.y * .5}}}};
    for (const auto& [index, local] : handles) {
      const auto expected = canvas_->view_point_for_world(transform_point(*fresh->world_matrix(id), local));
      check(QLineF(field_position(index), expected).length() < 1.5,
          "Field rendered/hit-test handles follow fresh sampled size and world pose");
    }
    check(editor_.session.document() == animated && editor_.session.undo_size() == sample_history &&
        canvas_->findChildren<QWidget*>().size() == widgets,
        "Field sampling retains widgets, history and authored source");
  }
  if (!menu_command(field_position(4), "parameterHandleReset", "animated; no key on current frame")) return false;
  const auto reset = editor_.session.document();
  check(editor_.session.displayed_document().find_field(id)->size == FieldIntent{}.size &&
      *reset.find_field(id) == base && editor_.session.undo_size() == sample_history + 1 &&
      editor_.session.undo().ok && editor_.session.document() == animated && editor_.session.redo().ok && editor_.session.document() == reset &&
      editor_.session.undo().ok, "Field reset keys immutable dimensions with exact history and unchanged base");
  check(editor_.timeline.set_current_frame(10).ok, "Field clear-key frame"); sync_panels();
  if (!menu_command(field_position(4), "parameterHandleClearKey", "key on current frame") ||
      !menu_command(field_position(4), "parameterHandleClearTrack", "animated; no key on current frame")) return false;
  check(editor_.session.document().base_animation_tracks().size() == 3 &&
      !editor_.session.document().find_base_animation_track(id, kFieldSizeX) &&
      !editor_.session.document().find_base_animation_track(id, kFieldSizeY),
      "Field dimension clear preserves independent pose tracks");
  check(editor_.timeline.set_auto_key(true).ok, "Field Auto Key"); sync_panels();
  drag(field_position(4), {22, -16});
  check(editor_.session.document().base_animation_tracks().size() == 5 && *editor_.session.document().find_field(id) == base,
      "Field untracked compound Auto Key preserves authored base");
  for (const auto property : {kFieldSizeX, kFieldSizeY}) {
    const auto* track = editor_.session.document().find_base_animation_track(id, property);
    if (!check(track && editor_.timeline.set_animation_track_enabled(track->id, false).ok,
        "disable Field dimension track")) return false;
  }
  sync_panels(); const auto disabled = editor_.session.document().base_animation_tracks();
  drag(field_position(4), {20, -15});
  check(editor_.session.document().base_animation_tracks() == disabled && editor_.session.document().find_field(id)->size != base.size &&
      editor_.session.document().find_field(id)->transform == base.transform,
      "disabled Field drag edits only base dimensions while Auto Key preserves retained keys");
  if (!menu_command(field_position(4), "parameterHandleReset", "animation track disabled")) return false;
  check(editor_.session.document().find_field(id)->size == FieldIntent{}.size &&
      editor_.session.document().base_animation_tracks() == disabled,
      "disabled Field reset uses immutable defaults without changing tracks");
  Document decoded_field;
  check(DocumentCodec::decode(DocumentCodec::encode(editor_.session.document()), decoded_field).ok &&
      decoded_field == editor_.session.document(), "Field handle tracks and disabled state persist exactly");

  // Sampled Type determines handle count and the radius's single diameter channel.
  if (!check(editor_.timeline.set_auto_key(false).ok && editor_.session.new_document().ok &&
      editor_.fields.create_field(FieldKind::ellipse).ok && editor_.timeline.add_or_update_keys({std::string(kFieldKind)}).ok &&
      editor_.timeline.set_current_frame(10).ok && editor_.properties.set_properties({{std::string(kFieldKind), std::string("radial")}}).ok &&
      editor_.timeline.set_current_frame(20).ok && editor_.properties.set_properties({{std::string(kFieldKind), std::string("index")}}).ok &&
      editor_.timeline.set_current_frame(0).ok, "Field sampled Type fixture")) return false;
  prepare(); const auto radial_id = *editor_.session.selection().primary;
  check(canvas_->field_parameter_handle_geometry(4).has_value(), "sampled Ellipse exposes compound size");
  check(editor_.timeline.set_current_frame(10).ok, "sample Radial Type"); sync_panels();
  check(canvas_->field_parameter_handle_geometry(2).has_value() &&
      !canvas_->field_parameter_handle_geometry(3).has_value(), "sampled Radial exposes only its radius");
  alt_key(field_position(2));
  drag(field_position(2), {25, 0});
  check(editor_.session.document().base_animation_tracks().size() == 2 &&
      editor_.session.document().find_base_animation_track(radial_id, kFieldSizeX) &&
      !editor_.session.document().find_base_animation_track(radial_id, kFieldSizeY) &&
      editor_.session.document().find_field(radial_id)->kind == FieldKind::ellipse &&
      editor_.session.document().find_field(radial_id)->size == FieldIntent{}.size &&
      editor_.session.displayed_document().find_field(radial_id)->size != FieldIntent{}.size,
      "sampled Radial drag keys diameter without baking Type or dimensions");
  if (!menu_command(field_position(2), "parameterHandleReset", "key on current frame")) return false;
  check(editor_.session.displayed_document().find_field(radial_id)->size == FieldIntent{}.size &&
      editor_.session.document().find_base_animation_track(radial_id, kFieldKind), "radius reset preserves independent Type track");
  check(editor_.timeline.set_current_frame(20).ok, "sample Index Type"); sync_panels();
  check(!canvas_->field_parameter_handle_geometry(0).has_value(), "sampled Index Field has no spatial handles");
}
