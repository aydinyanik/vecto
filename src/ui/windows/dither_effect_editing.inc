  bool begin();
  bool submit_to(const std::vector<core::EffectSelection>& selection, const core::EffectProperties& p);
  void stream(const core::EffectProperties& p);
  void apply(const core::EffectProperties& p);
  void finish(const core::ActionResult& result);
  void commit();
  void cancel();
  bool palette_available(const Target& target) const;
  void refresh();
