#include "desktop_harness_window.hpp"
#include "vecto/core/published_frame.hpp"
#include "hotkey_preferences.hpp"
#include "fill_settings_controls.hpp"
#include "stroke_settings_controls.hpp"
#include "vecto/core/document_codec.hpp"
#include <QSettings>
#include <QHelpEvent>
#include <QTemporaryDir>
#include <QListWidget>
#include <QToolTip>
#include <QWheelEvent>
#include <QContextMenuEvent>

namespace vecto_desktop {

bool DesktopHarnessWindow::run_gradient_toolbar_animation_smoke() {
  using namespace vecto::core;
  smoke_ = true;
  bool passed = true;
  const auto check = [&](bool ok, const char* label) {
    if (!ok) { passed = false; std::fprintf(stderr, "Gradient animation: %s\n", label); }
    return ok;
  };
  const auto key = [](QWidget* field, int code, QString text = {}) {
    QKeyEvent press(QEvent::KeyPress, code, Qt::NoModifier, text);
    QKeyEvent release(QEvent::KeyRelease, code, Qt::NoModifier, text);
    QApplication::sendEvent(field, &press); QApplication::sendEvent(field, &release);
    QApplication::processEvents();
  };
  const auto reset = [&](QWidget* field) {
    bool activated = false;
    QElapsedTimer elapsed; elapsed.start(); QTimer menu_wait; menu_wait.setInterval(5);
    connect(&menu_wait, &QTimer::timeout, this, [&] {
      auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
      if (elapsed.elapsed() > 2000) { menu_wait.stop(); if (menu) menu->close(); return; }
      if (!menu) return;
      for (auto* action : menu->actions()) if (action->text() == QStringLiteral("Reset to Default")) {
        menu_wait.stop(); activated = true; menu->setActiveAction(action); key(menu, Qt::Key_Return); return;
      }
    });
    menu_wait.start();
    QContextMenuEvent event(QContextMenuEvent::Keyboard, field->rect().center(),
        field->mapToGlobal(field->rect().center()));
    QApplication::sendEvent(field, &event);
    while (menu_wait.isActive()) { QApplication::processEvents(); QThread::msleep(1); }
    QApplication::processEvents();
    field->clearFocus(); QApplication::processEvents();
    check(activated, "quick number opens the production default/reset menu");
  };
  resize(1920, 1080); raise(); activateWindow();
  for (const bool sdf : {false, true}) {
    if (!check(editor_.session.new_document().ok && editor_.creation.create_rectangle().ok, "fixture")) return false;
    const auto owner = *editor_.session.selection().primary;
    const AppearanceEntrySelection fill{{AppearanceOwnerKind::base, owner},
        editor_.session.document().appearance.appearance_of(owner)->base_entries.front().id};
    check(editor_.creation.create_rectangle().ok, "SDF reference fixture");
    const auto source = *editor_.session.selection().primary;
    check(editor_.session.set_selection({owner}, owner, false).ok &&
        editor_.appearance.set_fill_material_type({fill}, sdf ? FillMaterialType::sdf_gradient :
            FillMaterialType::linear_gradient).ok, "active material fixture");
    canvas_->activate_gradient_tool(); sync_panels(); QApplication::processEvents();
    std::vector<std::pair<QWidget*, const char*>> fields;
    if (sdf) fields = {{gradient_context_->sdf_distance(), "distance"},
        {gradient_context_->sdf_offset_x(), "sdf_offset.x"}, {gradient_context_->sdf_offset_y(), "sdf_offset.y"},
        {gradient_context_->sdf_source(), "sdf_source"}};
    else fields = {{gradient_context_->type(), "type"}, {gradient_context_->mapping(), "mapping_space"},
        {gradient_context_->spread(), "extend"}};
    for (const auto& [field, name] : fields) {
      const auto property = material_animation_property(fill.entry, name);
      const auto base = animation_base_value(editor_.session.document(), owner, property);
      if (!check(base && field->isVisible() && field->property("animatable").toBool(),
          "visible quick field has an authored animation binding")) {
        std::fprintf(stderr, "field=%s base=%d visible=%d bound=%d\n", name, bool(base),
            field->isVisible(), field->property("animatable").toBool());
        return false;
      }
      const auto original = editor_.session.document(); const auto history = editor_.session.undo_size();
      auto* number = qobject_cast<QDoubleSpinBox*>(field);
      auto* combo = qobject_cast<QComboBox*>(field);
      auto* surface = number ? static_cast<QWidget*>(number->findChild<QLineEdit*>()) : field;
      const auto edit = [&] {
        if (number) {
          auto* line = number->findChild<QLineEdit*>(); line->setFocus(); line->selectAll();
          key(line, 0, QString::number(number->value() + 7, 'f', number->decimals()));
          key(line, Qt::Key_Return); line->clearFocus();
        } else if (combo) {
          combo->setFocus(); key(combo, Qt::Key_Down); combo->clearFocus();
        } else {
          QMimeData mime; mime.setData(kObjectReferenceMime, QByteArray::fromStdString(source.text()));
          QDragEnterEvent enter(QPoint(8, 8), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
          QApplication::sendEvent(field, &enter);
          QDropEvent drop(QPointF(8, 8), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
          QApplication::sendEvent(field, &drop);
          check(drop.isAccepted(), "SDF source uses the production reference-drop route");
        }
        QApplication::processEvents(); sync_panels();
        check(!editor_.session.transaction_active(), "ordinary quick-field edit commits");
      };
      const auto restore = [&] {
        surface->clearFocus(); field->clearFocus(); QApplication::processEvents();
        while (editor_.session.undo_size() > history)
          if (!check(editor_.session.undo().ok, "restore quick-field lifecycle")) return;
        check(editor_.session.document() == original, "quick-field exact undo restoration");
        sync_panels();
      };
      const QPoint click(8, surface->height() / 3);
      for (const auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
        QMouseEvent event(type, click, surface->mapToGlobal(click), Qt::LeftButton,
            type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::AltModifier);
        QApplication::sendEvent(surface, &event);
      }
      QApplication::processEvents();
      auto* track = editor_.session.document().find_base_animation_track(owner, property);
      if (!check(track && field->property("animationState").toString() == "key on current frame",
          "Alt-click keys the active material and refreshes feedback")) return false;
      check(editor_.timeline.set_current_frame(10).ok, "tracked edit frame"); sync_panels(); edit();
      track = editor_.session.document().find_base_animation_track(owner, property);
      if (!check(track && track->keys.size() == 2 &&
          animation_base_value(editor_.session.document(), owner, property) == base,
          "ordinary quick edit keys without baking base material")) return false;
      const auto id = track->id; const auto keys = track->keys; const auto keyed = editor_.session.document();
      check(!animation_value_equal(keys.front().value, keys.back().value), "input changes its own channel");
      Document decoded;
      check(DocumentCodec::decode(DocumentCodec::encode(keyed), decoded).ok && decoded == keyed,
          "toolbar keys persist");
      check(editor_.timeline.set_current_frame(5).ok, "sampled toolbar frame"); sync_panels();
      const auto fresh = sampled_document_at_frame(keyed, 5, 100, {owner});
      const auto sampled = animation_base_value(editor_.session.displayed_document(), owner, property);
      check(sampled == animation_base_value(fresh, owner, property) && editor_.session.document() == keyed,
          "toolbar sampling agrees with fresh evaluation and preserves source");
      if (number) check(sampled && std::abs(number->value() - std::get<double>(*sampled)) < 0.01,
          "numeric quick field displays sampled value");
      check(field->property("animationState").toString() == "animated; no key on current frame",
          "toolbar feedback follows playback");
      if (number) {
        check(editor_.timeline.set_current_frame(10).ok, "keyed reset frame"); sync_panels(); reset(surface);
        const auto reset_document = editor_.session.document();
        check(reset_document != keyed && animation_base_value(reset_document, owner, property) == base &&
            editor_.session.undo().ok && editor_.session.document() == keyed && editor_.session.redo().ok &&
            editor_.session.document() == reset_document && editor_.session.undo().ok,
            "quick default reset keys the value with independent exact history");
        sync_panels();
        auto* line = number->findChild<QLineEdit*>(); line->setFocus(); line->selectAll();
        key(line, 0, QString::number(number->value() + 9)); key(line, Qt::Key_Escape);
        check(editor_.session.document() == keyed && !editor_.session.transaction_active(),
            "Escape restores keyed quick-number input");
      }
      check(editor_.timeline.set_current_frame(10).ok && editor_.timeline.set_animation_track_enabled(id, false).ok &&
          editor_.timeline.set_auto_key(true).ok, "disabled track fixture"); sync_panels(); edit();
      check(editor_.session.document().find_base_animation_track(id)->keys == keys &&
          animation_base_value(editor_.session.document(), owner, property) != base,
          "disabled toolbar tracks edit base with Auto Key and preserve keys");
      restore();
      check(editor_.timeline.set_current_frame(10).ok, "first Auto Key frame"); sync_panels(); edit();
      check(editor_.session.document().find_base_animation_track(owner, property) &&
          animation_base_value(editor_.session.document(), owner, property) == base,
          "toolbar Auto Key creates the channel without baking base");
      check(editor_.timeline.set_auto_key(false).ok, "restore Auto Key"); restore();
      check(editor_.timeline.set_current_frame(0).ok, "restore frame"); sync_panels();
    }
    if (sdf) {
      const auto y = material_animation_property(fill.entry, "sdf_offset.y");
      check(editor_.timeline.component_animation_command({{owner, y}}, ComponentKeyCommand::set).ok &&
          editor_.timeline.set_current_frame(10).ok &&
          editor_.appearance.set_material_properties({fill}, {.sdf_offset_y = 90}).ok &&
          editor_.timeline.set_current_frame(5).ok && editor_.timeline.set_auto_key(true).ok,
          "independently sampled offset companion fixture");
      const auto retained_y = *editor_.session.document().find_base_animation_track(owner, y);
      const auto material_base = editor_.session.document().appearance.appearance_entries(fill.target)->front().material;
      sync_panels();
      auto* line = gradient_context_->sdf_offset_x()->findChild<QLineEdit*>(); line->setFocus(); line->selectAll();
      key(line, 0, QStringLiteral("27")); key(line, Qt::Key_Return); line->clearFocus();
      check(*editor_.session.document().find_base_animation_track(owner, y) == retained_y &&
          editor_.session.document().appearance.appearance_entries(fill.target)->front().material == material_base &&
          editor_.session.document().find_base_animation_track(owner,
              material_animation_property(fill.entry, "sdf_offset.x")),
          "editing Offset X does not rekey or bake sampled Offset Y");
      check(editor_.timeline.set_auto_key(false).ok, "restore companion fixture Auto Key");
    }
  }
  // Switching appearance rows must retarget settings, keying and the real canvas handle.
  {
    if (!check(editor_.session.new_document().ok && editor_.timeline.set_auto_key(false).ok &&
        editor_.creation.create_rectangle().ok, "multiple-fill fixture")) return false;
    const auto owner = *editor_.session.selection().primary;
    const AppearanceTarget target{AppearanceOwnerKind::base, owner};
    const AppearanceEntrySelection first{target, editor_.session.document().appearance.appearance_entries(target)->front().id};
    if (!check(editor_.appearance.add_appearance_entry(target, AppearanceEntryKind::fill).ok,
        "second fill fixture")) return false;
    const AppearanceEntrySelection second{target, editor_.session.document().appearance.appearance_entries(target)->back().id};
    MaterialProperties properties;
    properties.type = FillMaterialType::radial_gradient;
    properties.extend = GradientExtendMode::repeat;
    properties.mapping_transform = AffineTransform{2., 0., 0., 2., -.4, -1.};
    check(editor_.appearance.set_fill_material_type({first}, FillMaterialType::linear_gradient).ok &&
        editor_.appearance.set_material_properties({second}, properties).ok, "distinct fill mappings and settings");
    canvas_->activate_gradient_tool(); sync_panels(); canvas_->frame_selected(); QApplication::processEvents();
    const auto original = editor_.session.document(); const auto history = editor_.session.undo_size();
    const auto select_fill = [&](const AppearanceEntrySelection& selection) {
      auto* rows = attributes_panel_->appearance_attributes()->findChild<QListWidget*>(QStringLiteral("AppearanceUnifiedRows"));
      if (!check(rows != nullptr, "appearance fill rows")) return false;
      for (int index = 0; index < rows->count(); ++index) {
        auto* row = rows->item(index);
        if (row->data(Qt::UserRole + 3).toString().toStdString() != selection.entry.text()) continue;
        rows->setCurrentItem(row, QItemSelectionModel::ClearAndSelect);
        QApplication::processEvents();
        return check(canvas_->gradient_tool_selection() == selection, "gradient target follows selected fill row");
      }
      return check(false, "requested fill row exists");
    };
    if (!select_fill(first) || !select_fill(second)) return false;
    check(gradient_context_->type()->currentData().toInt() == static_cast<int>(FillMaterialType::radial_gradient) &&
        gradient_context_->spread()->currentData().toInt() == static_cast<int>(GradientExtendMode::repeat),
        "quick settings follow second fill");
    check(editor_.session.document() == original && editor_.session.undo_size() == history,
        "fill navigation preserves document and history");
    const QPoint click(8, gradient_context_->spread()->height() / 3);
    for (const auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
      QMouseEvent event(type, click, gradient_context_->spread()->mapToGlobal(click), Qt::LeftButton,
          type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::AltModifier);
      QApplication::sendEvent(gradient_context_->spread(), &event);
    }
    QApplication::processEvents();
    check(editor_.session.document().find_base_animation_track(owner, material_animation_property(second.entry, "extend")) &&
        !editor_.session.document().find_base_animation_track(owner, material_animation_property(first.entry, "extend")),
        "quick settings key the selected fill only");
    check(editor_.session.undo_size() == history + 1 && editor_.session.undo().ok && editor_.session.document() == original,
        "second-fill keying exact undo");
    sync_panels(); QApplication::processEvents();
    const auto endpoint = [&]() -> QPointF {
      for (const auto& draw : editor_.frame.scene().items) if (draw.owner == owner)
        for (const auto& entry : draw.appearance_program) if (entry.entry == second.entry) {
          const auto matrix = inverse(entry.material.mapping_transform);
          if (!check(matrix.has_value(), "second fill has invertible mapping")) return {};
          const auto point = transform_point(*matrix, {1., 0.});
          const auto& bounds = entry.mapping_bounds;
          return canvas_->view_point_for_world(transform_point(entry.mapping_world,
              {bounds.x + point.x * bounds.width, bounds.y + (1. - point.y) * bounds.height}));
        }
      check(false, "evaluated second fill exists"); return {};
    };
    const auto mouse = [&](QEvent::Type type, QPointF point) {
      QMouseEvent event(type, point, canvas_->mapToGlobal(point.toPoint()),
          type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
          type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(canvas_, &event);
    };
    const auto snapping = canvas_->snap_preferences();
    auto unsnapped = snapping; unsnapped.enabled = false; canvas_->set_snap_preferences(unsnapped);
    const auto start = endpoint(), end = start + QPointF(-45., -30.);
    mouse(QEvent::MouseButtonPress, start);
    check(editor_.session.transaction_active(), "selected-fill handle starts production gesture");
    mouse(QEvent::MouseMove, (start + end) * .5); QApplication::processEvents();
    mouse(QEvent::MouseButtonRelease, end); QApplication::processEvents();
    canvas_->set_snap_preferences(snapping);
    const auto edited = editor_.session.document();
    const auto* before = original.appearance.appearance_entries(target);
    const auto* after = edited.appearance.appearance_entries(target);
    check(!editor_.session.transaction_active() && editor_.session.undo_size() == history + 1 &&
        QLineF(endpoint(), end).length() < 1. && after->front() == before->front() &&
        after->back().material.type == FillMaterialType::radial_gradient &&
        after->back().material.mapping_transform != before->back().material.mapping_transform,
        "second-fill handle edits only its mapping in one gesture");
    check(editor_.session.undo().ok && editor_.session.document() == original &&
        editor_.session.redo().ok && editor_.session.document() == edited, "selected-fill handle exact undo and redo");
    if (!select_fill(first)) return false;
    check(gradient_context_->type()->currentData().toInt() == static_cast<int>(FillMaterialType::linear_gradient) &&
        gradient_context_->spread()->currentData().toInt() == static_cast<int>(GradientExtendMode::pad),
        "quick settings switch back to first fill");
  }
#include "material_mapping_animation_smoke.inc"
#include "stroke_gradient_tool_smoke.inc"
#include "gradient_gpu_render_smoke.inc"
  return passed;
}

bool DesktopHarnessWindow::run_grid_warp_animation_smoke() {
  using namespace vecto::core;
  smoke_ = true;
  bool passed = true;
  const auto check = [&](bool ok, const char* label) {
    if (!ok) { passed = false; std::fprintf(stderr, "Grid Warp animation: %s\n", label); }
    return ok;
  };
  const auto wait = [](int milliseconds) {
    QElapsedTimer timer; timer.start();
    while (timer.elapsed() < milliseconds) { QApplication::processEvents(); QThread::msleep(1); }
  };
  const auto mouse = [&](QEvent::Type type, QPointF point, Qt::MouseButton button) {
    QMouseEvent event(type, point, canvas_->mapToGlobal(point.toPoint()),
        type == QEvent::MouseMove ? Qt::NoButton : button,
        type == QEvent::MouseButtonRelease ? Qt::NoButton : button, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &event);
  };
  if (!check(editor_.session.new_document().ok && editor_.creation.create_rectangle().ok &&
      editor_.creation.create_deformer(DeformerKind::grid_warp, CreationMode::child).ok, "fixture")) return false;
  const auto owner = *editor_.session.selection().primary;
  const auto base = editor_.session.document();
  const auto knots = base.find_bend(owner)->grid_knots;
  constexpr std::size_t index = 5;
  canvas_->activate_move_tool(); editor_.tools.set_canvas_widget_mode(CanvasWidgetMode::parameter_widgets);
  resize(1920, 1080); raise(); activateWindow(); sync_panels(); canvas_->fit_canvas(); wait(150);
  const auto position = [&](bool handle = false) {
    const auto& document = editor_.session.displayed_document();
    const auto* bend = document.find_bend(owner);
    const auto& knot = bend->grid_knots[index];
    auto point = knot.position;
    if (handle) { point.x += knot.handle_u.x; point.y += knot.handle_u.y; }
    return canvas_->view_point_for_world(transform_point(*document.world_matrix(owner),
        {point.x * bend->width, point.y * bend->height}));
  };
  const auto menu_command = [&](bool reset, QString expected_state) {
    bool activated = false;
    QTimer poll; poll.setInterval(5); QElapsedTimer elapsed; elapsed.start();
    connect(&poll, &QTimer::timeout, this, [&] {
      auto* menu = findChild<QMenu*>(QStringLiteral("gridWarpKnotMenu"));
      if (elapsed.elapsed() > 2000) { poll.stop(); if (menu) menu->close(); return; }
      if (!menu || !menu->isVisible()) return;
      auto* status = menu->findChild<QLabel*>(QStringLiteral("gridWarpKnotAnimationState"));
      check(status && status->property("animationState").toString() == expected_state,
          "point context uses shared authored-field animation feedback");
      auto* target_menu = reset ? menu : menu->findChild<QMenu*>(QStringLiteral("pathPointAnimationMenu"));
      auto* action = menu->findChild<QAction*>(reset ? QStringLiteral("gridWarpResetKnot") :
          QStringLiteral("pathPointSetKey"));
      if (!check(target_menu && action && action->isEnabled(), "production point key/default menu")) {
        poll.stop(); menu->close(); return;
      }
      poll.stop(); activated = true;
      if (target_menu != menu) {
        menu->setActiveAction(target_menu->menuAction());
        QKeyEvent right(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier); QApplication::sendEvent(menu, &right);
      }
      target_menu->setActiveAction(action);
      QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier); QApplication::sendEvent(target_menu, &enter);
    });
    poll.start(); const auto point = position();
    mouse(QEvent::MouseButtonPress, point, Qt::RightButton);
    mouse(QEvent::MouseButtonRelease, point, Qt::RightButton);
    while (poll.isActive()) { QApplication::processEvents(); QThread::msleep(1); }
    QApplication::processEvents(); canvas_->clearFocus(); QApplication::processEvents();
    return check(activated, "native knot context action activates");
  };
  if (!menu_command(false, "not animated")) return false;
  for (const auto field : kGridWarpAnimationFields)
    if (!check(editor_.session.document().find_base_animation_track(owner, grid_warp_animation_property(knots[index].id, field)),
        "context keys every eligible knot channel")) return false;
  const auto keyed = editor_.session.document(); const auto history = editor_.session.undo_size();
  check(editor_.timeline.set_current_frame(10).ok, "drag frame"); sync_panels();
  const auto drag = [&](bool handle, bool cancel) {
    const auto from = position(handle), to = from + QPointF(24, 17);
    mouse(QEvent::MouseButtonPress, from, Qt::LeftButton);
    mouse(QEvent::MouseMove, to, Qt::LeftButton); wait(40);
    check(editor_.session.transaction_active(), "real knot/handle move previews an edit");
    if (cancel) {
      QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier); QApplication::sendEvent(canvas_, &escape);
    }
    mouse(QEvent::MouseButtonRelease, to, Qt::LeftButton); QApplication::processEvents();
  };
  drag(false, false);
  check(!editor_.session.transaction_active() && editor_.session.undo_size() == history + 1 &&
      editor_.session.document().find_bend(owner)->grid_knots == knots &&
      editor_.session.displayed_document().find_bend(owner)->grid_knots[index].position != knots[index].position,
      "production knot drag commits active-track keys without baking intent");
  const auto moved = editor_.session.document();
  drag(true, true);
  check(editor_.session.document() == moved && !editor_.session.transaction_active(), "Escape restores handle preview exactly");
  drag(true, false);
  check(editor_.session.document().find_bend(owner)->grid_knots == knots &&
      editor_.session.displayed_document().find_bend(owner)->grid_knots[index].handle_u != knots[index].handle_u &&
      editor_.session.undo().ok && editor_.session.document() == moved, "real tangent drag keys and undoes independently");
  sync_panels();
  if (!menu_command(true, "mixed animation states")) return false;
  check(editor_.session.document().find_bend(owner)->grid_knots == knots &&
      editor_.session.displayed_document().find_bend(owner)->grid_knots[index] == knots[index] &&
      editor_.session.undo().ok && editor_.session.document() == moved && editor_.session.redo().ok && editor_.session.undo().ok &&
      editor_.session.undo().ok && editor_.session.document() == keyed, "knot defaults key changed values with exact undo/redo");
  return passed;
}

void DesktopHarnessWindow::run_halftone_stress(const QString& output) {
  using namespace vecto::core;
  smoke_=true;
  bool passed=true;
  const auto check=[&](bool ok,const char* message) {
    if(!ok) { passed=false; std::fprintf(stderr,"Halftone stress: %s\n",message); }
    return ok;
  };
  if(!check(QDir().mkpath(output),"evidence directory")) { QApplication::exit(1); return; }
  const auto blank=std::filesystem::path((output+"/fixture.vecto").toStdU16String());
  if(!check(DocumentCodec::write_atomic(blank,Document::make_new()).ok && editor_.session.open(blank).ok,
      "fresh fixture")) { QApplication::exit(1); return; }
  // Real image source and production post-appearance sampling, with varied
  // channels instead of an artificially constant remap input.
  QImage image(320,240,QImage::Format_RGBA8888);
  auto pixels=std::make_shared<ImagePixels>(); pixels->width=320; pixels->height=240;
  for(int y=0;y<240;++y)for(int x=0;x<320;++x) {
    const QColor color(32+208*x/319,40+200*y/239,64+140*((x^y)%256)/255);
    image.setPixelColor(x,y,color);
    pixels->half_rgba.push_back(float_to_half_pixel({float(color.redF()),float(color.greenF()),float(color.blueF()),1.f}));
  }
  const auto image_path=QDir(output).absoluteFilePath("source.png");
  QFile file(image_path);
  if(!check(image.save(image_path) && file.open(QIODevice::ReadOnly),"source image")) { QApplication::exit(1); return; }
  ImageIntent source; source.asset=make_uuid_v7(); source.locator=image_path.toStdString();
  source.digest=QCryptographicHash::hash(file.readAll(),QCryptographicHash::Sha256).toHex().toStdString();
  source.width=320; source.height=240; source.interpretation="Linear sRGB"; source.input_space=ImageInputSpace::linear_srgb;
  if(!check(editor_.images.place_images({source},CreationMode::normal).ok,"place image")) { QApplication::exit(1); return; }
  editor_.images.publish_image(image_content_key(*editor_.session.document().raster.find_image(*editor_.session.selection().primary)),pixels);
  if(!check(editor_.creation.create_generate(GenerateModifierKind::halftone).ok,"create Halftone")) { QApplication::exit(1); return; }
  const auto owner=*editor_.session.selection().primary;
  check(editor_.properties.set_properties({PropertyEdit{"halftone.width",320.0},PropertyEdit{"halftone.height",240.0},
      PropertyEdit{"halftone.spacing",1.25},PropertyEdit{"halftone.preserve_colors",true}}).ok,"dense grid");
  resize(1920,1080); apply_layout(); raise(); activateWindow(); sync_panels(); canvas_->fit_canvas();
  QApplication::processEvents();
  QPointer<SplineProfileEditor> curve;
  for(auto* widget:attributes_panel_->generate_attributes()->findChildren<QWidget*>("SplineProfileCurve_halftone-remap"))
    if(!widget->isHidden())curve=dynamic_cast<SplineProfileEditor*>(widget);
  if(!check(bool(curve),"production remap control")) { QApplication::exit(1); return; }
  for(QWidget* parent=curve;parent;parent=parent->parentWidget()) {
    if(auto* tabs=qobject_cast<QTabWidget*>(parent))for(int i=0;i<tabs->count();++i)
      if(tabs->widget(i)->isAncestorOf(curve))tabs->setCurrentIndex(i);
  }
  QApplication::processEvents();
  for(QWidget* parent=curve;parent;parent=parent->parentWidget())
    if(auto* scroll=qobject_cast<QScrollArea*>(parent)) {
      scroll->ensureWidgetVisible(curve); QApplication::processEvents();
    }
  const auto send=[&](QEvent::Type type,QPointF point,Qt::MouseButton button,Qt::MouseButtons buttons) {
    QMouseEvent event(type,point,QPointF(curve->mapToGlobal(point.toPoint())),button,buttons,Qt::NoModifier);
    QApplication::sendEvent(curve,&event);
  };
  const auto plot=curve->plotRect();
  const auto position=[&](double x,double y) { return QPointF{plot.left()+x*plot.width(),plot.bottom()-y*plot.height()}; };
  const auto handle=curve->profile().front().out_handle;
  send(QEvent::MouseButtonPress,position(handle.x,handle.y),Qt::LeftButton,Qt::LeftButton);
  if(!check(curve->gestureActive(),"grab actual tangent handle")) {
    const auto local=curve->mapTo(this,position(handle.x,handle.y).toPoint());
    const auto* grabber=QWidget::mouseGrabber();
    std::fprintf(stderr,"window %dx%d handle=(%d,%d) grabber=%s/%s\n",width(),height(),local.x(),local.y(),
        grabber?grabber->metaObject()->className():"none",grabber?qPrintable(grabber->objectName()):"none");
    std::fprintf(stderr,"curve %dx%d visible=%d status=%s\n",curve->width(),curve->height(),curve->isVisible(),qPrintable(status_bar_->message()));
    const auto& point=curve->profile().front(); const auto screen=position(handle.x,handle.y);
    std::fprintf(stderr,"enabled=%d point=(%g,%g) handle=(%g,%g) pixel=(%g,%g) selected_first=%d transaction=%d\n",
        curve->isEnabled(),point.position,point.value,handle.x,handle.y,screen.x(),screen.y(),
        !curve->selected_point_ids().empty() && curve->selected_point_ids().front()==point.id,editor_.session.transaction_active());
    QApplication::exit(1); return;
  }
  QJsonArray samples; std::vector<double> interaction;
  const auto undo_before=editor_.session.undo_size();
  for(int i=-4;i<30;++i) {
    const auto before=canvas_->metrics(); const auto evaluation=editor_.frame.metrics().cumulative_duration_ms;
    MotionPathUiEventTrace trace; MotionPathUiEventTrace::active=&trace;
    QElapsedTimer timer; timer.start();
    send(QEvent::MouseMove,position(.32+.08*std::sin(i*.31),.4+.22*std::cos(i*.23)),Qt::NoButton,Qt::LeftButton);
    const double dispatched=timer.nsecsElapsed()/1e6;
    QApplication::processEvents();
    const double elapsed=timer.nsecsElapsed()/1e6;
    MotionPathUiEventTrace::active=nullptr;
    const auto after=canvas_->metrics();
    check(curve && curve->gestureActive() && editor_.frame.scene().items.size()==49152,
        "dense drag retains control and all marks");
    if(i>=0) {
      interaction.push_back(elapsed);
      QJsonObject stages;
      for(const auto& stage:trace.stages) stages.insert(stage.name,(stage.end_ns-stage.begin_ns)/1e6);
      const auto& render=after.last_render_stages;
      samples.append(QJsonObject{{"interaction_ms",elapsed},
          {"event_pump_ms",elapsed-dispatched},{"active_window",isActiveWindow()},{"ui_stages",stages},
          {"acquire_ms",(render.acquire_image.end_ns-render.acquire_image.begin_ns)/1e6},
          {"present_ms",render.present_ms},{"flush_ms",render.flush_ms},
          {"evaluator_ms",editor_.frame.metrics().cumulative_duration_ms-evaluation},
          {"renderer_last_ms",after.last_renderer_duration_ms},
          {"draw_submissions",qint64(after.scene_draw_calls-before.scene_draw_calls)},
          {"presents",qint64(after.frames_presented-before.frames_presented)}});
    }
  }
  send(QEvent::MouseButtonRelease,position(.32,.4),Qt::LeftButton,Qt::NoButton);
  check(!editor_.session.transaction_active() && editor_.session.undo_size()==undo_before+1,"one tangent-drag undo step");
  std::ranges::sort(interaction);
  QJsonObject report{{"passed",passed},{"marks",49152},{"spacing",1.25},
      {"median_interaction_ms",interaction[interaction.size()/2]},
      {"p95_interaction_ms",interaction[std::size_t((interaction.size()-1)*.95)]},{"samples",samples}};
  QFile result(output+"/report.json");
  check(result.open(QIODevice::WriteOnly) && result.write(QJsonDocument(report).toJson())>0,"write report");
  QApplication::exit(passed?0:1);
}

void DesktopHarnessWindow::run_hierarchy_navigation_smoke(const QString& output) {
  using namespace vecto::core;
  const auto require = [](bool passed, const char* message) {
    if (!passed) { std::fprintf(stderr, "Navigation smoke: %s\n", message); std::exit(1); }
  };
#ifndef _WIN32
  const auto settle_compositor_for_capture = [] {
    QApplication::processEvents(QEventLoop::AllEvents, 100);
    QThread::msleep(1000);
    QApplication::processEvents(QEventLoop::AllEvents, 100);
  };
#endif
  const bool parent_selection_only = QApplication::arguments().contains(
      QStringLiteral("--parent-selection-only"));
  resize(1920,1080);
  raise(); activateWindow();
  const auto key = [](QWidget* widget, int code, QString text = {}) {
    for (const auto type : {QEvent::KeyPress, QEvent::KeyRelease}) {
      QKeyEvent event(type, code, Qt::NoModifier, text);
      QApplication::sendEvent(widget, &event);
    }
  };
  const auto click_canvas = [this](Point world, Qt::KeyboardModifiers modifiers) {
    const auto point = canvas_->view_point_for_world(world);
    for (const auto type : {QEvent::MouseButtonPress,QEvent::MouseButtonRelease}) {
      QMouseEvent event(type, point, canvas_->mapToGlobal(point.toPoint()), Qt::LeftButton,
          type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, modifiers);
      QApplication::sendEvent(canvas_, &event);
    }
  };
  const auto center = [this](const Uuid& id) {
    for (const auto& proxy : editor_.frame.scene().manipulation_proxies) {
      if (proxy.owner != id) continue;
      const auto bounds = proxy.local_bounds;
      return transform_point(proxy.world_matrix,
          {bounds.x + bounds.width * 0.5, bounds.y + bounds.height * 0.5});
    }
    return Point{};
  };
  QDir().mkpath(output);
  const auto* zoom_controls = status_bar_->findChild<QWidget*>(QStringLiteral("CanvasZoomControls"));
  const auto* zoom_percent = status_bar_->findChild<QPushButton*>(QStringLiteral("CanvasZoomPercent"));
  const auto capture = [this, &output, &require, zoom_controls](const QString& name) {
    for (const auto* button : zoom_controls->findChildren<QPushButton*>())
      require(zoom_controls->rect().contains(button->geometry()), "zoom buttons fit status bar");
    // Diagnostic-only GPU readback; the interactive path never captures pixels.
    canvas_->enable_diagnostic_capture(true);
    canvas_->submit_scene();
    const auto frame = canvas_->consume_diagnostic_frame();
    canvas_->enable_diagnostic_capture(false);
    require(frame.has_value(), "production GPU diagnostic frame");
    const QImage image(frame->bgra_pixels.data(), static_cast<int>(frame->width),
        static_cast<int>(frame->height), static_cast<int>(frame->width * 4U),
        QImage::Format_ARGB32_Premultiplied);
    require(image.save(output + "/" + name + "-canvas.png"), "canvas image");
    require(grab().save(output + "/" + name + "-widgets.png"), "widget image");
    return image.copy();
  };
  if (QApplication::arguments().contains(QStringLiteral("--camera-navigation-only"))) {
#include "camera_navigation_smoke.inc"
    return;
  }
  if (!parent_selection_only) {
    (void)editor_.session.clear_selection();
    require(editor_.creation.create_rectangle().ok, "create first object");
    const auto a = *editor_.session.selection().primary;
    require(editor_.creation.create_rectangle().ok, "create second object");
    const auto b = *editor_.session.selection().primary;
    require(editor_.properties.set_properties({{std::string(kTransformPositionX), 700.0}}).ok, "separate rectangles");
    canvas_->submit_scene(); sync_panels();
    settle_compositor_for_capture();
    const QPersistentModelIndex retained_root(object_manager_->tree()->model()->index(0,0));
    (void)editor_.session.clear_selection(); sync_panels(); canvas_->update_overlays();
    canvas_->fit_canvas();
    click_canvas(center(a), Qt::NoModifier);
    require(editor_.session.selection().primary == a, "canvas click selects first object");
    click_canvas(center(b), Qt::ShiftModifier);
    require(editor_.session.selection().ordered.size() == 2, "canvas shift multi selection");
    require(object_manager_->tree()->selectionModel()->selectedRows().size() == 2, "manager reflects canvas multi selection");
    require(retained_root.isValid(), "selection changes retain unchanged hierarchy rows");
    const auto swatch = [&] {
      return object_manager_->tree()->rowIndex(QString::fromStdString(b.text())).data(kHierarchySwatchRole);
    };
    const auto before_swatch = swatch();
    require(editor_.session.begin_transaction("Hierarchy color preview").ok &&
        editor_.properties.stream_properties({{std::string(kBaseFillColor),Color{.2,.4,.6,1.0}}}).ok,
        "preview selected owner colors");
    sync_panel_values();
    require(swatch()!=before_swatch, "retained hierarchy displays preview color");
    require(editor_.session.cancel_transaction().ok, "cancel hierarchy color preview");
    sync_panels();
    require(retained_root.isValid() && swatch()==before_swatch,
        "cancelled preview reconciles hierarchy row values in place");
    const auto before = editor_.session.document();
    const auto undo = editor_.session.undo_size();
    canvas_->set_zoom_scale(0.15);
    canvas_->setFocus(); key(canvas_, Qt::Key_F);
    require(canvas_->zoom_scale() > 0.15, "F changes the camera scale");
    const auto pa = canvas_->view_point_for_world(center(a));
    const auto pb = canvas_->view_point_for_world(center(b));
    require(canvas_->rect().contains(pa.toPoint()) && canvas_->rect().contains(pb.toPoint()), "F frames both objects");
    require(std::abs((pa.x()+pb.x())*0.5-canvas_->width()*0.5)<1e-6, "F centers the combined selection");
    const auto owner = object_manager_->tree()->rowIndex(QString::fromStdString(b.text()));
    require(owner.isValid(), "thumbnail owner row");
    object_manager_->tree()->scrollTo(owner);
    const auto thumb = hierarchy_swatch_rect(object_manager_->tree()->visualRect(owner),
        owner.data(kHierarchyDepthRole).toInt()).center();
    QMouseEvent double_click(QEvent::MouseButtonDblClick, thumb, object_manager_->tree()->viewport()->mapToGlobal(thumb),
        Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(object_manager_->tree()->viewport(), &double_click);
    const auto framed = canvas_->view_point_for_world(center(b));
    require(std::abs(framed.x()-canvas_->width()*0.5)<1e-6 &&
        std::abs(framed.y()-canvas_->height()*0.5)<1e-6, "thumbnail frames clicked object");
    findChild<QAction*>("Zoom100")->trigger();
    require(std::abs(canvas_->zoom_scale() - 1.0) < 1e-8, "100 percent action");
    require(zoom_percent->text() == "100%", "live percentage");
    findChild<QPushButton*>("CanvasZoomIn")->click();
    require(canvas_->zoom_scale() > 1.0, "zoom in");
    findChild<QPushButton*>("CanvasZoomOut")->click();
    require(std::abs(canvas_->zoom_scale() - 1.0) < 1e-8, "zoom out");
    const QPointF wheel_point(canvas_->width()*0.5, canvas_->height()*0.5);
    QWheelEvent wheel(wheel_point, canvas_->mapToGlobal(wheel_point.toPoint()), {}, {0,120},
        Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(canvas_, &wheel);
    require(canvas_->zoom_scale()>1.0 && zoom_percent->text()!="100%", "wheel updates percentage");
    canvas_->set_zoom_scale(1.0);
    header_->search()->setFocus(); key(header_->search(), Qt::Key_F, "f");
    require(header_->search()->text().contains("f") && std::abs(canvas_->zoom_scale()-1.0)<1e-8, "typing owns F");
    header_->search()->clear(); canvas_->setFocus();
    const QPointF pan_start(canvas_->width()*0.5, canvas_->height()*0.5);
    const QPointF pan_delta(47, -29);
    const auto pan_event = [&](QEvent::Type type, QPointF position, Qt::MouseButton button,
                                Qt::MouseButtons buttons) {
      QMouseEvent event(type, position, canvas_->mapToGlobal(position.toPoint()), button, buttons, Qt::NoModifier);
      QApplication::sendEvent(canvas_, &event);
    };
    QPointingDevice tablet(QStringLiteral("Navigation tablet"), 23, QInputDevice::DeviceType::Stylus,
        QPointingDevice::PointerType::Pen, QInputDevice::Capability::Position | QInputDevice::Capability::Pressure, 1, 3);
    const auto tablet_event = [&](QEvent::Type type, QPointF position, Qt::MouseButton button,
                                    Qt::MouseButtons buttons, double pressure) {
      QTabletEvent event(type, &tablet, position, canvas_->mapToGlobal(position.toPoint()),
          pressure, 0, 0, 0, 0, 0, Qt::NoModifier, button, buttons);
      QApplication::sendEvent(canvas_, &event);
    };
    for (const bool pencil : {true, false}) {
      if (pencil) canvas_->activate_pencil_tool(); else canvas_->activate_pen_tool();
      const auto pan_before = canvas_->view_point_for_world(center(a));
      pan_event(QEvent::MouseButtonPress, pan_start, Qt::MiddleButton, Qt::MiddleButton);
      pan_event(QEvent::MouseMove, pan_start + pan_delta, Qt::NoButton, Qt::MiddleButton);
      pan_event(QEvent::MouseButtonRelease, pan_start + pan_delta, Qt::MiddleButton, Qt::NoButton);
      const auto panned = canvas_->view_point_for_world(center(a));
      require(QLineF(panned, pan_before + pan_delta).length() < 1e-6,
              "middle mouse pans with Pen and Pencil active");
      pan_event(QEvent::MouseMove, pan_start, Qt::NoButton, Qt::NoButton);
      require(canvas_->view_point_for_world(center(a)) == panned && QWidget::mouseGrabber() != canvas_,
              "middle mouse release stops panning and releases capture");
      tablet_event(QEvent::TabletPress, pan_start, Qt::MiddleButton, Qt::MiddleButton, .6);
      tablet_event(QEvent::TabletMove, pan_start + pan_delta, Qt::NoButton, Qt::MiddleButton, .7);
      tablet_event(QEvent::TabletRelease, pan_start + pan_delta, Qt::MiddleButton, Qt::NoButton, 0);
      const auto tablet_panned = canvas_->view_point_for_world(center(a));
      require(QLineF(tablet_panned, panned + pan_delta).length() < 1e-6,
              "pressure-tablet middle button pans before drawing-tool contact handling");
      tablet_event(QEvent::TabletMove, pan_start, Qt::NoButton, Qt::NoButton, 0);
      require(canvas_->view_point_for_world(center(a)) == tablet_panned && QWidget::mouseGrabber() != canvas_,
              "tablet release ends navigation and hover cannot keep panning");
    }
    canvas_->activate_move_tool();
    if (command_palette_->popup()) command_palette_->popup()->hide();
    findChild<QAction*>("ZoomFitCanvas")->trigger();
    settle_compositor_for_capture();
    capture("desktop");
    resize(1100,760); apply_layout();
    settle_compositor_for_capture();
    findChild<QPushButton*>("CanvasZoomFit")->click();
    const auto fitted = make_canvas_projection(editor_.frame.scene().artboard_bounds,
        canvas_->width(), canvas_->height(), devicePixelRatioF(), {});
    require(std::abs(canvas_->zoom_scale()-fitted.scale*fitted.device_scale)<1e-8,
        "fit after resize");
    canvas_->set_zoom_scale(1.0);
    resize(1180,800); apply_layout(); settle_compositor_for_capture();
    require(std::abs(canvas_->zoom_scale()-1.0)<1e-8, "100 percent survives resize");
    capture("narrow");
    resize(1920,1080); apply_layout(); settle_compositor_for_capture();
    require(object_manager_->tree()->isVisible(), "hierarchy visible for state-control gestures");
    require(editor_.session.document() == before && editor_.session.undo_size() == undo, "navigation preserves intent and undo");
    verify_hierarchy_state_strokes(a,b);
  }
  if (!QApplication::arguments().contains(QStringLiteral("--hierarchy-retention-only"))) {
#include "hierarchy_parent_selection_smoke.inc"
  }
  if (!parent_selection_only)
    std::fprintf(stdout, "Canvas selection, F, typing, status zoom and resize smoke passed\n");
  QApplication::exit(0);
}

}  // namespace vecto_desktop
