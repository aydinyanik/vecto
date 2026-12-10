void run_filter_layer_smoke() {
  using namespace vecto::core;
  const auto require = [](bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
  };
  try {
    workspace_.timeline_expanded = false;
    workspace_.object_manager_height = 280;
    apply_layout();
    require(editor_.session.new_document().ok, "new document");
    require(editor_.creation.create_rectangle().ok, "source");
    const auto source = *editor_.session.selection().primary;
    sync_panels();
    auto* action = findChild<QAction*>(QStringLiteral("CreateFilterLayer"));
    require(action != nullptr, "canonical creation action");
    action->trigger();
    const auto layer = *editor_.session.selection().primary;
    require(editor_.session.document().find_group(layer) &&
            editor_.session.document().parent_of(source) == layer, "creation wraps source");
    sync_panels();
    auto* mode = findChild<QComboBox*>(QStringLiteral("FilterLayerApplication"));
    require(mode && mode->isVisible() && mode->currentIndex() == 0, "visible Combined control");
    const auto undo = editor_.session.undo_size();
    mode->setFocus();
    QKeyEvent down(QEvent::KeyPress, Qt::Key_Down, Qt::NoModifier);
    QApplication::sendEvent(mode, &down);
    require(editor_.session.document().find_group(layer)->filter_layer == FilterLayerMode::per_object,
            "keyboard edits production mode control");
    require(editor_.session.undo_size() == undo + 1, "mode edit is one transaction");
    require(editor_.session.undo().ok, "undo mode"); sync_panels();
    require(mode->currentIndex() == 0, "undo refresh");
    require(editor_.effects.add_effect(layer, EffectType::gaussian_blur).ok, "Add FX to Filter Layer");
    canvas_->submit_scene(); sync_panels();
    require(!editor_.frame.scene().paint_scopes.empty(), "rendered filter scope");
    require(editor_.session.clear_selection().ok, "clear effect selection");
    require(editor_.session.set_selection(layer).ok, "select layer"); sync_panels();
    const auto folder = std::filesystem::path("evidence/filter-layer/FX-008");
    std::filesystem::create_directories(folder);
    settle_compositor_for_capture();
    require(externally_composed_native_widget(*this).save(
        QString::fromStdString((folder / "desktop.png").string())), "capture");
    std::puts("Filter Layer desktop passed");
    QApplication::exit(0);
  } catch (const std::exception& error) {
    std::fprintf(stderr, "Filter Layer desktop: %s\n", error.what());
    QApplication::exit(1);
  }
}
