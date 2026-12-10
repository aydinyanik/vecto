  struct PerspectiveChoice {
    std::string id;
    QComboBox* field{};
    AnimationKeyButton* key{};
    bool boolean{};
  };
  std::vector<PerspectiveChoice> perspective_choices_;
  struct PerspectiveViewField {
    vecto::ui::NumericField* control{};
    std::optional<double> gesture_start;
  };
  std::array<PerspectiveViewField, 3> perspective_view_fields_;

  bool perspective_field_visible(std::string_view id) const;
  QString perspective_field_label(std::string_view id, QString label) const;

  double perspective_view_value(std::size_t index) const;
  void set_perspective_view_value(std::size_t index, double value);
  void setup_perspective_view_controls(QVBoxLayout* layout);

  void setup_perspective_controls(QWidget* parent, QVBoxLayout* layout);
  void setup_pattern_controls(QWidget* parent, QVBoxLayout* layout);
  std::size_t refresh_perspective_controls(const std::vector<core::PropertyDescriptor>& descriptors);
