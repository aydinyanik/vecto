  bool begin();
  bool submit(const core::EffectProperties& properties);
  void stream(const core::EffectProperties& properties);
  void apply(const core::EffectProperties& properties);
  void finish(const core::ActionResult& result);
  void commit();
  void cancel();
  void refresh_values();
  void refresh();
