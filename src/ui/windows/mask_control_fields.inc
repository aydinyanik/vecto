  void number(const char* label, const char* name, double S::* member,
      std::optional<double> P::* edit, double low, double high, double factor);
  // `values` gives each choice's enum value when the list skips some (default: the index).
  template<class T> QWidget* combo(const char* label, const char* name, T S::* member,
      std::optional<T> P::* edit, const QStringList& choices, const std::vector<T>& values = {}) {
    auto* field = new QComboBox(this);
    for (qsizetype index = 0; index < choices.size(); ++index) {
      const auto value = static_cast<std::size_t>(index) < values.size() ? int(values[std::size_t(index)]) : int(index);
      field->addItem(choices[index], value);
    }
    const QString key = QStringLiteral("mask.")+name;
    field->setObjectName(key); field->setAccessibleName(label);
    field->setPlaceholderText(QString(QChar(0x2014))); bind(field,key.toStdString());
    updates_.push_back([field,member](const Entries& entries) {
      const auto value = entries.front().entry.mask.*member;
      const bool mixed = std::ranges::any_of(entries,[&](const auto& t) { return t.entry.mask.*member != value; });
      const QSignalBlocker blocker(field); field->setProperty("vectoMixed",mixed);
      field->setCurrentIndex(mixed ? -1 : field->findData(int(value)));
    });
    connect(field,qOverload<int>(&QComboBox::currentIndexChanged),this,[this,edit,field](int index) {
      if (refreshing_ || index < 0) return;
      P p;
      p.*edit = static_cast<T>(field->itemData(index).toInt());
      apply({.mask = p});
    });
    bind_property_default(field,defaults_.*member,[this,edit](T value) { P p; p.*edit = value; apply({.mask = p}); });
    return row(label,field);
  }
  QWidget* reference(bool source);
