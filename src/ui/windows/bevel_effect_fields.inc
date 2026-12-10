// Included inside BevelEffectControls; edits patch only the addressed member.
  template<class T> QWidget* number(const char* label,const char* name,T S::* member,
      std::optional<T> P::* edit,double low,double high,double step=1,double factor=1) {
    auto* wrapper=ui::make_numeric_field(label,double(S{}.*member)*factor,{.accessible_name=QStringLiteral("Bevel ")+label,
        .minimum=low*factor,.maximum=high*factor,.decimals=std::is_integral_v<T>?0:2,.step=step,
        .fine=std::is_integral_v<T>?std::optional<double>{1.}:std::nullopt},this);
    auto* field=wrapper->editor();if(factor==100) field->setSuffix("%");
    bind(field,name);
    updates_.push_back([field,member,factor](const Entries& entries) {
      const auto first=entries.front().entry.bevel.*member;
      set_numeric_mixed(*field,std::ranges::any_of(entries,[&](const auto& t) {return t.entry.bevel.*member!=first;}),double(first)*factor);
    });
    connect(field,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this,edit,factor](double value) {
      if(refreshing_) return;P patch;
      if constexpr(std::is_integral_v<T>) patch.*edit=static_cast<T>(std::llround(value/factor));else patch.*edit=value/factor;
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
      const auto first=entries.front().entry.bevel.*member;
      const bool mixed=std::ranges::any_of(entries,[&](const auto& t) {return t.entry.bevel.*member!=first;});
      const QSignalBlocker blocker(field);field->setProperty("vectoMixed",mixed);field->setCurrentIndex(mixed?-1:int(first));
    });
    connect(field,qOverload<int>(&QComboBox::currentIndexChanged),this,[this,edit](int value) {
      if(refreshing_ || value<0) return;P p;p.*edit=static_cast<T>(value);apply(properties(p));
    });
    bind_property_default(field,S{}.*member,[this,edit](T value) {P p;p.*edit=value;apply(properties(p));});return row(label,field);
  }
  QWidget* check(const char* label,const char* name,bool S::* member,std::optional<bool> P::* edit);
  QWidget* blend(const char* label,const char* name,core::BlendMode S::* member,std::optional<core::BlendMode> P::* edit);
  QWidget* color(const char* label,const char* name,core::Color S::* member,std::optional<core::Color> P::* edit);
