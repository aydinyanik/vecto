// Included inside AdvancedEffectControls. Reuses its field/key/multi-edit and
// transaction paths; playback refreshes these retained widgets in place.
QWidget* kaleidoscope_{};
QWidget *kaleidoscope_axes_row_{}, *kaleidoscope_size_row_{};
std::vector<EffectNumber> kaleidoscope_numbers_;
std::vector<std::function<void()>> kaleidoscope_enum_refresh_;

template<class T>
QWidget* kaleidoscope_number(const char* name, const char* label,
    T core::KaleidoscopeSettings::* member, std::optional<T> core::KaleidoscopePatch::* patch,
    double low, double high, double step, double scale=1, int decimals=2) {
  const std::string property=std::string("kaleidoscope.")+name;
  return keyed(settings_number(kaleidoscope_numbers_,&core::EffectEntry::kaleidoscope,
      &core::EffectProperties::kaleidoscope,property,label,member,patch,low,high,step,scale,decimals),property);
}

template<class T>
QWidget* kaleidoscope_enum(const char* name, const char* label,
    T core::KaleidoscopeSettings::* member, std::optional<T> core::KaleidoscopePatch::* patch,
    const QStringList& labels) {
  const std::string property=std::string("kaleidoscope.")+name;
  auto* combo=new QComboBox(kaleidoscope_);
  combo->setObjectName(QString::fromStdString(property));
  combo->setAccessibleName(QString::fromLatin1(label)); combo->addItems(labels);
  if constexpr (std::is_same_v<T,core::KaleidoscopePattern>) {
    combo->setIconSize(QSize(48,32));
    for (int i=0;i<combo->count();++i) combo->setItemIcon(i,kaleidoscope_pattern_preview(T(i)));
  }
  auto submit=[this,patch](T value) {
    core::EffectProperties edit; edit.kaleidoscope.emplace().*patch=value;
    const QPointer<AdvancedEffectControls> alive(this);
    apply_once(edit,"Set Kaleidoscope Pattern");
    if (alive) refresh_kaleidoscope();
  };
  bind_property_default(combo,core::KaleidoscopeSettings{}.*member,submit);
  connect(combo,qOverload<int>(&QComboBox::currentIndexChanged),this,[this,submit](int index) {
    if (!refreshing_ && index>=0) submit(static_cast<T>(index));
  });
  kaleidoscope_enum_refresh_.push_back([this,combo,member] {
    const auto entries=selected_intents();
    const auto value=entries.empty() ? effect_->kaleidoscope.*member : entries.front()->kaleidoscope.*member;
    const bool mixed=std::ranges::any_of(entries,[&](const auto* e) {return e->kaleidoscope.*member!=value;});
    set_combo_mixed(*combo,mixed,int(value));
  });
  return keyed(combo,property,QString::fromLatin1(label));
}

void setup_kaleidoscope(QVBoxLayout* root);

void refresh_kaleidoscope();
