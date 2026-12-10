struct MazeHandleLayout final {
  bool visible{};
  std::array<core::Point,2> local{}, world{}, resolved{};
  core::AffineTransform inverse{};
};

[[nodiscard]] MazeHandleLayout maze_handle_layout() const;
bool begin_maze_handle_drag(TransformHandle handle, QPointF point);
bool apply_maze_handle_sample(QPointF point);
