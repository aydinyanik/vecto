// The Transform FX shows the Move tool's box: dragging inside moves Position, the rotate handle
// turns about the moved pivot, the pivot moves without moving the artwork, a corner scales about
// the opposite corner, Alt-click keys one handle's channels and held V moves Position.
if (!QApplication::arguments().contains(QStringLiteral("--kaleidoscope-only")) && !radial_only && !lens_only && !swirl_only) {
  if (!check(editor_.session.new_document().ok && editor_.timeline.set_auto_key(false).ok &&
      editor_.creation.create_rectangle().ok, "Transform FX box fixture")) return false;
  const auto owner = *editor_.session.selection().primary;
  const auto object_transform = *editor_.session.document().transform_of(owner);
  if (!check(editor_.effects.add_effect(owner, EffectType::transform).ok, "Transform FX box effect")) return false;
  const auto effect = *editor_.session.selected_effect();
  prepare();
  const auto value = [&] {
    const auto& entries = *editor_.session.document().effects.effect_entries(effect.definition, effect.effect);
    return std::ranges::find(entries, effect.effect, &EffectEntry::id)->transform;
  };
  const auto at = [&](std::size_t index) {
    const auto point = canvas_->transform_box_handle_view(index);
    check(point.has_value(), "the Transform FX box handle is shown");
    return point.value_or(QPointF{});
  };
  const auto close_to = [](QPointF a, QPointF b) { return std::hypot(a.x() - b.x(), a.y() - b.y()) < 1.; };
  if (!check(canvas_->transform_box_handle_view(9).has_value() && !canvas_->effect_parameter_handle_geometry(0),
      "a Transform FX shows the Move tool's box instead of an FX centre handle")) return false;
  auto history = editor_.session.undo_size();
  drag((at(0) * 3. + at(4)) * .25, {40, 0});
  check(value().position_x > 1. && std::abs(value().position_y) < 1.e-6 && value().pivot_x == 0 &&
      editor_.session.undo_size() == history + 1, "dragging inside the box moves Position as one undo");
  const auto pivot = at(9), rotate = at(8), arm = rotate - pivot;
  drag(rotate, pivot + QPointF(-arm.y(), arm.x()) - rotate);
  check(std::abs(value().rotation - 90.) < 1. && close_to(at(9), pivot), "the rotate handle turns Rotation about the moved pivot");
  const auto corner = at(0), opposite = at(4);
  drag(at(9), {20, 10});
  check((value().pivot_x != 0 || value().pivot_y != 0) && close_to(at(0), corner) && close_to(at(4), opposite) &&
      close_to(at(9), pivot + QPointF(20, 10)), "the pivot moves under the pointer without moving the artwork");
  const auto scale_start = value().scale_x;
  drag(at(4), (at(4) - at(0)) * .25);
  check(value().scale_x > scale_start * 1.1 && close_to(at(0), corner), "a corner scales about the opposite corner");
  alt_key(at(8));
  check(editor_.session.document().find_base_animation_track(effect.definition, effect_animation_property(effect.effect, "transform.rotation")) &&
      editor_.session.document().base_animation_tracks().size() == 1, "Alt-click on the rotate handle keys only Rotation");
  history = editor_.session.undo_size();
  const double held_start = value().position_x;
  QKeyEvent hold(QEvent::KeyPress, Qt::Key_V, Qt::NoModifier, QStringLiteral("v"));
  QKeyEvent let_go(QEvent::KeyRelease, Qt::Key_V, Qt::NoModifier, QStringLiteral("v"));
  canvas_->setFocus(); QApplication::sendEvent(canvas_, &hold);
  drag(QPointF(canvas_->width() - 40., canvas_->height() - 40.), {-30, 0});
  QApplication::sendEvent(canvas_, &let_go); wait(20);
  check(value().position_x < held_start - 1. && editor_.session.undo_size() == history + 1 &&
      editor_.tools.widget_mode() == CanvasWidgetMode::parameter_widgets, "held V moves the Transform FX Position from anywhere");
  check(*editor_.session.document().transform_of(owner) == object_transform, "the Transform FX box never edits the object's transform");
}
// Exercise production FX handles on gradient artwork and a placed image.
for (const auto& [kind, placed_image] : {
    std::pair{EffectType::kaleidoscope, false}, std::pair{EffectType::radial_blur, false},
    std::pair{EffectType::lens_distortion, false}, std::pair{EffectType::swirl, false},
    std::pair{EffectType::swirl, true}}) {
  const bool radial = kind == EffectType::radial_blur;
  const bool lens = kind == EffectType::lens_distortion;
  const bool swirl = kind == EffectType::swirl;
  if (QApplication::arguments().contains(QStringLiteral("--radial-blur-only")) && !radial) continue;
  if (QApplication::arguments().contains(QStringLiteral("--kaleidoscope-only")) && kind != EffectType::kaleidoscope) continue;
  if (QApplication::arguments().contains(QStringLiteral("--lens-distortion-only")) && !lens) continue;
  if (QApplication::arguments().contains(QStringLiteral("--swirl-only")) && !swirl) continue;
  const auto center_x = radial ? "radial_blur_center_x" : lens ? "lens_distortion.center_x" : swirl ? "swirl.center_x" : "kaleidoscope.center_x";
  const auto center_y = radial ? "radial_blur_center_y" : lens ? "lens_distortion.center_y" : swirl ? "swirl.center_y" : "kaleidoscope.center_y";
  if (!check(editor_.session.new_document().ok && editor_.timeline.set_auto_key(false).ok,
      "Effect center canvas fixture")) return false;
  if (placed_image) {
    ImageIntent image; image.asset = make_uuid_v7(); image.locator = "swirl-handles.png";
    image.digest = std::string(64, 'e'); image.width = 320; image.height = 240;
    image.interpretation = "Linear sRGB"; image.input_space = ImageInputSpace::linear_srgb;
    if (!check(editor_.images.place_images({image}, CreationMode::normal).ok, "Place FX handle image")) return false;
    auto pixels = std::make_shared<ImagePixels>(); pixels->width = 320; pixels->height = 240;
    pixels->half_rgba.assign(320 * 240, float_to_half_pixel({.25F, .5F, .75F, 1.F}));
    editor_.images.publish_image(image_content_key(*editor_.session.document().raster.find_image(
        *editor_.session.selection().primary)), pixels);
  } else if (!check(editor_.creation.create_rectangle().ok, "Effect center rectangle fixture")) return false;
  const auto owner = *editor_.session.selection().primary;
  const AppearanceTarget appearance{AppearanceOwnerKind::base, owner};
  std::vector<AppearanceEntry> gradient;
  if (!placed_image) {
    if (!check(editor_.appearance.add_appearance_entry(appearance, AppearanceEntryKind::fill).ok,
        "Gradient-filled FX handle fixture")) return false;
    const AppearanceEntrySelection fill{appearance, editor_.session.document().appearance.appearance_entries(appearance)->back().id};
    const auto material = kind == EffectType::kaleidoscope ? FillMaterialType::freeform_gradient : FillMaterialType::linear_gradient;
    if (!check(editor_.appearance.set_fill_material_type({fill}, material).ok,
        "Gradient applied before selecting FX")) return false;
    gradient = *editor_.session.document().appearance.appearance_entries(appearance);
  }
  if (!check(editor_.effects.add_effect(owner, kind).ok, "Effect center canvas effect")) return false;
  const auto* image = editor_.session.document().raster.find_image(owner);
  const auto original_image = image ? std::optional{*image} : std::nullopt;
  const auto effect = *editor_.session.selected_effect();
  const auto settings = [&](const Document& document) {
    const auto& entries = *document.effects.effect_entries(effect.definition, effect.effect);
    const auto& value = *std::ranges::find(entries, effect.effect, &EffectEntry::id);
    return radial ? Point{value.radial_blur_center_x, value.radial_blur_center_y}
                  : lens ? Point{value.lens_distortion.center_x, value.lens_distortion.center_y}
                  : swirl ? Point{value.swirl.center_x, value.swirl.center_y}
                  : Point{value.kaleidoscope.center_x, value.kaleidoscope.center_y};
  };
  const auto center = [&] {
    const auto& document = editor_.session.displayed_document(); const auto value = settings(document);
    return QPointF(canvas_->view_point_for_world(transform_point(*document.world_matrix(owner),
        value)).toPoint());
  };
  const auto center_drag = [&](QPointF delta, bool cancel = false) {
    const auto from = center();
    // Mouse capture can deliver a native move in addition to the synthetic
    // samples. Keep the real cursor at the same destination while pumping Qt.
    QCursor::setPos(canvas_->mapToGlobal((from + delta).toPoint())); wait(20);
    drag(from, delta, cancel);
  };
  if (placed_image) {
    canvas_->activate_move_tool(false); editor_.tools.set_canvas_widget_mode(CanvasWidgetMode::transform_box);
    sync_panels(); canvas_->fit_canvas(); wait(80);
    auto* mode = canvas_->findChild<QWidget*>(QStringLiteral("canvasModeSwitch"));
    if (!check(mode && mode->isVisible(), "Placed image has canvas mode controls")) return false;
    key(mode, Qt::Key_2); sync_panels(); wait(20);
    if (!check(editor_.tools.widget_mode() == CanvasWidgetMode::parameter_widgets,
        "Placed image can enter and retain FX Handles mode")) return false;
  } else prepare();
  if (!check(canvas_->effect_parameter_handle_geometry(0).has_value() &&
      canvas_->effect_parameter_handle_geometry(1).has_value() == swirl &&
      canvas_->effect_parameter_handle_geometry(2).has_value() == swirl,
      "FX center and Swirl radius/strength widgets on the selected artwork")) return false;
  alt_key(center());
  if (editor_.session.document().base_animation_tracks().size() != 2) {
    const auto handle = canvas_->effect_parameter_handle_geometry(0);
    std::fprintf(stderr, "FX center key failure: tracks=%zu pointer=(%.1f,%.1f) handle=(%d,%d) selected=%d\n",
        editor_.session.document().base_animation_tracks().size(), center().x(), center().y(),
        handle ? handle->center().x() : -1, handle ? handle->center().y() : -1, bool(editor_.session.selected_effect()));
  }
  if (!check(editor_.session.document().base_animation_tracks().size() == 2,
      "Effect center Alt-click keys its two effect channels")) return false;
  const auto base = settings(editor_.session.document()); const auto keyed = editor_.session.document();
  check(editor_.timeline.set_current_frame(10).ok, "Effect center keyed handle frame"); sync_panels();
  check(editor_.session.document().find_base_animation_track(effect.definition,
      effect_animation_property(effect.effect, center_y))->keys.size() == 1,
      "Effect center untouched Y has one key before drag");
  const auto history = editor_.session.undo_size();
  center_drag({32, 0});
  const auto animated = editor_.session.document();
  const auto* y = animated.find_base_animation_track(effect.definition,
      effect_animation_property(effect.effect, center_y));
  const auto sample = settings(editor_.session.displayed_document());
  const auto* x = animated.find_base_animation_track(effect.definition, effect_animation_property(effect.effect, center_x));
  check(settings(animated) == base, "Effect center drag preserves authored base");
  if (!check(sample.x != 0 && sample.y == 0 && x && x->keys.size() == 2 && y && y->keys.size() == 1,
      "Horizontal effect center drag keys only X"))
    std::fprintf(stderr, "Effect center sample: %.17g, %.17g; Y keys: %zu\n", sample.x, sample.y, y ? y->keys.size() : 0);
  check(editor_.session.undo_size() == history + 1 && editor_.session.undo().ok && editor_.session.document() == keyed &&
      editor_.session.redo().ok && editor_.session.document() == animated,
      "Effect center drag coalesces exact undo/redo");
  sync_panels(); center_drag({18, -12}, true);
  check(editor_.session.document() == animated, "Escape cancels the effect center preview");
  if (!menu_command(center(), "parameterHandleReset", "mixed animation states")) return false;
  check(settings(editor_.session.displayed_document()) == Point{} && settings(editor_.session.document()) == base,
      "Effect center context reset keys defaults without baking");
  if (swirl) {
    const auto distance = [&](const Document& document) {
      const auto& entries = *document.effects.effect_entries(effect.definition, effect.effect);
      return std::ranges::find(entries, effect.effect, &EffectEntry::id)->swirl.distance;
    };
    const auto radius_position = [&] { return QPointF(canvas_->effect_parameter_handle_geometry(1)->center()); };
    alt_key(radius_position());
    const auto property = effect_animation_property(effect.effect, "swirl.distance");
    if (!check(editor_.session.document().find_base_animation_track(effect.definition, property) &&
        editor_.session.document().base_animation_tracks().size() == 3, "Swirl radius keys only Distance")) return false;
    const auto radius_keyed = editor_.session.document(); const auto radius_history = editor_.session.undo_size();
    check(editor_.timeline.set_current_frame(20).ok, "Swirl radius animation frame"); sync_panels();
    const auto radius_drag = [&](QPointF delta, bool cancel = false) {
      const auto from = radius_position(); QCursor::setPos(canvas_->mapToGlobal((from + delta).toPoint())); wait(20);
      drag(from, delta, cancel);
    };
    radius_drag({48, 0}); const auto radius_animated = editor_.session.document();
    check(distance(radius_animated) == SwirlSettings{}.distance && distance(editor_.session.displayed_document()) > distance(radius_animated) &&
        radius_animated.find_base_animation_track(effect.definition, property)->keys.size() == 2 &&
        settings(editor_.session.displayed_document()) == Point{}, "radius drag keys Distance without baking base or moving center");
    check(editor_.session.undo_size() == radius_history + 1 && editor_.session.undo().ok && editor_.session.document() == radius_keyed &&
        editor_.session.redo().ok && editor_.session.document() == radius_animated, "Swirl radius has one exact undo/redo");
    sync_panels(); radius_drag({20, 12}, true);
    check(editor_.session.document() == radius_animated, "Escape cancels Swirl radius");
    if (!menu_command(radius_position(), "parameterHandleReset", "key on current frame")) return false;
    check(distance(editor_.session.displayed_document()) == SwirlSettings{}.distance &&
        distance(editor_.session.document()) == SwirlSettings{}.distance, "radius reset keys the default Distance");
    const auto strength = [&](const Document& document) {
      const auto& entries = *document.effects.effect_entries(effect.definition, effect.effect);
      return std::ranges::find(entries, effect.effect, &EffectEntry::id)->swirl.strength;
    };
    const auto strength_position = [&] { return QPointF(canvas_->effect_parameter_handle_geometry(2)->center()); };
    const auto strength_property = effect_animation_property(effect.effect, "swirl.strength");
    alt_key(strength_position());
    if (!check(editor_.session.document().find_base_animation_track(effect.definition, strength_property) &&
        editor_.session.document().base_animation_tracks().size() == 4, "Swirl strength Alt-click keys only Strength")) return false;
    const auto strength_keyed = editor_.session.document(); const auto strength_history = editor_.session.undo_size();
    check(editor_.timeline.set_current_frame(30).ok, "Swirl strength animation frame"); sync_panels();
    const auto strength_drag = [&](bool cancel = false) {
      const auto from = strength_position(), origin = center(), direction = from-origin;
      const auto to = origin + QPointF(-direction.y(), direction.x());
      QCursor::setPos(canvas_->mapToGlobal(to.toPoint())); wait(20); drag(from, to-from, cancel);
    };
    strength_drag(); const auto strength_animated = editor_.session.document();
    check(strength(strength_animated) == 0 && std::abs(strength(editor_.session.displayed_document())-90.) < 1. &&
        strength_animated.find_base_animation_track(effect.definition, strength_property)->keys.size() == 2 &&
        distance(editor_.session.displayed_document()) == SwirlSettings{}.distance && settings(editor_.session.displayed_document()) == Point{},
        "clockwise strength drag keys the angle without baking or changing radius/center");
    check(editor_.session.undo_size() == strength_history + 1 && editor_.session.undo().ok && editor_.session.document() == strength_keyed &&
        editor_.session.redo().ok && editor_.session.document() == strength_animated, "Swirl strength has one exact undo/redo");
    sync_panels(); strength_drag(true);
    check(editor_.session.document() == strength_animated, "Escape cancels Swirl strength");
    if (!menu_command(strength_position(), "parameterHandleReset", "key on current frame")) return false;
    check(strength(editor_.session.displayed_document()) == 0 && strength(editor_.session.document()) == 0,
        "strength reset keys the default angle");
    if (!check(editor_.timeline.component_animation_command({{effect.definition, strength_property}}, ComponentKeyCommand::clear_track).ok && editor_.timeline.set_auto_key(true).ok &&
        editor_.timeline.set_current_frame(40).ok, "Swirl strength Auto Key setup")) return false;
    sync_panels(); strength_drag();
    const auto* strength_track = editor_.session.document().find_base_animation_track(effect.definition, strength_property);
    if (!check(strength_track && strength_track->keys.size() == 1 && strength(editor_.session.document()) == 0,
        "Swirl strength canvas Auto Key preserves base")) return false;
    const auto saved_keys = strength_track->keys;
    if (!check(editor_.timeline.set_animation_track_enabled(strength_track->id, false).ok &&
        editor_.timeline.set_auto_key(false).ok, "Swirl strength disabled track")) return false;
    sync_panels(); strength_drag();
    check(std::abs(strength(editor_.session.document())-90.) < 1. &&
        editor_.session.document().find_base_animation_track(effect.definition, strength_property)->keys == saved_keys,
        "disabled strength track edits base and retains keys");
  }
  if (placed_image)
    check(*editor_.session.document().raster.find_image(owner) == *original_image,
        "FX handle gestures leave the placed image unchanged");
  else check(*editor_.session.document().appearance.appearance_entries(appearance) == gradient,
      "FX handle gestures leave the applied gradient unchanged");
}
