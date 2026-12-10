  template<class T> QWidget* number(const char* label,const char* name,T S::* member,
      std::optional<T> P::* edit,double low,double high,double step) {
    auto* wrapper=ui::make_numeric_field(label,double(S{}.*member),{.accessible_name=QStringLiteral("Contour ")+label,
        .minimum=low,.maximum=high,.decimals=std::is_integral_v<T>?0:3,.step=step,
        .fine=std::is_integral_v<T>?std::optional<double>{1.}:std::nullopt},this);
    auto* field=wrapper->editor();bind(field,name);
    updates_.push_back([field,member](const Entries& entries) {
      const auto first=entries.front().settings.*member;
      set_numeric_mixed(*field,std::ranges::any_of(entries,[&](const auto& t) {return t.settings.*member!=first;}),double(first));
    });
    connect(field,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this,edit](double value) {
      if(refreshing_) return;P patch;
      if constexpr(std::is_integral_v<T>) patch.*edit=static_cast<T>(std::llround(value));else patch.*edit=value;
      stream(properties(patch));
    });
    connect(field,&QDoubleSpinBox::editingFinished,this,[this] {commit();});field->setEditingCanceledCallback([this] {cancel();});
    return wrapper;
  }
  template<class T> QWidget* combo(const char* label,const char* name,T S::* member,
      std::optional<T> P::* edit,const QStringList& choices) {
    auto* field=new QComboBox(this);field->addItems(choices);field->setAccessibleName(label);
    field->setPlaceholderText(QString(QChar(0x2014)));bind(field,name);
    updates_.push_back([field,member](const Entries& entries) {
      const auto first=entries.front().settings.*member;
      const bool mixed=std::ranges::any_of(entries,[&](const auto& t) {return t.settings.*member!=first;});
      const QSignalBlocker blocker(field);field->setProperty("vectoMixed",mixed);field->setCurrentIndex(mixed?-1:int(first));
    });
    connect(field,qOverload<int>(&QComboBox::currentIndexChanged),this,[this,edit](int value) {
      if(refreshing_ || value<0) return;P p;p.*edit=static_cast<T>(value);apply(properties(p));
    });
    bind_property_default(field,S{}.*member,[this,edit](T value) {P p;p.*edit=value;apply(properties(p));});return row(label,field);
  }
  QWidget* check(const char* label,const char* name,bool S::* member,std::optional<bool> P::* edit);
