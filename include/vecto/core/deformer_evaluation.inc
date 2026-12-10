struct SliceExtendCutters;
struct SliceExtendPlan;
struct SplineDeformerPlan;
struct FitCurvePlan;
struct FitCurveCache;
struct RigBindingPlan;
struct RigPartWeights;
struct PuppetPlan;
struct PuppetPart;
struct BendEvaluationContext final {
  EvaluationQuality quality{EvaluationQuality::preview};
  AffineTransform host_to_view{};
  AffineTransform host_to_document{};
  // Optional referenced curves already converted into modifier-local space.
  std::shared_ptr<const CanonicalPath> spline_path{};
  std::shared_ptr<const CanonicalPath> rail_path{};
  std::function<double(Point)> influence{};
  std::function<double(Point, const CanonicalPath&, std::size_t)> component_influence{};
  std::function<FieldLayerResult(Point, const CanonicalPath*, std::size_t, double)> field_value{};
  // Secondary authored parameters, sampled in modifier-local coordinates.
  std::function<FieldLayerResult(std::string_view, double, Point,
                                const CanonicalPath*, std::size_t)> parameter_value{};
  InflatePreparedCache* inflate_prepared_cache{};
  // Custom callbacks conservatively retain endpoint selection interpolation.
  bool field_depends_on_components{true};
  std::size_t parallel_field_sample_work{};
  std::optional<ProjectiveTransform> projective{};
  std::shared_ptr<const SliceExtendCutters> slice_cutters{};
  std::shared_ptr<const SliceExtendPlan> slice_plan{};
  double slice_fraction{1};
  std::shared_ptr<const SplineDeformerPlan> spline_plan{};
  FitCurveCache* fit_curve_cache{};
  std::shared_ptr<const FitCurvePlan> fit_curve_plan{};
  // Rig Binding: the route posed in modifier-local space at this frame.
  std::shared_ptr<const RigBindingPlan> rig_binding_plan{};
  // Weighted Rig Binding: the weights of the current item's part (owned by the plan).
  const RigPartWeights* rig_binding_part{};
  // Mesh Rig Binding: the meshes solved at this frame, and the one mapping the current item.
  std::shared_ptr<const PuppetPlan> puppet_plan{};
  const PuppetPart* puppet_part{};
  // The path is a raster item's frame: it only bounds the warped pixels, so a Mesh binding maps
  // it as a sampled outline instead of refitting it.
  bool raster_frame{};
};
