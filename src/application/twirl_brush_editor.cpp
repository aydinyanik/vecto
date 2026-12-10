#include "vecto/core/editor_core.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/path_point_animation.hpp"
#include "vecto/core/pencil_commands.hpp"
#include "vecto/core/primitive_paths.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/geometry/pencil_fit.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace vecto::core {

// Twirl gesture state. Each eligible path keeps its authored contours; a segment
// the brush reaches becomes a dense polyline whose points, like the anchors under
// the brush, rotate around the brush center. Release refits only the runs that
// moved, so anchors and curves the brush never reached stay exact.
struct TwirlState final {
  struct Span final {
    std::vector<Point> points;            // interior points in path space
    std::vector<Uuid> anchors, segments;  // ids of those points and of the segments after them
    bool dense{}, changed{};
  };
  struct Target final {
    Uuid id;
    AffineTransform world, inverse;
    Rect bounds;  // world space; rotation never moves a point out of the brush
    PathIntent source;
    std::vector<std::vector<Point>> positions;  // per contour: current anchor positions
    std::vector<std::vector<bool>> moved;       // per contour: anchors the brush rotated
    std::vector<std::vector<Span>> spans;       // per contour: one per authored segment
    bool changed{};
  };
  Snapshot before;
  TwirlSettings settings;
  std::vector<Target> targets;
  std::size_t points{};
};

