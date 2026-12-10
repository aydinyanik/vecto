#include "desktop_harness_window.hpp"
#include "attribute_tooltips.hpp"
#include "vecto/core/audio_probe.hpp"
#include "vecto/core/editorial.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/sound_audio.hpp"
#include <QtGui/QHelpEvent>
#include <QtWidgets/QToolTip>
#include <cstring>

namespace vecto_desktop {

void DesktopHarnessWindow::verify_hierarchy_state_strokes(const vecto::core::Uuid& a, const vecto::core::Uuid& b) {
  using namespace vecto::core;
  const auto require = [](bool ok, const char* message) {
    if (!ok) { std::fprintf(stderr,"State stroke smoke: %s\n",message); std::exit(1); }
  };
  const auto point = [this,&require](const Uuid& id, HierarchyStateControl control) {
    const auto item = object_manager_->tree()->rowIndex(QString::fromStdString(id.text()));
    require(item.isValid(),"object row");
    const auto rect = object_manager_->tree()->visualRect(item);
    const int depth = item.data(kHierarchyDepthRole).toInt();
    const int x = control == HierarchyStateControl::locks ? rect.right()-hierarchy_px(18) :
        hierarchy_control_x(control == HierarchyStateControl::enabled ?
            kHierarchyEnableLeft : kHierarchyVisibilityLeft,depth)+hierarchy_px(9);
    return QPoint(x,rect.center().y());
  };
  const auto mouse = [this](QEvent::Type type,QPoint point) {
    QMouseEvent event(type,point,object_manager_->tree()->viewport()->mapToGlobal(point),
        type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
        type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton,Qt::NoModifier);
    QApplication::sendEvent(object_manager_->tree()->viewport(),&event);
  };
  for (auto control : {HierarchyStateControl::enabled,HierarchyStateControl::visibility,HierarchyStateControl::locks}) {
    if (control == HierarchyStateControl::locks) {
      require(editor_.session.set_selection({a,b},a).ok,"select rows to lock");
      sync_panels();
      require(object_manager_->lock_button()->text().isEmpty() && !object_manager_->lock_button()->icon().isNull(),"icon-only lock button");
      const auto undo = editor_.session.undo_size();
      object_manager_->lock_button()->click();
      require(object_manager_->lock_button()->isChecked() && editor_.session.undo_size()==undo+1,"toolbar locks selection in one undo");
    }
    const auto before = editor_.session.document();
    const auto selection = editor_.session.selection();
    const auto undo = editor_.session.undo_size();
    mouse(QEvent::MouseButtonPress,point(a,control));
    require(object_manager_->tree()->stateStrokeActive(),"press survives production refresh");
    mouse(QEvent::MouseMove,point(b,control));
    require(editor_.session.document()!=before,"stroke mutates source intent");
    const bool equal = control == HierarchyStateControl::enabled ?
        editor_.session.document().enabled_of(a)==editor_.session.document().enabled_of(b) :
        control == HierarchyStateControl::visibility ?
            editor_.session.document().visibility_of(a)==editor_.session.document().visibility_of(b) :
            editor_.session.document().locks_of(a)==editor_.session.document().locks_of(b);
    require(equal,"both objects receive first state");
    mouse(QEvent::MouseButtonRelease,point(b,control));
    require(editor_.session.selection()==selection && editor_.session.undo_size()==undo+1,"one undo and unchanged selection");
    require(editor_.session.undo().ok && editor_.session.document()==before,"undo restores live canvas scene");
    canvas_->submit_scene(); sync_panels();
    mouse(QEvent::MouseButtonPress,point(a,control));
    mouse(QEvent::MouseMove,point(b,control));
    QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
    QApplication::sendEvent(object_manager_->tree(),&escape);
    require(!object_manager_->tree()->stateStrokeActive() && editor_.session.document()==before,"global Escape cancels whole stroke");
  }
  object_manager_->lock_button()->click();
  require(!object_manager_->lock_button()->isChecked() && editor_.session.document().locks_of(a)->bits==0 &&
          editor_.session.document().locks_of(b)->bits==0,"toolbar unlocks selected rows");
  std::fprintf(stdout,"Production enable, visibility, lock strokes and global Escape passed\n");
}

bool DesktopHarnessWindow::run_knife_smoke() {
  using namespace vecto::core;
  const auto check = [](bool value, const char* label) {
    if (!value) std::fprintf(stderr, "Knife desktop: %s\n", label);
    return value;
  };
  const auto mouse = [&](QEvent::Type type, QPointF point) {
    QMouseEvent event(type, point, canvas_->mapToGlobal(point.toPoint()),
        type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
        type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &event);
  };
  const auto drag = [&](QPointF a, QPointF b) {
    mouse(QEvent::MouseButtonPress, a);
    for (int i = 1; i <= 12; ++i) mouse(QEvent::MouseMove, a + (b - a) * (i / 12.0));
    mouse(QEvent::MouseButtonRelease, b); QApplication::processEvents();
  };
  if (!check(editor_.session.new_document().ok && editor_.creation.create_rectangle().ok, "source fixture")) return false;
  const auto source = *editor_.session.selection().primary;
  canvas_->fit_canvas(); sync_panels(); QApplication::processEvents();
  const auto item = editor_.frame.scene().items.front();
  const auto center = transform_point(item.world_matrix,
      {item.local_bounds.x + item.local_bounds.width * .5, item.local_bounds.y + item.local_bounds.height * .5});
  const auto start = canvas_->view_point_for_world({center.x, center.y - 180});
  const auto end = canvas_->view_point_for_world({center.x, center.y + 180});
  tool_rail_->knife_tool()->trigger();
  if (!check(canvas_->knife_tool_active() && tool_rail_->knife_tool()->isChecked() && pencil_context_->knife_width()->isVisible(),
      "left rail activates Knife and the shared cut-width control")) return false;
  pencil_context_->knife_width()->setValue(12);
  canvas_->set_pencil_stabilizer_enabled(false); canvas_->set_pencil_smoothness(0);
  const auto history = editor_.session.undo_size();
  drag(start, end);
  const auto knife = *editor_.session.selection().primary;
  const auto cutters = knife_cutter_paths(editor_.session.document(), knife);
  if (!check(is_knife(editor_.session.document(), knife) && cutters.size() == 1 &&
      editor_.session.undo_size() == history + 1 && editor_.session.document().find_primitive(source) &&
      editor_.frame.scene().items.size() == 2, "canvas draw creates one live cut in one undo")) return false;
  const auto cutter = cutters.front();
  const auto authored = editor_.session.document();
  mouse(QEvent::MouseButtonPress, start); mouse(QEvent::MouseMove, end);
  QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
  QApplication::sendEvent(canvas_, &escape);
  if (!check(editor_.session.document() == authored, "Escape cancels the next cut")) return false;
  canvas_->activate_node_tool(); sync_panels();
  const auto* path = editor_.session.document().find_path(cutter);
  const auto anchor = path->contours.front().anchors.front().position;
  const auto anchor_view = canvas_->view_point_for_world(transform_point(*editor_.session.document().world_matrix(cutter), anchor));
  drag(anchor_view, anchor_view + QPointF(20, 0));
  if (!check(editor_.session.selection().primary == cutter && editor_.session.document().find_path(cutter)->contours.front().anchors.front().position != anchor &&
      editor_.session.undo().ok && editor_.session.document() == authored, "Node tool edits the original cutter from parent selection")) return false;
  if (!editor_.session.set_selection(knife).ok) return false;
  canvas_->activate_corner_tool(); sync_panels();
  mouse(QEvent::MouseButtonPress, anchor_view); mouse(QEvent::MouseButtonRelease, anchor_view);
  if (!check(editor_.session.selection().primary == cutter && !editor_.session.selected_path_components().empty(),
      "Rounding tool addresses original cutter anchors from parent selection")) return false;
  if (!editor_.session.set_selection(knife).ok) return false;
  canvas_->activate_stroke_width_tool(); sync_panels();
  const auto middle = canvas_->view_point_for_world(center);
  drag(middle, middle + QPointF(25, 0));
  if (!check(editor_.session.selection().primary == cutter &&
      !editor_.session.document().appearance.appearance_of(cutter)->base_entries.front().stroke_width_profile.empty() &&
      editor_.session.undo().ok && editor_.session.document() == authored,
      "Stroke Width tool edits the original cutter from parent selection")) return false;
  if (!editor_.session.set_selection(knife).ok) return false;
  // Knife's default shortcut is Shift+K (hotkey_defaults.cpp).
  QKeyEvent key(QEvent::KeyPress, Qt::Key_K, Qt::ShiftModifier);
  QApplication::sendEvent(canvas_, &key);
  drag(start + QPointF(30, 0), end + QPointF(30, 0));
  if (!check(canvas_->knife_tool_active() && editor_.session.selection().primary == knife &&
      knife_cutter_paths(editor_.session.document(), knife) == cutters &&
      editor_.session.document().find_path(cutter)->contours.size() == 2 &&
      *editor_.session.document().children_of(knife) == std::vector<Uuid>{source, cutter},
       "Shift+K shortcut appends to one shared cutter in a flat Knife")) return false;
  sync_panels();
  const auto live = editor_.session.document();
  canvas_->activate_stroke_width_tool(); sync_panels();
  drag(middle, middle + QPointF(15, 0));
  const auto first_contour = editor_.session.document().find_path(cutter)->contours.front().id;
  const auto& first_profile = editor_.session.document().appearance.appearance_of(cutter)->base_entries.front().stroke_width_profile;
  if (!check(!first_profile.empty() && std::ranges::all_of(first_profile, [&](const auto& knot) {
        return knot.contour == first_contour;
      }), "Stroke Width drag addresses only the first cutter contour")) return false;
  const auto first_widths = first_profile;
  drag(middle + QPointF(30, 0), middle + QPointF(45, 0));
  const auto second_contour = editor_.session.document().find_path(cutter)->contours.back().id;
  const auto& both_profiles = editor_.session.document().appearance.appearance_of(cutter)->base_entries.front().stroke_width_profile;
  if (!check(std::ranges::all_of(first_widths, [&](const auto& knot) {
        return std::ranges::find(both_profiles, knot) != both_profiles.end();
      }) && std::ranges::any_of(both_profiles, [&](const auto& knot) { return knot.contour == second_contour; }) &&
      editor_.session.undo().ok && editor_.session.undo().ok && editor_.session.document() == live,
      "editing the second cutter width preserves the first and both edits undo independently")) return false;
  if (!editor_.session.set_selection(knife).ok) return false;
  sync_panels();
  QMenu object_menu(this);
  bool converted{}, failed{};
  populate_default_object_menu(object_menu, editor_,
      [&] { converted = true; canvas_->submit_scene(); sync_panels(); },
      [&](QString error) { failed = true; std::fprintf(stderr, "%s\n", qPrintable(error)); });
  auto* convert = object_menu.findChild<QAction*>(QStringLiteral("CollapseToCurvesObjectAction"));
  if (!check(convert && convert->text() == QStringLiteral("Convert to Curves") && convert->isEnabled(),
      "Knife object context menu exposes enabled Convert to Curves (Collapse)")) return false;
  convert->trigger();
  if (!check(converted && !failed && editor_.session.document().find_group(knife) &&
      editor_.session.document().find_group(knife)->children.size() == 3 &&
      !editor_.session.document().contains_node(cutter) && editor_.session.undo().ok && editor_.session.document() == live,
      "context conversion bakes independent pieces and undo restores the live Knife")) return false;
  sync_panels();
  if (!check(application_menus_->convert_action() && application_menus_->convert_action()->isEnabled(), "Edit menu enables Knife conversion")) return false;
  application_menus_->convert_action()->trigger();
  if (!check(editor_.session.document().find_group(knife) && !editor_.session.document().contains_node(source) &&
      editor_.session.undo().ok && editor_.session.document() == live, "Edit Convert to Curves also bakes the Knife")) return false;
  std::fprintf(stdout, "Knife desktop checks passed\n");
  return true;
}

void DesktopHarnessWindow::run_layout_smoke(const QString& output) {
  using namespace vecto::core;
  smoke_ = true;
  bool passed = true;
  const auto check = [&](bool value, const char* label) {
    if (!value) { passed = false; qWarning("Layout: %s", label); }
    return value;
  };
  const auto wait = [](int milliseconds) {
    QElapsedTimer timer; timer.start();
    while (timer.elapsed() < milliseconds) { QApplication::processEvents(); QThread::msleep(1); }
  };
  if (!check(QDir().mkpath(output), "evidence directory")) { QApplication::exit(2); return; }
  Document document = Document::make_new();
  const auto board = document.artboard().id;
  const auto layout = document.create_layout({board, {}, 0}, TransformIntent{Point{80, 80}});
  check(document.set_layout_property(layout, "layout.width", 960.0), "frame width");
  check(document.set_layout_property(layout, "layout.height", 600.0), "frame height");
  check(document.set_layout_property(layout, "layout.mode", std::string("Grid")), "grid mode");
  check(document.set_layout_property(layout, "layout.columns", std::int64_t{12}), "grid columns");
  check(document.set_layout_property(layout, "layout.gap", 8.0), "grid gap");
  check(document.set_layout_property(layout, "layout.line_gap", 8.0), "grid line gap");
  for (const auto* side : {"left", "top", "right", "bottom"})
    check(document.set_layout_property(layout, std::string("layout.padding_") + side, 24.0), "guide padding");
  std::vector<Uuid> children;
  for (std::size_t i = 0; i < 96; ++i) {
    const auto id = document.create_rectangle({board, layout, i}); children.push_back(id);
    check(document.set_layout_property(id, "layout_item.width_policy", std::string("Fill")) &&
          document.set_layout_property(id, "layout_item.height_policy", std::string("Fill")) &&
          document.set_layout_property(id, "layout_item.content", std::string("Uniform Fit")), "item fit");
  }
  Uuid unrelated;
  for (int i = 0; i < 12; ++i) unrelated = document.create_rectangle(Point{1250.0, 80.0 + i * 75});
  const auto fixture = std::filesystem::path((output + "/layout.vecto").toStdU16String());
  if (!check(DocumentCodec::write_atomic(fixture, document).ok && editor_.session.open(fixture).ok, "open fixture")) {
    QApplication::exit(2); return;
  }
  resize(1920, 1080); apply_layout(); raise(); activateWindow();
  check(editor_.session.set_selection({layout}, layout).ok, "select Layout");
  canvas_->activate_move_tool(); editor_.tools.set_canvas_widget_mode(CanvasWidgetMode::parameter_widgets);
  sync_panels(); attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->layout_attributes());
  canvas_->fit_canvas(); canvas_->submit_scene(); wait(150);
  check(findChild<QAction*>("CreateLayout") && !findChild<QAction*>("CreateLayoutNormal"), "single Layout creation entry");
  auto* guides_menu = findChild<QMenu*>("GuidesMenu");
  auto* layout_guides = findChild<QAction*>("ShowLayoutGuides");
  auto* show_bounds = findChild<QAction*>("ShowArtboardBounds");
  auto* field_heat_map = findChild<QAction*>("FieldHeatMap");
  auto* helpers = findChild<QAction*>("ShowHelpers");
  auto* view_menu = findChild<QMenu*>("ViewMenu");
  if (check(guides_menu && layout_guides && show_bounds && view_menu && field_heat_map && helpers &&
            view_menu->actions().contains(guides_menu->menuAction()) &&
            guides_menu->actions().contains(field_heat_map) && !view_menu->actions().contains(field_heat_map) &&
            guides_menu->actions().contains(helpers) && !view_menu->actions().contains(helpers) &&
            guides_menu->actions().contains(show_bounds) && show_bounds->isCheckable() &&
            show_bounds->text() == QStringLiteral("Artboard Bounds") &&
            guides_menu->actions().contains(layout_guides) && layout_guides->isCheckable() &&
            layout_guides->text() == QStringLiteral("Layout Guides"),
            "View Guides submenu and Layout toggle")) {
    const bool saved = layout_guides->isChecked();
    const auto authored = editor_.session.document();
    check(editor_.session.set_selection({},std::nullopt).ok,"deselect Layout for guides");
    const auto capture = [&](bool visible) {
      layout_guides->setChecked(visible);
      canvas_->enable_diagnostic_capture(true); canvas_->submit_scene(); wait(400);
      QImage image;
      if (auto frame = canvas_->consume_diagnostic_frame())
        image = QImage(frame->bgra_pixels.data(),int(frame->width),int(frame->height),
                       int(frame->width * 4),QImage::Format_ARGB32).copy();
      canvas_->enable_diagnostic_capture(false);
      return image;
    };
    const auto selection_only = capture(false);
    const auto persistent = capture(true);
    check(canvas_->snap_preferences().show_layout_guides && workspace_.snap_preferences.show_layout_guides &&
          !selection_only.isNull() && !persistent.isNull() && selection_only != persistent,
          "persistent guides render with no selection");
    check(persistent.save(output + "/layout.guides.png"),"persistent guides capture");
    const bool bounds_visible = show_bounds->isChecked();
    show_bounds->setChecked(true);
    const auto shown_bounds = capture(true);
    show_bounds->setChecked(false);
    const auto hidden_bounds = capture(true);
    check(canvas_->artboard_bounds_hidden() && !shown_bounds.isNull() &&
          !hidden_bounds.isNull() && shown_bounds != hidden_bounds,
          "Artboard Bounds unchecked hides the rendered orange canvas outline");
    show_bounds->setChecked(bounds_visible);
    check(editor_.session.document() == authored,"guide visibility does not author the document");
    layout_guides->setChecked(saved);
    check(editor_.session.set_selection(layout).ok,"restore Layout after guide check");
    sync_panels(); attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->layout_attributes());
  }
  if (field_heat_map && guides_menu) {
    check(editor_.fields.create_field(FieldKind::linear).ok,
          "select Field for contextual Q shortcut");
    const bool saved = canvas_->field_heat_map_visible();
    const bool quick_mask = canvas_->quick_mask_active();
    canvas_->setFocus();
    for (const bool expected : {!saved, saved}) {
      for (const auto type : {QEvent::ShortcutOverride, QEvent::KeyPress, QEvent::KeyRelease}) {
        QKeyEvent key(type, Qt::Key_Q, Qt::NoModifier);
        QApplication::sendEvent(canvas_, &key);
      }
      guides_menu->aboutToShow();
      check(canvas_->field_heat_map_visible() == expected && field_heat_map->isChecked() == expected &&
            canvas_->quick_mask_active() == quick_mask,
            "Q toggles Field Heat Map and synchronizes Guides without changing Quick Mask");
    }
    check(editor_.session.open(fixture).ok && editor_.session.set_selection(layout).ok,
          "restore Layout after contextual Q check");
    sync_panels();
  }
  auto* audio_guides = findChild<QAction*>("ShowAudioWaveforms");
  if (check(guides_menu && audio_guides && guides_menu->actions().contains(audio_guides) &&
            audio_guides->isCheckable() && audio_guides->text() == QStringLiteral("Audio Waveforms") &&
            !audio_guides->toolTip().isEmpty() && audio_guides->toolTip() == attribute_tooltip(QStringLiteral("audioFxWaveformsVisible")),
            "View Guides Audio Waveforms action and help")) {
    const bool saved = audio_guides->isChecked();
    auto source = std::make_shared<SoundAudioData>();
    source->sample_rate = 48000; source->channels = 1; source->pcm_format = 3; source->pcm_bits = 32;
    source->duration = 1; source->pcm.resize(48000 * sizeof(float));
    const float level = .5f;
    for (std::size_t i = 0; i < 48000; ++i) std::memcpy(source->pcm.data() + i * sizeof(float), &level, sizeof(float));
    build_sound_peaks(*source);
    ImageIntent image; image.asset = make_uuid_v7(); image.locator = "waveform-guides.wav"; image.digest = std::string(64, 'a');
    image.video = VideoIntent{}; image.video->duration_seconds = 1; image.video->source_out = 1; image.video->frames_per_second = 24;
    image.video->editorial = EditorialMedia{}; image.video->editorial->audio = true; image.audio_source = source;
    EditorialImport incoming; incoming.name = "Audio Guides"; incoming.intent.duration = {24, 24};
    EditorialTrack track; track.intent.audio = true; track.clips.push_back(image); incoming.tracks.push_back(track);
    auto prepared = prepare_editorial_import(editor_.session.document(), editor_.session.active_artboard_id(), incoming);
    const auto clip = prepared.first_clip;
    const auto curve = prepared.document.create_primitive(PrimitiveKind::line, {prepared.artboard, {}, 1}, TransformIntent{Point{960, 540}});
    AudioCurveProbe probe; probe.curve = curve;
    check(prepared.document.raster.set_audio_probes(clip, {probe}) && editor_.editorial.import_editorial(std::move(prepared)).ok,
          "waveform guide fixture");
    canvas_->fit_canvas(); sync_panels();
    const auto authored = editor_.session.document();
    const auto previous_observer = canvas_->motion_path_present_observer;
    std::size_t ribbons{}, handles{}, presents{};
    canvas_->motion_path_present_observer = [&](std::uint64_t, const auto& overlay) {
      ++presents; ribbons = overlay.audio_waveforms.size(); handles = 0;
      for (const auto& ribbon : overlay.audio_waveforms) handles += ribbon.handles.size();
    };
    const auto inspect = [&](bool persistent, const std::vector<Uuid>& selected) {
      check(editor_.session.set_selection(selected, selected.empty() ? std::nullopt : std::optional{selected.front()}).ok,
            "waveform guide selection");
      audio_guides->setChecked(persistent);
      const auto before = presents;
      canvas_->submit_scene(); wait(150);
      check(presents > before, "waveform overlay reached the production renderer");
    };
    inspect(false, {}); check(ribbons == 0 && handles == 0, "unselected waveforms hidden with Guides off");
    inspect(true, {}); check(ribbons > 0 && handles == 0, "persistent waveforms have no editing handles");
    check(QSettings().value(QStringLiteral("view/showAudioWaveforms")).toBool(), "waveform preference is saved");
    inspect(false, {clip}); check(ribbons > 0 && handles == 3, "selected clip retains waveform editing");
    inspect(false, {curve}); check(ribbons > 0 && handles == 3, "selected curve retains waveform editing");
    inspect(false, {unrelated}); check(ribbons == 0 && handles == 0, "unrelated selection does not expose audio handles");
    check(editor_.session.document() == authored, "waveform guides do not author the document");
    guides_menu->popup(mapToGlobal(QPoint(120, 100))); wait(50);
    const auto tip_at = guides_menu->actionGeometry(audio_guides).center();
    QHelpEvent help(QEvent::ToolTip, tip_at, guides_menu->mapToGlobal(tip_at));
    QApplication::sendEvent(guides_menu, &help); wait(50);
    check(QToolTip::text() == audio_guides->toolTip(), "Audio Waveforms hover delivers its shared tooltip");
    guides_menu->close(); QToolTip::hideText();
    canvas_->motion_path_present_observer = previous_observer;
    audio_guides->setChecked(saved);
    check(editor_.session.open(fixture).ok && editor_.session.set_selection(layout).ok, "restore Layout after audio guides");
    canvas_->fit_canvas(); sync_panels(); attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->layout_attributes());
  }
  auto* width = attributes_panel_->layout_attributes()->findChild<QDoubleSpinBox*>("layout.width");
  auto* mode = attributes_panel_->layout_attributes()->findChild<QComboBox*>("layout.mode");
  auto* width_policy = attributes_panel_->layout_attributes()->findChild<QComboBox*>("layout.width_policy");
  auto* height_policy = attributes_panel_->layout_attributes()->findChild<QComboBox*>("layout.height_policy");
  if (!check(width && mode && width_policy && height_policy && attributes_panel_->layout_attributes()->isVisible(), "production inspector")) { QApplication::exit(2); return; }
  check(mode->findText("Horizontal") >= 0 && mode->findText("Vertical") >= 0 && mode->findText("Row") < 0, "container names");
  check(width_policy->currentText() == "Fill Parent" && !width->isVisible(), "responsive default and hidden inactive width");
  check(editor_.artboards.resize_artboard(board,1100,700,ResizeAnchor::top_left).ok &&
        evaluate_layout(editor_.session.displayed_document(),layout).frame.width == 1100 && editor_.session.undo().ok, "responsive artboard edit");
  int groups = 0;
  for (auto* section : attributes_panel_->layout_attributes()->findChildren<QWidget*>()) {
    const auto group = section->property("layoutGroup").toString();
    if (group == "layout.Minimum Size" || group == "layout.Maximum Size" || group == "layout.Padding") ++groups;
  }
  check(groups == 3, "separate minimum maximum and padding groups");
  const auto choose = [](QComboBox* combo, const char* value) {
    combo->setCurrentIndex(combo->findData(value));
    QMetaObject::invokeMethod(combo,"activated",Qt::DirectConnection,Q_ARG(int,combo->currentIndex()));
  };
  choose(width_policy,"Fixed"); choose(height_policy,"Fixed");
  check(width->isVisible(), "custom size exposes width");
  const auto inspector_before = editor_.session.document();
  width->setValue(980); QMetaObject::invokeMethod(width, "editingFinished", Qt::DirectConnection);
  check(layout_of(editor_.session.document(), layout)->settings.width == 980 && editor_.session.undo().ok &&
        editor_.session.document() == inspector_before, "numeric control and undo");
  sync_panels();
  check(editor_.timeline.add_or_update_key("layout.width").ok && editor_.timeline.set_current_frame(10).ok, "width key setup");
  const auto baseline = editor_.session.document(); const auto undo = editor_.session.undo_size();
  const auto mouse = [&](QEvent::Type type, QPointF point) {
    QMouseEvent event(type, point, canvas_->mapToGlobal(point.toPoint()),
        type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
        type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &event);
  };
  for (bool cancel : {true, false}) {
    sync_panels(); canvas_->submit_scene(); wait(30);
    const auto world = transform_point(*editor_.session.displayed_document().world_matrix(layout), {960, 300});
    const auto start = canvas_->view_point_for_world(world), end = start + QPointF(45, 0);
    mouse(QEvent::MouseButtonPress, start); const bool began = editor_.session.transaction_active();
    mouse(QEvent::MouseMove, end); wait(40); // Flush the shared pointer-frame coalescer.
    const bool preview = editor_.session.document() != baseline && layout_of(editor_.session.document(), layout)->settings.width == 960;
    if (!began || !preview) qWarning("Layout canvas state: begin=%d preview=%d parameter_mode=%d", began, preview,
        editor_.tools.widget_mode() == CanvasWidgetMode::parameter_widgets);
    if (cancel) {
      QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier); QApplication::sendEvent(canvas_, &escape);
      mouse(QEvent::MouseButtonRelease, end);
      check(began && preview && editor_.session.document() == baseline && editor_.session.undo_size() == undo, "animated canvas Escape");
    } else {
      mouse(QEvent::MouseButtonRelease, end);
      check(began && preview && editor_.session.undo_size() == undo + 1 && editor_.session.undo().ok && editor_.session.document() == baseline,
            "animated canvas one-step undo");
    }
  }
  const auto unrelated_item = [&](const DrawItem& item) { return item.source == unrelated || item.owner == unrelated; };
  const auto saved_snap = workspace_.snap_preferences;
  auto guide_snap = saved_snap;
  guide_snap.points = guide_snap.curve_midpoints = guide_snap.tangents = guide_snap.curves = false;
  guide_snap.object_centers = guide_snap.object_bounds = guide_snap.object_spacing = false;
  guide_snap.padding = guide_snap.grid = guide_snap.text_baselines = false;
  guide_snap.enabled = guide_snap.layout_guides = true;
  auto* snap_layout_guides = findChild<QAction*>("SnapLayoutGuides");
  if (check(snap_layout_guides && snap_layout_guides->isCheckable() &&
            snap_control_->menu()->actions().contains(snap_layout_guides),"Layout guides snapping option"))
  for (int sample = 0; sample < 3; ++sample) {
    const bool corner = sample == 2, enabled = sample != 1;
    workspace_.snap_preferences = corner ? SnapPreferences{} : guide_snap;
    workspace_.snap_preferences.show_layout_guides = true;
    canvas_->set_snap_preferences(workspace_.snap_preferences);
    check(editor_.session.set_selection(unrelated).ok,"select guide snapping artwork"); sync_panels();
    snap_layout_guides->setChecked(enabled);
    check(workspace_.snap_preferences.enabled && workspace_.snap_preferences.layout_guides == enabled &&
          canvas_->snap_preferences().layout_guides == enabled &&
          canvas_->snap_preferences().show_layout_guides,"Layout snapping toggle is independent of guide visibility");
    const auto item = std::ranges::find_if(editor_.frame.scene().items,unrelated_item);
    if (!check(item != editor_.frame.scene().items.end(),"moving guide fixture exists")) continue;
    const auto bounds = item->transformed_bounds;
    const auto world = *editor_.session.displayed_document().world_matrix(layout);
    const auto solved = evaluate_layout(editor_.session.displayed_document(),layout);
    const auto frame = corner ? solved.content_frame : solved.frame;
    const auto guide = transform_point(world,{frame.x + frame.width,frame.y + frame.height});
    const double zoom = canvas_->view_point_for_world({1,0}).x() - canvas_->view_point_for_world({0,0}).x();
    const Point target = corner ? Point{guide.x - bounds.width,guide.y - bounds.height} : Point{guide.x,400};
    const Point destination{target.x + 2.0 / zoom,target.y + (corner ? 3.0 / zoom : 0.0)};
    const Point grab{bounds.x + bounds.width*.4,bounds.y + bounds.height*.8};
    const auto start = canvas_->view_point_for_world(grab);
    const auto end = canvas_->view_point_for_world({grab.x + destination.x - bounds.x,
                                                   grab.y + destination.y - bounds.y});
    const auto before = editor_.session.document();
    mouse(QEvent::MouseButtonPress,start); mouse(QEvent::MouseMove,end); wait(40);
    if (corner) {
      canvas_->enable_diagnostic_capture(true); canvas_->submit_scene(); wait(400);
      QImage image;
      if (auto frame_capture = canvas_->consume_diagnostic_frame())
        image = QImage(frame_capture->bgra_pixels.data(),int(frame_capture->width),int(frame_capture->height),
                       int(frame_capture->width * 4),QImage::Format_ARGB32).copy();
      canvas_->enable_diagnostic_capture(false);
      check(!image.isNull() && image.save(output + "/layout.snap-corner.png"),"corner snapping indicator capture");
      const auto anchor = canvas_->view_point_for_world(guide) * canvas_->devicePixelRatioF();
      check(image.copy(QRect(int(anchor.x()) - 40,int(anchor.y()) - 20,80,60)).save(output + "/layout.snap-label.png"),
            "LAY indicator detail capture");
    }
    mouse(QEvent::MouseButtonRelease,end);
    const auto moved = std::ranges::find_if(editor_.frame.scene().items,unrelated_item);
    check(moved != editor_.frame.scene().items.end() &&
          std::abs(moved->transformed_bounds.x - (enabled ? target.x : destination.x)) < 1e-6 &&
          std::abs(moved->transformed_bounds.y - (enabled ? target.y : destination.y)) < 1e-6,
          corner ? "native move captures both padding corner axes with default snapping" :
          enabled ? "native object move captures Layout guide with Curves disabled" : "Layout option disables Layout capture");
    check(editor_.session.document() != before && editor_.session.undo().ok && editor_.session.document() == before,
          "guide-snapped movement retains undo");
  }
  workspace_.snap_preferences = saved_snap; canvas_->set_snap_preferences(saved_snap);
  const auto percentile = [](std::vector<double> values) {
    std::ranges::sort(values); return values.empty() ? 0.0 : values[static_cast<std::size_t>((values.size() - 1) * .95)];
  };
  QJsonObject report;
  for (int phase = 0; phase < 3; ++phase) {
    check(editor_.session.set_selection(phase == 2 ? children.front() : layout).ok, "stress selection");
    sync_panels();
    const std::string property = phase == 0 ? "layout.width" : phase == 1 ? "layout.gap" : std::string(kTransformPositionX);
    const double base = phase == 0 ? 960 : phase == 1 ? 8 : 0;
    std::vector<double> edit_ms, authoring_ms, submission_ms, evaluation_ms, render_ms;
    std::map<QString, std::vector<double>> sections;
    const auto before = editor_.frame.metrics();
    const auto original_item = std::ranges::find_if(editor_.frame.scene().items, unrelated_item);
    const auto unrelated_path = original_item == editor_.frame.scene().items.end() ? nullptr : original_item->path;
    check(editor_.session.begin_transaction("Layout responsive stress").ok, "stress begin");
    for (int i = 0; i < 24; ++i) {
      const auto frames = canvas_->metrics().frames_presented;
      QElapsedTimer timer; timer.start();
      check(editor_.properties.stream_properties({{property, base + (i % 12)}}).ok, "stress edit");
      authoring_ms.push_back(timer.nsecsElapsed() / 1e6);
      QJsonObject timings; canvas_->submit_scene(&timings);
      for (auto it = timings.begin(); it != timings.end(); ++it)
        if (it->isDouble()) sections[it.key()].push_back(it->toDouble());
      edit_ms.push_back(timer.nsecsElapsed() / 1e6);
      submission_ms.push_back(edit_ms.back() - authoring_ms.back());
      evaluation_ms.push_back(editor_.frame.metrics().last_duration_ms);
      timer.restart();
      while (canvas_->metrics().frames_presented == frames && timer.elapsed() < 2000) wait(1);
      check(canvas_->metrics().frames_presented > frames, "native frame presentation");
      render_ms.push_back(canvas_->metrics().last_renderer_duration_ms);
      wait(16); // Let the native FIFO presenter/compositor consume this frame.
    }
    const auto after = editor_.frame.metrics();
    const auto item = std::ranges::find_if(editor_.frame.scene().items, unrelated_item);
    check(unrelated_path && item != editor_.frame.scene().items.end() && item->path == unrelated_path, "unrelated branch geometry retained");
    check(editor_.session.cancel_transaction().ok, "stress rollback");
    QJsonObject stage_p95; for (const auto& [name, values] : sections) stage_p95[name] = percentile(values);
    report[phase == 0 ? "resize" : phase == 1 ? "gap" : "offset"] = QJsonObject{
        {"edit_p95_ms", percentile(edit_ms)}, {"evaluation_p95_ms", percentile(evaluation_ms)},
        {"authoring_p95_ms", percentile(authoring_ms)}, {"submission_p95_ms", percentile(submission_ms)},
        {"submit_sections_p95_ms", stage_p95},
        {"renderer_p95_ms", percentile(render_ms)}, {"path_misses", double(after.path_misses - before.path_misses)},
        {"items_rebuilt", double(after.scene_items_rebuilt - before.scene_items_rebuilt)}};
  }
  check(editor_.session.set_selection({layout}, layout).ok, "restore selection"); sync_panels();
  wait(100); attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->layout_attributes()); attributes_panel_->layout_attributes()->refresh();
  check(editor_.session.selection().primary == layout && attributes_panel_->tabs()->currentWidget() == attributes_panel_->layout_attributes(), "Layout inspector visible");
  repaint(); canvas_->enable_diagnostic_capture(true); canvas_->submit_scene(); wait(1200);
  bool gpu_saved = false;
  if (auto frame = canvas_->consume_diagnostic_frame()) {
    QImage gpu(frame->bgra_pixels.data(), int(frame->width), int(frame->height), int(frame->width * 4), QImage::Format_ARGB32);
    gpu_saved = gpu.save(output + "/layout.gpu.png");
  }
  check(gpu_saved && externally_composed_native_widget(*this).save(output + "/layout.desktop.png"), "native Qt and Ganesh capture");
  check(attributes_panel_->layout_attributes()->grab().save(output + "/layout.inspector.png"), "grouped inspector capture");
  check(!canvas_->metrics().rendering_stopped && canvas_->metrics().interactive_readbacks == 0, "healthy renderer without interactive readbacks");
  canvas_->enable_diagnostic_capture(false);
  {
    const bool earlier_checks_passed=passed; passed=true;
    Document words=Document::make_new(); const auto artboard=words.artboard().id;
    const auto stack=words.create_layout({artboard,{},0},TransformIntent{Point{80,80}});
    check(words.set_layout_property(stack,"layout.mode",std::string("Vertical")) &&
          words.set_layout_property(stack,"layout.row_sizing",std::string("Balanced")) &&
          words.set_layout_property(stack,"layout.width_policy",std::string("Fixed")) &&
          words.set_layout_property(stack,"layout.height_policy",std::string("Fixed")) &&
          words.set_layout_property(stack,"layout.width",600.0) &&
          words.set_layout_property(stack,"layout.height",500.0) &&
          words.set_layout_property(stack,"layout.gap",12.0),"balanced text fixture");
    for (const auto* word : {"MAKE","IT","MOVE"}) {
      const auto id=words.create_text({artboard,stack,words.children_of(stack)->size()});
      auto text=*words.find_text(id); text.content=word; text.layout_mode=TextLayoutMode::area;
      text.frame_width=300; text.frame_height=80;
      check(words.replace_text(id,text) &&
            words.set_layout_property(id,"layout_item.frame_width",300.0) &&
            words.set_layout_property(id,"layout_item.frame_height",80.0) &&
            words.set_layout_property(id,"layout_item.width_policy",std::string("Fill")) &&
            words.set_layout_property(id,"layout_item.height_policy",std::string("Fill")) &&
            words.set_layout_property(id,"layout_item.content",std::string("Stretch")),"stretch text source");
    }
    const auto file=std::filesystem::path((output+"/layout.tracks.vecto").toStdU16String());
    check(DocumentCodec::write_atomic(file,words).ok && editor_.session.open(file).ok && editor_.session.set_selection(stack).ok,"open balanced words");
    sync_panels(); attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->layout_attributes());
    QPointer<QComboBox> row_selector=attributes_panel_->layout_attributes()->findChild<QComboBox*>("LayoutRowSelector");
    if (check(row_selector && row_selector->count()==3 && row_selector->isVisible(),"ordinal row selector")) {
      const auto undo=editor_.session.undo_size();
      const auto key=[](QWidget* widget,int code) {
        QKeyEvent event(QEvent::KeyPress,code,Qt::NoModifier); QApplication::sendEvent(widget,&event);
      };
      key(row_selector,Qt::Key_Down);
      auto* next=attributes_panel_->layout_attributes()->findChild<QComboBox*>("LayoutRowSelector");
      check(row_selector && !row_selector->isVisible() && row_selector->objectName().isEmpty() &&
            next && next!=row_selector && next->currentIndex()==1,"row navigation keeps signal sender alive and retires lookup names");
      if (next) key(next,Qt::Key_Up);
      // Genuine schema changes retire controls; ordinary sampled refreshes
      // below still check bounded identity without draining deferred deletes.
      QApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
      check(!row_selector && editor_.session.undo_size()==undo,"track navigation releases retired controls without authoring history");

      QPointer<QComboBox> mode=attributes_panel_->layout_attributes()->findChild<QComboBox*>("layout.mode");
      if (check(bool(mode),"arrangement control for lifetime regression")) {
        key(mode,Qt::Key_Down); // Vertical -> Grid changes both track schemas.
        check(mode && !mode->isVisible() && layout_of(editor_.session.document(),stack)->settings.mode==LayoutMode::grid,
              "arrangement change keeps activated sender alive");
      }
      QPointer<QDoubleSpinBox> columns=attributes_panel_->layout_attributes()->findChild<QDoubleSpinBox*>("layout.columns");
      if (check(columns && columns->isVisible(),"grid count control for lifetime regression")) {
        const auto before=editor_.session.document(); const auto count_undo=editor_.session.undo_size();
        key(columns,Qt::Key_Down); attributes_panel_->layout_attributes()->refresh();
        check(columns && columns==attributes_panel_->layout_attributes()->findChild<QDoubleSpinBox*>("layout.columns") &&
              editor_.session.transaction_active(),"count preview retains the active numeric editor across schema changes");
        if (columns) key(columns,Qt::Key_Return);
        check(columns && !columns->isVisible() && !editor_.session.transaction_active() && editor_.session.undo_size()==count_undo+1,
              "count commit defers sender deletion and records one edit");
        check(editor_.session.undo().ok && editor_.session.document()==before,"count edit remains undoable after retirement"); sync_panels();
      }
      check(editor_.session.undo().ok && layout_of(editor_.session.document(),stack)->settings.mode==LayoutMode::column,
            "restore vertical arrangement after lifetime regression"); sync_panels();
      QApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
      check(!mode && !columns,"structural controls are released after event delivery");
    }
    QPointer<QDoubleSpinBox> weight=attributes_panel_->layout_attributes()->findChild<QDoubleSpinBox*>("layout.row.0.weight");
    if (check(weight && weight->isVisible(),"balanced weight production control")) {
      weight->setValue(3); QMetaObject::invokeMethod(weight,"editingFinished",Qt::DirectConnection);
      const QPointF point{4,weight->height()/2.0};
      for (const auto type : {QEvent::MouseButtonPress,QEvent::MouseButtonRelease}) {
        QMouseEvent event(type,point,weight->mapToGlobal(point.toPoint()),Qt::LeftButton,
            type==QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,Qt::AltModifier);
        QApplication::sendEvent(weight,&event);
      }
      check(editor_.session.document().find_base_animation_track(stack,"layout.row.0.weight"),"weight field Alt-key gesture");
      check(editor_.timeline.set_current_frame(12).ok,"weight key frame"); sync_panels();
      weight->setValue(6); QMetaObject::invokeMethod(weight,"editingFinished",Qt::DirectConnection);
      check(std::get<double>(*layout_animation_base(editor_.session.document(),stack,"layout.row.0.weight"))==3,"active weight edit preserves base");
      const auto widgets=attributes_panel_->layout_attributes()->findChildren<QWidget*>().size();
      for (int i=0;i<36;++i) { check(editor_.timeline.set_current_frame(i%12).ok,"sample track key"); attributes_panel_->layout_attributes()->refresh(); }
      check(weight && attributes_panel_->layout_attributes()->findChild<QDoubleSpinBox*>("layout.row.0.weight")==weight &&
            attributes_panel_->layout_attributes()->findChildren<QWidget*>().size()==widgets,"track playback retains inspector widgets without event drains");
    }
    check(editor_.fields.create_field(FieldKind::index,CreationMode::child,{"layout.row.weight"}).ok && editor_.session.set_selection(stack).ok,"create targeted Layout Field");
    sync_panels(); attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->field_attributes());
    const auto layer=field_layers(editor_.session.document(),stack)->front().id;
    auto* layer_mode=attributes_panel_->field_attributes()->findChild<QToolButton*>("FieldLayerMode_"+QString::fromStdString(layer.text()));
    if (check(layer_mode && attributes_panel_->field_attributes()->isVisible(),"shared Fields tab on Layout")) layer_mode->click();
    auto layers=*field_layers(editor_.session.displayed_document(),stack);
    check(layers.front().mode==FieldLayerMode::value,"shared Value mode control");
    layers.front().low=1; layers.front().high=3; layers.front().blend_mode=FieldBlendMode::replace;
    check(editor_.fields.set_field_assignments(stack,layers).ok,"animate per-row field values");
    check(evaluate_layout(editor_.session.displayed_document(),stack).items.size()==3,"child Field leaves three text rows");
    sync_panels(); attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->layout_attributes()); canvas_->fit_canvas(); canvas_->submit_scene(); wait(500);
    check(externally_composed_native_widget(*this).save(output+"/layout.tracks.desktop.png") &&
          DocumentCodec::write_atomic(file,editor_.session.document()).ok,"balanced text and Fields evidence");
    report["tracks_passed"]=passed; passed=passed && earlier_checks_passed;
  }
  report["passed"] = passed; report["items"] = 108; report["frames_presented"] = double(canvas_->metrics().frames_presented);
  report["retained_renderer_bytes"] = double(canvas_->metrics().retained_cache_bytes);
  QFile evidence(output + "/report.json");
  check(evidence.open(QIODevice::WriteOnly) && evidence.write(QJsonDocument(report).toJson()) > 0, "performance report");
  qInfo("Layout native inspector, animated canvas history, responsive stress and Ganesh capture: %s", passed ? "passed" : "failed");
  if (!QApplication::arguments().contains("--keep-open")) QApplication::exit(passed ? 0 : 2);
}

