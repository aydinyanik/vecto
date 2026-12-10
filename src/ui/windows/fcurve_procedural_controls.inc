  struct MotionHandle {
    core::TrackKeyRef ref;
    int kind{};  // 0/1 influence; 2 peak/amount; 3 rebound; 4 tail; 5/6 handoff.
    QPointF point, anchor;
    core::AnimationProcedure procedure;
    double span{}, start_frame{}, rest{}, delta{}, limit{};
    std::size_t index{};
    bool departure{};
    core::AnimationMotionConnection connection;
  };
  std::optional<core::Point> motion_amount_feature(const core::AnimationTrack& track, std::size_t index, bool departure) const;
  std::vector<MotionHandle> motion_handles() const;
  void paint_motion_handles(QPainter& p) const;
  std::optional<MotionHandle> motion_handle_at(QPointF point) const;
  bool begin_motion_handle(QPointF point);
  void move_motion_handle(QPointF point);
  bool motion_tooltip(QPointF point);
  std::optional<MotionHandle> motion_drag_;
  std::optional<core::AnimationTrack> motion_track_;
