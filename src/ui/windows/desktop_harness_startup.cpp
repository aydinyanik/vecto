// Harness-only startup: smoke, stress and demo documents selected by command-line
// flags. Compiled into vecto-desktop-harness, never into the Vecto application.
#include "desktop_harness_window.hpp"

namespace vecto_desktop {

DesktopHarnessWindow::DesktopHarnessWindow(bool smoke)
    : VectoWindow(Startup{
          .smoke = smoke,
          .document = harness_initial_document(),
          .size = harness_argument("--reduced-viewport") ? QSize(1200, 820) : QSize(1920, 1080),
          .sync = false}) {
  apply_harness_startup();
  if (harness_argument("--pixel-selection-smoke"))
    QTimer::singleShot(700, this, [this] { run_pixel_selection_smoke(); });
}

vecto::core::Document DesktopHarnessWindow::harness_initial_document() {
  return QApplication::arguments().contains(QStringLiteral("--slice010-demo")) ||
          QApplication::arguments().contains(QStringLiteral("--automation-lifecycle-smoke")) ||
          QApplication::arguments().contains(QStringLiteral("--connect-nearest-demo"))
      ? vecto::core::Document::make_new()
      : slice009_demo_document();
}

void DesktopHarnessWindow::apply_harness_startup() {
  const bool connect_nearest_demo = QApplication::arguments().contains(
      QStringLiteral("--connect-nearest-demo"));
  if (QApplication::arguments().contains(QStringLiteral("--slice010-demo"))) {
    if (const auto* screen = QGuiApplication::primaryScreen())
      setGeometry(screen->availableGeometry());
  } else if (connect_nearest_demo) {
    resize(2100, 900);
    move(12, 12);
  }
  const bool slice006_demo = QApplication::arguments().contains(QStringLiteral("--slice006-demo"));
  const bool slice009_demo = QApplication::arguments().contains(QStringLiteral("--slice009-demo"));
  const bool slice010_demo = QApplication::arguments().contains(QStringLiteral("--slice010-demo"));
  if (slice009_demo && !editor_.session.document().primitives().empty())
    (void)editor_.session.set_selection(editor_.session.document().primitives().back().id);
  if (connect_nearest_demo) {
    (void)editor_.creation.create_rectangle();
    const auto rectangle = editor_.session.selection().primary;
    (void)editor_.properties.set_properties({
        {std::string(vecto::core::kPrimitiveWidth), 420.0},
        {std::string(vecto::core::kPrimitiveHeight), 300.0}},
        "Size connection curve");
    (void)editor_.creation.create_point_cloud(vecto::core::CreationMode::normal);
    const auto cloud_id = editor_.session.selection().primary;
    if (cloud_id) {
      auto cloud = *editor_.session.document().find_point_cloud(*cloud_id);
      cloud.points = {
          {vecto::core::make_uuid_v7(), {-150.0, -70.0}, -15.0, 1.0},
          {vecto::core::make_uuid_v7(), {-60.0, -115.0}, 10.0, 1.0},
          {vecto::core::make_uuid_v7(), {45.0, -90.0}, 25.0, 1.0},
          {vecto::core::make_uuid_v7(), {145.0, -55.0}, 45.0, 1.0},
          {vecto::core::make_uuid_v7(), {-130.0, 65.0}, 80.0, 1.0},
          {vecto::core::make_uuid_v7(), {-25.0, 105.0}, 100.0, 1.0},
          {vecto::core::make_uuid_v7(), {80.0, 85.0}, 125.0, 1.0},
          {vecto::core::make_uuid_v7(), {155.0, 35.0}, 150.0, 1.0},
          {vecto::core::make_uuid_v7(), {0.0, 0.0}, 0.0, 1.0}};
      if (editor_.session.begin_transaction("Build Connect Nearest demo").ok) {
        if (editor_.properties.stream_point_cloud(*cloud_id, std::move(cloud)).ok)
          (void)editor_.session.commit_transaction();
        else
          (void)editor_.session.cancel_transaction();
      }
    }
    if (rectangle && cloud_id) {
      (void)editor_.session.set_selection({*rectangle, *cloud_id}, *rectangle);
      (void)editor_.creation.create_connect_nearest(
          vecto::core::CreationMode::parent);
      const auto generator_id = editor_.session.selection().primary;
      (void)editor_.properties.set_properties({
          {std::string(vecto::core::kConnectMaximumDistance), 150.0},
          {std::string(vecto::core::kConnectLinks), 3.0}},
          "Configure Connect Nearest demo");
      (void)editor_.fields.create_effector(vecto::core::EffectorKind::random,
                                   vecto::core::CreationMode::child);
      (void)editor_.properties.set_properties({
          {std::string(vecto::core::kEffectorPositionX), 55.0},
          {std::string(vecto::core::kEffectorPositionY), 35.0}},
          "Move generated points");
      if (generator_id) (void)editor_.session.set_selection(*generator_id);
    }
    workspace_ = vecto::application::default_workspace();
    workspace_.right_dock_width = 480;
    workspace_.right_dock_collapsed = false;
    workspace_.active_panel = vecto::application::Panel::attributes;
    workspace_.object_manager_tab_active = false;
    apply_layout();
    dock_chrome_->right_dock()->show();
    object_manager_->show();
    attributes_panel_->show();
    dock_chrome_->right_dock()->raise();
  } else if (slice010_demo) {
    (void)editor_.creation.create_rectangle();
    (void)editor_.properties.set_properties({
        {std::string(vecto::core::kPrimitiveWidth), 110.0},
        {std::string(vecto::core::kPrimitiveHeight), 110.0}});
    (void)editor_.creation.create_cloner(vecto::core::CreationMode::parent);
    (void)editor_.properties.set_properties({
        {std::string(vecto::core::kClonerDistribution), std::string("radial")}});
    (void)editor_.properties.set_properties({
        {std::string(vecto::core::kClonerRadialCount), 12.0},
        {std::string(vecto::core::kClonerRadialRadius), 260.0},
        {std::string(vecto::core::kClonerRadialOrientation), std::string("1")}});
    editor_.tools.set_canvas_widget_mode(vecto::core::CanvasWidgetMode::parameter_widgets);
    workspace_ = vecto::application::default_workspace();
    workspace_.right_dock_width = 480;
    workspace_.right_dock_collapsed = false;
    workspace_.active_panel = vecto::application::Panel::attributes;
    workspace_.object_manager_tab_active = false;
    apply_layout();
    dock_chrome_->right_dock()->show();
    object_manager_->show();
    attributes_panel_->show();
    dock_chrome_->right_dock()->raise();
  }
  const bool grid_warp_demo = QApplication::arguments().contains(QStringLiteral("--grid-warp-demo")); const bool noise_warp_demo = QApplication::arguments().contains(QStringLiteral("--noise-warp-demo"));
  if (noise_warp_demo) setup_noise_warp_demo(); else if (grid_warp_demo) setup_grid_warp_demo();
  else if (slice006_demo) {
    (void)editor_.creation.create_rectangle();
    const auto owner = editor_.session.selection().primary;
    (void)editor_.creation.create_bend();
    const auto bend = editor_.session.selection().primary;
    if (owner) {
      const auto blur = editor_.effects.add_effect(*owner, vecto::core::EffectType::gaussian_blur);
      if (blur.ok && editor_.session.selected_effect()) {
        const auto definition = editor_.session.selected_effect()->definition;
        (void)editor_.effects.add_effect(definition, vecto::core::EffectType::drop_shadow);
        const auto* effects = editor_.session.document().effects.effect_entries(definition);
        if (effects && effects->size() == 2) {
          vecto::core::EffectProperties blur_properties;
          blur_properties.blur_radius = 18.0;
          (void)editor_.effects.set_effect_properties({{definition, effects->front().id}},
                                              blur_properties);
          vecto::core::EffectProperties shadow_properties;
          shadow_properties.blur_radius = 24.0;
          shadow_properties.shadow_offset = vecto::core::Point{24.0, 18.0};
          shadow_properties.shadow_color = vecto::core::Color{35, 15, 55, 255};
          shadow_properties.shadow_opacity = 0.75;
          (void)editor_.effects.set_effect_properties({{definition, effects->back().id}},
                                              shadow_properties);
        }
      }
    }
    if (bend) {
      (void)editor_.session.set_selection(*bend);
      (void)editor_.properties.set_properties({
          {std::string(vecto::core::kBendStrength), 65.0},
          {std::string(vecto::core::kBendStart), 0.1},
          {std::string(vecto::core::kBendEnd), 0.9}}, "Slice 006 demo Bend");
    }
  } else if (attribute_tabs_smoke_) {
    (void)editor_.creation.create_rectangle();
    if (QApplication::arguments().contains(QStringLiteral("--keep-open"))) {
      const auto first = *editor_.session.selection().primary;
      (void)editor_.hierarchy.rename_selection("Blue Rectangle");
      (void)editor_.properties.set_properties({
          {std::string(vecto::core::kPrimitiveWidth), 220.0},
          {std::string(vecto::core::kBaseFillColor),
           vecto::core::Color{76, 141, 255, 255}}}, "Prepare Mixed Review");
      (void)editor_.creation.create_rectangle();
      const auto second = *editor_.session.selection().primary;
      (void)editor_.hierarchy.rename_selection("Red Rectangle");
      (void)editor_.properties.set_properties({
          {std::string(vecto::core::kPrimitiveWidth), 420.0},
          {std::string(vecto::core::kBaseFillColor),
           vecto::core::Color{232, 93, 74, 255}}}, "Prepare Mixed Review");
      vecto::core::LockScopes locks;
      locks.set(vecto::core::LockScope::hierarchy, true);
      (void)editor_.hierarchy.set_selection_locks(locks);
      (void)editor_.session.set_selection({first, second}, second);
      workspace_ = vecto::application::default_workspace();
      workspace_.active_panel = vecto::application::Panel::attributes;
      attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->slice001_controls());
      appearance_settings_popover_->hide();
      apply_layout();
      dock_chrome_->right_dock()->show();
      object_manager_->show();
      attributes_panel_->show();
      dock_chrome_->right_dock()->raise();
    }
  } else if (slice001_smoke_) {
    if (auto* remove = findChild<QPushButton*>(QStringLiteral("DeleteArtboard"))) {
      remove->click();
      lifecycle_contract_passed_ = status_bar_->message().contains(QStringLiteral("final"));
    }
    if (auto* add = findChild<QPushButton*>(QStringLiteral("CreateArtboard"))) {
      add->click();
      lifecycle_contract_passed_ &= editor_.session.document().artboards().size() == 2;
      header_->undo_button()->click();
      lifecycle_contract_passed_ &= editor_.session.document().artboards().size() == 1;
    }
    (void)editor_.creation.create_rectangle();
    for (int index = 1; index < 32; ++index) {
      (void)editor_.artboards.create_artboard();
      (void)editor_.creation.create_rectangle();
    }
    (void)editor_.hierarchy.move_selection({1040.0, 590.0});
  } else if (slice002_smoke_) {
    (void)editor_.creation.create_text({960.0, 540.0});
    (void)editor_.text.replace_text_selection("office \xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7");
    (void)editor_.text.commit_text_edit();
  } else if (slice003_smoke_) {
#ifdef _WIN32
    setup_slice003_smoke();
#endif
  } else if (slice004_smoke_) {
#ifdef _WIN32
    setup_slice004_smoke();
#endif
  } else if (slice010_smoke_) {
    dispatch(vecto::core::CommandId::create_rectangle);
    (void)editor_.creation.create_cloner(vecto::core::CreationMode::parent);
  }
#ifdef _WIN32
  else if (slice011_smoke_) setup_slice011_smoke();
#endif
  else if (smoke_) dispatch(vecto::core::CommandId::create_rectangle);
  if (QApplication::arguments().contains(QStringLiteral("--perspective-grid-smoke")))
    QTimer::singleShot(700, this, [this] { QApplication::exit(run_perspective_grid_smoke() ? 0 : 1); });
#ifdef _WIN32
  if (slice006_smoke_)
    slice006_contract_passed_ = setup_slice006_effect_attributes_smoke();
#endif
  sync_panels();
  if (connect_nearest_demo) {
    QTimer::singleShot(0, this, [this] {
      dock_chrome_->right_dock()->show();
      object_manager_->show();
      attributes_panel_->show();
      dock_chrome_->right_dock()->raise();
      attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->effector_attributes());
    });
  }
  if (attribute_tabs_smoke_ &&
      QApplication::arguments().contains(QStringLiteral("--keep-open"))) {
    attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->slice001_controls());
    appearance_settings_popover_->hide();
    apply_layout();
  }
