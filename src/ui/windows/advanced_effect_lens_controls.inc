  QWidget* lens_controls_{};
  ObjectReferencePicker* lens_source_{}; QComboBox* lens_preset_{};
  QPushButton* lens_edit_{};
  LensPreviewBinding lens_preview_;
  std::vector<EffectNumber> lens_numbers_;
  void setup_lens_blur(QVBoxLayout*);
  void refresh_lens_blur();
