// Included inside NeighborhoodEffectControls: explicit matrix/preset commands.
  void matrix_operation(const char* label, MatrixAction action, double fill = 0);
  void setup_matrix_menu(QMenu& menu);
  void populate_presets();
  void save_preset();
  std::vector<NamedNeighborhoodPreset> user_presets_;