bool DesktopHarnessWindow::exercise_maze_endpoint_contract() {
  using namespace vecto::core;
  const auto check=[](bool ok,const char* message) {
    if(!ok)std::fprintf(stderr,"Maze endpoint smoke: %s\n",message);
    return ok;
  };
  if (!editor_.session.clear_selection().ok ||
      !editor_.creation.create_generate(GenerateModifierKind::maze,CreationMode::normal).ok ||
      !editor_.properties.set_properties({{"maze.width",160.},{"maze.height",120.},{"maze.cell_size",20.},
           {"transform.rotation",27.},{"transform.scale.x",1.4}}).ok)
    return check(false,"create transformed Maze");
  const auto id=*editor_.session.selection().primary;
  editor_.tools.set_canvas_widget_mode(CanvasWidgetMode::parameter_widgets);
  const auto saved_snapping=canvas_->snap_preferences();
  auto snapping=saved_snapping;snapping.enabled=false;canvas_->set_snap_preferences(snapping);
  sync_panels();canvas_->submit_scene();canvas_->update_overlays();QApplication::processEvents();
  const auto base=editor_.session.document().find_generate_modifier(id)->maze;
  const auto start=canvas_->maze_endpoint_handle_geometry(true),end=canvas_->maze_endpoint_handle_geometry(false);
  if (!start || !end || !editor_.timeline.set_auto_key(true).ok) return check(false,"visible handles and Auto Key");
  const auto send=[&](QEvent::Type type,QPointF p) {
    QMouseEvent event(type,p,canvas_->mapToGlobal(p.toPoint()),
        type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
        type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
    QApplication::sendEvent(canvas_,&event);
  };
  const auto drag=[&](QPointF from,QPointF to) {
    send(QEvent::MouseButtonPress,from);
    send(QEvent::MouseMove,(from+to)*.5);
    send(QEvent::MouseButtonRelease,to); // Release differs from the queued move.
  };
  const auto close_to=[](const std::optional<QRect>& r,QPointF p) {
    return r && std::hypot(r->center().x()-p.x(),r->center().y()-p.y())<2.;
  };
  const auto undo_before=editor_.session.undo_size();
  const auto target=QPointF(start->center())+QPointF(38,-24);
  drag(start->center(),target);
  const auto manual=editor_.session.displayed_document().find_generate_modifier(id)->maze;
  bool passed=check(!editor_.session.transaction_active() && editor_.session.undo_size()==undo_before+1 &&
      !manual.automatic_openings && editor_.session.document().find_generate_modifier(id)->maze==base &&
      close_to(canvas_->maze_endpoint_handle_geometry(true),target) &&
      close_to(canvas_->maze_endpoint_handle_geometry(false),end->center()),"Auto Key drag and exact release");
  passed &= check(editor_.session.undo().ok && editor_.session.displayed_document().find_generate_modifier(id)->maze==base &&
      editor_.session.redo().ok && editor_.session.displayed_document().find_generate_modifier(id)->maze==manual,"one-step undo/redo");
  passed &= editor_.timeline.set_auto_key(false).ok && editor_.timeline.set_current_frame(10).ok;
  sync_panels();canvas_->submit_scene();canvas_->update_overlays();
  const auto end_at_key=canvas_->maze_endpoint_handle_geometry(false);
  if (!end_at_key) return check(false,"End handle after frame change");
  const auto end_target=QPointF(end_at_key->center())+QPointF(-36,29);
  drag(end_at_key->center(),end_target);
  const auto keyed=editor_.session.displayed_document().find_generate_modifier(id)->maze;
  passed &= check(keyed.entrance_x==manual.entrance_x && keyed.entrance_y==manual.entrance_y &&
      editor_.session.document().find_generate_modifier(id)->maze==base &&
      close_to(canvas_->maze_endpoint_handle_geometry(false),end_target),"active-track End drag preserves authored bases");
  const auto cancel_start=canvas_->maze_endpoint_handle_geometry(true);
  if (!cancel_start) return check(false,"Start handle before cancellation");
  const auto cancel_history=editor_.session.undo_size();
  send(QEvent::MouseButtonPress,cancel_start->center());
  send(QEvent::MouseMove,QPointF(cancel_start->center())+QPointF(20,10));
  QApplication::processEvents();
  QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
  QApplication::sendEvent(canvas_,&escape);
  passed &= check(!editor_.session.transaction_active() && editor_.session.undo_size()==cancel_history &&
      editor_.session.displayed_document().find_generate_modifier(id)->maze==keyed,"Escape cancels preview without history");
  canvas_->set_snap_preferences(saved_snapping);
  return passed;
}

}  // namespace vecto_desktop
