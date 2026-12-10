#pragma once

#include "vecto/core/evaluator.hpp"
#include "effector_field_evaluator.hpp"
#include "vecto/geometry/path_gradient.hpp"
#include <deque>
#include <map>

namespace vecto::core {
// Disposable world-space history. Stable source IDs, never storage addresses,
// join samples. Stationary samples retain their time without zero-length paint.
struct TrailSample final { Point position; double frame{}; };
struct TrailSourcePoint final { std::string identity; Point position; };
struct TrailStrand final {
  std::deque<TrailSample> samples;
  Point previous;
  double previous_frame{}, filtered_speed{}, rest_frames{}, rest_length{}, length{};
  double maximum_length{std::numeric_limits<double>::infinity()};
};
struct TrailHistory final {
  std::map<std::string, TrailStrand> strands;
  TrailTrace trace{};
  std::optional<double> frame;
  bool overflow{};
};
struct TrailEvaluationState final {
  bool replaying{};
  Uuid document;
  std::optional<Uuid> artboard;
  std::uint64_t revision{};
  std::optional<double> frame;
  std::shared_ptr<RectangleEvaluator> history;
  std::map<std::string, TrailHistory> generators;
  std::string warning;
};
using TrailFieldSamplers = std::map<std::string, FieldStackSampler, std::less<>>;
std::vector<TrailSourcePoint> collect_trail_points(const Document&, const GenerateModifierIntent&,
    AffineTransform, std::span<const DrawItem>, const PointSourceResolver&);
TrailFieldSamplers prepare_trail_fields(const EvalContext&, const Document&, const GenerateModifierIntent&,
    AffineTransform);
double trail_field_number(const TrailFieldSamplers&, std::string_view, double, double, double,
    Point, std::uint32_t, std::uint32_t);
void advance_trail_history(TrailHistory&, const GenerateModifierIntent&, std::span<const TrailSourcePoint>,
    double frame, double fps, AffineTransform inverse, const TrailFieldSamplers&);
// Shared with the graph Trail node: endpoint of a path element, an unlabelled
// path's structural signature, and one strand's clipped world-space centerline.
Point trail_element_endpoint(const PathElement&);
std::string trail_topology_signature(const CanonicalPath&);
struct TrailStrandCurve final {
  CanonicalPath path;
  geometry::ArcLengthTable original;
  double first{};
  std::vector<TrailSample> knots;
};
std::optional<TrailStrandCurve> trail_strand_curve(const GenerateModifierIntent&, const TrailStrand&,
    AffineTransform inverse, const TrailFieldSamplers&, std::uint32_t index, std::uint32_t count, EvaluationQuality);
std::vector<DrawItem> draw_trail_history(const Document&, const GenerateModifierIntent&, const ArtboardIntent&,
    const Uuid&, AffineTransform, const TrailHistory&, const TrailFieldSamplers&, EvaluationQuality,
    std::optional<EvaluationWarning>&, bool visible);
} // namespace vecto::core
