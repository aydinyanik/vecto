void AdvancedEffectControls::setup_unmultiply(QVBoxLayout* root) {
  unmultiply_ = new QWidget(this);
  unmultiply_->setObjectName(QStringLiteral("UnmultiplyEffectControls"));
  auto* layout = new QVBoxLayout(unmultiply_);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(5);
  unmultiply_color_ = new CompactAppearanceColorControl(QStringLiteral("Remove Color"), false,
      {[this] { return begin_gesture(); },
       [this](core::Color value) { stream({.unmultiply_color = value}); refresh_unmultiply(); },
       [this] { commit_gesture(); }, [this] { cancel_gesture(); }, {}, {}},
      unmultiply_, core::EffectEntry{}.unmultiply_color, true);
  unmultiply_color_->setObjectName(QStringLiteral("unmultiply_color"));
  unmultiply_color_->setStableSamplingSource(true);
  unmultiply_color_->setToolTip(QStringLiteral(
      "Remove this background RGB and recover transparency in linear light. "
      "Click to pick a color; drag the swatch to sample the screen with a live preview from a stable source. "
      "Matching colors are removed throughout the input. Color alpha is ignored; FX Opacity controls strength."));
  unmultiply_color_->configureAnimation(editor_, [this] {
    std::vector<core::AnimationPropertyAddress> result;
    if (effect_ && effect_->type == core::EffectType::unmultiply)
      for (const auto& target : selected_(effect_->type))
        result.push_back({target.definition, core::effect_animation_property(target.effect, "unmultiply_color")});
    return result;
  }, [this] { refresh_after_edit(); }, failed_);
  unmultiply_color_->setSamplePreview([this](core::Color value) {
    if (!begin_gesture()) return;
    for (const auto& target : gesture_effects_) {
      const auto* entries = editor_.session.displayed_document().effects.effect_entries(target.definition, target.effect);
      if (!entries) continue;
      const auto found = std::ranges::find(*entries, target.effect, &core::EffectEntry::id);
      if (found == entries->end()) continue;
      value.alpha = found->unmultiply_color.alpha;
      if (!effect_edit_.check(editor_.effects.set_effect_properties({target}, {.unmultiply_color = value}))) return;
    }
    update_local({}); refresh_unmultiply(); previewed_();
  });
  layout->addWidget(unmultiply_color_);
  auto* shortcuts = new QHBoxLayout;
  shortcuts->setSpacing(5);
  const auto add = [this, shortcuts](const char* label, core::Color value) {
    auto* button = new QPushButton(QString::fromLatin1(label), unmultiply_);
    button->setObjectName(QStringLiteral("Unmultiply") + QString::fromLatin1(label));
    button->setAccessibleName(QStringLiteral("Remove ") + QString::fromLatin1(label));
    connect(button, &QPushButton::clicked, this, [this, value] { unmultiply_color_->editValue(value); });
    shortcuts->addWidget(button);
  };
  add("Black", {0, 0, 0, 255});
  add("White", {255, 255, 255, 255});
  add("Magenta", {255, 0, 255, 255});
  shortcuts->addStretch(1);
  layout->addLayout(shortcuts);
  root->addWidget(unmultiply_);
}

void AdvancedEffectControls::refresh_unmultiply() {
  const bool active = effect_ && effect_->type == core::EffectType::unmultiply;
  unmultiply_->setVisible(active);
  if (!active) return;
  const auto value = effect_->unmultiply_color;
  unmultiply_color_->setColor(value);
  const auto entries = selected_intents();
  unmultiply_color_->setMixedColor(std::ranges::any_of(entries,
      [&](const auto* entry) { return entry->unmultiply_color != value; }));
}
