  // Collects every stale or unbuilt object name instead of dereferencing a missing child.
  template <typename T>
  T* slice006_child(const char* name, QStringList& missing) {
    auto* child = findChild<T*>(QString::fromLatin1(name));
    if (!child) missing << QString::fromLatin1(name);
    return child;
  }

  bool setup_slice006_effect_attributes_smoke() {
    if (!editor_.session.selection().primary) {
      qWarning("Slice 006 FX setup failed: no selected object");
      return false;
    }
    const auto owner = *editor_.session.selection().primary;
    const auto blur_result = editor_.effects.add_effect(
        owner, vecto::core::EffectType::gaussian_blur);
    const auto selected = editor_.session.selected_effect();
    const auto shadow_result = selected
        ? editor_.effects.add_effect(selected->definition, vecto::core::EffectType::drop_shadow)
        : vecto::core::ActionResult{};
    // The Appearance FX settings build their effect families only when an effect is
    // first inspected, so show the selected Drop Shadow before looking them up.
    sync_panels();
    const auto* appearance = editor_.session.document().appearance.appearance_of(owner);
    const auto* tag = appearance && !appearance->style_tags.empty()
        ? editor_.session.document().appearance.find_style_tag(appearance->style_tags.back()) : nullptr;
    const auto* definition = tag
        ? editor_.session.document().appearance.find_style_definition(tag->definition) : nullptr;
    const auto& items = editor_.frame.scene().items;
    const bool visual_grows = !items.empty() &&
        items.front().visual_bounds.width > items.front().transformed_bounds.width;
    const bool document_ok = blur_result.ok && shadow_result.ok && definition &&
        definition->entries.empty() && definition->effects.size() == 2 && visual_grows;

    // One FX catalog feeds the Appearance Add FX button, the creation toolbar and
    // Create > FX; each surface prefixes the same category and action names.
    QStringList missing;
    (void)slice006_child<QToolButton>("AppearanceAddFx", missing);
    for (const char* surface : {"Appearance", "Toolbar", "Create"}) {
      for (const char* category : {"FxBlurMenu", "FxShadowGlowMenu", "FxColorCorrectionMenu",
                                   "FxTextureMenu", "FxStylizeMenu", "FxDistortMenu",
                                   "FxLightLensMenu", "FxPixelGlitchMenu"}) {
        const QString name = QString::fromLatin1(surface) + QString::fromLatin1(category);
        if (!findChild<QMenu*>(name)) missing << name;
      }
    }
    for (const char* action : {"AddGaussianBlur", "AddDirectionalBlur", "AddPathBlur", "AddRadialBlur",
                               "AddDropShadow", "AddInnerShadow", "AddOuterGlow", "AddInnerGlow",
                               "AddHueSaturationLuminance", "AddBrightnessContrastGamma",
                               "AddLevels", "AddCurves", "AddFilmGrain", "AddPixelate",
                               "AddChromaticAberration"}) {
      const QString name = QStringLiteral("Appearance") + QString::fromLatin1(action);
      if (!findChild<QAction*>(name)) missing << name;
    }

    // Pixelate, Chromatic Aberration, Film Grain and Radial Blur sit in their own
    // categories on every surface; Create's actions carry no prefix.
    QStringList misplaced;
    const std::pair<const char*, const char*> placements[] = {
        {"AddPixelate", "FxPixelGlitchMenu"},
        {"AddChromaticAberration", "FxLightLensMenu"},
        {"AddFilmGrain", "FxTextureMenu"},
        {"AddRadialBlur", "FxBlurMenu"}};
    for (const auto& [action, category] : placements) {
      for (const char* surface : {"Appearance", "Toolbar", "Create"}) {
        const QString surface_name = QString::fromLatin1(surface);
        const QString action_prefix = surface_name == QStringLiteral("Create") ? QString{} : surface_name;
        const QString action_name = action_prefix + QString::fromLatin1(action);
        const QString menu_name = surface_name + QString::fromLatin1(category);
        auto* menu = findChild<QMenu*>(menu_name);
        const bool placed = menu && std::ranges::any_of(menu->actions(), [&action_name](QAction* entry) {
          return entry->objectName() == action_name;
        });
        if (!placed) misplaced << action_name + QStringLiteral(" in ") + menu_name;
      }
    }

    QStringList not_scrubbable;
    for (const char* name : {"EffectPixelateSizeField", "EffectChromaticAberrationDistanceField",
                             "EffectChromaticAberrationAngleField", "EffectSpreadRadiusField",
                             "EffectDirectionalDistanceField", "EffectDirectionalAngleField",
                             "EffectRadialBlurDistanceField", "EffectPathBlurDistanceField",
                             "EffectPathBlurRadiusField", "EffectPathBlurStrengthField",
                             "EffectFilmGrainAmount", "EffectFilmGrainSize",
                             "EffectFilmGrainRoughness", "EffectFilmGrainSoftness",
                             "EffectFilmGrainColorAmount", "EffectFilmGrainShadows",
                             "EffectFilmGrainMidtones", "EffectFilmGrainHighlights",
                             "EffectFilmGrainSeed", "EffectFilmGrainEvolution",
                             "EffectHueField", "EffectLevelsGamma"}) {
      auto* field = slice006_child<QDoubleSpinBox>(name, missing);
      if (field && !field->property("scrubbableNumeric").toBool())
        not_scrubbable << QString::fromLatin1(name);
    }
    (void)slice006_child<QComboBox>("EffectRadialBlurMode", missing);
    (void)slice006_child<QComboBox>("EffectFilmGrainMapping", missing);
    (void)slice006_child<QCheckBox>("EffectFilmGrainMonochromatic", missing);
    (void)slice006_child<QPushButton>("EffectFilmGrainRandomize", missing);

    const bool passed = document_ok && missing.isEmpty() && misplaced.isEmpty() &&
        not_scrubbable.isEmpty();
    if (!passed) {
      qWarning("Slice 006 FX setup failed: blur_added=%d shadow_added=%d definition=%d "
               "entries=%lld effects=%lld visual_grows=%d",
               blur_result.ok, shadow_result.ok, definition != nullptr,
               definition ? static_cast<long long>(definition->entries.size()) : -1LL,
               definition ? static_cast<long long>(definition->effects.size()) : -1LL,
               visual_grows);
      if (!missing.isEmpty())
        qWarning("Slice 006 FX setup: missing objects: %s",
                 qPrintable(missing.join(QStringLiteral(", "))));
      if (!misplaced.isEmpty())
        qWarning("Slice 006 FX setup: actions outside their category: %s",
                 qPrintable(misplaced.join(QStringLiteral(", "))));
      if (!not_scrubbable.isEmpty())
        qWarning("Slice 006 FX setup: not shared scrub fields: %s",
                 qPrintable(not_scrubbable.join(QStringLiteral(", "))));
    }
    return passed;
  }

  bool run_slice006_effect_attributes_smoke() {
    if (!editor_.session.selected_effect()) return false;
    const auto definition_id = editor_.session.selected_effect()->definition;
    const auto* effects = editor_.session.document().effects.effect_entries(definition_id);
    if (!effects || effects->size() != 2) return false;
    const auto blur_id = effects->front().id;
    const auto shadow_id = effects->back().id;
    const auto manager_item = [this](const vecto::core::Uuid& id) {
      return object_manager_->tree()->rowIndex(QString::fromStdString(id.text()));
    };
    const auto click_effect = [this, &manager_item](const vecto::core::Uuid& id) {
      const auto row = manager_item(id);
      if (!row.isValid()) return false;
      object_manager_->tree()->setCurrentIndex(row);
      emit object_manager_->tree()->clicked(row);
      // Let the inspector apply the deferred layout of the page it just showed.
      QApplication::processEvents();
      return true;
    };
    // The attributes panel also owns a hidden Audio FX Slice005Controls built
    // earlier with the same child names, so a window-wide findChild returns its
    // fields. Look the visible Appearance editor's children up directly.
    QWidget* appearance = attributes_panel_->appearance_attributes();
    auto* radius = appearance->findChild<QDoubleSpinBox*>(
        QStringLiteral("EffectBlurRadiusField"));
    auto* offset_x = appearance->findChild<QDoubleSpinBox*>(
        QStringLiteral("EffectShadowOffsetXField"));
    auto* offset_y = appearance->findChild<QDoubleSpinBox*>(
        QStringLiteral("EffectShadowOffsetYField"));
    // An inspected FX's Opacity sits in its Compositing group, which moves to the
    // Compositing peer tab page (Slice005Controls::update_inspection_layout).
    auto* opacity = attributes_panel_->appearance_attributes()->effect_compositing_page()
        ->findChild<QDoubleSpinBox*>(QStringLiteral("EffectOpacityField"));
    auto* shadow_color = appearance->findChild<QWidget*>(
        QStringLiteral("EffectShadowColorCard"));
    auto* rows = appearance->findChild<QListWidget*>(
        QStringLiteral("AppearanceUnifiedRows"));
    const bool blur_selected = click_effect(blur_id) && editor_.session.selected_effect() &&
        editor_.session.selected_effect()->effect == blur_id &&
        attributes_panel_->tabs()->currentWidget() == attributes_panel_->appearance_attributes() && radius &&
        !radius->isHidden() && radius->property("scrubbableNumeric").toBool() &&
        canvas_->effect_parameter_handle_geometry(0).has_value();
    const auto undo_before = editor_.session.undo_size();
    if (blur_selected) radius->setValue(19.0);
    const bool scrub_transaction = editor_.session.transaction_active();
    const bool scrub_row = rows && rows->currentItem() &&
        rows->currentItem()->data(Qt::UserRole + 3).toString() ==
            QString::fromStdString(blur_id.text());
    const bool scrub_retained = scrub_transaction && radius && radius->isEnabled() &&
        !radius->isHidden() && scrub_row;
    if (blur_selected) radius->editingFinished();
    const auto* edited = editor_.session.document().effects.effect_entries(definition_id);
    const bool live_radius = edited && edited->front().blur_radius == 19.0 &&
        !editor_.session.transaction_active() && editor_.session.undo_size() == undo_before + 1;
    const bool shadow_clicked = click_effect(shadow_id);
    // This smoke runs from the harness constructor, before the window is shown, so
    // Qt defers the panel's resize and its layout keeps the tab widget at an earlier
    // size. Lay the panel out at its current size before checking the tab geometry.
    if (auto* panel_layout = attributes_panel_->layout()) {
      panel_layout->invalidate();
      panel_layout->activate();
    }
    const bool shadow_selected = shadow_clicked && editor_.session.selected_effect() &&
        editor_.session.selected_effect()->effect == shadow_id && offset_x && offset_y && opacity &&
        shadow_color && !offset_x->isHidden() && !offset_y->isHidden() &&
        !opacity->isHidden() && !shadow_color->isHidden() &&
        offset_x->property("scrubbableNumeric").toBool() &&
        offset_y->property("scrubbableNumeric").toBool() &&
        opacity->property("scrubbableNumeric").toBool() &&
        canvas_->effect_parameter_handle_geometry(0).has_value() &&
        canvas_->effect_parameter_handle_geometry(1).has_value() &&
        attributes_panel_->tabs()->y() <= 36 &&
        attributes_panel_->tabs()->height() > attributes_panel_->height() / 2;
    // The Effect Color picker (colorPickerPopover) is a Qt::Tool window built on
    // first open (Slice005Controls::open_shadow_picker), so it is not checked here.
    if (!blur_selected || !scrub_retained || !shadow_selected) {
      qWarning("Slice 006 FX selection: radius=%d offset_x=%d offset_y=%d opacity=%d shadow_color=%d "
               "rows=%d appearance_tab=%d handle0=%d handle1=%d tabs_y=%d tabs_height=%d panel_height=%d "
               "scrub_transaction=%d scrub_row=%d",
               radius != nullptr, offset_x != nullptr, offset_y != nullptr, opacity != nullptr,
               shadow_color != nullptr, rows != nullptr,
               attributes_panel_->tabs()->currentWidget() == attributes_panel_->appearance_attributes(),
               canvas_->effect_parameter_handle_geometry(0).has_value(),
               canvas_->effect_parameter_handle_geometry(1).has_value(),
               attributes_panel_->tabs()->y(), attributes_panel_->tabs()->height(),
               attributes_panel_->height(), scrub_transaction, scrub_row);
    }
    bool handle_dragged{};
    const auto shadow_handle = canvas_->effect_parameter_handle_geometry(0);
    const auto* before_drag = editor_.session.document().effects.effect_entries(definition_id);
    if (shadow_selected && shadow_handle && before_drag) {
      const auto before_offset = before_drag->back().shadow_offset;
      const auto handle_undo = editor_.session.undo_size();
      const QPointF start = shadow_handle->center();
      const QPointF target = start + QPointF{18.0, 11.0};
      QMouseEvent press(QEvent::MouseButtonPress, start,
                        canvas_->mapToGlobal(start.toPoint()),
                        Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(canvas_, &press);
      QMouseEvent move(QEvent::MouseMove, target,
                       canvas_->mapToGlobal(target.toPoint()),
                       Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(canvas_, &move);
      QMouseEvent release(QEvent::MouseButtonRelease, target,
                          canvas_->mapToGlobal(target.toPoint()),
                          Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
      QApplication::sendEvent(canvas_, &release);
      const auto* after_drag = editor_.session.document().effects.effect_entries(definition_id);
      handle_dragged = after_drag &&
          after_drag->back().shadow_offset != before_offset &&
          editor_.session.undo_size() == handle_undo + 1 && !editor_.session.transaction_active();
    }
    const auto hsl_added = editor_.effects.add_effect(
        definition_id, vecto::core::EffectType::hue_saturation_luminance);
    sync_panels();
    const auto* advanced_effects = editor_.session.document().effects.effect_entries(definition_id);
    const auto hsl_id = advanced_effects && advanced_effects->size() == 3
        ? advanced_effects->back().id : vecto::core::Uuid{};
    auto* hue = appearance->findChild<QDoubleSpinBox*>(QStringLiteral("EffectHueField"));
    auto* mix = appearance->findChild<QDoubleSpinBox*>(
        QStringLiteral("EffectAdjustmentMixField"));
    const auto advanced_undo = editor_.session.undo_size();
    const bool hsl_selected = hsl_added.ok && !hsl_id.empty() &&
        click_effect(hsl_id) && hue && mix && !hue->isHidden() && !mix->isHidden() &&
        hue->property("scrubbableNumeric").toBool() &&
        mix->property("scrubbableNumeric").toBool();
    if (hsl_selected) { hue->setValue(35.0); hue->editingFinished(); }
    advanced_effects = editor_.session.document().effects.effect_entries(definition_id);
    const bool hsl_edited = advanced_effects && advanced_effects->size() == 3 &&
        advanced_effects->back().hue_shift == 35.0 &&
        editor_.session.undo_size() == advanced_undo + 1 && !editor_.session.transaction_active();
    const auto path_added = editor_.effects.add_effect(
        definition_id, vecto::core::EffectType::path_blur);
    sync_panels();
    advanced_effects = editor_.session.document().effects.effect_entries(definition_id);
    const auto path_id = advanced_effects && advanced_effects->size() == 4
        ? advanced_effects->back().id : vecto::core::Uuid{};
    auto* path_distance = appearance->findChild<QDoubleSpinBox*>(
        QStringLiteral("EffectPathBlurDistanceField"));
    auto* path_radius = appearance->findChild<QDoubleSpinBox*>(
        QStringLiteral("EffectPathBlurRadiusField"));
    auto* path_strength = appearance->findChild<QDoubleSpinBox*>(
        QStringLiteral("EffectPathBlurStrengthField"));
    auto* path_source = dynamic_cast<ObjectReferencePicker*>(
        appearance->findChild<QWidget*>(QStringLiteral("EffectPathBlurSource")));
    const bool path_selected = path_added.ok && !path_id.empty() &&
        click_effect(path_id) && path_distance && path_radius && path_strength &&
        path_source && !path_distance->isHidden() && !path_radius->isHidden() &&
        !path_strength->isHidden() && !path_source->isHidden();
    bool path_bound{};
    if (path_selected && editor_.session.selection().primary) {
      path_source->editValue(editor_.session.selection().primary);
      QApplication::processEvents();
      advanced_effects = editor_.session.document().effects.effect_entries(definition_id);
      path_bound = advanced_effects && advanced_effects->size() == 4 &&
          advanced_effects->back().path_blur_source == editor_.session.selection().primary;
    }
    const auto path_undo = editor_.session.undo_size();
    bool tab_typing{};
    if (path_selected && path_bound) {
      auto* numeric_editor = path_radius->findChild<QLineEdit*>();
      if (numeric_editor) {
        numeric_editor->setFocus(Qt::TabFocusReason);
        QApplication::processEvents();
        // The test window is never the active window, so setFocus only records
        // the focus widget; deliver the Tab focus-in the field reacts to.
        if (!numeric_editor->hasFocus()) {
          QFocusEvent focus_in(QEvent::FocusIn, Qt::TabFocusReason);
          QCoreApplication::sendEvent(numeric_editor, &focus_in);
          QApplication::processEvents();
        }
        tab_typing = !numeric_editor->isReadOnly();
        QKeyEvent four(QEvent::KeyPress, Qt::Key_4, Qt::NoModifier,
                       QStringLiteral("4"));
        QCoreApplication::sendEvent(numeric_editor, &four);
        QKeyEvent zero(QEvent::KeyPress, Qt::Key_0, Qt::NoModifier,
                       QStringLiteral("0"));
        QCoreApplication::sendEvent(numeric_editor, &zero);
        QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QCoreApplication::sendEvent(numeric_editor, &enter);
        QApplication::processEvents();
      }
    }
    if (path_selected && path_bound) {
      path_distance->setValue(55.0);
      path_distance->editingFinished();
    }
    advanced_effects = editor_.session.document().effects.effect_entries(definition_id);
    const bool path_edited = advanced_effects && advanced_effects->size() == 4 &&
        advanced_effects->back().path_blur_radius == 40.0 &&
        advanced_effects->back().path_blur_distance == 55.0 && tab_typing &&
        editor_.session.undo_size() == path_undo + 2 && !editor_.session.transaction_active();
    if (path_selected && path_bound && !path_edited && advanced_effects &&
        !advanced_effects->empty())
      qWarning("Slice 006 FX path edit: tab_typing=%d radius=%.2f distance=%.2f "
               "undo_delta=%lld transaction=%d",
               tab_typing,
               advanced_effects->back().path_blur_radius,
               advanced_effects->back().path_blur_distance,
               static_cast<long long>(editor_.session.undo_size()) -
                   static_cast<long long>(path_undo),
               editor_.session.transaction_active());

    const auto radial_added = editor_.effects.add_effect(
        definition_id, vecto::core::EffectType::radial_blur);
    sync_panels();
    advanced_effects = editor_.session.document().effects.effect_entries(definition_id);
    const auto radial_id = advanced_effects && advanced_effects->size() == 5
        ? advanced_effects->back().id : vecto::core::Uuid{};
    auto* radial_mode = findChild<QComboBox*>(
        QStringLiteral("EffectRadialBlurMode"));
    auto* radial_distance = findChild<QDoubleSpinBox*>(
        QStringLiteral("EffectRadialBlurDistanceField"));
    const auto radial_undo = editor_.session.undo_size();
    const bool radial_selected = radial_added.ok && !radial_id.empty() &&
        click_effect(radial_id) && radial_mode && radial_distance &&
        !radial_mode->isHidden() && !radial_distance->isHidden() &&
        radial_distance->property("scrubbableNumeric").toBool();
    if (radial_selected) {
      radial_mode->setCurrentIndex(1);
      radial_distance->setValue(72.0);
      radial_distance->editingFinished();
    }
    advanced_effects = editor_.session.document().effects.effect_entries(definition_id);
    const bool radial_edited = advanced_effects && advanced_effects->size() == 5 &&
        advanced_effects->back().radial_blur_mode ==
            vecto::core::RadialBlurMode::zoom &&
        advanced_effects->back().radial_blur_distance == 72.0 &&
        editor_.session.undo_size() == radial_undo + 2 && !editor_.session.transaction_active();

    const auto grain_added = editor_.effects.add_effect(
        definition_id, vecto::core::EffectType::film_grain);
    sync_panels();
    advanced_effects = editor_.session.document().effects.effect_entries(definition_id);
    const auto grain_id = advanced_effects && advanced_effects->size() == 6
        ? advanced_effects->back().id : vecto::core::Uuid{};
    auto* grain_amount = findChild<QDoubleSpinBox*>(
        QStringLiteral("EffectFilmGrainAmount"));
    auto* grain_mapping = findChild<QComboBox*>(
        QStringLiteral("EffectFilmGrainMapping"));
    auto* grain_monochromatic = findChild<QCheckBox*>(
        QStringLiteral("EffectFilmGrainMonochromatic"));
    auto* grain_randomize = findChild<QPushButton*>(
        QStringLiteral("EffectFilmGrainRandomize"));
    const auto grain_seed_before = advanced_effects && advanced_effects->size() == 6
        ? advanced_effects->back().film_grain_seed : -1;
    const auto grain_undo = editor_.session.undo_size();
    const bool grain_selected = grain_added.ok && !grain_id.empty() &&
        click_effect(grain_id) && grain_amount && grain_mapping &&
        grain_monochromatic && grain_randomize && !grain_amount->isHidden() &&
        grain_amount->property("scrubbableNumeric").toBool();
    if (grain_selected) {
      grain_amount->setValue(42.0);
      grain_amount->editingFinished();
      grain_mapping->setCurrentIndex(1);
      grain_monochromatic->click();
      grain_randomize->click();
    }
    advanced_effects = editor_.session.document().effects.effect_entries(definition_id);
    const bool grain_edited = advanced_effects && advanced_effects->size() == 6 &&
        advanced_effects->back().film_grain_amount == 0.42 &&
        advanced_effects->back().film_grain_mapping ==
            vecto::core::FilmGrainMapping::canvas &&
        !advanced_effects->back().film_grain_monochromatic &&
        advanced_effects->back().film_grain_seed != grain_seed_before &&
        editor_.session.undo_size() == grain_undo + 4 && !editor_.session.transaction_active();

    const bool noise_deform_catalog =
        findChild<QMenu*>(QStringLiteral("CreateFxDistortMenu")) &&
        findChild<QMenu*>(QStringLiteral("ToolbarFxDistortMenu")) &&
        findChild<QMenu*>(QStringLiteral("AppearanceFxDistortMenu"));
    const auto noise_deform_added = editor_.effects.add_effect(
        definition_id, vecto::core::EffectType::noise_deform);
    sync_panels();
    advanced_effects = editor_.session.document().effects.effect_entries(definition_id);
    const auto noise_deform_id = advanced_effects && advanced_effects->size() == 7
        ? advanced_effects->back().id : vecto::core::Uuid{};
    auto* noise_deform_amount = findChild<QDoubleSpinBox*>(
        QStringLiteral("EffectNoiseDeformAmountXField"));
    auto* noise_deform_noise = findChild<QWidget*>(
        QStringLiteral("EffectNoiseDeformSettings"));
    auto* advanced_effect_layout = findChild<QWidget*>(
        QStringLiteral("AdvancedEffectControls"));
    auto* noise_grid = noise_deform_noise
        ? qobject_cast<QGridLayout*>(noise_deform_noise->layout()) : nullptr;
    const bool effect_layout_compact = advanced_effect_layout && noise_grid &&
        advanced_effect_layout->sizePolicy().verticalPolicy() ==
            QSizePolicy::Maximum &&
        (advanced_effect_layout->layout()->alignment() & Qt::AlignTop) &&
        noise_deform_noise->sizePolicy().verticalPolicy() == QSizePolicy::Maximum &&
        noise_grid->columnCount() == 2 && noise_grid->rowCount() >= 3;
    const auto noise_deform_undo = editor_.session.undo_size();
    const bool noise_deform_selected = noise_deform_added.ok &&
        !noise_deform_id.empty() && click_effect(noise_deform_id) &&
        noise_deform_amount && noise_deform_noise && !noise_deform_amount->isHidden() &&
        noise_deform_amount->property("scrubbableNumeric").toBool();
    if (noise_deform_selected) {
      noise_deform_amount->setValue(29.0);
      noise_deform_amount->editingFinished();
    }
    advanced_effects = editor_.session.document().effects.effect_entries(definition_id);
    const bool noise_deform_edited = advanced_effects &&
        advanced_effects->size() == 7 &&
        advanced_effects->back().noise_deform_amount.x == 29.0 &&
        editor_.session.undo_size() == noise_deform_undo + 1 &&
        !editor_.session.transaction_active();

    const auto pixelate_added = editor_.effects.add_effect(
        definition_id, vecto::core::EffectType::pixelate);
    sync_panels();
    advanced_effects = editor_.session.document().effects.effect_entries(definition_id);
    const auto pixelate_id = advanced_effects && advanced_effects->size() == 8
        ? advanced_effects->back().id : vecto::core::Uuid{};
    auto* pixelate_size = findChild<QDoubleSpinBox*>(
        QStringLiteral("EffectPixelateSizeField"));
    const auto pixelate_undo = editor_.session.undo_size();
    const bool pixelate_selected = pixelate_added.ok && !pixelate_id.empty() &&
        click_effect(pixelate_id) && pixelate_size && !pixelate_size->isHidden() &&
        pixelate_size->property("scrubbableNumeric").toBool();
    if (pixelate_selected) {
      pixelate_size->setValue(24.0);
      pixelate_size->editingFinished();
    }
    advanced_effects = editor_.session.document().effects.effect_entries(definition_id);
    const bool pixelate_edited = advanced_effects && advanced_effects->size() == 8 &&
        advanced_effects->back().pixelate_size == 24.0 &&
        editor_.session.undo_size() == pixelate_undo + 1 && !editor_.session.transaction_active();

    const auto chromatic_added = editor_.effects.add_effect(
        definition_id, vecto::core::EffectType::chromatic_aberration);
    sync_panels();
    advanced_effects = editor_.session.document().effects.effect_entries(definition_id);
    const auto chromatic_id = advanced_effects && advanced_effects->size() == 9
        ? advanced_effects->back().id : vecto::core::Uuid{};
    auto* chromatic_distance = findChild<QDoubleSpinBox*>(
        QStringLiteral("EffectChromaticAberrationDistanceField"));
    auto* chromatic_angle = findChild<QDoubleSpinBox*>(
        QStringLiteral("EffectChromaticAberrationAngleField"));
    const auto chromatic_undo = editor_.session.undo_size();
    const bool chromatic_selected = chromatic_added.ok && !chromatic_id.empty() &&
        click_effect(chromatic_id) && chromatic_distance && chromatic_angle &&
        !chromatic_distance->isHidden() && !chromatic_angle->isHidden() &&
        chromatic_distance->property("scrubbableNumeric").toBool() &&
        chromatic_angle->property("scrubbableNumeric").toBool();
    if (chromatic_selected) {
      chromatic_distance->setValue(16.0);
      chromatic_distance->editingFinished();
      chromatic_angle->setValue(40.0);
      chromatic_angle->editingFinished();
    }
    advanced_effects = editor_.session.document().effects.effect_entries(definition_id);
    const bool chromatic_edited = advanced_effects && advanced_effects->size() == 9 &&
        advanced_effects->back().chromatic_aberration_distance == 16.0 &&
        advanced_effects->back().chromatic_aberration_angle == 40.0 &&
        editor_.session.undo_size() == chromatic_undo + 2 && !editor_.session.transaction_active();

    const auto scene_item = editor_.session.selection().primary
        ? std::ranges::find(editor_.frame.scene().items,
                            *editor_.session.selection().primary, &vecto::core::DrawItem::owner)
        : editor_.frame.scene().items.end();
    const bool path_live = scene_item != editor_.frame.scene().items.end() &&
        std::ranges::any_of(scene_item->style_program, [](const auto& style) {
          return std::ranges::any_of(style.effects, [](const auto& effect) {
            return effect.type == vecto::core::EffectType::path_blur &&
                !effect.path_blur_segments.empty() &&
                effect.path_blur_radius == 40.0 && effect.path_blur_distance == 55.0;
          });
        });
    const bool passed = blur_selected && scrub_retained && live_radius &&
        shadow_selected && handle_dragged && hsl_selected && hsl_edited &&
        path_selected && path_bound && path_edited && path_live &&
        radial_selected && radial_edited && grain_selected && grain_edited &&
        noise_deform_catalog && effect_layout_compact && noise_deform_selected &&
        noise_deform_edited && pixelate_selected && pixelate_edited && chromatic_selected &&
        chromatic_edited;
    if (!passed)
      qWarning("Slice 006 FX smoke failed: blur=%d scrub=%d radius=%d shadow=%d "
               "handle=%d hsl_select=%d hsl_edit=%d path_select=%d path_bound=%d "
               "path_edit=%d path_live=%d radial_select=%d radial_edit=%d "
               "grain_select=%d grain_edit=%d noise_deform_catalog=%d "
               "effect_layout=%d noise_deform_select=%d noise_deform_edit=%d "
               "pixel_select=%d pixel_edit=%d "
               "chromatic_select=%d chromatic_edit=%d",
               blur_selected, scrub_retained, live_radius, shadow_selected,
               handle_dragged, hsl_selected, hsl_edited, path_selected, path_bound,
               path_edited, path_live, radial_selected, radial_edited,
               grain_selected, grain_edited, noise_deform_catalog,
               effect_layout_compact, noise_deform_selected, noise_deform_edited,
               pixelate_selected,
               pixelate_edited,
               chromatic_selected, chromatic_edited);
    // The FX checks above leave an FX inspected (the Attributes panel then lists
    // only that FX's page, AttributesPanel::configure_attribute_tabs) and the
    // Transition check adds a second rectangle, keys and a later current frame.
    // finish_smoke's shared contracts expect the ordinary single-object inspector,
    // so undo the Transition check's edits and return to plain object selection.
    const auto undo_size = editor_.session.undo_size();
    const auto frame = editor_.timeline.current_frame();
    const auto widget_mode = editor_.tools.widget_mode();
    const auto selection = editor_.session.selection();
    const bool transition_passed = passed && run_transition_handle_smoke();

    bool undone = true;
    while (undone && editor_.session.undo_size() > undo_size)
      undone = editor_.session.undo().ok;
    const bool frame_restored = editor_.timeline.set_current_frame(frame).ok;
    editor_.tools.set_canvas_widget_mode(widget_mode);
    const bool selected =
        editor_.session.set_selection(selection.ordered, selection.primary).ok;
    (void)editor_.session.select_effect(std::nullopt);
    sync_panels();
    const bool restored = undone && editor_.session.undo_size() == undo_size &&
        frame_restored && selected && !editor_.session.selected_effect();
    if (!restored)
      qWarning("Slice 006 FX smoke: restoring the ordinary inspector failed: undo=%d "
               "undo_size=%lld expected=%lld frame=%d selection=%d effect_selected=%d",
               undone, static_cast<long long>(editor_.session.undo_size()),
               static_cast<long long>(undo_size), frame_restored, selected,
               editor_.session.selected_effect().has_value());
    return transition_passed && restored;
  }
#include "transition_ui_smoke.inc"