namespace {
// Dense points across one gesture; beyond this, stretched runs stop gaining points.
constexpr std::size_t kMaximumTwirlPoints = 250000;

ActionResult fail(std::string message) { return {false, std::move(message)}; }

bool overlaps(const Rect& a, const Rect& b) {
  return a.x <= b.x + b.width && b.x <= a.x + a.width && a.y <= b.y + b.height && b.y <= a.y + a.height;
}

bool selection_reaches(const Document& document, const std::vector<Uuid>& selection, const Uuid& path) {
  for (auto id = std::optional{path}; id; id = document.parent_of(*id))
    if (std::ranges::find(selection, *id) != selection.end()) return true;
  return false;
}

// Topology changes cannot be keyed, and rig-bound points follow their controllers.
bool twirlable(const Document& document, const PathIntent& path) {
  return !std::ranges::any_of(document.composed_read_animation_tracks(), [&](const AnimationTrack& track) {
           return track.owner == path.id && track.property.starts_with(kPathPointAnimationPrefix);
         }) &&
      !std::ranges::any_of(path.contours, [](const PathContourIntent& contour) {
        return std::ranges::any_of(contour.anchors, [](const PathAnchorIntent& anchor) { return anchor.binding.has_value(); });
      });
}

Point offset(Point point, const std::optional<Point>& handle) {
  return handle ? Point{point.x + handle->x, point.y + handle->y} : point;
}

Point cubic_at(const std::array<Point, 4>& c, double t) {
  const double u = 1.0 - t;
  const double a = u * u * u, b = 3.0 * u * u * t, d = 3.0 * u * t * t, e = t * t * t;
  return {a * c[0].x + b * c[1].x + d * c[2].x + e * c[3].x, a * c[0].y + b * c[1].y + d * c[2].y + e * c[3].y};
}

double distance(Point a, Point b) { return std::hypot(a.x - b.x, a.y - b.y); }

// Fits a moved run through its points; the run's end anchors stay where they are.
std::vector<std::array<Point, 4>> fit_run(const std::vector<Point>& points, bool closed, double tolerance) {
  std::vector<std::array<Point, 4>> cubics;
  if (points.size() >= 3) {
    std::vector<geometry::PencilSample> samples;
    samples.reserve(points.size() + 1);
    for (const auto& point : points) samples.push_back({point});
    if (closed) samples.push_back({points.front()});
    if (const auto fit = geometry::fit_pencil_cleanup_with_error(samples, tolerance, closed))
      for (const auto& cubic : fit.cubics) cubics.push_back({cubic.start, cubic.control1, cubic.control2, cubic.end});
  }
  if (cubics.empty()) {  // Too short to fit, or rejected: keep the polyline.
    for (std::size_t index = 0; index + 1 < points.size(); ++index)
      cubics.push_back({points[index], points[index], points[index + 1], points[index + 1]});
    if (closed && points.size() >= 2) cubics.push_back({points.back(), points.back(), points.front(), points.front()});
  }
  if (!cubics.empty() && !closed) {
    cubics.front()[0] = points.front();
    cubics.back()[3] = points.back();
  }
  return cubics;
}

std::optional<Point> handle_between(Point anchor, Point control) {
  const Point handle{control.x - anchor.x, control.y - anchor.y};
  return std::hypot(handle.x, handle.y) > 1e-9 ? std::optional{handle} : std::nullopt;
}

// A run end keeps its type: a smooth anchor stays smooth by aligning the new
// handle opposite the one it keeps.
void replace_handle(PathAnchorIntent& anchor, bool outgoing, Point control) {
  auto handle = handle_between(anchor.position, control);
  const auto& other = outgoing ? anchor.incoming : anchor.outgoing;
  if (handle && other && (anchor.type == PathPointType::smooth || anchor.type == PathPointType::symmetric)) {
    const double length = std::hypot(handle->x, handle->y), other_length = std::hypot(other->x, other->y);
    if (other_length > 1e-9) *handle = {-other->x / other_length * length, -other->y / other_length * length};
    anchor.type = PathPointType::smooth;
  }
  (outgoing ? anchor.outgoing : anchor.incoming) = handle;
}

PathAnchorIntent fitted_anchor(Point position, Point incoming, Point outgoing) {
  PathAnchorIntent anchor{make_uuid_v7(), position};
  anchor.incoming = handle_between(position, incoming);
  anchor.outgoing = handle_between(position, outgoing);
  anchor.type = PathPointType::corner;
  if (anchor.incoming && anchor.outgoing) {
    const double a = std::hypot(anchor.incoming->x, anchor.incoming->y), b = std::hypot(anchor.outgoing->x, anchor.outgoing->y);
    const double cross = (anchor.incoming->x * anchor.outgoing->y - anchor.incoming->y * anchor.outgoing->x) / (a * b);
    const double dot = (anchor.incoming->x * anchor.outgoing->x + anchor.incoming->y * anchor.outgoing->y) / (a * b);
    if (std::abs(cross) < 0.02 && dot < 0.0) anchor.type = PathPointType::smooth;
  }
  return anchor;
}

// The live path: dense spans are straight runs through their points.
PathIntent working_path(const TwirlState::Target& target) {
  auto path = target.source;
  for (std::size_t c = 0; c < path.contours.size(); ++c) {
    const auto& source = target.source.contours[c];
    const auto& spans = target.spans[c];
    const auto count = source.anchors.size();
    auto& contour = path.contours[c];
    contour.anchors.clear();
    contour.segments.clear();
    for (std::size_t j = 0; j < count; ++j) {
      auto anchor = source.anchors[j];
      anchor.position = target.positions[c][j];
      if ((j > 0 || source.closed) && spans[(j + count - 1) % count].dense) anchor.incoming.reset();
      if (j < spans.size() && spans[j].dense) anchor.outgoing.reset();
      contour.anchors.push_back(std::move(anchor));
      if (j >= spans.size()) continue;
      contour.segments.push_back(source.segments[j]);
      const auto& span = spans[j];
      for (std::size_t k = 0; k < span.points.size(); ++k) {
        contour.anchors.push_back({span.anchors[k], span.points[k]});
        contour.segments.push_back(span.segments[k]);
      }
    }
  }
  return path;
}

// Rebuilds a contour: unchanged spans keep their authored curves; each run of
// changed spans between anchors the brush did not move is refit as cubics.
PathContourIntent refit_contour(const PathContourIntent& source, const std::vector<Point>& positions,
    const std::vector<bool>& moved, const std::vector<TwirlState::Span>& spans, double tolerance) {
  if (std::ranges::none_of(spans, &TwirlState::Span::changed)) return source;
  const auto count = source.anchors.size();
  const auto segments = spans.size();
  const auto run_points = [&](std::size_t first, std::size_t length) {
    std::vector<Point> points{positions[first]};
    for (std::size_t step = 0; step < length; ++step) {
      const auto& span = spans[(first + step) % segments];
      points.insert(points.end(), span.points.begin(), span.points.end());
      if (!(source.closed && step + 1 == length && length == segments)) points.push_back(positions[(first + step + 1) % count]);
    }
    return points;
  };
  PathContourIntent result{source.id, {}, {}, source.closed};
  const auto start = source.closed
      ? static_cast<std::size_t>(std::ranges::find(moved, false) - moved.begin()) : std::size_t{0};
  if (start == count) {  // Every anchor turned: refit the whole closed outline.
    const auto cubics = fit_run(run_points(0, segments), true, tolerance);
    for (std::size_t k = 0; k < cubics.size(); ++k) {
      const auto& previous = cubics[(k + cubics.size() - 1) % cubics.size()];
      result.anchors.push_back(fitted_anchor(cubics[k][0], previous[2], cubics[k][1]));
      result.segments.push_back(k == 0 ? source.segments.front() : make_uuid_v7());
    }
    return result;
  }
  const auto authored = [&](std::size_t index) {
    auto anchor = source.anchors[index];
    anchor.position = positions[index];
    return anchor;
  };
  result.anchors.push_back(authored(start));
  for (std::size_t i = 0; i < segments;) {
    const auto first = (start + i) % segments;
    if (!spans[first].changed) {
      result.segments.push_back(source.segments[first]);
      if (!(source.closed && i + 1 == segments)) result.anchors.push_back(authored((first + 1) % count));
      ++i;
      continue;
    }
    std::size_t length = 1;
    while (i + length < segments && moved[(first + length) % count]) ++length;
    const auto cubics = fit_run(run_points(first, length), false, tolerance);
    replace_handle(result.anchors.back(), true, cubics.front()[1]);
    for (std::size_t k = 0; k < cubics.size(); ++k) {
      result.segments.push_back(k == 0 ? source.segments[first] : make_uuid_v7());
      if (k + 1 < cubics.size()) {
        result.anchors.push_back(fitted_anchor(cubics[k][3], cubics[k][2], cubics[k + 1][1]));
      } else if (source.closed && i + length == segments) {
        replace_handle(result.anchors.front(), false, cubics[k][2]);
      } else {
        result.anchors.push_back(authored((first + length) % count));
        replace_handle(result.anchors.back(), false, cubics[k][2]);
      }
    }
    i += length;
  }
  return result;
}
}  // namespace