#ifdef _WIN32
  if (slice006_smoke_)
    slice006_contract_passed_ &= run_slice006_effect_attributes_smoke();
  if (slice005_smoke_ && editor_.session.selection().primary)
    schedule_slice005_appearance_smoke(*editor_.session.selection().primary);
  const bool artistic_text_smoke = QApplication::arguments().contains(
      QStringLiteral("--artistic-text-smoke"));
  if (artistic_text_smoke) {
    QTimer::singleShot(700, this,
                       [this] { run_artistic_text_interaction_smoke(); });
  } else if (smoke_ &&
             // The knife smoke edits its own document and exits with its own result.
             !QApplication::arguments().contains(QStringLiteral("--knife-smoke")) &&
             !QApplication::arguments().contains(QStringLiteral("--hierarchy-navigation-smoke")) &&
             !QApplication::arguments().contains(QStringLiteral("--object-manager-navigation-smoke"))) {
    if (primitive001_smoke_) {
      // Like the field smoke below, finish only once the primitive smoke has returned,
      // instead of idling on a fixed timer close to the ctest timeout.
      QTimer::singleShot(120, this, [this] {
        primitive_contract_passed_ = run_primitive001_smoke();
        QTimer::singleShot(0, this, [this] { finish_smoke(); });
      });
    } else if (field_interaction_smoke_) {
      // finish_smoke() edits the same document and exits, so it starts only after the
      // field smoke returns; a slow start must not let both timers fire together.
      QTimer::singleShot(200, this, [this] {
        run_field_interaction_smoke();
        QTimer::singleShot(0, this, [this] { finish_smoke(); });
      });
    } else {
      QTimer::singleShot(700, this, [this] { finish_smoke(); });
    }
  }
#endif
}

}  // namespace vecto_desktop
