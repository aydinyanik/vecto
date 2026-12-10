// Real Fill/Stroke mapping handles with a coordinate-free authored base mode.
// Runs within the existing gradient animation desktop smoke.
for (const auto [path,mode] : {std::pair{false,PathGradientMode::linear},
    std::pair{true,PathGradientMode::linear},std::pair{true,PathGradientMode::noise}}) {
  if (!check(editor_.session.new_document().ok && editor_.timeline.set_auto_key(false).ok &&
      editor_.creation.create_rectangle().ok, "mapping canvas fixture")) return false;
  const auto owner = *editor_.session.selection().primary;
  check(editor_.styles.add_style_tag(owner).ok, "mapping shared Style fixture");
  const auto tag = editor_.session.document().appearance.style_tags().back();
  const AppearanceTarget target{AppearanceOwnerKind::style_definition, tag.definition};
  check(editor_.appearance.add_appearance_entry(target, path ? AppearanceEntryKind::stroke : AppearanceEntryKind::fill).ok,
      "mapping material fixture");
  const AppearanceEntrySelection entry{target, editor_.session.document().appearance.appearance_entries(target)->back().id};
  check(editor_.creation.create_rectangle().ok, "mapping second Style user");
  const auto linked_owner = *editor_.session.selection().primary;
  check(editor_.styles.link_style_tag(tag.id, linked_owner).ok && editor_.session.set_selection(owner).ok,
      "mapping linked Style selection");
  const auto property = [&](std::string_view field) {
    return path ? path_material_animation_property(entry.entry, field) : material_animation_property(entry.entry, field);
  };
  check(path ? editor_.appearance.set_path_gradient_mode({entry}, PathGradientMode::along_curve, true).ok
             : editor_.appearance.set_fill_material_type({entry}, FillMaterialType::sdf_gradient).ok,
      "mapping coordinate-free authored mode");
  check(editor_.timeline.component_animation_command({{target.id, property(path ? "mode" : "type")}}, ComponentKeyCommand::set).ok &&
      editor_.timeline.set_current_frame(10).ok, "mapping mode key fixture");
  check(path ? editor_.appearance.set_path_gradient_mode({entry}, mode).ok
             : editor_.appearance.set_fill_material_type({entry}, FillMaterialType::linear_gradient).ok,
      "mapping sampled coordinate mode");
  editor_.timeline.set_default_interpolation(AnimationInterpolation::linear);
  canvas_->activate_gradient_tool();
  auto snapping = canvas_->snap_preferences(); snapping.enabled = false; canvas_->set_snap_preferences(snapping);
  sync_panels(); canvas_->frame_selected(); QApplication::processEvents();
  const auto evaluated = [&](const Uuid& user) -> const EvaluatedAppearanceEntry* {
    for (const auto& draw : editor_.frame.scene().items) if (draw.owner == user)
      for (const auto& style : draw.style_program) for (const auto& material : style.entries)
        if (material.entry == entry.entry) return &material;
    return nullptr;
  };
  const auto endpoint = [&]() -> QPointF {
    const auto* material = evaluated(owner);
    if (!check(material != nullptr, "mapping evaluated shared material")) return {};
    const auto matrix = inverse(material->material.mapping_transform);
    if (!check(matrix.has_value(), "mapping invertible handle")) return {};
    const auto point = transform_point(*matrix, {1., 0.});
    const auto& bounds = material->mapping_bounds;
    Point local{bounds.x+point.x*bounds.width,bounds.y+(1.-point.y)*bounds.height};
    if(mode==PathGradientMode::noise) {
      const auto source=inverse(scalar_noise_mapping_transform(material->material.noise.mapping,bounds,material->mapping_world));
      if(!check(source.has_value(),"Noise mapping basis")) return {};
      local=transform_point(*source,point);
    }
    return canvas_->view_point_for_world(transform_point(material->mapping_world,local));
  };
  const auto mouse = [&](QEvent::Type type, QPointF point) {
    QMouseEvent event(type, point, canvas_->mapToGlobal(point.toPoint()),
        type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
        type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &event);
  };
  const auto drag = [&](QPointF delta, bool cancel = false) {
    const auto start = endpoint(), end = start + delta;
    mouse(QEvent::MouseButtonPress, start);
    if (!check(editor_.session.transaction_active(), "mapping pointer starts production gesture")) return;
    mouse(QEvent::MouseMove, start + delta * .5); QApplication::processEvents();
    if (cancel) key(canvas_, Qt::Key_Escape);
    else mouse(QEvent::MouseButtonRelease, end);
    QApplication::processEvents();
    check(!editor_.session.transaction_active(), "mapping pointer settles transaction");
    if (!cancel) check(QLineF(endpoint(), end).length() < 1., "mapping release flushes exact final handle position");
  };
  const auto initial = editor_.session.document(); const auto initial_history = editor_.session.undo_size();
  check(editor_.timeline.set_auto_key(true).ok, "mapping canvas Auto Key");
  drag({-60., -35.});
  const auto keyed = editor_.session.document();
  check(editor_.session.undo_size() == initial_history + 1 &&
      *keyed.appearance.appearance_entries(target) == *initial.appearance.appearance_entries(target),
      "mapping canvas Auto Key is one gesture and preserves every authored companion");
  std::vector<Uuid> tracks;
  for (const auto* component : {"a", "b", "c", "d", "tx", "ty"}) {
    const auto address = property(std::string("mapping_transform.") + component);
    const auto* track = keyed.find_base_animation_track(target.id, address);
    if (!check(track && track->keys.size() == 1 && track->keys.front().frame == 10. &&
        animation_base_value(editor_.session.displayed_document(), target.id, address) == track->keys.front().value,
        "mapping canvas keys all six stable coefficients on the shared definition")) return false;
    tracks.push_back(track->id);
  }
  check(evaluated(owner) && evaluated(linked_owner) &&
      evaluated(owner)->material.mapping_transform == evaluated(linked_owner)->material.mapping_transform,
      "mapping sampling invalidates both shared Style users");
  check(editor_.session.undo().ok && editor_.session.document() == initial && editor_.session.redo().ok && editor_.session.document() == keyed,
      "mapping canvas Auto Key has exact undo/redo");
  sync_panels();
  drag({20., 15.}, true);
  check(editor_.session.document() == keyed && editor_.session.undo_size() == initial_history + 1,
      "mapping Escape restores keys, base intent and history");
  check(editor_.timeline.set_auto_key(false).ok && editor_.timeline.set_current_frame(20).ok, "mapping active-track frame"); sync_panels();
  drag({-30., 20.});
  const auto active = editor_.session.document();
  for (const auto& id : tracks) check(active.find_base_animation_track(id)->keys.size() == 2,
      "mapping ordinary canvas drag updates enabled tracks with Auto Key off");
  check(*active.appearance.appearance_entries(target) == *initial.appearance.appearance_entries(target) &&
      editor_.session.undo_size() == initial_history + 2 && editor_.session.undo().ok && editor_.session.document() == keyed &&
      editor_.session.redo().ok && editor_.session.document() == active, "mapping active edit preserves bases and exact history");
  check(editor_.timeline.set_current_frame(15).ok, "mapping interpolation frame"); sync_panels();
  const auto fresh = sampled_document_at_frame(active, 15., 100, {owner, linked_owner});
  for (const auto& id : tracks) {
    const auto* track = active.find_base_animation_track(id);
    const auto sample = animation_base_value(editor_.session.displayed_document(), target.id, track->property);
    check(sample && sample == animation_base_value(fresh, target.id, track->property) &&
        std::abs(std::get<double>(*sample) - (std::get<double>(track->keys.front().value) +
            std::get<double>(track->keys.back().value)) * .5) < 1.e-9,
        "mapping playback agrees with fresh evaluation and affine interpolation");
  }
  check(editor_.timeline.set_current_frame(0).ok, "mapping dormant sample frame"); sync_panels();
  check(animation_base_value(editor_.session.displayed_document(), target.id, property(path ? "mode" : "type")) ==
      animation_base_value(initial, target.id, property(path ? "mode" : "type")) && editor_.session.document() == active,
      "mapping mode can become coordinate-free without replacing authored intent or keys");
  check(editor_.timeline.set_current_frame(20).ok && editor_.timeline.set_auto_key(true).ok, "mapping disabled-track frame");
  for (const auto& id : tracks) check(editor_.timeline.set_animation_track_enabled(id, false).ok, "mapping disabled track fixture");
  sync_panels(); const auto disabled = editor_.session.document(); const auto disabled_history = editor_.session.undo_size();
  drag({-40., -25.});
  const auto edited_base = editor_.session.document();
  for (const auto& id : tracks) check(*edited_base.find_base_animation_track(id) == *disabled.find_base_animation_track(id),
      "mapping disabled channels preserve retained keys even with Auto Key on");
  check(*edited_base.appearance.appearance_entries(target) != *disabled.appearance.appearance_entries(target) &&
      animation_base_value(edited_base, target.id, property(path ? "mode" : "type")) ==
          animation_base_value(initial, target.id, property(path ? "mode" : "type")) &&
      editor_.session.undo_size() == disabled_history + 1 && editor_.session.undo().ok && editor_.session.document() == disabled &&
      editor_.session.redo().ok && editor_.session.document() == edited_base,
      "mapping disabled drag edits dormant base coefficients with exact single-gesture history");
  Document decoded;
  check(DocumentCodec::decode(DocumentCodec::encode(edited_base), decoded).ok && decoded == edited_base,
      "mapping canvas keys, dormant base and shared owners cold-roundtrip");
  check(editor_.timeline.set_auto_key(false).ok, "mapping restore Auto Key");
}
