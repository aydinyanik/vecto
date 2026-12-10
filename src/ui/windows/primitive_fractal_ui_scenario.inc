    // Names each failed Fractal Curve step; the aggregate line at the end stays.
    bool fractal_controls = true;
    const auto fractal_expect = [&fractal_controls](bool ok, const char* step) {
      if (ok) return true;
      fractal_controls = false;
      std::fprintf(stderr, "PRIM-001 Fractal Curve step failed: %s\n", step);
      return false;
    };
    fractal_expect(editor_.timeline.set_auto_key(false).ok, "Auto Key turns off");
    fractal_expect(editor_.creation.create_fractal_curve().ok, "Fractal Curve is created");
    const auto fractal_id = *editor_.session.selection().primary;
    const auto fractal_base = *editor_.session.document().find_primitive(fractal_id);
    (void)editor_.timeline.set_current_frame(0);
    sync_panels();
    const std::array fractal_properties{vecto::core::kPrimitiveWidth, vecto::core::kPrimitiveHeight,
        vecto::core::kPrimitiveFractalOrder, vecto::core::kPrimitiveCornerRadius};
    const auto fractal_canvas_field = [this](std::size_t index) {
      return canvas_->findChild<QDoubleSpinBox*>(
          QStringLiteral("canvasParameter%1").arg(static_cast<int>(index)));
    };
    const auto property_text = [](std::string_view property) {
      return std::string(property);
    };
    for (std::size_t index = 0; index < fractal_properties.size(); ++index) {
      const auto property = fractal_properties[index];
      auto* field = inspector_field(property);
      auto* canvas_field = fractal_canvas_field(index);
      const bool scrubbable = field && field->property("scrubbableNumeric").toBool() &&
          canvas_field && canvas_field->property("scrubbableNumeric").toBool();
      if (!fractal_expect(scrubbable, "inspector and canvas fields are shared scrub fields"))
        std::fprintf(stderr, "  property=%s inspector=%d canvas=%d\n",
                     property_text(property).c_str(), field != nullptr, canvas_field != nullptr);
      if (field) alt_key(field);
      if (!fractal_expect(
              editor_.session.document().find_base_animation_track(fractal_id, property) != nullptr,
              "Alt-click on the inspector field creates a track"))
        std::fprintf(stderr, "  property=%s\n", property_text(property).c_str());
    }
    // Real text input on both production surfaces must follow the same keyed edit path.
    for (const bool on_canvas : {false, true}) {
      const int frame = on_canvas ? 20 : 10;
      (void)editor_.timeline.set_current_frame(frame);
      sync_panels();
      const std::array values = on_canvas ? std::array{320.0, 200.0, 5.0, 4.0}
                                         : std::array{300.0, 180.0, 4.0, 6.0};
      for (std::size_t index = 0; index < fractal_properties.size(); ++index) {
        const auto property = fractal_properties[index];
        auto* field = on_canvas ? fractal_canvas_field(index) : inspector_field(property);
        if (!fractal_expect(field != nullptr, "typed field exists")) {
          std::fprintf(stderr, "  property=%s canvas=%d\n", property_text(property).c_str(),
                       on_canvas);
          continue;
        }
        if (index == 2) {
          const int decimals = display_decimals(field);
          if (!fractal_expect(field->minimum() == 1 &&
                                  field->maximum() == vecto::core::kFractalCurveMaxOrder &&
                                  decimals == 0,
                              "Order field spans 1..max order with no decimals"))
            std::fprintf(stderr, "  canvas=%d range=%g..%g decimals=%d\n", on_canvas,
                         field->minimum(), field->maximum(), decimals);
        }
        if (!fractal_expect(type_number(field, values[index]), "F2 opens the field for typing"))
          std::fprintf(stderr, "  property=%s canvas=%d\n", property_text(property).c_str(),
                       on_canvas);
        sync_panels();
        // A panel sync may rebuild either surface; read the fields shown now.
        auto* inspector = inspector_field(property);
        auto* canvas_field = fractal_canvas_field(index);
        for (auto* bound : {inspector, canvas_field}) {
          const char* surface = bound == canvas_field ? "canvas" : "inspector";
          const QString state =
              bound ? bound->property("animationState").toString() : QString();
          const bool shown = bound && bound->value() == values[index] &&
              state == QStringLiteral("key on current frame");
          if (!fractal_expect(shown, "typed value is keyed and shown on both surfaces"))
            std::fprintf(stderr,
                "  property=%s typed_on=%s frame=%d read_on=%s found=%d typed=%g shown=%g "
                "state='%s' text='%s'\n",
                property_text(property).c_str(), on_canvas ? "canvas" : "inspector", frame,
                surface, bound != nullptr, values[index], bound ? bound->value() : -1.0,
                qPrintable(state), bound ? qPrintable(bound->text()) : "");
        }
      }
      const auto* shown = editor_.session.displayed_document().find_primitive(fractal_id);
      const bool base_kept =
          *editor_.session.document().find_primitive(fractal_id) == fractal_base;
      const bool sampled = shown->width == values[0] && shown->height == values[1] &&
          shown->fractal_order == values[2] && shown->corner_radius == values[3];
      if (!fractal_expect(base_kept && sampled && !editor_.session.transaction_active(),
                          "typed keys sample without changing the base"))
        std::fprintf(stderr,
            "  canvas=%d base_kept=%d width=%g height=%g order=%g corner=%g transaction=%d\n",
            on_canvas, base_kept, shown->width, shown->height,
            static_cast<double>(shown->fractal_order), shown->corner_radius,
            editor_.session.transaction_active());
    }
    const auto algorithm_field = [&] {
      return qobject_cast<QComboBox*>(object_widget(vecto::core::kPrimitiveFractalAlgorithm));
    };
    const auto algorithm_key = [&](Qt::Key key) {
      auto* field = algorithm_field();
      if (!fractal_expect(field != nullptr, "Algorithm field exists for a key press")) return;
      QKeyEvent event(QEvent::KeyPress, key, Qt::NoModifier);
      QApplication::sendEvent(field, &event);
      sync_panels();
    };
    const auto algorithm_index = [&] {
      auto* field = algorithm_field();
      return field ? field->currentIndex() : -2;
    };
    (void)editor_.timeline.set_current_frame(0); sync_panels();
    auto* algorithm = algorithm_field();
    if (!fractal_expect(algorithm &&
                            algorithm->count() ==
                                static_cast<int>(vecto::core::kFractalCurveDefinitions.size()) &&
                            algorithm->currentIndex() == 0 &&
                            algorithm->property("hasPropertyReset").toBool(),
                        "Algorithm lists every curve with reset support"))
      std::fprintf(stderr, "  found=%d count=%d want=%zu index=%d reset=%d\n",
                   algorithm != nullptr, algorithm ? algorithm->count() : -1,
                   vecto::core::kFractalCurveDefinitions.size(),
                   algorithm ? algorithm->currentIndex() : -2,
                   algorithm && algorithm->property("hasPropertyReset").toBool());
    if (algorithm) alt_key(algorithm);
    const auto algorithm_property = vecto::core::kPrimitiveFractalAlgorithm;
    for (int index = 1; index <= 2; ++index) {
      (void)editor_.timeline.set_current_frame(index * 10); sync_panels();
      algorithm_key(Qt::Key_Down);
      algorithm = algorithm_field();
      const auto* track =
          editor_.session.document().find_base_animation_track(fractal_id, algorithm_property);
      const QString state =
          algorithm ? algorithm->property("animationState").toString() : QString();
      const bool keyed = algorithm && algorithm->currentIndex() == index && track &&
          track->keys.size() == static_cast<std::size_t>(index + 1) &&
          track->keys.back().interpolation == vecto::core::AnimationInterpolation::step &&
          *editor_.session.document().find_primitive(fractal_id) == fractal_base &&
          state == QStringLiteral("key on current frame");
      if (!fractal_expect(keyed, "Down on Algorithm adds a Step key"))
        std::fprintf(stderr, "  frame=%d index=%d want=%d keys=%lld base_kept=%d state='%s'\n",
                     index * 10, algorithm ? algorithm->currentIndex() : -2, index,
                     track ? static_cast<long long>(track->keys.size()) : -1LL,
                     *editor_.session.document().find_primitive(fractal_id) == fractal_base,
                     qPrintable(state));
    }
    (void)editor_.timeline.set_current_frame(5); sync_panels();
    algorithm = algorithm_field();
    const QString between_state =
        algorithm ? algorithm->property("animationState").toString() : QString();
    if (!fractal_expect(algorithm && algorithm->currentIndex() == 0 &&
                            between_state == QStringLiteral("animated; no key on current frame"),
                        "Algorithm holds its Step value between keys"))
      std::fprintf(stderr, "  index=%d state='%s'\n", algorithm_index(),
                   qPrintable(between_state));
    (void)editor_.timeline.set_current_frame(10); sync_panels();
    bool algorithm_reset{};
    if (auto* field = algorithm_field()) {
      QTimer::singleShot(0, [&] {
        for (auto* widget : QApplication::topLevelWidgets())
          if (auto* menu = qobject_cast<QMenu*>(widget); menu && menu->isVisible()) {
            for (auto* action : menu->actions()) if (action->objectName() == QStringLiteral("resetToDefault")) {
              algorithm_reset = true; action->trigger(); break;
            }
            menu->close();
          }
      });
      const auto point = field->rect().center();
      QContextMenuEvent context(QContextMenuEvent::Keyboard, point, field->mapToGlobal(point));
      QApplication::sendEvent(field, &context); sync_panels();
    }
    const bool reset_base_kept =
        *editor_.session.document().find_primitive(fractal_id) == fractal_base;
    if (!fractal_expect(algorithm_reset && algorithm_index() == 0 && reset_base_kept,
                        "Reset to Default keys the default Algorithm"))
      std::fprintf(stderr, "  menu_reset=%d index=%d base_kept=%d\n", algorithm_reset,
                   algorithm_index(), reset_base_kept);
    fractal_expect(editor_.session.undo().ok, "undo after reset");
    sync_panels();
    if (!fractal_expect(algorithm_index() == 1, "undo restores the keyed Algorithm"))
      std::fprintf(stderr, "  index=%d\n", algorithm_index());
    fractal_expect(editor_.session.redo().ok, "redo the reset");
    (void)editor_.timeline.set_current_frame(20);
    fractal_expect(editor_.creation.create_fractal_curve(vecto::core::CreationMode::sibling).ok,
                   "sibling Fractal Curve is created");
    const auto fractal_peer = *editor_.session.selection().primary;
    fractal_expect(editor_.session.set_selection({fractal_id, fractal_peer}, fractal_id).ok,
                   "both curves are selected");
    sync_panels();
    if (!fractal_expect(algorithm_index() == -1, "mixed Algorithm shows no current entry"))
      std::fprintf(stderr, "  index=%d\n", algorithm_index());
    algorithm_key(Qt::Key_Home);
    if (!fractal_expect(algorithm_index() == 0, "Home sets both curves to the first Algorithm"))
      std::fprintf(stderr, "  index=%d\n", algorithm_index());
    fractal_expect(editor_.session.undo().ok, "undo the mixed edit");
    sync_panels();
    if (!fractal_expect(algorithm_index() == -1, "undo restores the mixed Algorithm"))
      std::fprintf(stderr, "  index=%d\n", algorithm_index());
    fractal_expect(editor_.session.set_selection(fractal_id).ok, "single curve is selected");
    if (const auto* track =
            editor_.session.document().find_base_animation_track(fractal_id, algorithm_property))
      fractal_expect(editor_.timeline.set_animation_track_enabled(track->id, false).ok,
                     "Algorithm track is disabled");
    else fractal_expect(false, "Algorithm track exists to disable");
    const auto fractal_tracks = editor_.session.document().base_animation_tracks();
    sync_panels(); algorithm_key(Qt::Key_Down);
    const bool tracks_kept = editor_.session.document().base_animation_tracks() == fractal_tracks;
    if (!fractal_expect(algorithm_index() == 1 && tracks_kept &&
                            !editor_.session.transaction_active(),
                        "disabled track edits the base without keys"))
      std::fprintf(stderr, "  index=%d tracks_kept=%d transaction=%d\n", algorithm_index(),
                   tracks_kept, editor_.session.transaction_active());
    if (!fractal_controls) std::fprintf(stderr, "PRIM-001 Fractal Curve authored controls failed\n");