ActionResult PencilCommands::begin_twirl(const TwirlSettings& settings) {
  if (twirl_) return fail("Twirl is already active");
  if (!std::isfinite(settings.size) || settings.size <= 0 || !std::isfinite(settings.rate) ||
      !std::isfinite(settings.detail) || !std::isfinite(settings.simplify))
    return fail("Twirl settings are invalid");
  const auto& document = editor_.session_.document;
  const auto* board = document.find_artboard(editor_.session_.active_artboard_id);
  if (!board) return fail("Twirl needs an active artboard");
  auto state = std::make_shared<TwirlState>();
  state->before = editor_.snapshot();
  state->settings = settings;
  const auto& sampled = editor_.session.evaluated_document();
  const auto& selection = editor_.session_.selection.ordered;
  // A selection limits the brush to the selected artwork.
  for (const auto& path : document.paths()) {
    const auto* owner = document.owning_artboard(path.id);
    if (!owner || owner->id != board->id || path.contours.empty() || !document.effective_visibility(path.id) ||
        document.effective_lock(path.id, LockScope::hierarchy) || document.effective_lock(path.id, LockScope::full_branch) ||
        !twirlable(document, path) || (!selection.empty() && !selection_reaches(document, selection, path.id)))
      continue;
    const auto world = sampled.world_matrix(path.id);
    const auto inverse_world = world ? inverse(*world) : std::nullopt;
    if (!inverse_world) continue;
    const auto bounds = transform_canonical_path(std::make_shared<const CanonicalPath>(make_editable_path(path)), *world);
    if (!bounds) continue;
    TwirlState::Target target{path.id, *world, *inverse_world, bounds->bounds, path, {}, {}, {}, false};
    for (const auto& contour : path.contours) {
      std::vector<Point> positions;
      for (const auto& anchor : contour.anchors) positions.push_back(anchor.position);
      target.positions.push_back(std::move(positions));
      target.moved.emplace_back(contour.anchors.size(), false);
      target.spans.emplace_back(contour.segments.size());
    }
    state->targets.push_back(std::move(target));
  }
  twirl_ = std::move(state);
  return {true, {}};
}

