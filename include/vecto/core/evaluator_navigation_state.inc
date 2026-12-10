  // One bounded, disposable reprojection of the current source publication.
  std::shared_ptr<const EditorCameraView> editor_camera_;
  mutable std::shared_ptr<EvaluatedScene> editor_camera_scene_;
  mutable const EvaluatedScene* editor_camera_source_{};
  mutable std::shared_ptr<const std::uint8_t> editor_camera_source_identity_;
  mutable std::uint64_t editor_camera_source_generation_{};
  [[nodiscard]] const EvaluatedScene& editor_camera_scene(const EvaluatedScene&) const;
