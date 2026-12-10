  static std::array<double, 4> components(core::Color color);

  core::Color sdr_color() const;

  void configure_rgb_field(CompactScrubbableSpinBox& field, std::size_t channel,
                           double value, double scale);

  struct Spec final { const char* label; double minimum; double maximum; int decimals; const char* suffix; };
  std::array<Spec, 3> specs() const;

  void refresh_controls();

  void refresh_text();

  // Output clipping and the sRGB display gamut are reported, never applied to the
  // authored color. Above-range values are not display warnings: HDR presentation
  // owns them.
  void refresh_gamut();