bool PencilCommands::twirling() const noexcept { return twirl_ != nullptr; }

ActionResult PencilCommands::twirl_at(Point world_center, double seconds, bool reverse) {
  if (!twirl_) return fail("Twirl is not active");
  auto& state = *twirl_;
  const double radius = state.settings.size * 0.5;
  // Positive rates turn counterclockwise on screen; world y points down.
  const double turn = -(reverse ? -1.0 : 1.0) * state.settings.rate * std::clamp(seconds, 0.0, 0.1) * std::numbers::pi / 180.0;
  if (turn == 0.0 || !std::isfinite(world_center.x) || !std::isfinite(world_center.y)) return {true, {}};
  const double spacing = state.settings.size / (8.0 * std::clamp(state.settings.detail, 1.0, 10.0));
  const Rect brush{world_center.x - radius, world_center.y - radius, radius * 2.0, radius * 2.0};
  auto& document = editor_.session_.document;
  bool changed{};
  for (auto& target : state.targets) {
    if (!overlaps(target.bounds, brush)) continue;
    const auto world = [&](Point point) { return transform_point(target.world, point); };
    const auto rotate = [&](Point& point) {
      const auto at = world(point);
      const double dx = at.x - world_center.x, dy = at.y - world_center.y;
      const double reach = (dx * dx + dy * dy) / (radius * radius);
      if (reach >= 1.0) return false;
      const double angle = turn * (1.0 - reach) * (1.0 - reach);  // fastest at the center
      const double cosine = std::cos(angle), sine = std::sin(angle);
      point = transform_point(target.inverse,
          {world_center.x + dx * cosine - dy * sine, world_center.y + dx * sine + dy * cosine});
      return true;
    };
    bool moved{};
    for (std::size_t c = 0; c < target.spans.size(); ++c) {
      const auto& source = target.source.contours[c];
      auto& positions = target.positions[c];
      auto& spans = target.spans[c];
      const auto count = positions.size();
      // A curve's control points bound it, so curves whose hull misses the brush stay authored.
      for (std::size_t s = 0; s < spans.size(); ++s) {
        auto& span = spans[s];
        if (span.dense) continue;
        const auto end = (s + 1) % count;
        const std::array<Point, 4> curve{positions[s], offset(positions[s], source.anchors[s].outgoing),
            offset(positions[end], source.anchors[end].incoming), positions[end]};
        double left = 1e300, top = 1e300, right = -1e300, bottom = -1e300, length{};
        for (std::size_t k = 0; k < 4; ++k) {
          const auto at = world(curve[k]);
          left = std::min(left, at.x); right = std::max(right, at.x);
          top = std::min(top, at.y); bottom = std::max(bottom, at.y);
          if (k > 0) length += distance(at, world(curve[k - 1]));
        }
        const double nearest_x = std::clamp(world_center.x, left, right), nearest_y = std::clamp(world_center.y, top, bottom);
        if (std::hypot(nearest_x - world_center.x, nearest_y - world_center.y) >= radius) continue;
        const auto pieces = static_cast<std::size_t>(std::clamp(std::ceil(length / spacing), 1.0, 4096.0));
        span.dense = true;
        for (std::size_t k = 1; k < pieces; ++k) {
          span.points.push_back(cubic_at(curve, static_cast<double>(k) / static_cast<double>(pieces)));
          span.anchors.push_back(make_uuid_v7());
          span.segments.push_back(make_uuid_v7());
        }
        state.points += pieces - 1;
      }
      std::vector<bool> turned(count);
      for (std::size_t j = 0; j < count; ++j) {
        if (!rotate(positions[j])) continue;
        turned[j] = target.moved[c][j] = true;
        moved = true;
      }
      for (std::size_t s = 0; s < spans.size(); ++s) {
        auto& span = spans[s];
        bool touched = turned[s] || turned[(s + 1) % count];
        for (auto& point : span.points) touched = rotate(point) || touched;
        if (!touched) continue;
        span.changed = moved = true;
        if (state.points >= kMaximumTwirlPoints) continue;
        // Twirling stretches the run; add points where neighbors drift apart.
        std::vector<Point> points;
        std::vector<Uuid> anchors, segments;
        auto previous = positions[s];
        const auto add_gap = [&](Point next) {
          const auto pieces = static_cast<std::size_t>(std::ceil(distance(world(previous), world(next)) / spacing));
          for (std::size_t k = 1; k < pieces && pieces > 1 && state.points < kMaximumTwirlPoints; ++k, ++state.points) {
            const double t = static_cast<double>(k) / static_cast<double>(pieces);
            points.push_back({previous.x + (next.x - previous.x) * t, previous.y + (next.y - previous.y) * t});
            anchors.push_back(make_uuid_v7());
            segments.push_back(make_uuid_v7());
          }
        };
        for (std::size_t k = 0; k < span.points.size(); ++k) {
          add_gap(span.points[k]);
          points.push_back(span.points[k]);
          anchors.push_back(std::move(span.anchors[k]));
          segments.push_back(std::move(span.segments[k]));
          previous = span.points[k];
        }
        add_gap(positions[(s + 1) % count]);
        span.points = std::move(points);
        span.anchors = std::move(anchors);
        span.segments = std::move(segments);
      }
    }
    if (!moved) continue;
    if (!document.replace_path(target.id, working_path(target))) return fail("Twirl could not edit a path");
    target.changed = changed = true;
    const double left = std::min(target.bounds.x, brush.x), top = std::min(target.bounds.y, brush.y);
    target.bounds = {left, top, std::max(target.bounds.x + target.bounds.width, brush.x + brush.width) - left,
        std::max(target.bounds.y + target.bounds.height, brush.y + brush.height) - top};
  }
  if (changed) editor_.evaluate();
  return {true, {}};
}

