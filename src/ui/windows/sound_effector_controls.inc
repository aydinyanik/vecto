  bool sound_uses_audio();
  bool sound_uses_rhythm();
  QWidget* make_sound_curve_presets();
  void build_sound_band(QFormLayout& form, const std::string& prefix);
  void build_sound(QFormLayout& form);
  bool sound_uses_events();
  void build_sound_advanced(QFormLayout& form);
  void build_sound_structure(QFormLayout& form);
  void build_sound_pattern(QFormLayout& form);
