#pragma once
// Coherent deformation fitting shared by Lottie export (LOTTIE-004) and Bake
// Deformation to Paths: one fixed source contour/segment/parameter schedule whose
// cubic spans are refitted at every sampled frame, then reduced to keys that linear
// interpolation reproduces within a tolerance. Source intent is never modified.
#include "../modifiers/rig_binding_map.hpp"
#include "vecto/core/evaluator.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <stop_token>
#include <unordered_set>
#include <vector>

namespace vecto::core {
using ShapeCubic = std::array<Point, 4>;
struct ShapeSpan {std::size_t segment{}; double start{}, end{1};};
struct ShapeContour {
  std::vector<ShapeCubic> source;
  std::vector<ShapeSpan> spans;
  bool closed{};
};
// Thrown when a temporal probe refined the shared schedule; the fit restarts.
struct ShapeScheduleChanged {};
// Temporal probes per run, matching the motion-bake scalar sample budget.
inline constexpr std::uint64_t kCoherentFitProbeLimit = 1000000;
// Geometry probes per run.
inline constexpr std::uint64_t kCoherentFitGeometryLimit = 8000000;
// Shared budgets and measurements of one fitting run. `tolerance` is in the
// fit's pixel space (PathFit::to_pixels).
struct CoherentFitBudget {
  const Document& document;
  std::stop_token stop;
  double tolerance{};
  std::uint64_t geometry_samples{}, probe_samples{};
  double spatial_error{}, temporal_error{};
  // Throws when cancellation was requested.
  void check() const;
};
// Resolves one deformer's complete authored state at a source frame through the
// document's own animation sampling (every registered parameter, including
// procedural noise evolution), applied to a private scratch copy.
struct DeformerSampler {
  CoherentFitBudget& budget;
  Document& scratch;
  Uuid id;
  std::uint64_t& revision;
  std::map<double, BendIntent> cache{};
  const BendIntent& at(double frame);
  // A Rig Binding's pose at a source frame, in the binding's space: its route
  // Bones and their ancestors are sampled and the constraint pass places Bone
  // limits and stretch frames. IK and other constraints must already be Direct
  // keys (Lottie bakes them first); the bake refuses solved constraints.
  std::vector<Uuid> rig_route{};
  std::unordered_set<Uuid> rig_owners{};
  std::optional<Document> rig_scratch{};
  std::map<double, std::shared_ptr<const RigBindingPlan>> rig_plans{};
  const std::shared_ptr<const RigBindingPlan>& rig_plan(double frame);
};
// Fills a Rig Binding sampler's route and the nodes whose tracks pose it.
void prepare_rig_sampler(DeformerSampler&, const BendIntent& binding);
// The route Bones of a Rig Binding and their ancestors: every node its pose reads.
[[nodiscard]] std::unordered_set<Uuid> rig_route_owners(const Document&, const BendIntent& binding);
struct DeformerLink {
  DeformerSampler* sampler{};
  AffineTransform host, back;
  BendEvaluationContext context;
  // Spline's shared source frame of all children; otherwise the sampled cage.
  std::optional<Rect> scope;
  // Weighted Rig Binding: the bound part the fitted shape comes from.
  Uuid part{};
};
// Source contour/segment/parameter identities survive every time sample,
// including identity deformation at a neutral key. Points are fitted in the last
// deformer's host space; earlier links map through world space in stack order.
struct PathFit {
  CoherentFitBudget& budget;
  std::vector<DeformerLink> chain;
  AffineTransform to_pixels;
  std::vector<ShapeContour> contours;
  std::vector<const BendIntent*> current;
  double spatial_error{};
  std::size_t segments{};
  PathFit(CoherentFitBudget&, std::vector<DeformerLink>, const CanonicalPath&, AffineTransform);
  void set_frame(double);
  Point mapped(Point);
  // Fitted cubic plus its probe error (infinite when the deformation adds
  // turning, such as loops or waves, that one cubic cannot represent). A
  // margin below one tightens the turning guard's span-size gate. Light checks
  // serve temporal probes after full checks seeded the shared schedule.
  std::pair<ShapeCubic, double> fit(const ShapeContour&, const ShapeSpan&, double margin = 1, bool light = false);
  void presplit(double length);
  void refine(double frame);
  std::vector<ShapeCubic> sample(double frame);
  double error(const std::vector<ShapeCubic>&, const std::vector<ShapeCubic>&,
      const std::vector<ShapeCubic>&, double) const;
};
struct ShapeKey {double frame{}; std::vector<ShapeCubic> cubics; bool hold{};};
// Adaptive temporal reduction over one PathFit: keys at event frames and wherever
// linear interpolation between kept keys would exceed half the tolerance.
struct TemporalFit {
  PathFit& path;
  // Optional measurement of each probe (Lottie's exact serialized sizes).
  std::function<std::vector<std::size_t>(const std::vector<ShapeCubic>&)> measure{};
  // Only arrays at or after the latest emitted key stay cached; earlier probe
  // frames keep just their measurements.
  std::map<double, std::vector<ShapeCubic>> cache{};
  std::map<double, std::vector<std::size_t>> sizes{};
  std::set<double> baseline_frames{};
  std::vector<ShapeKey> keys{};
  double error{};
  // Keys over the sorted `events` (at least two). Restarts while probes refine the
  // shared schedule, so every key has the final topology.
  std::vector<ShapeKey> run(const std::set<double>& events);

 private:
  const std::vector<ShapeCubic>& sample(double frame, bool baseline = true);
  void interval(double a, double b, const std::vector<ShapeCubic>& ca, const std::vector<ShapeCubic>& cb, unsigned depth = 0);
};
}  // namespace vecto::core
