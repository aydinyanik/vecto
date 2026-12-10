  // Shift-and-trace (light table): with the mode on, a canvas drag moves the
  // chosen onion ghosts, Shift-drag rotates and Alt-drag scales them about their
  // centre. Offsets are editor state; the source drawings never change.
  struct ShiftTraceDrag {
    enum class Mode { move, rotate, scale } mode{};
    core::Point press, pivot;
    std::vector<core::Uuid> targets;
    std::vector<std::pair<core::Uuid, core::AffineTransform>> start;
  };
  std::optional<ShiftTraceDrag> shift_trace_drag_;
  bool shift_trace_press(QPointF view, Qt::KeyboardModifiers modifiers);
  bool shift_trace_move(QPointF view);
  bool shift_trace_release(bool cancel);
