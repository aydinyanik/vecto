  static QString pretty(std::string_view text);
  ui::ScrubbableDoubleSpinBox* makeNumber(const QString& label,const std::string& field,
      double low,double high,double initial,double scale,const QString& suffix,QWidget* parent);
  ui::ScrubbableDoubleSpinBox* number(const char* label,const char* field,double low,double high,
      double initial,double scale=1,const char* suffix="");
  template<class T> QComboBox* makeMode(const QString& label,const std::string& field,QWidget* parent) {
    auto* value=new QComboBox(parent);
    for(const auto& [mode,name]:core::brush_modes<T>())value->addItem(pretty(name),QString::fromLatin1(name));
    const auto initial=fieldValue(core::AppearanceEntry{},field);
    initialize_property(value,initial ? std::max(0,value->findData(QString::fromStdString(std::get<std::string>(*initial)))) : 0);
    value->setAccessibleName(label); value->setObjectName(QStringLiteral("Brush_%1").arg(QString::fromStdString(field)));
    bind(value,field,label);
    connect(value,qOverload<int>(&QComboBox::currentIndexChanged),this,[this,value,field](int index) {
      if(index>=0)setValue(field,value->itemData(index).toString().toStdString(),false);
    });
    queueUpdate([this,value,field] {
      const QSignalBlocker block(value); const auto current=fieldValue(draft_,field);
      value->setEnabled(current.has_value()); value->setPlaceholderText(QStringLiteral("—"));
      value->setCurrentIndex(!current || mixed(field) ? -1 : value->findData(QString::fromStdString(std::get<std::string>(*current))));
    });
    return value;
  }
  template<class T> QComboBox* mode(const char* label,const char* field) {
    auto* value=makeMode<T>(QString::fromUtf8(label),field,form_->parentWidget());
    form_->addRow(QString::fromUtf8(label),value); return value;
  }
  MixedStateCheckBox* makeCheck(const QString& label,const std::string& field,bool initial,QWidget* parent);
  void check(const char* label,const char* field,bool initial);
  QHBoxLayout* row(QWidget* parent,int margins=0);
  void heading(const char* text);
  void columns(const char* base="Base");
  void parameter(const char* label,const char* field,double low,double high,double initial,
      double scale,const char* suffix,const std::string& mapping);
  void channel(const char* label,const char* field,double low,double high,double initial,double scale,const char* suffix,std::size_t index);
