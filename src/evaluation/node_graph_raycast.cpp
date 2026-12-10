#include "vecto/core/node_graph_raycast.hpp"
#include "graph_ray_roots.hpp"
#include "vecto/core/appearance_entry_evaluation.hpp"
#include "vecto/core/eval_context.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/geometry/path_gradient.hpp"
#include "vecto/geometry/variable_width_stroke.hpp"
#include "vecto/core/action_result.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
constexpr std::size_t segment_budget = 200000;
constexpr double hit_epsilon = 1.e-7;
Point subtract(Point a, Point b) { return {a.x - b.x, a.y - b.y}; }
double dot(Point a, Point b) { return a.x * b.x + a.y * b.y; }
double cross(Point a, Point b) { return a.x * b.y - a.y * b.x; }
Point unit(Point p) {
  const auto length = std::hypot(p.x, p.y);
  return length > 1.e-12 ? Point{p.x / length, p.y / length} : Point{};
}
Point vector_to_world(AffineTransform matrix, Point p) {
  return subtract(transform_point(matrix, p), transform_point(matrix, {}));
}
Point cubic_at(const std::array<Point, 4>& c, double t) {
  const double s = 1 - t;
  return {s*s*s*c[0].x + 3*s*s*t*c[1].x + 3*s*t*t*c[2].x + t*t*t*c[3].x,
          s*s*s*c[0].y + 3*s*s*t*c[1].y + 3*s*t*t*c[2].y + t*t*t*c[3].y};
}
Point cubic_tangent(const std::array<Point, 4>& c, double t) {
  const double s = 1 - t;
  return {3*s*s*(c[1].x-c[0].x) + 6*s*t*(c[2].x-c[1].x) + 3*t*t*(c[3].x-c[2].x),
          3*s*s*(c[1].y-c[0].y) + 6*s*t*(c[2].y-c[1].y) + 3*t*t*(c[3].y-c[2].y)};
}
bool intersects_bounds(Rect bounds, Point origin, Point direction, double near, double far) {
  for (const auto axis : {0, 1}) {
    const double o = axis ? origin.y : origin.x, d = axis ? direction.y : direction.x;
    const double start = (axis ? bounds.y : bounds.x) - hit_epsilon;
    const double end = start + (axis ? bounds.height : bounds.width) + 2*hit_epsilon;
    if (std::abs(d) < 1.e-14) { if (o < start || o > end) return false; }
    else {
      double a = (start-o)/d, b = (end-o)/d; if (a > b) std::swap(a, b);
      near = std::max(near, a); far = std::min(far, b); if (near > far) return false;
    }
  }
  return true;
}
struct Hit {
  std::size_t item{}, contour{}, segment{};
  double parameter{}, distance{}, u{};
  Point position, local_tangent, tangent;
};
Color sample_color(const EvaluatedAppearanceEntry& entry, const DrawItem& item, const Hit& hit) {
  auto color = sample_appearance_entry_color(entry, item, hit.position, hit.u);
  color.red *= entry.opacity; color.green *= entry.opacity;
  color.blue *= entry.opacity; color.alpha *= entry.opacity;
  return geometry::to_document_color(color);
}
void sample_appearance(GraphRaycastResult& result, const DrawItem& item,
                       const geometry::ArcLengthTable& table, const Hit& hit) {
  const EvaluatedAppearanceEntry *stroke = nullptr, *fill = nullptr;
  const auto visit = [&](const auto& entries) {
    for (const auto& entry : entries) {
      if (entry.kind == AppearanceEntryKind::stroke) stroke = &entry;
      else if (entry.kind == AppearanceEntryKind::fill) fill = &entry;
    }
  };
  visit(item.appearance_program);
  for (const auto& style : item.style_program) visit(style.entries);
  auto& out = result.outputs;
  const auto paint_supported = [](const EvaluatedAppearanceEntry* entry) {
    return !entry || appearance_entry_paint_sampled(*entry);
  };
  const bool supported = item.appearance_layers.empty() && paint_supported(stroke) && paint_supported(fill);
  out["appearance_valid"] = supported;
  if (!supported) {
    // Do not present an approximate base color as a sampled composite material.
    out.erase("stroke_color"); out.erase("fill_color");
    result.error = "Raycast hit is available; layered, mesh-mapped, SDF or blended paint cannot be sampled by this node.";
  }
  out["stroke_present"] = stroke != nullptr;
  out["fill_present"] = fill != nullptr;
  if (fill && supported) out["fill_color"] = sample_color(*fill, item, hit);
  if (!stroke) return;
  if (supported) out["stroke_color"] = sample_color(*stroke, item, hit);
  const auto& contour = table.contours[hit.contour];
  const auto profile = geometry::prepare_width_profile(stroke->stroke_width_profile, contour.source_contour);
  const auto widths = geometry::sample_stroke_half_widths(*stroke, profile, hit.contour,
      hit.u, contour.closed, hit.local_tangent);
  const double width = widths.x + widths.y;
  const auto world_normal = vector_to_world(item.world_matrix, {-hit.local_tangent.y, hit.local_tangent.x});
  // Perpendicular separation, including nonuniform scale/shear; not the length
  // of the transformed offset vector (which includes a tangential component).
  out["stroke_width"] = width;
  out["stroke_width_world"] = width * std::abs(cross(hit.tangent, world_normal));
}
} // namespace

