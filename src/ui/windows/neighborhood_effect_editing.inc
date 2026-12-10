// Included inside NeighborhoodEffectControls: owner-local transactions and input.
  void finish(const core::ActionResult& result);
  bool begin(const char* label = "Edit Neighborhood Filter");
  bool submit(const std::vector<core::EffectSelection>& selected, const Patch& patch);
  void stream(const Patch& patch);
  void apply(const Patch& patch, const char* label);
  void commit();
  void cancel();
  void refresh();
  void select_cell(std::size_t cell, Qt::KeyboardModifiers modifiers);
  void paint_cell(std::size_t cell);
  bool eventFilter(QObject* object, QEvent* event) override;
