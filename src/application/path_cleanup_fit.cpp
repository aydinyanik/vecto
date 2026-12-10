#include "path_cleanup_fit.hpp"

#include "vecto/core/document_algorithms.hpp"
#include "vecto/geometry/pencil_fit.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <numbers>
#include <utility>

namespace vecto::core {
namespace {

bool finite_affine(const AffineTransform& value) noexcept {
  return is_finite(value.a) && is_finite(value.b) &&
      is_finite(value.c) && is_finite(value.d) &&
      is_finite(value.tx) && is_finite(value.ty);
}

Point add(Point left, Point right) noexcept {
  return {left.x + right.x, left.y + right.y};
}
Point subtract(Point left, Point right) noexcept {
  return {left.x - right.x, left.y - right.y};
}
Point scale(Point value, double amount) noexcept {
  return {value.x * amount, value.y * amount};
}
Point cubic_point(Point p0, Point p1, Point p2, Point p3, double t) noexcept {
  const double u = 1.0 - t;
  return add(add(scale(p0, u * u * u), scale(p1, 3.0 * u * u * t)),
             add(scale(p2, 3.0 * u * t * t), scale(p3, t * t * t)));
}


// Sharp corners measured on the curve itself, whatever the anchor types say:
// samples where the direction turns at least `angle` degrees within about a
// screen pixel on each side. Round bends turn gradually and stay below it.
// Closed samples are a ring without the repeated start.
std::vector<std::size_t> sharp_corner_samples(
    const std::vector<geometry::PencilSample>& samples, bool closed, double angle) {
  constexpr double reach = 1.0;
  const std::size_t count = samples.size();
  std::vector<std::size_t> corners;
  if (count < 3) return corners;
  const double threshold = std::cos(std::clamp(angle, 1.0, 179.0) * std::numbers::pi / 180.0);
  const auto neighbour = [&](std::size_t index, bool ahead) -> std::optional<std::size_t> {
    double travelled = 0;
    std::size_t current = index;
    for (std::size_t step = 1; step < count; ++step) {
      if (!closed && (ahead ? current + 1 >= count : current == 0)) return std::nullopt;
      const std::size_t next = ahead ? (current + 1) % count : (current + count - 1) % count;
      travelled += std::hypot(samples[next].position.x - samples[current].position.x,
                              samples[next].position.y - samples[current].position.y);
      current = next;
      if (travelled >= reach) return current;
    }
    return std::nullopt;
  };
  std::vector<double> turn(count, 1.0);  // cosine of the direction change
  for (std::size_t index = 0; index < count; ++index) {
    const auto back = neighbour(index, false), ahead = neighbour(index, true);
    if (!back || !ahead) continue;
    const Point in = subtract(samples[index].position, samples[*back].position);
    const Point out = subtract(samples[*ahead].position, samples[index].position);
    const double lengths = std::hypot(in.x, in.y) * std::hypot(out.x, out.y);
    if (lengths > 1e-12) turn[index] = (in.x * out.x + in.y * out.y) / lengths;
  }
  // One corner per run of sharp samples: the sharpest.
  for (std::size_t index = 0; index < count; ++index) {
    if (turn[index] > threshold) continue;
    const bool run_start = closed ? turn[(index + count - 1) % count] > threshold : index == 0 || turn[index - 1] > threshold;
    if (!run_start) continue;
    std::size_t best = index;
    for (std::size_t step = 1; step < count; ++step) {
      const std::size_t next = closed ? (index + step) % count : index + step;
      if (next >= count || turn[next] > threshold) break;
      if (turn[next] < turn[best]) best = next;
    }
    corners.push_back(best);
  }
  if (corners.empty() && closed && std::ranges::all_of(turn, [&](double value) { return value <= threshold; }))
    corners.push_back(static_cast<std::size_t>(std::ranges::min_element(turn) - turn.begin()));
  std::ranges::sort(corners);
  corners.erase(std::unique(corners.begin(), corners.end()), corners.end());
  return corners;
}

struct CleanupFit final {
  std::vector<geometry::FittedPencilCubic> cubics;
  std::vector<bool> corner_start;  // per cubic: its start anchor is a kept corner
  std::string error;
};

// Fits each span between kept corners on its own, so the corners stay sharp.
// `bounds` are sample indices: the spans' ends, including the contour's ends.
CleanupFit fit_cleanup_spans(const std::vector<geometry::PencilSample>& samples,
                             const std::vector<std::size_t>& bounds,
                             const std::vector<bool>& bound_is_corner, double error) {
  CleanupFit result;
  for (std::size_t span = 0; span + 1 < bounds.size(); ++span) {
    const std::vector<geometry::PencilSample> part(samples.begin() + static_cast<std::ptrdiff_t>(bounds[span]),
                                                   samples.begin() + static_cast<std::ptrdiff_t>(bounds[span + 1]) + 1);
    auto fit = geometry::fit_pencil_cleanup_with_error(part, error, false);
    if (!fit) { result.error = fit.error; return result; }
    for (std::size_t index = 0; index < fit.cubics.size(); ++index) {
      result.cubics.push_back(fit.cubics[index]);
      result.corner_start.push_back(index == 0 && bound_is_corner[span]);
    }
  }
  return result;
}

// Screen samples along `count` segments from anchor `first`, wrapping on closed
// contours. Corner measuring (`dense`) needs samples about a pixel apart on short
// segments.
std::vector<geometry::PencilSample> contour_samples(const PathContourIntent& contour,
    std::size_t first, std::size_t count, AffineTransform local_to_screen, bool dense) {
  std::vector<geometry::PencilSample> samples;
  samples.reserve(count * 12 + 1);
  const std::size_t anchors = contour.anchors.size();
  for (std::size_t segment = 0; segment < count; ++segment) {
    const auto& start = contour.anchors[(first + segment) % anchors];
    const auto& end = contour.anchors[(first + segment + 1) % anchors];
    const Point p0 = start.position;
    const Point p1 = start.outgoing ? add(p0, *start.outgoing) : p0;
    const Point p3 = end.position;
    const Point p2 = end.incoming ? add(p3, *end.incoming) : p3;
    std::size_t subdivisions = 12;
    if (dense) {
      const Point s0 = transform_point(local_to_screen, p0), s1 = transform_point(local_to_screen, p1);
      const Point s2 = transform_point(local_to_screen, p2), s3 = transform_point(local_to_screen, p3);
      const double hull = std::hypot(s1.x - s0.x, s1.y - s0.y) + std::hypot(s2.x - s1.x, s2.y - s1.y) +
          std::hypot(s3.x - s2.x, s3.y - s2.y);
      subdivisions = static_cast<std::size_t>(std::clamp(std::ceil(hull / 0.75), 12.0, 256.0));
    }
    if (segment == 0)
      samples.push_back({transform_point(local_to_screen, p0), 1.0, false});
    for (std::size_t step = 1; step <= subdivisions; ++step) {
      const double t = static_cast<double>(step) /
          static_cast<double>(subdivisions);
      samples.push_back({transform_point(local_to_screen,
          cubic_point(p0, p1, p2, p3, t)), 1.0, false});
    }
  }
  return samples;
}

// Fits the samples with fewer than `anchor_limit` anchors, loosening the error until
// the fit reduces. Keep Corners fits the spans between sharp corners separately; a
// closed ring is rotated to start at a corner. Fitter failures set `error`.
std::optional<CleanupFit> reduce_fit(std::vector<geometry::PencilSample>& samples, bool closed,
    std::optional<double> corner_angle, double cleanup, std::size_t anchor_limit, std::string& error) {
  std::vector<std::size_t> bounds;
  std::vector<bool> bound_is_corner;
  if (corner_angle) {
    if (closed) samples.pop_back();
    auto corners = sharp_corner_samples(samples, closed, *corner_angle);
    if (closed) {
      if (!corners.empty()) {
        const auto first = corners.front();
        std::ranges::rotate(samples, samples.begin() + static_cast<std::ptrdiff_t>(first));
        for (auto& corner : corners) corner -= first;
      }
      samples.push_back(samples.front());
    }
    if (!corners.empty()) {
      if (closed) {
        bounds = corners;
        bound_is_corner.assign(corners.size(), true);
        bounds.push_back(samples.size() - 1);
        bound_is_corner.push_back(true);
      } else {
        bounds.push_back(0);
        bound_is_corner.push_back(false);
        for (const auto corner : corners) {
          if (corner == 0 || corner + 1 >= samples.size()) continue;
          bounds.push_back(corner);
          bound_is_corner.push_back(true);
        }
        bounds.push_back(samples.size() - 1);
        bound_is_corner.push_back(false);
      }
    }
  }
  double tolerance = geometry::pencil_cleanup_error_pixels(cleanup);
  for (std::size_t attempt = 0; attempt < 12; ++attempt) {
    CleanupFit trial;
    if (bounds.size() >= 2) {
      trial = fit_cleanup_spans(samples, bounds, bound_is_corner, tolerance);
    } else {
      auto whole = geometry::fit_pencil_cleanup_with_error(samples, tolerance, closed);
      trial.error = whole.error;
      trial.cubics = std::move(whole.cubics);
      trial.corner_start.assign(trial.cubics.size(), false);
    }
    if (!trial.error.empty()) {
      error = std::move(trial.error);
      return std::nullopt;
    }
    const std::size_t anchor_count = trial.cubics.size() + (closed ? 0U : 1U);
    if (anchor_count >= 2 && anchor_count < anchor_limit) return trial;
    if (anchor_count < 2) break;
    tolerance *= 1.35;
  }
  return std::nullopt;
}

// The fitted cubics as local anchors, both ends included. Interior fits stay intact
// and link without equalizing handle lengths; kept corners keep independent handles.
std::vector<PathAnchorIntent> fitted_anchors(const CleanupFit& fitted, const AffineTransform& screen_to_local) {
  const auto local = [&](Point screen) { return transform_point(screen_to_local, screen); };
  std::vector<PathAnchorIntent> anchors;
  anchors.reserve(fitted.cubics.size() + 1);
  anchors.push_back(fitted_anchor(local(fitted.cubics.front().start)));
  for (const auto& cubic : fitted.cubics) {
    const Point start = local(cubic.start);
    const Point end = local(cubic.end);
    anchors.back().outgoing = subtract(local(cubic.control1), start);
    auto anchor = fitted_anchor(end);
    anchor.incoming = subtract(local(cubic.control2), end);
    anchors.push_back(std::move(anchor));
  }
  for (std::size_t index = 0; index < anchors.size(); ++index)
    anchors[index].type = index < fitted.corner_start.size() && fitted.corner_start[index]
        ? PathPointType::corner : PathPointType::smooth;
  return anchors;
}

// A kept anchor at the end of a refit run takes the fitted handle on the run's side.
// A smooth or symmetric anchor keeps that handle's direction so the join stays as smooth
// as it was; the handle lengths may now differ, so symmetric becomes smooth. A sharp
// anchor that gains a handle becomes a corner.
void join_refit_handle(PathAnchorIntent& anchor, bool outgoing, Point fitted) {
  auto& handle = outgoing ? anchor.outgoing : anchor.incoming;
  const auto& opposite = outgoing ? anchor.incoming : anchor.outgoing;
  const double length = std::hypot(fitted.x, fitted.y);
  const bool linked = anchor.type == PathPointType::smooth || anchor.type == PathPointType::symmetric;
  std::optional<Point> direction;
  if (linked && opposite && std::hypot(opposite->x, opposite->y) > 1.0e-12)
    direction = scale(*opposite, -1.0 / std::hypot(opposite->x, opposite->y));
  else if (linked && handle && std::hypot(handle->x, handle->y) > 1.0e-12)
    direction = scale(*handle, 1.0 / std::hypot(handle->x, handle->y));
  handle = direction ? scale(*direction, length) : fitted;
  if (anchor.type == PathPointType::symmetric) anchor.type = PathPointType::smooth;
  if (anchor.type == PathPointType::sharp && length > 1.0e-12) anchor.type = PathPointType::corner;
}

// Refits each run of selected anchors between kept anchors. `selected` marks the anchors
// that may be replaced; at least one anchor is kept. Returns whether any run reduced.
bool refit_selected_runs(PathContourIntent& contour, const std::vector<bool>& selected, double cleanup,
    AffineTransform local_to_screen, const AffineTransform& screen_to_local, std::optional<double> corner_angle,
    std::vector<Uuid>& refit_anchors, std::string& error) {
  const std::size_t count = contour.anchors.size();
  std::vector<std::size_t> kept;
  for (std::size_t index = 0; index < count; ++index)
    if (!selected[index]) kept.push_back(index);
  struct Run final {
    std::size_t segments{};
    std::optional<std::vector<PathAnchorIntent>> interior;  // engaged when refit
  };
  auto anchors = contour.anchors;  // kept anchors take the refit runs' handles
  const std::size_t span_count = contour.closed ? kept.size() : kept.size() - 1;
  std::vector<Run> runs;
  runs.reserve(span_count);
  bool reduced = false;
  for (std::size_t span = 0; span < span_count; ++span) {
    const std::size_t first = kept[span], last = kept[(span + 1) % kept.size()];
    Run run{contour.closed ? (kept.size() == 1 ? count : (last + count - first) % count) : last - first, {}};
    if (run.segments >= 2) {
      auto samples = contour_samples(contour, first, run.segments, local_to_screen, corner_angle.has_value());
      const auto fit = reduce_fit(samples, false, corner_angle, cleanup, run.segments + 1, error);
      if (!error.empty()) return false;
      if (fit) {
        auto fitted = fitted_anchors(*fit, screen_to_local);
        join_refit_handle(anchors[first], true, *fitted.front().outgoing);
        join_refit_handle(anchors[last], false, *fitted.back().incoming);
        run.interior.emplace(std::make_move_iterator(fitted.begin() + 1), std::make_move_iterator(fitted.end() - 1));
        for (const auto& anchor : *run.interior) refit_anchors.push_back(anchor.id);
        reduced = true;
      }
    }
    runs.push_back(std::move(run));
  }
  if (!reduced) return false;
  PathContourIntent result;
  result.id = contour.id;
  result.closed = contour.closed;
  for (std::size_t span = 0; span < kept.size(); ++span) {
    const std::size_t first = kept[span];
    result.anchors.push_back(anchors[first]);
    if (span >= span_count) break;
    const auto& run = runs[span];
    if (run.interior) {
      result.anchors.insert(result.anchors.end(), run.interior->begin(), run.interior->end());
      for (std::size_t segment = 0; segment <= run.interior->size(); ++segment)
        result.segments.push_back(make_uuid_v7());
      continue;
    }
    for (std::size_t segment = 0; segment < run.segments; ++segment) {
      result.segments.push_back(contour.segments[(first + segment) % count]);
      if (segment + 1 < run.segments) result.anchors.push_back(anchors[(first + segment + 1) % count]);
    }
  }
  // A closed contour keeps its original start when that anchor survives.
  if (result.closed) {
    const auto start = std::ranges::find(result.anchors, contour.anchors.front().id, &PathAnchorIntent::id);
    const auto offset = start == result.anchors.end() ? 0 : start - result.anchors.begin();
    std::ranges::rotate(result.anchors, result.anchors.begin() + offset);
    std::ranges::rotate(result.segments, result.segments.begin() + offset);
  }
  contour = std::move(result);
  return true;
}

}  // namespace

PathAnchorIntent fitted_anchor(Point position) {
  PathAnchorIntent anchor;
  anchor.id = make_uuid_v7();
  anchor.position = position;
  anchor.type = PathPointType::corner;
  return anchor;
}

void smooth_fitted_closure(PathContourIntent& contour) noexcept {
  // The fitter treats the closure as two endpoints. Smooth only that join,
  // preserving each handle's fitted length and the anchor's position.
  auto& seam = contour.anchors.front();
  const double incoming_length = std::hypot(seam.incoming->x, seam.incoming->y);
  const double outgoing_length = std::hypot(seam.outgoing->x, seam.outgoing->y);
  if (incoming_length > 1.0e-12 && outgoing_length > 1.0e-12) {
    const Point direction = subtract(scale(*seam.outgoing, 1.0 / outgoing_length),
                                     scale(*seam.incoming, 1.0 / incoming_length));
    const double magnitude = std::hypot(direction.x, direction.y);
    const Point tangent = magnitude > 1.0e-12
        ? scale(direction, 1.0 / magnitude)
        : scale(*seam.outgoing, 1.0 / outgoing_length);
    seam.incoming = scale(tangent, -incoming_length);
    seam.outgoing = scale(tangent, outgoing_length);
  }
  seam.type = PathPointType::smooth;
}

CleanupCandidate make_cleanup_candidate(const PathIntent& source, double cleanup,
    AffineTransform local_to_screen, std::optional<double> corner_angle,
    std::span<const Uuid> selected_anchors) {
  const auto screen_to_local = inverse(local_to_screen);
  if (!is_finite(cleanup) || !finite_affine(local_to_screen) || !screen_to_local ||
      (corner_angle && !is_finite(*corner_angle)))
    return {std::nullopt, "Cleanup transform or amount is invalid", {}};
  auto replacement = source;
  bool reduced_topology = false;
  std::vector<Uuid> refit_anchors;
  std::string error;
  for (auto& contour : replacement.contours) {
    if (contour.anchors.size() < 2 || contour.segments.empty()) continue;
    std::vector<bool> selected(contour.anchors.size(), true);
    if (!selected_anchors.empty()) {
      for (std::size_t index = 0; index < contour.anchors.size(); ++index)
        selected[index] = std::ranges::find(selected_anchors, contour.anchors[index].id) != selected_anchors.end();
      if (!contour.closed) selected.front() = selected.back() = false;
      if (std::ranges::none_of(selected, [](bool value) { return value; })) continue;
      if (!contour.closed || !std::ranges::all_of(selected, [](bool value) { return value; })) {
        if (refit_selected_runs(contour, selected, cleanup, local_to_screen, *screen_to_local, corner_angle,
                                refit_anchors, error))
          reduced_topology = true;
        if (!error.empty()) return {std::nullopt, std::move(error), {}};
        continue;
      }
    }
    auto samples = contour_samples(contour, 0, contour.segments.size(), local_to_screen, corner_angle.has_value());
    const auto fitted = reduce_fit(samples, contour.closed, corner_angle, cleanup, contour.anchors.size(), error);
    if (!error.empty()) return {std::nullopt, std::move(error), {}};
    if (!fitted) continue;
    PathContourIntent cleaned;
    cleaned.id = contour.id;
    cleaned.closed = contour.closed;
    cleaned.anchors = fitted_anchors(*fitted, *screen_to_local);
    for (std::size_t segment = 0; segment < fitted->cubics.size(); ++segment)
      cleaned.segments.push_back(make_uuid_v7());
    if (cleaned.closed) {
      cleaned.anchors.front().incoming = cleaned.anchors.back().incoming;
      cleaned.anchors.pop_back();
      if (!fitted->corner_start.front()) smooth_fitted_closure(cleaned);
    }
    if (cleaned.anchors.size() < contour.anchors.size()) {
      // Selecting every anchor of a closed contour refits it whole.
      if (!selected_anchors.empty())
        for (const auto& anchor : cleaned.anchors) refit_anchors.push_back(anchor.id);
      contour = std::move(cleaned);
      reduced_topology = true;
    }
  }
  if (!reduced_topology)
    return {std::nullopt, selected_anchors.empty() ? "The path is already clean at this amount"
                                                   : "The selected points are already clean at this amount", {}};
  return {std::move(replacement), {}, std::move(refit_anchors)};
}

}  // namespace vecto::core
