  struct PatternChoice {
    std::string id;
    QComboBox* control{};
    AnimationKeyButton* key{};
  };
  std::vector<PatternChoice> pattern_choices_;
  QWidget* pattern_gap_row_{};
  MixedStateCheckBox* pattern_constrain_gaps_{};
  AnimationKeyButton* pattern_constrain_gaps_key_{};
  vecto::ui::NumericField* pattern_gap_y_{};
  QWidget* pattern_details_title_{};
  std::vector<std::string> pattern_detail_ids_;

  bool pattern_field_visible(std::string_view id,
      const std::vector<core::PropertyDescriptor>&) const;

  void setup_pattern_grid_controls(QWidget* parent, QVBoxLayout* layout);

  std::size_t refresh_pattern_grid_controls(const std::vector<core::PropertyDescriptor>& descriptors);
