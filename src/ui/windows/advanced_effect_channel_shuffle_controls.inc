// Retained production controls; shared gestures, field menus and animation.
QWidget* channel_shuffle_{};
std::vector<EffectNumber> channel_shuffle_numbers_;
std::vector<std::function<void()>> channel_shuffle_enum_refresh_;

template<class T, std::size_t N>
QWidget* channel_shuffle_enum(const char* name, const char* label,
    T core::ChannelShuffleSettings::* member, std::optional<T> core::ChannelShufflePatch::* patch,
    const std::array<std::string_view, N>& labels) {
  const std::string property = std::string("channel_shuffle.") + name;
  auto* combo = new QComboBox(channel_shuffle_);
  combo->setObjectName(QString::fromStdString(property));
  combo->setAccessibleName(QString::fromLatin1(label));
  combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  for (std::size_t i = 0; i < labels.size(); ++i) {
    if constexpr (std::is_same_v<T, core::ChannelShuffleSource>) {
      if (T(i) == T::hue || T(i) == T::zero || T(i) == T::unchanged) combo->insertSeparator(combo->count());
    }
    const auto text = labels[i];
    combo->addItem(QString::fromUtf8(text.data(), qsizetype(text.size())), int(i));
  }
  auto submit = [this, patch](T value) {
    core::EffectProperties edit; edit.channel_shuffle.emplace().*patch = value;
    const QPointer<AdvancedEffectControls> alive(this);
    apply_once(edit, "Set Channel Shuffle");
    if (alive) refresh_channel_shuffle();
  };
  bind_property_default(combo, core::ChannelShuffleSettings{}.*member, submit);
  connect(combo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, combo, submit](int index) {
    if (!refreshing_ && index >= 0 && combo->itemData(index).isValid()) submit(static_cast<T>(combo->itemData(index).toInt()));
  });
  channel_shuffle_enum_refresh_.push_back([this, combo, member] {
    const auto entries = selected_intents();
    const auto value = entries.empty() ? effect_->channel_shuffle.*member : entries.front()->channel_shuffle.*member;
    const bool mixed = std::ranges::any_of(entries, [&](const auto* e) { return e->channel_shuffle.*member != value; });
    set_combo_mixed(*combo, mixed, combo->findData(int(value)));
  });
  return keyed(combo, property);
}

void setup_channel_shuffle(QVBoxLayout* root);

void refresh_channel_shuffle();
