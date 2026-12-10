  using MotionMenuGuard = std::function<bool()>;
  void append_motion_bake_action(QMenu* menu, std::vector<core::TrackKeyRef> intervals, const MotionMenuGuard& valid, bool all = false);
  QString motion_handle_name(const MotionHandle& h) const;
  void populate_motion_menu(QMenu* menu, const MotionHandle& h, const MotionMenuGuard& valid);
  void contextMenuEvent(QContextMenuEvent* event) override;