ActionResult PencilCommands::commit_twirl() {
  if (!twirl_) return fail("Twirl is not active");
  const auto state = std::move(twirl_);
  bool changed{};
  for (const auto& target : state->targets) {
    if (!target.changed) continue;
    const double scale = 1.0 / std::sqrt(std::max(std::abs(target.world.a * target.world.d - target.world.b * target.world.c), 1e-12));
    const double tolerance = std::max(0.01, state->settings.size * std::clamp(state->settings.simplify, 0.0, 100.0) * 1e-4) * scale;
    auto path = target.source;
    for (std::size_t c = 0; c < path.contours.size(); ++c)
      path.contours[c] = refit_contour(target.source.contours[c], target.positions[c], target.moved[c], target.spans[c], tolerance);
    if (!editor_.session_.document.replace_path(target.id, std::move(path))) {
      editor_.restore(state->before);
      return fail("Twirl could not refit a path");
    }
    changed = true;
  }
  if (!changed) return {true, {}};
  editor_.evaluate();
  editor_.push_history("Twirl", state->before);
  return {true, {}};
}

ActionResult PencilCommands::cancel_twirl() {
  if (!twirl_) return {true, {}};
  const auto state = std::move(twirl_);
  if (std::ranges::any_of(state->targets, &TwirlState::Target::changed)) editor_.restore(state->before);
  return {true, {}};
}

}  // namespace vecto::core
