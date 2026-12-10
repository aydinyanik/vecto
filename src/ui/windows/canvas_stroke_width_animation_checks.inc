// A8: actual canvas pointer events edit sampled stable width-knot channels.
for (const bool linked_pressure : {false, true}) {
  stage(linked_pressure ? "Stroke Width shared Style fixture" : "Stroke Width base fixture");
  if (!check(editor_.timeline.set_auto_key(false).ok && editor_.session.new_document().ok && editor_.creation.create_rectangle().ok &&
      editor_.timeline.set_default_interpolation(AnimationInterpolation::linear).ok, "Stroke Width canvas fixture")) return false;
  auto width_owner = *editor_.session.selection().primary;
  QTemporaryDir fixture_directory;
  std::optional<Uuid> linked_owner;
  AppearanceTarget target{AppearanceOwnerKind::base, width_owner};
  if (linked_pressure) {
    auto source = Document::make_new();
    std::vector<PathContourIntent> contours;
    for (const double y : {200., 400.}) {
      PathContourIntent contour; contour.id = make_uuid_v7();
      contour.anchors = {{make_uuid_v7(), {100., y}}, {make_uuid_v7(), {600., y}}};
      contour.segments = {make_uuid_v7()}; contours.push_back(std::move(contour));
    }
    width_owner = source.create_path({source.artboard().id, {}, 0}, {}, std::move(contours));
    (void)source.appearance.add_appearance_entry({AppearanceOwnerKind::base, width_owner}, AppearanceEntryKind::stroke);
    const auto tag = source.appearance.add_style_tag(width_owner);
    target = {AppearanceOwnerKind::style_definition, source.appearance.find_style_tag(tag)->definition};
    linked_owner = source.create_rectangle();
    check(!source.appearance.link_style_tag(tag, *linked_owner).text().empty(), "Width tool links heterogeneous Style users");
    const auto path = std::filesystem::path(fixture_directory.filePath(QStringLiteral("width.vecto")).toStdString());
    if (!check(fixture_directory.isValid() && DocumentCodec::write_atomic(path, source).ok &&
        editor_.session.open(path).ok && editor_.session.set_selection(width_owner).ok &&
        editor_.pencil.set_path_pressure_profile(width_owner, {{0., .5}, {1., .5}}).ok,
        "Width tool multi-contour path and pressure fixture")) return false;
  }
  const auto saved_snaps = canvas_->snap_preferences();
  auto snaps = saved_snaps; snaps.enabled = false; canvas_->set_snap_preferences(snaps);
  if (!check(editor_.appearance.add_appearance_entry(target, AppearanceEntryKind::stroke).ok,
      "Stroke Width canvas entry")) return false;
  const AppearanceEntrySelection selection{target, editor_.session.document().appearance.appearance_entries(target)->back().id};
  if (!check(editor_.appearance.set_appearance_properties({selection}, {.stroke_width=20.0}).ok,
      "Stroke Width canvas base width")) return false;
  if (linked_pressure) {
    const std::vector<AnimationPropertyAddress> inputs{
        {target.id, stroke_animation_property(selection.entry, "stroke_width")},
        {target.id, stroke_animation_property(selection.entry, "stroke_pressure_influence")}};
    check(editor_.appearance.set_appearance_properties({selection}, {.stroke_pressure_influence=.5}).ok &&
        editor_.timeline.component_animation_command(inputs, ComponentKeyCommand::set).ok &&
        editor_.timeline.set_current_frame(12).ok && editor_.appearance.set_appearance_properties({selection},
            {.stroke_width=32., .stroke_pressure_influence=1.}).ok && editor_.timeline.set_current_frame(0).ok,
        "Width tool samples width and pressure without changing their authored bases");
  }
  const auto base_entries = editor_.session.document().appearance.appearance_of(width_owner)->base_entries;
  const auto entry = [&](const Document& document) -> const AppearanceEntry& {
    return *std::ranges::find(*document.appearance.appearance_entries(target), selection.entry, &AppearanceEntry::id);
  };
  const auto point = [&](const Document& document, const Uuid& id) -> StrokeWidthKnot {
    const auto& profile = entry(document).stroke_width_profile;
    const auto found = std::ranges::find(profile, id, &StrokeWidthKnot::id);
    check(found != profile.end(), "Stroke Width stable knot remains addressable");
    return found == profile.end() ? StrokeWidthKnot{} : *found;
  };
  const auto address = [&](const Uuid& id, const char* field) {
    return AnimationPropertyAddress{target.id, stroke_width_animation_property(selection.entry, id, field)};
  };
  const auto track = [&](const Uuid& id, const char* field) {
    const auto a = address(id, field); return editor_.session.document().find_base_animation_track(a.owner, a.property);
  };
  std::size_t active_contour{};
  const auto at = [&](double u, double distance = 0.0, double along = 0.0) {
    const auto& items = editor_.frame.scene().items;
    const auto draw = std::ranges::find(items, width_owner, &DrawItem::owner);
    if (!check(draw != items.end() && draw->path, "Stroke Width evaluated curve exists")) return QPointF{};
    const auto table = vecto::geometry::build_arc_length_table(*draw->path, EvaluationQuality::preview);
    const auto coordinate = vecto::geometry::path_coordinate_at(table, active_contour, u);
    const auto tangent = vecto::geometry::path_tangent_at(table, active_contour, u);
    const auto& sampled_entry = entry(editor_.session.displayed_document());
    distance *= sampled_entry.stroke_width / 20. *
        (linked_pressure ? 1. - .5 * sampled_entry.stroke_pressure_influence : 1.);
    const auto length = std::hypot(tangent.x, tangent.y);
    const Point local{coordinate.point.x + (tangent.x * along - tangent.y * distance) / length,
                      coordinate.point.y + (tangent.y * along + tangent.x * distance) / length};
    return canvas_->view_point_for_world(transform_point(draw->world_matrix, local));
  };
  const auto handle = [&](const Uuid& id, int side) {
    const auto knot = point(editor_.session.displayed_document(), id);
    const auto half = 10.; // at() applies the sampled width and recorded pressure.
    return at(knot.position, side > 0 ? half * knot.left : side < 0 ? -half * knot.right : 0.0);
  };
  const auto preview_wait = [&] {
    // Keep queued native cursor events out of this synthetic pointer stream while
    // still running the evaluator/render timers for a live preview.
    QElapsedTimer timer; timer.start();
    while (timer.elapsed() < 25) {
      QApplication::processEvents(QEventLoop::ExcludeUserInputEvents); QThread::msleep(1);
    }
  };
  const auto width_drag = [&](QPointF from, QPointF to, Qt::KeyboardModifiers modifiers = Qt::NoModifier,
                              bool cancel = false) {
    mouse(QEvent::MouseButtonPress, from, Qt::LeftButton, modifiers);
    for (int i = 1; i <= 8; ++i)
      mouse(QEvent::MouseMove, from + (to - from) * (i / 10.0), Qt::LeftButton, modifiers);
    preview_wait();
    check(editor_.session.transaction_active(), "Stroke Width pointer burst previews a live transaction");
    if (cancel) key(canvas_, Qt::Key_Escape);
    mouse(QEvent::MouseButtonRelease, to, Qt::LeftButton, modifiers); wait(20); sync_panels();
    check(!editor_.session.transaction_active(), "Stroke Width authoritative release finishes the gesture");
  };
  canvas_->activate_stroke_width_tool(); sync_panels(); canvas_->fit_canvas(); wait(80);
  stage("Stroke Width canvas ready");
  if (linked_pressure) {
    auto* rows = attributes_panel_->appearance_attributes()->findChild<QListWidget*>(QStringLiteral("AppearanceUnifiedRows"));
    bool selected{};
    if (rows) for (int i = 0; i < rows->count(); ++i) {
      auto* row = rows->item(i);
      if (row->data(Qt::UserRole + 3).toString().toStdString() != selection.entry.text()) continue;
      rows->setCurrentItem(row, QItemSelectionModel::ClearAndSelect); selected = true; break;
    }
    QApplication::processEvents();
    if (!check(selected, "Width tool selects the actual linked Style appearance row")) return false;
  }
  auto before = editor_.session.document(); auto history = editor_.session.undo_size();
  width_drag(at(.12), at(.12, 18));
  if (!check(entry(editor_.session.document()).stroke_width_profile.size() == 1 && editor_.session.undo_size() == history + 1,
      "Stroke Width pointer drag creates one authored knot in one undo")) return false;
  auto created = editor_.session.document();
  check(editor_.session.undo().ok && editor_.session.document() == before && editor_.session.redo().ok && editor_.session.document() == created,
      "Stroke Width creation restores exact point identity on redo"); sync_panels();
  const auto first = entry(editor_.session.document()).stroke_width_profile.front().id;
  width_drag(at(.25), at(.25, 12));
  if (!check(entry(editor_.session.document()).stroke_width_profile.size() == 2,
      "Stroke Width second authored knot")) return false;
  const auto second = entry(editor_.session.document()).stroke_width_profile.back().id;
  const auto authored = editor_.session.document();
  const auto first_base = point(authored, first), second_base = point(authored, second);
  stage("Stroke Width authored knots ready");
  if (!check(editor_.timeline.component_animation_command({address(first,"position"),address(first,"left"),
      address(first,"right")}, ComponentKeyCommand::set).ok && editor_.timeline.set_current_frame(12).ok,
      "Stroke Width active-channel fixture")) return false;
  sync_panels(); before = editor_.session.document(); history = editor_.session.undo_size();
  width_drag(handle(first, 1), at(first_base.position, 28, 24), Qt::ShiftModifier);
  auto sampled = point(editor_.session.displayed_document(), first);
  if (!check(std::abs(sampled.position - first_base.position) < 1e-9 && std::abs(sampled.left - 2.8) < 1e-6 &&
      sampled.right == first_base.right && point(editor_.session.document(), first) == first_base &&
      track(first,"left") && track(first,"left")->keys.size() == 2 && track(first,"position")->keys.size() == 1 &&
      editor_.session.undo_size() == history + 1, "Shift width drag retains position/right/base and keys the exact release width")) {
    std::fprintf(stderr, "Width release: sample=%.12g/%.12g/%.12g base=%.12g/%.12g/%.12g retained=%d keys=%zu/%zu history=%zu/%zu\n",
        sampled.position,sampled.left,sampled.right,first_base.position,first_base.left,first_base.right,
        point(editor_.session.document(),first)==first_base,track(first,"left") ? track(first,"left")->keys.size() : 0,
        track(first,"position") ? track(first,"position")->keys.size() : 0,editor_.session.undo_size(),history);
    return false;
  }
  const auto left_edited = editor_.session.document();
  check(editor_.session.undo().ok && editor_.session.document() == before && editor_.session.redo().ok && editor_.session.document() == left_edited,
      "Stroke Width active left drag has exact undo/redo"); sync_panels();
  width_drag(handle(first, -1), at(sampled.position, -24), Qt::ShiftModifier);
  sampled = point(editor_.session.displayed_document(), first);
  if (!check(std::abs(sampled.right - 2.4) < 1e-6 && std::abs(sampled.left - 2.8) < 1e-6 &&
      point(editor_.session.document(), first) == first_base, "Stroke Width right drag preserves sampled left and authored base")) return false;
  width_drag(handle(first, 0), at(.30));
  sampled = point(editor_.session.displayed_document(), first);
  if (!check(sampled.position > second_base.position && std::abs(sampled.left - 2.8) < 1e-6 &&
      std::abs(sampled.right - 2.4) < 1e-6 && point(editor_.session.document(), first) == first_base &&
      point(editor_.session.document(), second) == second_base && entry(editor_.session.document()).stroke_width_profile.size() == 2,
      "Stroke Width center drag crosses a sibling using stable identity without baking sampled widths")) return false;
  before = editor_.session.document(); history = editor_.session.undo_size();
  width_drag(handle(first, 1), at(sampled.position, 36), Qt::ShiftModifier, true);
  check(editor_.session.document() == before && editor_.session.undo_size() == history,
      "Stroke Width Escape cancels the live keyed preview and release cannot reapply it");

  // A sampled world transform must move the hit location along with the keyed knot.
  stage("Stroke Width sampled pose");
  check(editor_.timeline.set_current_frame(0).ok && editor_.timeline.add_or_update_key(kTransformPositionX).ok &&
      editor_.timeline.set_current_frame(12).ok && editor_.properties.set_properties({{std::string(kTransformPositionX),
          editor_.session.document().transform_of(width_owner)->position.x + 50.0}}).ok, "Stroke Width sampled pose fixture");
  sync_panels(); before = editor_.session.document(); history = editor_.session.undo_size();
  const auto widgets = canvas_->findChildren<QWidget*>().size();
  for (const int frame : {0, 4, 8, 12}) {
    check(editor_.timeline.set_current_frame(frame).ok, "Stroke Width retained sample frame"); sync_panels();
    active_contour = linked_pressure && (frame == 4 || frame == 12) ? 1U : 0U;
    const auto knot = point(editor_.session.displayed_document(), first);
    mouse(QEvent::MouseButtonPress, handle(first, 1), Qt::LeftButton, Qt::ShiftModifier);
    mouse(QEvent::MouseMove, at(knot.position, (knot.left + .5) * 10), Qt::LeftButton, Qt::ShiftModifier); preview_wait();
    check(editor_.session.transaction_active() && entry(editor_.session.document()).stroke_width_profile.size() == 2 &&
        point(editor_.session.document(), first) == first_base &&
        std::abs(point(editor_.session.displayed_document(), first).left - knot.left - .5) < 1e-6,
        "Stroke Width sampled hit position selects the keyed stable knot, not a new point");
    key(canvas_, Qt::Key_Escape);
    mouse(QEvent::MouseButtonRelease, at(knot.position), Qt::LeftButton); sync_panels();
    check(editor_.session.document() == before && editor_.session.undo_size() == history &&
        canvas_->findChildren<QWidget*>().size() == widgets,
        "Stroke Width sampled gestures retain canvas widgets, authored intent and history");
  }
  active_contour = 0;
  if (!passed) return false;
  stage("Stroke Width Auto Key and disabled tracks");
  check(editor_.timeline.set_current_frame(18).ok && editor_.timeline.set_auto_key(true).ok, "Stroke Width Auto Key fixture"); sync_panels();
  width_drag(handle(second, 1), at(second_base.position, 22), Qt::ShiftModifier);
  if (!check(track(second,"left") && !track(second,"right") && !track(second,"position") &&
      point(editor_.session.document(), second) == second_base &&
      std::abs(point(editor_.session.displayed_document(), second).left - 2.2) < 1e-6,
      "Stroke Width untracked Auto Key changes only the dragged side and preserves base")) return false;
  const auto left_track = track(first,"left")->id;
  check(editor_.timeline.set_animation_track_enabled(left_track, false).ok, "Stroke Width disabled track fixture"); sync_panels();
  const auto disabled = *track(first,"left");
  before = editor_.session.document(); history = editor_.session.undo_size();
  sampled = point(editor_.session.displayed_document(), first);
  width_drag(handle(first, 1), at(sampled.position, 32), Qt::ShiftModifier);
  const auto disabled_edit = editor_.session.document();
  check(std::abs(point(disabled_edit, first).left - 3.2) < 1e-6 &&
      point(disabled_edit, first).position == first_base.position && point(disabled_edit, first).right == first_base.right &&
      *track(first,"left") == disabled && editor_.session.undo_size() == history + 1 && editor_.session.undo().ok &&
      editor_.session.document() == before && editor_.session.redo().ok && editor_.session.document() == disabled_edit,
      "Stroke Width disabled drag edits base only with Auto Key on and has exact history"); sync_panels();
  before = editor_.session.document(); history = editor_.session.undo_size();
  key(canvas_, Qt::Key_Delete);
  if (!check(editor_.session.document() == before && editor_.session.undo_size() == history,
      "Stroke Width Delete rejects retained animated knots without deleting their owner")) return false;
  for (const auto field : {"position","right"}) {
    const auto id = track(first,field)->id;
    check(editor_.timeline.set_animation_track_enabled(id, false).ok, "Disable all selected width-knot channels");
  }
  sync_panels(); before = editor_.session.document(); history = editor_.session.undo_size(); key(canvas_, Qt::Key_Backspace);
  check(editor_.session.document() == before && editor_.session.undo_size() == history,
      "Stroke Width Backspace also guards wholly disabled retained knots");
  if (!passed) return false;
  check(editor_.timeline.set_auto_key(false).ok, "Stroke Width structural creation fixture");
  width_drag(at(.7), at(.7, 15));
  if (!check(entry(editor_.session.document()).stroke_width_profile.size() == 3,
      "Stroke Width adds an unkeyed point beside retained animation")) return false;
  created = editor_.session.document(); history = editor_.session.undo_size(); key(canvas_, Qt::Key_Delete);
  check(editor_.session.document() == before && editor_.session.undo_size() == history + 1 && editor_.session.undo().ok &&
      editor_.session.document() == created && editor_.session.redo().ok && editor_.session.document() == before,
      "Stroke Width unkeyed deletion preserves existing IDs/tracks and exact undo/redo");
  Document decoded_width;
  check(DocumentCodec::decode(DocumentCodec::encode(editor_.session.document()), decoded_width).ok &&
      decoded_width == editor_.session.document(), "Stroke Width canvas channels and disabled state persist exactly");
  if (linked_pressure) {
    check(editor_.session.document().appearance.appearance_of(width_owner)->base_entries == base_entries &&
        entry(editor_.session.document()).stroke_width == 20. && entry(editor_.session.document()).stroke_pressure_influence == .5 &&
        std::ranges::all_of(entry(editor_.session.document()).stroke_width_profile,
            [](const auto& knot) { return knot.contour.empty(); }),
        "Style width gestures preserve base Stroke, pressure/width bases and shared contour identities");
    bool linked_sample{};
    for (const auto& draw : editor_.frame.scene().items) if (draw.owner == linked_owner)
      for (const auto& style : draw.style_program) for (const auto& stroke : style.entries)
        if (stroke.entry == selection.entry) linked_sample =
            stroke.stroke_width_profile == entry(editor_.session.displayed_document()).stroke_width_profile;
    check(linked_sample, "Width edits invalidate and sample the other heterogeneous linked Style user");
  }
  canvas_->set_snap_preferences(saved_snaps);
}
