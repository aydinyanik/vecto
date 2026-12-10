// Continue the native parameter-handle scenario through the A2 compound and
// sampled-mode routes, using the same real popup, pointer and history helpers.
{
  const auto fixture = [&](DeformerKind kind) {
    if (!check(editor_.session.new_document().ok && editor_.creation.create_rectangle().ok &&
        editor_.creation.create_deformer(kind, CreationMode::child).ok &&
        editor_.timeline.set_default_interpolation(AnimationInterpolation::linear).ok,
        "deformer handle fixture")) return false;
    canvas_->activate_move_tool(false);
    editor_.tools.set_canvas_widget_mode(CanvasWidgetMode::parameter_widgets);
    sync_panels(); canvas_->fit_canvas(); wait(80);
    return true;
  };
  const auto view = [&](Point normalized) {
    const auto id = *editor_.session.selection().primary;
    const auto& document = editor_.session.displayed_document();
    const auto* bend = document.find_bend(id);
    return canvas_->view_point_for_world(transform_point(*document.world_matrix(id),
        {normalized.x * bend->width, normalized.y * bend->height}));
  };
  if (!fixture(DeformerKind::envelope)) return false;
  const auto id = *editor_.session.selection().primary;
  const auto base = *editor_.session.document().find_bend(id);
  const auto corner = [&] { return view(editor_.session.displayed_document().find_bend(id)->envelope_corners[2]); };
  const auto channels = {kEnvelopeCornerProperties[4], kEnvelopeCornerProperties[5]};
  const auto key_history = editor_.session.undo_size();
  alt_key(corner());
  check(editor_.session.document().base_animation_tracks().size() == 2 && editor_.session.undo_size() == key_history + 1,
      "Envelope Alt-click keys only the hit corner's two channels atomically");
  const auto keyed = editor_.session.document();
  check(editor_.timeline.set_current_frame(10).ok, "Envelope active-track frame"); sync_panels();
  const auto drag_history = editor_.session.undo_size();
  drag(corner(), {24, -18});
  const auto animated = editor_.session.document();
  for (const auto property : channels) {
    const auto* track = animated.find_base_animation_track(id, property);
    check(track && track->keys.size() == 2, "Envelope drag edits both enabled tracks");
  }
  check(*animated.find_bend(id) == base &&
      editor_.session.displayed_document().find_bend(id)->envelope_corners[2] != base.envelope_corners[2] &&
      editor_.session.undo_size() == drag_history + 1 && editor_.session.undo().ok && editor_.session.document() == keyed &&
      editor_.session.redo().ok && editor_.session.document() == animated,
      "Envelope drag samples both components without baking and restores exact single-step history");
  sync_panels(); drag(corner(), {18, -14}, true);
  check(editor_.session.document() == animated, "Envelope Escape cancels the whole compound preview");
  const auto reset_history = editor_.session.undo_size();
  if (!menu_command(corner(), "parameterHandleReset", "key on current frame")) return false;
  check(editor_.session.displayed_document().find_bend(id)->envelope_corners[2] == Point{1, 1} &&
      *editor_.session.document().find_bend(id) == base && editor_.session.undo_size() == reset_history + 1 &&
      editor_.session.undo().ok && editor_.session.document() == animated && editor_.session.redo().ok,
      "Envelope reset uses the bottom-right authored default, keys once and preserves source");
  sync_panels();
  if (!menu_command(corner(), "parameterHandleClearKey", "key on current frame") ||
      !menu_command(corner(), "parameterHandleClearTrack", "animated; no key on current frame")) return false;
  check(editor_.session.document().base_animation_tracks().empty(), "Envelope clear removes exactly the corner tracks");
  check(editor_.timeline.set_auto_key(true).ok, "Envelope Auto Key"); sync_panels();
  drag(corner(), {22, -16});
  check(editor_.session.document().base_animation_tracks().size() == 2 && *editor_.session.document().find_bend(id) == base,
      "Envelope untracked handle creates keys through Auto Key without baking");
  for (const auto property : channels) {
    const auto* track = editor_.session.document().find_base_animation_track(id, property);
    if (!check(track && editor_.timeline.set_animation_track_enabled(track->id, false).ok,
        "disable Envelope corner channel")) return false;
  }
  sync_panels(); const auto disabled_tracks = editor_.session.document().base_animation_tracks();
  drag(corner(), {20, -15});
  check(editor_.session.document().base_animation_tracks() == disabled_tracks &&
      editor_.session.document().find_bend(id)->envelope_corners[2] != base.envelope_corners[2],
      "disabled compound drag changes base while Auto Key preserves all retained keys");
  if (!menu_command(corner(), "parameterHandleReset", "animation track disabled")) return false;
  check(*editor_.session.document().find_bend(id) == base && editor_.session.document().base_animation_tracks() == disabled_tracks,
      "disabled corner reset restores authored defaults without changing tracks");
  Document decoded_deformer;
  check(DocumentCodec::decode(DocumentCodec::encode(editor_.session.document()), decoded_deformer).ok &&
      decoded_deformer == editor_.session.document(), "compound deformer keys and disabled state persist exactly");

  // The visible handle changes from Strength to Strength + Angle according to
  // the sampled direction, even though authored direction is still Normal.
  if (!fixture(DeformerKind::noise)) return false;
  const auto noise = *editor_.session.selection().primary;
  check(editor_.timeline.add_or_update_keys({std::string(kNoiseDirection)}).ok && editor_.timeline.set_current_frame(10).ok &&
      editor_.properties.set_properties({{std::string(kNoiseDirection), std::string("angle")}}).ok &&
      editor_.timeline.set_current_frame(0).ok, "sampled Noise direction fixture"); sync_panels();
  const auto noise_position = [&] {
    const auto* bend = editor_.session.displayed_document().find_bend(noise);
    if (bend->noise_direction_mode == NoiseDirection::normal)
      return view({.5, .5 - bend->noise_strength / bend->height});
    const auto angle = bend->noise_direction * std::numbers::pi / 180.0;
    return view({.5 + std::cos(angle) * bend->noise_strength / bend->width,
                 .5 + std::sin(angle) * bend->noise_strength / bend->height});
  };
  alt_key(noise_position());
  check(editor_.session.document().find_base_animation_track(noise, kNoiseStrength) &&
      !editor_.session.document().find_base_animation_track(noise, kNoiseAngle),
      "Normal Noise handle keys Strength alone");
  check(editor_.timeline.set_current_frame(10).ok, "sample fixed-angle Noise handle"); sync_panels();
  if (!menu_command(noise_position(), "parameterHandleSetKey", "mixed animation states")) return false;
  const auto noise_base = *editor_.session.document().find_bend(noise);
  check(editor_.session.document().base_animation_tracks().size() == 3 &&
      editor_.session.document().find_base_animation_track(noise, kNoiseAngle) &&
      noise_base.noise_direction_mode == NoiseDirection::normal,
      "sampled Angle handle context keys both numeric channels without baking its mode");
  drag(noise_position(), {19, -13});
  if (!menu_command(noise_position(), "parameterHandleReset", "key on current frame")) return false;
  check(editor_.session.displayed_document().find_bend(noise)->noise_strength == 20.0 &&
      editor_.session.displayed_document().find_bend(noise)->noise_direction == 0.0 &&
      *editor_.session.document().find_bend(noise) == noise_base,
      "Noise reset changes only the sampled-mode handle channels");
  if (!menu_command(noise_position(), "parameterHandleClearTrack", "key on current frame")) return false;
  check(editor_.session.document().base_animation_tracks().size() == 1 &&
      editor_.session.document().find_base_animation_track(noise, kNoiseDirection),
      "Noise handle track clearing preserves its independent mode track");

  // Specialized scalar visitors supply the same immutable defaults as the
  // inspector; these compound handles do not use procedural_animation_base.
  for (const auto kind : {DeformerKind::mobius, DeformerKind::bulge_pinch, DeformerKind::circle_inversion}) {
    if (!fixture(kind)) return false;
    const auto owner = *editor_.session.selection().primary;
    const auto original = *editor_.session.document().find_bend(owner);
    const auto position = [&] {
      const auto* bend = editor_.session.displayed_document().find_bend(owner);
      if (kind != DeformerKind::mobius) return view(bend->radial_center);
      const auto unit = std::min(bend->width, bend->height) * .5;
      return view({.5 + unit * bend->mobius.coefficients[1].x / bend->width,
                   .5 + unit * bend->mobius.coefficients[1].y / bend->height});
    };
    alt_key(position());
    const auto properties = kind == DeformerKind::mobius
        ? std::array{kMobiusProperties[2], kMobiusProperties[3]}
        : std::array{kRadialCenterX, kRadialCenterY};
    for (const auto property : properties)
      check(editor_.session.document().find_base_animation_track(owner, property), "specialized handle keys its own component");
    check(editor_.session.document().base_animation_tracks().size() == 2 && editor_.timeline.set_current_frame(10).ok,
        "specialized compound handle selects exactly two channels"); sync_panels();
    drag(position(), {18, -12});
    if (!menu_command(position(), "parameterHandleReset", "key on current frame")) return false;
    check(*editor_.session.document().find_bend(owner) == original &&
        *editor_.session.displayed_document().find_bend(owner) == original,
        "specialized compound reset samples its immutable defaults and preserves authored intent");
  }
}