struct GraphRaycastContext::Impl {
  const Document& document;
  double frame;
  const EvalContext* outer;
  struct Target { std::vector<DrawItem> items; std::string error; };
  std::unordered_map<std::string, Target> targets;
  geometry::ArcLengthTableCache lengths{128};
  Impl(const Document& doc, double at, const EvalContext* context) : document(doc), frame(at), outer(context) {}
};
GraphRaycastContext::GraphRaycastContext(const Document& doc, double frame, const EvalContext* outer)
    : impl_(std::make_unique<Impl>(doc, frame, outer)) {}
GraphRaycastContext::~GraphRaycastContext() = default;

GraphRaycastResult GraphRaycastContext::cast(const Uuid& target, PropertyGraphNodeKind kind,
                                            const std::vector<GraphValue>& inputs) {
  GraphRaycastResult result;
  std::array<double, 5> args{};
  if (inputs.size() != args.size()) { result.error = "Raycast requires five numeric inputs."; return result; }
  for (std::size_t i = 0; i < args.size(); ++i) {
    const auto* value = std::get_if<double>(&inputs[i]);
    if (!value || !std::isfinite(*value) || std::abs(*value) > 100000) {
      result.error = "Raycast inputs must be finite Numbers within ±100000."; return result;
    }
    args[i] = *value;
  }
  if (args[4] < 0 || args[3] < args[4]) {
    result.error = "Raycast distances must satisfy 0 ≤ Min Distance ≤ Max Distance."; return result;
  }
  const Point origin{args[0], args[1]};
  const double angle = args[2] * std::numbers::pi / 180;
  const Point direction{std::cos(angle), std::sin(angle)};
  result.outputs = {{"hit", false}, {"position", Point{origin.x+direction.x*args[3], origin.y+direction.y*args[3]}},
      {"distance", args[3]}, {"normal", Point{}}, {"tangent", Point{}}, {"hit_count", std::int64_t{0}},
      {"curve_u", 0.}, {"contour", std::int64_t{-1}}, {"object", std::string{}}, {"appearance_valid", false},
      {"stroke_present", false}, {"stroke_color", Color{0,0,0,0}}, {"stroke_width", 0.}, {"stroke_width_world", 0.},
      {"fill_present", false}, {"fill_color", Color{0,0,0,0}}};
  auto& ctx = *impl_;
  auto at = ctx.targets.find(target.text());
  if (at == ctx.targets.end()) {
    // Temporal generators can sample another frame during capture. Diagnose a
    // recursive geometry dependency instead of recursively evaluating graph writes.
    auto eval = ctx.outer ? *ctx.outer : EvalContext{};
    if (GraphCaptureChain::recursive(eval.raycast_captures, ctx.document.id(), target)) {
      return {{}, "Raycast geometry dependency is recursive (including temporal samples)."};
    }
    const GraphCaptureChain capturing{eval.raycast_captures, ctx.document.id(), target};
    eval.raycast_captures = &capturing;
    if (ctx.targets.size() >= 16) ctx.targets.clear();
    Impl::Target captured;
    RectangleEvaluator evaluator;
    const auto status = evaluator.capture_graph_branch(eval, ctx.document, target, ctx.frame, captured.items);
    if (!status.ok) captured.error = status.message;
    std::size_t elements{};
    for (const auto& item : captured.items) if (item.path) elements += item.path->elements.size();
    if (elements > segment_budget) { captured.items.clear(); captured.error = "Raycast target exceeds the 200000-segment query budget."; }
    at = ctx.targets.emplace(target.text(), std::move(captured)).first;
  }
  if (!at->second.error.empty()) return {{}, at->second.error};
  std::vector<Hit> hits;
  const auto& items = at->second.items;
  for (std::size_t item_index = 0; item_index < items.size(); ++item_index) {
    const auto& item = items[item_index];
    if (!item.path || !item.paint_visible || !intersects_bounds(item.transformed_bounds, origin, direction, args[4], args[3])) continue;
    const auto table = ctx.lengths.get(item.path, EvaluationQuality::preview);
    for (std::size_t c = 0; c < table->contours.size(); ++c) {
      const auto& contour = table->contours[c];
      for (std::size_t s = 0; s < contour.segments.size(); ++s) {
        const auto& segment = contour.segments[s];
        auto world = segment.cubic;
        for (auto& p : world) p = transform_point(item.world_matrix, p);
        std::array<double, 4> side;
        for (std::size_t i = 0; i < 4; ++i) side[i] = cross(subtract(world[i], origin), direction);
        GraphRayParameters parameters;
        const bool line = segment.kind == geometry::ArcLengthSegmentKind::line;
        if (line) {
          const double divisor = side[0]-side[3];
          if (std::abs(divisor) > 1.e-12) {
            const double t = side[0]/divisor; if (t >= -1.e-10 && t <= 1+1.e-10) parameters.push_back(std::clamp(t, 0., 1.));
          }
        } else parameters = graph_ray_cubic_roots(side);
        for (double t : parameters) {
          const Point p = line ? Point{world[0].x+(world[3].x-world[0].x)*t, world[0].y+(world[3].y-world[0].y)*t} : cubic_at(world, t);
          const double distance = dot(subtract(p, origin), direction);
          if (distance < args[4]-hit_epsilon || distance > args[3]+hit_epsilon) continue;
          const double u = geometry::normalized_length_at_parameter(*table, c, s, t);
          auto tangent = unit(line ? subtract(segment.cubic[3], segment.cubic[0]) : cubic_tangent(segment.cubic, t));
          if (tangent == Point{}) tangent = geometry::path_tangent_at(*table, c, u);
          hits.push_back({item_index, c, s, t, std::clamp(distance, args[4], args[3]), u, p,
              tangent, unit(vector_to_world(item.world_matrix, tangent))});
        }
      }
    }
  }
  // Shared vertices are one geometric hit per contour, including the closed seam.
  std::ranges::sort(hits, [](const Hit& a, const Hit& b) {
    if (a.item != b.item) return a.item < b.item;
    if (a.contour != b.contour) return a.contour < b.contour;
    if (a.distance != b.distance) return a.distance < b.distance;
    return a.u < b.u;
  });
  hits.erase(std::unique(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) {
    return a.item == b.item && a.contour == b.contour && std::abs(a.distance-b.distance) < hit_epsilon;
  }), hits.end());
  if (hits.empty()) return result;
  const auto closer = [&](const Hit& a, const Hit& b) {
    if (std::abs(a.distance-b.distance) <= hit_epsilon) return a.item > b.item; // topmost wins ties
    return kind == PropertyGraphNodeKind::raycast_farthest ? a.distance > b.distance : a.distance < b.distance;
  };
  const auto& hit = *std::min_element(hits.begin(), hits.end(), closer);
  const auto& item = items[hit.item];
  Point normal{-hit.tangent.y, hit.tangent.x};
  if (dot(normal, direction) > 0) normal = {-normal.x, -normal.y};
  auto& out = result.outputs;
  out["hit"] = true; out["position"] = hit.position; out["distance"] = hit.distance;
  out["normal"] = normal; out["tangent"] = hit.tangent; out["curve_u"] = hit.u;
  out["hit_count"] = static_cast<std::int64_t>(hits.size());
  out["contour"] = static_cast<std::int64_t>(hit.contour); out["object"] = item.owner.text();
  sample_appearance(result, item, *ctx.lengths.get(item.path, EvaluationQuality::preview), hit);
  return result;
}
} // namespace vecto::core
