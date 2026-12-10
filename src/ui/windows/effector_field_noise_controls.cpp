#include "effector_field_controls.hpp"
#include "vecto/core/property_commands.hpp"

namespace vecto::ui::windows {

void EffectorFieldPropertyControls::add_noise(QFormLayout& form) {
  auto* noise = new NodeNoiseControls(editor_, committed_, preview_, failed_, form.parentWidget());
  form.addRow(noise);
  refresh_.bind_sampled([noise] { noise->refresh(); });
}

void EffectorFieldPropertyControls::build_output_transform(QFormLayout& form) {
  // Animated switches change visibility, never the identity of authored fields.
  const auto conditional = [this, &form](QWidget* row, std::string_view property) {
    refresh_.bind(property, [this, &form, row, property = std::string(property)] {
      const auto value = refresh_.value(property);
      form.setRowVisible(row, !value || !std::holds_alternative<bool>(*value) || std::get<bool>(*value));
    });
  };
  add_combo(form, QStringLiteral("Transform Space"), core::kEffectorTransformSpace,
      {{"member","Member"},{"effector","Effector"},{"document","Document"},{"distribution","Distribution"}});
  auto* wrap_along = add_check(form, QStringLiteral("Wrap Along"), core::kEffectorWrapAlong);
  auto* wrap_across = add_check(form, QStringLiteral("Wrap Across"), core::kEffectorWrapAcross);
  refresh_.bind(core::kEffectorTransformSpace, [this, &form, wrap_along, wrap_across] {
    const auto v = refresh_.value(core::kEffectorTransformSpace);
    const bool layout = !v || (std::holds_alternative<std::string>(*v) && std::get<std::string>(*v) == "distribution");
    form.setRowVisible(wrap_along, layout); form.setRowVisible(wrap_across, layout);
  });
  add_check(form, QStringLiteral("Enable Position"), core::kEffectorPositionEnabled);
  // Z axes move clones only inside a 3D Layer; flat artwork ignores them.
  auto* position = add_number_axes(form, QStringLiteral("Position Offset"), core::kEffectorPositionX,
      core::kEffectorPositionY, core::kEffectorPositionZ);
  position->setToolTip(QStringLiteral("Distribution: X is Along (degrees for Rings, distance for Path/Grid); Y is Across (radial/normal distance). Spatial Fields sample positions after earlier Effectors."));
  conditional(position, core::kEffectorPositionEnabled);
  refresh_.bind(core::kEffectorTransformSpace, [this, &form, position] {
    const auto v = refresh_.value(core::kEffectorTransformSpace);
    const bool layout = v && std::holds_alternative<std::string>(*v) && std::get<std::string>(*v) == "distribution";
    if (auto* label = qobject_cast<QLabel*>(form.labelForField(position))) label->setText(layout ? QStringLiteral("Along / Across") : QStringLiteral("Position Offset"));
  });
  add_check(form, QStringLiteral("Enable Rotation"), core::kEffectorRotationEnabled);
  conditional(add_number_axes(form, QStringLiteral("Rotation Offset"), core::kEffectorRotationX,
      core::kEffectorRotationY, core::kEffectorRotation, 1.0, QStringLiteral("°")),
      core::kEffectorRotationEnabled);
  add_check(form, QStringLiteral("Enable Scale"), core::kEffectorScaleEnabled);
  conditional(add_check(form, QStringLiteral("Uniform Scale"),
      core::kEffectorUniformScale), core::kEffectorScaleEnabled);
  auto* scale = add_number_axes(form, QStringLiteral("Scale Offset"),
      core::kEffectorScaleX, core::kEffectorScaleY, core::kEffectorScaleZ, 100.0, QStringLiteral("%"));
  conditional(scale, core::kEffectorScaleEnabled);
  // Uniform Scale drives Y and Z from X, so only X stays editable.
  auto* y = scale->findChild<QWidget*>(QStringLiteral("EffectorFieldScrub_") + QString::fromUtf8(core::kEffectorScaleY));
  auto* z = scale->findChild<QWidget*>(QStringLiteral("EffectorFieldScrub_") + QString::fromUtf8(core::kEffectorScaleZ));
  refresh_.bind(core::kEffectorUniformScale, [this, y, z] {
    const auto uniform = refresh_.value(core::kEffectorUniformScale);
    const bool separate = !uniform || !std::holds_alternative<bool>(*uniform) || !std::get<bool>(*uniform);
    y->setVisible(separate);
    z->setVisible(separate);
  });
}

bool EffectorFieldPropertyControls::sound_uses_audio() {
  const auto signal = refresh_.layout_value("effector.sound.signal");
  return !signal || std::get<std::string>(*signal) != "rhythm";
}

bool EffectorFieldPropertyControls::sound_uses_rhythm() {
  const auto signal = refresh_.layout_value("effector.sound.signal");
  return !signal || std::get<std::string>(*signal) != "audio";
}

QWidget* EffectorFieldPropertyControls::make_sound_curve_presets() {
  auto* row = new QWidget; auto* layout = new QHBoxLayout(row); layout->setContentsMargins(0, 0, 0, 0);
  auto* axes = new QLabel(QStringLiteral("Time → · Influence ↑")); layout->addWidget(axes, 1);
  auto* presets = new QComboBox(row); presets->setObjectName(QStringLiteral("SoundMotionPreset"));
  presets->setAccessibleName(QStringLiteral("Motion Curve Preset"));
  presets->addItems({QStringLiteral("Apply Preset…"), QStringLiteral("Smooth Bounce"), QStringLiteral("Quick Bounce"), QStringLiteral("Falling Ramp")});
  presets->setToolTip(QStringLiteral("Apply editable curve points. The preset is a starting shape, not a motion mode. Right-click the curve to reset to Smooth Bounce."));
  layout->addWidget(presets);
  connect(presets, &QComboBox::activated, presets, [this, presets](int choice) {
    presets->setCurrentIndex(0);
    if (choice <= 0) return;
    ui::run_field_menu_command(presets, presets, [this, choice] {
      auto* curve = sound_curves_ ? dynamic_cast<SplineProfileEditor*>(sound_curves_->findChild<QWidget*>("SplineProfileCurve_sound-envelope")) : nullptr;
      if (!curve || !curve->isEnabled()) return;
      auto points = core::default_sound_envelope();
      if (choice == 2) {
        points[1].position = .2;
        points[0].out_handle.x = .2 / 3; points[1].in_handle.x = -.2 / 3;
        points[1].out_handle.x = .8 / 3; points[2].in_handle.x = -.8 / 3;
      } else if (choice == 3) {
        for (auto& point : points) {
          point.value = 1 - point.position;
          point.in_handle.y = -point.in_handle.x; point.out_handle.y = -point.out_handle.x;
        }
      }
      curve->editValue(std::move(points));
    });
  });
  return row;
}

void EffectorFieldPropertyControls::build_sound_band(QFormLayout& form, const std::string& prefix) {
  add_check(form, QStringLiteral("Band Enabled"), prefix + "enabled");
  add_check(form, QStringLiteral("Solo Band"), prefix + "solo");
  if (mode_ == Mode::effector) add_combo(form, QStringLiteral("Band Output"), prefix + "output",
      {{"all","All Outputs"},{"position","Position"},{"rotation","Rotation"},{"scale","Scale"},
       {"color","Color (HSL)"},{"opacity","Opacity"},{"value","Value"},{"source","Source Offset"}});
  add_combo(form, QStringLiteral("Audio Response"), prefix + "response",
      {{"rms","RMS"},{"peak","Spectral Peak"},{"transient","Transient (Spectral Flux)"},{"pitch","Dominant Pitch"},
       {"pitch_class","Pitch-Class Energy"},{"brightness","Spectral Brightness"},{"tonality","Tonal Balance"},{"noise","Noisy Balance"}});
  add_combo(form, QStringLiteral("Pitch Class"), prefix + "pitch_class",
      {{"c","C"},{"cs","C♯"},{"d","D"},{"ds","D♯"},{"e","E"},{"f","F"},{"fs","F♯"},{"g","G"},{"gs","G♯"},{"a","A"},{"as","A♯"},{"b","B"}});
  add_check(form, QStringLiteral("Normalize Energy"), prefix + "normalize");
  add_check(form, QStringLiteral("Invert Response"), prefix + "invert");
  add_combo(form, QStringLiteral("Stereo Channel"), prefix + "channel",
      {{"combined","Combined"},{"left","Left"},{"right","Right"},{"difference","Difference (L − R) / 2"}});
  // Low/High, Gain/Floor, Attack/Release and the output range share rows.
  const auto& numbers = core::kSoundBandNumbers;
  const auto row = [&](std::size_t index) -> NumberRow {
    const auto& property = numbers[index];
    const bool frequency = property.suffix == "low" || property.suffix == "high";
    return {QString::fromUtf8(property.label), {}, 1.0, frequency ? QStringLiteral(" Hz") : QString{}};
  };
  std::vector<std::string> ids;
  for (const auto& property : numbers) ids.push_back(prefix + std::string(property.suffix));
  for (std::size_t i = 0; i < numbers.size(); ++i) {
    if (numbers[i].suffix == "overlap") continue;
    auto first = row(i); first.id = ids[i];
    const auto suffix = numbers[i].suffix;
    if ((suffix == "low" || suffix == "gain" || suffix == "attack" || suffix == "output_low") && i + 1 < numbers.size()) {
      auto second = row(i + 1); second.id = ids[i + 1];
      add_numbers(form, first, second); ++i; continue;
    }
    add_number(form, first.label, first.id, first.scale, first.suffix);
  }
  if (mode_ == Mode::effector) {
    add_combo(form, QStringLiteral("Frequency Distribution"), prefix + "distribution",
        {{"uniform","Same Band for All"},{"linear","Linear across Members"},{"logarithmic","Logarithmic across Members"}});
    add_number(form, QStringLiteral("Overlap"), prefix + "overlap");
  }
}

void EffectorFieldPropertyControls::build_sound(QFormLayout& form) {
  const auto signal = value("effector.sound.signal");
  const auto combination = signal && std::holds_alternative<std::string>(*signal) &&
      std::get<std::string>(*signal) != "rhythm" && std::get<std::string>(*signal) != "audio"
      ? std::get<std::string>(*signal) : std::string{"multiply"};
  add_combo(form, QStringLiteral("Signal"), "effector.sound.signal",
      {{"audio","Audio"},{"rhythm","Rhythm"},{combination.c_str(),"Audio-reactive Rhythm"}})->setToolTip(
          QStringLiteral("Audio follows the recording. Rhythm repeats the motion curve. Audio-reactive Rhythm uses audio to control the strength of that motion; change the combination under Advanced."));
  if (sound_uses_audio()) {
    if (audio_controls_) {
      form.addRow(audio_controls_); audio_controls_->show();
      form.addRow(audio_controls_->preview_controls()); audio_controls_->preview_controls()->show();
    }
    add_numbers(form, {QStringLiteral("Source In"), "effector.sound.audio.trim_start", 1.0, QStringLiteral(" s")},
                {QStringLiteral("Source Out"), "effector.sound.audio.trim_end", 1.0, QStringLiteral(" s")});
    add_number(form, QStringLiteral("Audio Offset"), "effector.sound.audio.offset", 1.0, QStringLiteral(" s"));
    add_check(form, QStringLiteral("Loop Audio"), "effector.sound.audio.loop");
    auto* bands = new QWidget(form.parentWidget()); auto* layout = new QVBoxLayout(bands);
    layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(4);
    for (std::size_t i = 0; i < core::kSoundBandPrefixes.size(); ++i) {
      const auto title = QStringLiteral("Band %1").arg(i + 1);
      const std::string prefix{core::kSoundBandPrefixes[i]};
      const auto enabled = value(prefix + "enabled");
      expanded_sections_.try_emplace(title.toStdString(), !enabled || std::get<bool>(*enabled));
      add_section(*layout, title, [&](QFormLayout& band) { build_sound_band(band, prefix); }, true);
    }
    form.addRow(bands);
  }
  if (sound_uses_rhythm()) {
    if (choice_or_mixed("effector.sound.timing", "bpm")) add_number(form, QStringLiteral("Tempo"), "effector.sound.bpm", 1.0, QStringLiteral(" BPM"));
    else form.addRow(new QLabel(QStringLiteral("Tempo follows Beat Map · edit under Advanced")));
    if (sound_uses_events()) {
      auto* repeat = new QWidget; auto* row = new QHBoxLayout(repeat); row->setContentsMargins(0, 0, 0, 0);
      row->addWidget(make_number(QStringLiteral("Repeat Every"), "effector.sound.every", 1.0, {}, repeat), 1);
      auto* units = new QWidget(repeat); auto* unit_form = new QFormLayout(units); unit_form->setContentsMargins(0, 0, 0, 0);
      auto* unit = add_combo(*unit_form, {}, "effector.sound.unit", {{"beats","Beats"},{"bars","Bars"}});
      unit->setAccessibleName(QStringLiteral("Repeat Unit")); row->addWidget(units); form.addRow(repeat);
      repeat->setToolTip(QStringLiteral("Time between starts of the motion curve."));
      if (choice_or_mixed("effector.sound.mode", "spike")) {
        auto* duration = make_number(QStringLiteral("Duration"), "effector.sound.duration", 1.0, QStringLiteral(" beats"), form.parentWidget());
        duration->setToolTip(QStringLiteral("Time to play the whole F-curve. A shorter duration leaves a rest before the next repeat. Overlapping curves use Advanced → Patterns → Retrigger."));
        form.addRow(duration);
      } else form.addRow(new QLabel(QStringLiteral("Duration fills the repeat interval")));
    } else form.addRow(new QLabel(QStringLiteral("Curve spans Song Structure · edit under Advanced")));
    if (mode_ == Mode::effector) {
      add_combo(form, QStringLiteral("Item Timing"), "effector.sound.item_timing",
          {{"together","Together"},{"wave","Wave"},{"random","Random"}})->setToolTip(QStringLiteral(
              "Together: all items in sync. Wave: delay each item by Stagger. Random: stable per-item delays within one repeat, controlled by Timing Seed."));
      if (choice_or_mixed("effector.sound.item_timing", "wave")) {
        auto* stagger = make_number(QStringLiteral("Stagger"), "effector.sound.member_delay", 1.0, QStringLiteral(" beats"), form.parentWidget());
        stagger->setToolTip(QStringLiteral("Delay between consecutive items. Negative values reverse the wave.")); form.addRow(stagger);
      }
      if (choice_or_mixed("effector.sound.item_timing", "random")) add_number(form, QStringLiteral("Timing Seed"), "effector.sound.item_seed");
    }
  }
}

bool EffectorFieldPropertyControls::sound_uses_events() {
  return choice_or_mixed("effector.sound.scope", "events") || choice_or_mixed("effector.sound.scope", "phrase_pattern") ||
      choice_or_mixed("effector.sound.scope", "section_pattern");
}

void EffectorFieldPropertyControls::build_sound_advanced(QFormLayout& form) {
  if (sound_uses_audio() && sound_uses_rhythm()) {
    auto* combination = add_combo(form, QStringLiteral("Combination"), "effector.sound.signal",
        {{"rhythm","Rhythm Only"},{"audio","Audio Only"},{"multiply","Audio Controls Strength"},{"add","Add"},
         {"minimum","Minimum"},{"maximum","Maximum"},{"threshold_gate","Audio Gates Rhythm"},{"event_gate","Rhythm Gates Audio"}});
    combination->setObjectName(QStringLiteral("SoundAdvancedCombination"));
    if (choice_or_mixed("effector.sound.signal", "threshold_gate") || choice_or_mixed("effector.sound.signal", "event_gate"))
      add_number(form, QStringLiteral("Gate Level"), "effector.sound.audio.gate");
  }
  if (!sound_uses_rhythm()) return;
  add_combo(form, QStringLiteral("Tempo Source"), "effector.sound.timing", {{"bpm","Manual BPM"},{"map","Beat Map"}});
  if (choice_or_mixed("effector.sound.scope", "phrase") || choice_or_mixed("effector.sound.scope", "phrase_pattern") ||
      (sound_uses_events() && choice_or_mixed("effector.sound.unit", "bars")))
    add_number(form, QStringLiteral("Beats per Bar"), "effector.sound.beats_per_bar");
  add_number(form, QStringLiteral("Start Offset"), "effector.sound.offset", 1.0, QStringLiteral(" beats"));
  if (sound_uses_events()) add_combo(form, QStringLiteral("Duration Mode"), "effector.sound.mode",
      {{"spike","Set Duration"},{"cycle","Fill Repeat Interval"}});
  auto* sections = new QWidget; auto* layout = new QVBoxLayout(sections); layout->setContentsMargins(0, 0, 0, 0);
  if (sound_uses_events()) add_section(*layout, QStringLiteral("Patterns"), [&](QFormLayout& sub) { build_sound_pattern(sub); }, true);
  add_section(*layout, QStringLiteral("Song Structure"), [&](QFormLayout& sub) { build_sound_structure(sub); }, true);
  if (audio_controls_) add_section(*layout, QStringLiteral("Beat Alignment"), [&](QFormLayout& sub) {
    sub.addRow(audio_controls_->beat_controls()); audio_controls_->beat_controls()->show();
  }, true);
  form.addRow(sections);
}

void EffectorFieldPropertyControls::build_sound_structure(QFormLayout& form) {
  add_combo(form, QStringLiteral("Apply Curve To"), "effector.sound.scope",
      {{"events","Each Repeat"},{"phrase","Whole Phrase"},{"phrase_pattern","Phrase and Repeats"},
       {"sections","Song Sections"},{"section_pattern","Sections and Repeats"}})->setToolTip(QStringLiteral(
           "Choose the time span of the F-curve. Each Repeat uses Duration; Whole Phrase spans Phrase Length; Song Sections span authored beat ranges. Combined choices multiply both envelopes."));
  if (choice_or_mixed("effector.sound.scope", "phrase") || choice_or_mixed("effector.sound.scope", "phrase_pattern"))
    add_number(form, QStringLiteral("Phrase Length"), "effector.sound.phrase_bars", 1.0, QStringLiteral(" bars"));
  if (choice_or_mixed("effector.sound.scope", "sections") || choice_or_mixed("effector.sound.scope", "section_pattern")) {
    auto* sections = new QWidget(form.parentWidget()); auto* layout = new QVBoxLayout(sections);
    layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(4);
    for (std::size_t i = 0; i < core::kSoundSectionPrefixes.size(); ++i) {
      const auto title = QStringLiteral("Section %1").arg(i + 1);
      const std::string prefix{core::kSoundSectionPrefixes[i]};
      const auto enabled = value(prefix + "enabled");
      expanded_sections_.try_emplace(title.toStdString(), !enabled || std::get<bool>(*enabled));
      add_section(*layout, title, [&](QFormLayout& section) {
        add_check(section, QStringLiteral("Section Enabled"), prefix + "enabled");
        add_combo(section, QStringLiteral("Label"), prefix + "label",
            {{"intro","Intro"},{"verse","Verse"},{"chorus","Chorus"},{"breakdown","Breakdown"},{"drop","Drop"},{"outro","Outro"}});
        for (const auto& p : core::kSoundSectionNumbers) add_number(section, QString::fromUtf8(p.label), prefix + std::string(p.suffix));
      }, true);
    }
    sections->setToolTip(QStringLiteral("Sections use beats after Start Offset and Item Timing. Later enabled slots win overlaps. An empty or reversed section is silent."));
    form.addRow(sections);
  }
}

void EffectorFieldPropertyControls::build_sound_pattern(QFormLayout& form) {
  add_combo(form, QStringLiteral("Pattern"), "effector.sound.pattern.mode",
      {{"regular","Every Step"},{"steps","Step Pattern"},{"euclidean","Euclidean"}});
  add_number(form, QStringLiteral("Swing"), "effector.sound.pattern.swing");
  if (!choice_or_mixed("effector.sound.pattern.mode", "regular") || !value("effector.sound.pattern.mode")) {
    add_number(form, QStringLiteral("Steps"), "effector.sound.pattern.steps");
    if (choice_or_mixed("effector.sound.pattern.mode", "euclidean")) add_number(form, QStringLiteral("Pulses"), "effector.sound.pattern.pulses");
    add_number(form, QStringLiteral("Pattern Rotation"), "effector.sound.pattern.rotation");
    auto* steps = new QWidget(form.parentWidget()); auto* grid = new QGridLayout(steps);
    grid->setContentsMargins(0, 0, 0, 0); grid->setSpacing(4);
    for (std::size_t i = 0; i < core::kSoundAccentProperties.size(); ++i)
      grid->addWidget(make_number(QStringLiteral("Step %1").arg(i + 1), core::kSoundAccentProperties[i], 1.0, {}, steps), i / 2, i % 2);
    steps->setToolTip(QStringLiteral("Each Every interval advances one step. Accent 0 is a rest; 1 is full strength. Steps beyond the pattern length are retained for later editing."));
    form.addRow(steps);
  }
  if (choice_or_mixed("effector.sound.mode", "spike")) {
    add_combo(form, QStringLiteral("Retrigger"), "effector.sound.pattern.retrigger",
        {{"restart","Restart"},{"add","Add (64 Voices)"},{"ignore","Ignore While Playing"}});
  }
  add_combo(form, QStringLiteral("Beat Strength Variation"), "effector.sound.pattern.random",
      {{"off","Off"},{"hold","Hold"},{"blend","Blend"}});
  if (!choice_or_mixed("effector.sound.pattern.random", "off") || !value("effector.sound.pattern.random")) {
    add_number(form, QStringLiteral("Random Amount"), "effector.sound.pattern.random_amount");
    add_number(form, QStringLiteral("Rhythm Seed"), "effector.sound.pattern.seed");
  }
}

void EffectorFieldPropertyControls::add_text_property(QFormLayout& form, const core::TextEffectorProperty& spec) {
  const auto label = QString::fromStdString(spec.label);
  if (spec.typography == core::kTextFontFamily) {
    auto* button = new TypographyFamilyButton(false, form.parentWidget());
    button->setObjectName(QString::fromStdString(spec.id)); button->setAccessibleName(label);
    auto* popup = new FontFamilyPopup(button);
    const auto stream = [this, id = spec.id](const QString& family) {
      if (!numeric_edit_.begin("Text Effector Font") ||
          !numeric_edit_.check(editor_.properties.stream_properties({{id, family.toStdString()}}))) return false;
      preview_(); return true;
    };
    popup->preview = [stream](const QString& family) { (void)stream(family); };
    popup->cancel = [this] { cancel_number(); };
    popup->commit = [this, stream](const QString& family) { if (!stream(family)) return false; commit_number(); return true; };
    connect(button, &QToolButton::clicked, button, [this, button, popup] {
      QStringList families = QFontDatabase::families(); QSet<QString> used;
      for (const auto& text : editor_.session.document().texts()) used.insert(QString::fromStdString(text.font.family));
      popup->open(*button, std::move(families), std::move(used), button->text());
    });
    refresh_.bind(spec.id, [this, button, id = spec.id] {
      const auto v = value(id); const auto* text = v ? std::get_if<std::string>(&*v) : nullptr;
      button->setText(text ? QString::fromStdString(*text) : QStringLiteral("—")); button->setProperty("vectoMixed", !text);
    });
    bind_choice_reset(button, spec.id);
    form.addRow(property_label(label, button, spec.id, form.parentWidget()), button); return;
  }
  if (spec.typography == core::kTextFontStyle) {
    auto* combo = new TypographyComboBox({}, form.parentWidget());
    combo->setObjectName(QString::fromStdString(spec.id)); combo->setAccessibleName(label);
    refresh_.bind_sampled([this, combo, id = spec.id] {
      const QSignalBlocker block(combo);
      const auto family = value("effector.text.output.text.font.family"), current = value(id);
      const auto* name = family ? std::get_if<std::string>(&*family) : nullptr;
      const auto* style = current ? std::get_if<std::string>(&*current) : nullptr;
      const auto family_name = name ? QString::fromStdString(*name) : QStringLiteral("Noto Sans");
      if (combo->property("textEffectorFamily").toString() == family_name &&
          (style ? combo->currentData().toString() == QString::fromStdString(*style) : combo->currentIndex() == -1)) return;
      combo->setProperty("textEffectorFamily", family_name);
      combo->clear(); auto styles = QFontDatabase::styles(family_name);
      if (style && !styles.contains(QString::fromStdString(*style))) styles.append(QString::fromStdString(*style));
      for (const auto& s : styles) combo->addItem(s, s);
      combo->setCurrentIndex(style ? combo->findData(QString::fromStdString(*style)) : -1); combo->setProperty("vectoMixed", !style);
    });
    connect(combo, &QComboBox::activated, combo, [this, combo, id = spec.id] { apply(id, combo->currentData().toString().toStdString()); });
    bind_choice_reset(combo, spec.id);
    form.addRow(property_label(label, combo, spec.id, form.parentWidget()), combo); return;
  }
  if (const auto* color = std::get_if<core::Color>(&spec.initial)) {
    auto* control = new CompactAppearanceColorControl(QString::fromStdString(spec.id), false,
        {[this] { return !editor_.session.transaction_active() && numeric_edit_.begin("Text Effector Color"); },
         [this, id = spec.id](core::Color next) {
           if (numeric_edit_.check(editor_.properties.stream_properties({{id, next}}))) preview_(); },
         [this] { commit_number(); }, [this] { cancel_number(); }, {}}, form.parentWidget());
    control->configureExposure(editor_, [this, id = spec.id] {
      std::vector<core::AnimationPropertyAddress> addresses;
      for (const auto& owner : editor_.properties.animation_property_targets(id))
        if (core::animatable_property_type(editor_.session.document(), owner, id) == core::AnimationValueType::color)
          addresses.push_back({owner, id});
      return addresses;
    }, preview_, failed_);
    control->setDefaultValue(*color);
    refresh_.bind(spec.id, [this, control, id = spec.id] {
      const auto v = value(id); const auto* color = v ? std::get_if<core::Color>(&*v) : nullptr;
      if (color) control->setColor(*color); control->setMixedColor(!color);
    });
    form.addRow(property_label(label, control, spec.id, form.parentWidget()), control); return;
  }
  if (std::holds_alternative<double>(spec.initial)) { add_number(form, label, spec.id); return; }
  if (std::holds_alternative<bool>(spec.initial)) { add_check(form, label, spec.id); return; }
  if (!spec.choices.empty()) {
    std::vector<std::pair<const char*, const char*>> choices;
    for (const auto& choice : spec.choices) choices.emplace_back(choice.c_str(), choice.c_str());
    add_combo(form, label, spec.id, choices); return;
  }
  auto* field = new QLineEdit(form.parentWidget());
  field->setObjectName(QString::fromStdString(spec.id)); field->setAccessibleName(label);
  refresh_.bind(spec.id, [this, field, id = spec.id] {
    const QSignalBlocker block(field);
    const auto v = value(id);
    const auto* text = v ? std::get_if<std::string>(&*v) : nullptr;
    field->setText(text ? QString::fromStdString(*text) : QString{});
    field->setPlaceholderText(text ? QString{} : QStringLiteral("—"));
    field->setProperty("vectoMixed", !text);
  });
  connect(field, &QLineEdit::editingFinished, field, [this, field, id = spec.id] {
    if (field->isModified()) { field->setModified(false); apply(id, field->text().toStdString()); }
  });
  bind_choice_reset(field, spec.id);
  form.addRow(property_label(label, field, spec.id, form.parentWidget()), field);
}

void EffectorFieldPropertyControls::add_text_panels(QVBoxLayout& outer, const core::Uuid& owner) {
  const auto* e = editor_.session.document().find_effector(owner);
  if (!e || e->kind != core::EffectorKind::text) return;
  add_section(outer, QStringLiteral("Selections"), [&](QFormLayout& form) {
    add_text_effector_selection_controls(form, editor_, committed_, failed_, &refresh_);
  });
  add_section(outer, QStringLiteral("Properties"), [&](QFormLayout& form) {
    auto* add = new QComboBox(form.parentWidget());
    add->setObjectName(QStringLiteral("TextEffectorAddProperty")); add->setAccessibleName(QStringLiteral("Add Text Output Property"));
    add->addItem(QStringLiteral("+ Add Property"), QString{});
    for (const auto& spec : core::text_effector_properties()) if (!spec.typography.empty()) {
      bool present = false;
      for (const auto& id : editor_.session.inspected_selection().ordered)
        if (const auto* selected = editor_.session.document().find_effector(id)) {
          present |= selected->text_outputs.contains(spec.id);
          present |= std::ranges::any_of(editor_.session.document().container_animation_tracks(), [&](const auto& track) {
            const auto component = core::parse_color_component_property(track.property);
            return track.owner == id && (track.property == spec.id || (component && component->color_property == spec.id));
          });
        }
      if (!present) add->addItem(QString::fromStdString(spec.label), QString::fromStdString(spec.id));
      else {
        add_check(form, QString::fromStdString(spec.label + " Enabled"), "effector.text.enable." + spec.typography);
        add_text_property(form, spec);
      }
    }
    connect(add, &QComboBox::activated, add, [this, add] {
      const auto* spec = core::text_effector_property(add->currentData().toString().toStdString());
      if (!spec) return;
      const auto v = std::visit([](const auto& value) -> core::PropertyValue { return value; }, spec->initial);
      const auto result = editor_.properties.set_properties({{spec->id, v}, {"effector.text.enable." + spec->typography, true}});
      if (!result.ok) failed_(QString::fromStdString(result.message)); else committed_();
    });
    form.addRow(add);
  });
  for (const auto section : {"Character Content", "Reveal", "Caret", "Layout"})
    add_section(outer, QString::fromUtf8(section), [&](QFormLayout& form) {
      for (const auto& spec : core::text_effector_properties())
        if (spec.section == section) add_text_property(form, spec);
    }, true);
}

auto EffectorFieldPropertyControls::time_number_spec(std::string_view id, double scale) const -> std::optional<NumberSpec> {
  const core::TimeFieldSettings initial;
#define VECTO_TIME_NUMBER(P, M, LABEL, LOW, HIGH, STEP) \
  if (id == P) return NumberSpec{LOW * scale, HIGH * scale, initial.M * scale, STEP * scale, 6, false};
#define VECTO_TIME_INTEGER(P, M, LABEL, LOW, HIGH) \
  if (id == P) return NumberSpec{double(LOW), double(HIGH), double(initial.M), 1.0, 0, true};
#define VECTO_TIME_BOOL(P, M, LABEL)
#define VECTO_TIME_CHOICE(P, M, LABEL, TYPE)
#include "vecto/core/time_field_properties.inc"
#undef VECTO_TIME_NUMBER
#undef VECTO_TIME_INTEGER
#undef VECTO_TIME_BOOL
#undef VECTO_TIME_CHOICE
  return std::nullopt;
}

void EffectorFieldPropertyControls::build_time_field(QFormLayout& form, const core::Uuid& owner) {
  form.addRow(new AttributeGroupTitle(QStringLiteral("Timing"), form.parentWidget()));
  add_combo(form, QStringLiteral("Mode"), "field.time.mode", {
      {"once", "Once"}, {"repeat", "Repeat"}, {"ping_pong", "Ping-Pong"},
      {"oscillate", "Oscillate"}, {"pulse", "Pulse"}, {"random_hold", "Random Hold"}});
  const auto* board = editor_.session.document().owning_artboard(owner);
  const double scale = time_frames_ ? (board ? board->timeline.fps : editor_.session.document().timeline().fps) : 1.0;
  const auto suffix = time_frames_ ? QStringLiteral(" f") : QStringLiteral(" s");
  time_pair(form, [&](auto& left, auto& right) {
    auto* units = new QComboBox(left.parentWidget());
    units->setObjectName(QStringLiteral("TimeFieldDisplayUnits"));
    units->setAccessibleName(QStringLiteral("Time Display Units"));
    units->addItems({QStringLiteral("Seconds"), QStringLiteral("Frames")});
    units->setCurrentIndex(time_frames_ ? 1 : 0);
    connect(units, &QComboBox::activated, units, [this](int index) {
      commit_number(); time_frames_ = index == 1; refresh();
    });
    left.addRow(QStringLiteral("Units"), units);
    add_number(right, QStringLiteral("Period"), "field.time.period", scale, suffix);
  });
  time_pair(form, [&](auto& left, auto& right) {
    add_number(left, QStringLiteral("Start"), "field.time.start", scale, suffix);
    add_number(right, QStringLiteral("Phase"), "field.time.phase", 100, QStringLiteral("%"))->setToolTip(
        QStringLiteral("100% is a full cycle. Positive phase advances; negative phase delays. Assign a Field with the Shapes button or drop it here; edit its range in Fields."));
  });
  add_check(form, QStringLiteral("Reverse"), "field.time.reverse");
  if (!choice_or_mixed("field.time.mode", "once") || !value("field.time.mode"))
    add_number(form, QStringLiteral("Cycles"), "field.time.repeats")->setToolTip(QStringLiteral("0 repeats indefinitely. A positive count stops after that many complete cycles."));
  const std::vector<std::pair<const char*, const char*>> boundaries{
      {"zero", "Zero"}, {"first", "Hold First"}, {"last", "Hold Last"}};
  if (!value("field.time.mode") || (!choice_or_mixed("field.time.mode", "ping_pong") &&
      !choice_or_mixed("field.time.mode", "oscillate"))) time_pair(form, [&](auto& left, auto& right) {
    add_combo(left, QStringLiteral("Before"), "field.time.before", boundaries)->setToolTip(
        QStringLiteral("Output before a delayed start, including per-element stagger. Hold First/Last uses the waveform's initial/final value."));
    auto* after = add_combo(right, QStringLiteral("After"), "field.time.after", boundaries);
    refresh_.bind_sampled([this, after] {
      bool finite = false;
      for (const auto& id : editor_.session.inspected_selection().ordered) if (const auto* field = editor_.session.displayed_document().find_field(id)) {
        if (field->kind != core::FieldKind::time) continue;
        finite |= field->time.mode == core::TimeFieldMode::once || field->time.repeats > 0;
        finite |= !core::field_layers_for_target(field->fields, "field.time.repeats").empty();
      }
      after->setEnabled(finite);
      after->setToolTip(finite ? QStringLiteral("Output after the final cycle: hold its final value or return to zero.")
          : QStringLiteral("Unlimited cycles never finish. Set Cycles above 0 to choose an end behavior."));
    });
  });
  if (choice_or_mixed("field.time.mode", "pulse")) {
    add_number(form, QStringLiteral("Pulse On-Time"), "field.time.duty", 100, QStringLiteral("%"))->setToolTip(
        QStringLiteral("Duration of each pulse as a percentage of Period. 0% stays off; 100% stays on. With hard edges, use a partial-cycle Value range when driving a cyclic offset."));
  }
  if (choice_or_mixed("field.time.mode", "pulse") || choice_or_mixed("field.time.mode", "random_hold")) {
    const bool pulse = value("field.time.mode") && choice_or_mixed("field.time.mode", "pulse");
    const auto label = !value("field.time.mode") ? QStringLiteral("Transition") :
        pulse ? QStringLiteral("Pulse Transition") : QStringLiteral("Random Transition");
    add_number(form, label, "field.time.smoothing", 100, QStringLiteral("%"))->setToolTip(pulse
        ? QStringLiteral("0%: hard jumps. 100%: smooth rise and fall across the whole on-time. Intermediate values keep a flat top. On-Time of 0% or 100% stays constant.")
        : QStringLiteral("Pulse: fraction of on-time spent fading in and out. Random Hold: fraction of each cycle spent smoothly transitioning to the next value. 0% keeps hard jumps."));
  }
  if (choice_or_mixed("field.time.mode", "ping_pong")) time_pair(form, [&](auto& left, auto& right) {
    add_number(left, QStringLiteral("Hold 0%"), "field.time.hold_low", scale, suffix);
    add_number(right, QStringLiteral("Hold 100%"), "field.time.hold_high", scale, suffix)->setToolTip(
        QStringLiteral("Holds fit inside Period; oversized holds are proportionally limited during evaluation."));
  });
  add_number(form, QStringLiteral("Output Steps"), "field.time.levels")->setToolTip(
      QStringLiteral("0 or 1: smooth output. 2: only 0% and 100%. 3: only 0%, 50% and 100%. Higher counts add intermediate steps."));
  form.addRow(new AttributeGroupTitle(QStringLiteral("Staggering"), form.parentWidget()));
  time_pair(form, [&](auto& left, auto& right) {
    add_combo(left, QStringLiteral("Stagger"), "field.time.stagger_mode",
        {{"per_element", "Per Element"}, {"total_spread", "Total Spread"}});
    add_number(right, QStringLiteral("Delay"), "field.time.stagger", scale, suffix)->setToolTip(
        QStringLiteral("Uses the receiving modifier's ordered element population. A singleton has no stagger."));
  });
  add_combo(form, QStringLiteral("Order"), "field.time.order",
      {{"forward", "Forward"}, {"reverse", "Reverse"}, {"center_out", "Center Out"}, {"random", "Random"}});
  add_number(form, QStringLiteral("Seed"), "field.time.seed");
  add_number(form, QStringLiteral("Random Phase"), "field.time.random_phase", 100, QStringLiteral("%"));
}

}  // namespace vecto::ui::windows
