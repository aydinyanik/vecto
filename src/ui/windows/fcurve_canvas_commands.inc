 protected:
  void keyReleaseEvent(QKeyEvent* event) override;
 private:
  static bool curve_shortcut(const QKeyEvent* event);
  void tangent_preset(core::AnimationTangentMode mode, std::optional<double> in = {},
      std::optional<double> out = {}, std::optional<double> in_weight = {},
      std::optional<double> out_weight = {}, bool symmetrize = false);
  bool handle_curve_shortcut(QKeyEvent* event);
