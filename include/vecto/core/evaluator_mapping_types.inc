// Disposable evaluated mappings for cages and associative point attachments.
struct ModifierMapping final {
  Uuid modifier;
  Rect scope_bounds{};
  AffineTransform host_world;
  std::optional<ProjectiveTransform> projective{};
  std::shared_ptr<const std::vector<AttachmentPoint>> attachment_points{}; // Modifier-local evaluated controls.
  friend bool operator==(const ModifierMapping&, const ModifierMapping&) = default;
};

// Disposable SDF/Curvature source geometry. `source_to_local` maps the referenced
// evaluated object's path into the painted DrawItem's local space. A Curvature Fill's
// proximity occluders travel in the same list, marked `occluder`.
struct EvaluatedSdfSource final {
  std::shared_ptr<const CanonicalPath> path;
  AffineTransform source_to_local;
  bool occluder{};
  friend bool operator==(const EvaluatedSdfSource&,
                         const EvaluatedSdfSource&) = default;
};

