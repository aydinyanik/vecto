struct ExtrudeHandleLayout final {
  bool visible{};
  core::Point local_center{};
  core::Point local_handle{};
  core::Point world_center{};
  core::Point world_handle{};
  core::AffineTransform world_matrix{};
  core::AffineTransform world_inverse{};
};

[[nodiscard]] ExtrudeHandleLayout extrude_handle_layout() const;

bool begin_extrude_handle_drag(TransformHandle handle, QPointF point);
bool apply_extrude_handle_sample(QPointF point);
