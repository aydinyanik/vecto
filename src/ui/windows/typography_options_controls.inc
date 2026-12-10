  static QString choice_label(const QString& value);
  QWidget* option(const core::TextTypographyProperty& spec);
  QGroupBox* advanced_options();
  void add_options(QVBoxLayout& layout, core::TextTypographyGroup group, bool inspector = false);
  void add_flyout(QHBoxLayout& layout, core::TextTypographyGroup group, QString label);
  void refresh_features();
