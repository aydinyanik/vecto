#include "morph_topology.hpp"

#include "vecto/core/evaluator.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <limits>
#include <ranges>
#include <set>
#include <utility>

namespace vecto::core {
namespace {
struct Cubic final { Point start, c1, c2, end; };
struct CubicContour final { std::vector<Cubic> segments; bool closed{}; };

Point mix(Point a, Point b, double t) noexcept { return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t}; }

double cubic_component(double p0, double p1, double p2, double p3, double t) noexcept {
  const double u = 1.0 - t;
  return u * u * u * p0 + 3.0 * u * u * t * p1 + 3.0 * u * t * t * p2 + t * t * t * p3;
}

// One contour of a path as cubics; lines and quadratics are raised exactly.
std::optional<CubicContour> cubics(const CanonicalPath& path) {
  CubicContour result;
  Point current{}, start{};
  bool began{};
  for (const auto& element : path.elements) {
    switch (element.verb) {
      case PathVerb::move:
        if (began) return std::nullopt;
        current = start = element.points[0];
        began = true;
        break;
      case PathVerb::line:
        result.segments.push_back({current, mix(current, element.points[0], 1.0 / 3.0),
                                   mix(current, element.points[0], 2.0 / 3.0), element.points[0]});
        current = element.points[0];
        break;
      case PathVerb::quadratic:
        result.segments.push_back({current, mix(current, element.points[0], 2.0 / 3.0),
                                   mix(element.points[1], element.points[0], 2.0 / 3.0), element.points[1]});
        current = element.points[1];
        break;
      case PathVerb::cubic:
        result.segments.push_back({current, element.points[0], element.points[1], element.points[2]});
        current = element.points[2];
        break;
      case PathVerb::close:
        if (current != start)
          result.segments.push_back({current, mix(current, start, 1.0 / 3.0), mix(current, start, 2.0 / 3.0), start});
        result.closed = true;
        current = start;
        break;
    }
  }
  if (!began || result.segments.empty()) return std::nullopt;
  return result;
}

CubicContour aligned(CubicContour source, std::size_t, bool reverse) {
  if (!reverse) return source;
  std::ranges::reverse(source.segments);
  for (auto& piece : source.segments) piece = {piece.end, piece.c2, piece.c1, piece.start};
  return source;
}

std::pair<Cubic, Cubic> split_cubic(const Cubic& piece, double t) noexcept {
  const Point a = mix(piece.start, piece.c1, t), b = mix(piece.c1, piece.c2, t), c = mix(piece.c2, piece.end, t);
  const Point d = mix(a, b, t), e = mix(b, c, t), point = mix(d, e, t);
  return {{piece.start, a, d, point}, {point, e, c, piece.end}};
}

void include(Point point, Rect& bounds, bool& first) noexcept {
  if (first) {
    bounds = {point.x, point.y, 0.0, 0.0};
    first = false;
    return;
  }
  const double right = std::max(bounds.x + bounds.width, point.x);
  const double bottom = std::max(bounds.y + bounds.height, point.y);
  bounds.x = std::min(bounds.x, point.x);
  bounds.y = std::min(bounds.y, point.y);
  bounds.width = right - bounds.x;
  bounds.height = bottom - bounds.y;
}

void include_extrema(const Cubic& value, bool x_axis, Rect& bounds, bool& first) noexcept {
  const auto component = [x_axis](Point point) { return x_axis ? point.x : point.y; };
  const double p0 = component(value.start), p1 = component(value.c1);
  const double p2 = component(value.c2), p3 = component(value.end);
  const double a = -p0 + 3.0 * p1 - 3.0 * p2 + p3, b = 2.0 * (p0 - 2.0 * p1 + p2), c = p1 - p0;
  std::array<double, 2> roots{std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::quiet_NaN()};
  if (std::abs(a) <= 1.0e-14) {
    if (std::abs(b) > 1.0e-14) roots[0] = -c / b;
  } else if (const double discriminant = b * b - 4.0 * a * c; discriminant >= 0.0) {
    const double root = std::sqrt(discriminant);
    roots = {(-b - root) / (2.0 * a), (-b + root) / (2.0 * a)};
  }
  for (const double t : roots)
    if (t > 0.0 && t < 1.0)
      include({cubic_component(value.start.x, value.c1.x, value.c2.x, value.end.x, t),
               cubic_component(value.start.y, value.c1.y, value.c2.y, value.end.y, t)}, bounds, first);
}

// Twice the signed area of a closed contour (only its sign is used).
double contour_area(const CanonicalPath& path) {
  const auto contour = cubics(path);
  if (!contour || !contour->closed) return 0.0;
  double area{};
  for (const auto& c : contour->segments) {
    Point previous = c.start;
    for (int i = 1; i <= 8; ++i) {
      const double t = i / 8.0;
      const Point point{cubic_component(c.start.x, c.c1.x, c.c2.x, c.end.x, t),
                        cubic_component(c.start.y, c.c1.y, c.c2.y, c.end.y, t)};
      area += previous.x * point.y - point.x * previous.y;
      previous = point;
    }
  }
  return area;
}

// A sampled outline position: its cubic, the parameter on it and the point.
struct MorphOutlinePoint final {
  std::size_t segment{};
  double t{};
  Point point;
};

std::vector<MorphOutlinePoint> morph_outline_points(const CubicContour& contour, std::size_t per_segment) {
  std::vector<MorphOutlinePoint> points;
  for (std::size_t segment = 0; segment < contour.segments.size(); ++segment) {
    const auto& c = contour.segments[segment];
    for (std::size_t i = 0; i < per_segment; ++i) {
      const double t = double(i) / double(per_segment);
      points.push_back({segment, t, {cubic_component(c.start.x, c.c1.x, c.c2.x, c.end.x, t),
                                     cubic_component(c.start.y, c.c1.y, c.c2.y, c.end.y, t)}});
    }
  }
  return points;
}

bool morph_segments_cross(Point p, Point q, Point r, Point s) {
  const double d = (q.x - p.x) * (s.y - r.y) - (q.y - p.y) * (s.x - r.x);
  if (std::abs(d) < 1.0e-12) return false;
  const double t = ((r.x - p.x) * (s.y - r.y) - (r.y - p.y) * (s.x - r.x)) / d;
  const double v = ((r.x - p.x) * (q.y - p.y) - (r.y - p.y) * (q.x - p.x)) / d;
  return t > 1.0e-6 && t < 1.0 - 1.0e-6 && v > 1.0e-9 && v < 1.0 - 1.0e-9;
}

// The closed outline starting and ending at `at`, as cubics.
std::vector<Cubic> morph_outline_from(const CubicContour& contour, const MorphOutlinePoint& at) {
  std::vector<Cubic> result;
  const auto count = contour.segments.size();
  const auto [before, after] = split_cubic(contour.segments[at.segment], at.t);
  if (at.t > 0.0) result.push_back(after);
  else result.push_back(contour.segments[at.segment]);
  for (std::size_t i = 1; i < count; ++i) result.push_back(contour.segments[(at.segment + i) % count]);
  if (at.t > 0.0) result.push_back(before);
  return result;
}

Point morph_frame_position(Point p, Rect frame) {
  return {(p.x - frame.x) / std::max(frame.width, 1.0e-9), (p.y - frame.y) / std::max(frame.height, 1.0e-9)};
}

// A one-contour path of cubics, skipping zero-length pieces.
CanonicalPath morph_path_from(const std::vector<Cubic>& outline, bool closed, FillRule fill_rule) {
  CanonicalPath result;
  result.fill_rule = fill_rule;
  result.elements.push_back({PathVerb::move, {{outline.front().start, {}, {}}}});
  bool first = true;
  include(outline.front().start, result.bounds, first);
  for (const auto& segment : outline) {
    if (segment.start == segment.end && segment.c1 == segment.start && segment.c2 == segment.start) continue;
    result.elements.push_back({PathVerb::cubic, {{segment.c1, segment.c2, segment.end}}});
    include(segment.end, result.bounds, first);
    include_extrema(segment, true, result.bounds, first);
    include_extrema(segment, false, result.bounds, first);
  }
  if (result.elements.size() == 1)
    result.elements.push_back({PathVerb::cubic, {{outline.front().start, outline.front().start, outline.front().start}}});
  if (closed) {
    result.elements.back().points[2] = result.elements.front().points[0];
    result.elements.push_back({PathVerb::close, {}});
  }
  return result;
}

// Joins `piece` (a counter of `host`, or a separate outline) to `host` with a
// zero-width bridge, giving one outline with the same fill. Each candidate bridge
// runs from a piece point to its nearest host point; `placement` scores it from its
// midpoint in the host frame (0..1), and shorter bridges win ties. Bridges never
// cross `obstacles` or the piece. Returns the outline and the bridge midpoint.
std::optional<std::pair<CanonicalPath, Point>> morph_bridged(
    const CanonicalPath& host, const CanonicalPath& piece, bool counter,
    const std::function<double(Point, Point)>& placement, const std::vector<const CanonicalPath*>& obstacles) {
  const auto host_curve = cubics(host);
  auto piece_curve = cubics(piece);
  if (!host_curve || !piece_curve || !host_curve->closed || !piece_curve->closed) return std::nullopt;
  const bool same_turn = contour_area(host) * contour_area(piece) > 0;
  if (same_turn == counter) piece_curve = aligned(*piece_curve, 0, true);
  const auto host_points = morph_outline_points(*host_curve, std::max<std::size_t>(2, 512 / host_curve->segments.size()));
  const auto piece_points = morph_outline_points(*piece_curve, std::max<std::size_t>(2, 64 / piece_curve->segments.size()));
  const auto frame = host.bounds;
  const double scale = std::max({frame.width, frame.height, 1.0e-9});
  std::vector<std::vector<Point>> walls;
  for (const auto* obstacle : obstacles)
    if (const auto curve = cubics(*obstacle)) {
      auto& wall = walls.emplace_back();
      for (const auto& sample : morph_outline_points(*curve, 8)) wall.push_back(sample.point);
      if (!wall.empty()) wall.push_back(wall.front());
    }
  auto& piece_wall = walls.emplace_back();
  for (const auto& sample : piece_points) piece_wall.push_back(sample.point);
  piece_wall.push_back(piece_wall.front());
  double best = std::numeric_limits<double>::infinity();
  std::optional<std::pair<MorphOutlinePoint, MorphOutlinePoint>> bridge;
  for (const auto& to : piece_points) {
    const auto from = *std::ranges::min_element(host_points, {}, [&](const auto& sample) {
      return (sample.point.x - to.point.x) * (sample.point.x - to.point.x) +
             (sample.point.y - to.point.y) * (sample.point.y - to.point.y);
    });
    const double length = std::hypot(to.point.x - from.point.x, to.point.y - from.point.y);
    bool blocked{};
    for (const auto& wall : walls)
      for (std::size_t i = 0; i + 1 < wall.size() && !blocked; ++i)
        blocked = morph_segments_cross(from.point, to.point, wall[i], wall[i + 1]);
    if (blocked) continue;
    const double score = placement(morph_frame_position(from.point, frame), morph_frame_position(to.point, frame)) +
        0.25 * length / scale;
    if (score < best) { best = score; bridge = {from, to}; }
  }
  if (!bridge) return std::nullopt;
  const auto line = [](Point a, Point b) { return Cubic{a, mix(a, b, 1.0 / 3.0), mix(a, b, 2.0 / 3.0), b}; };
  std::vector<Cubic> outline = morph_outline_from(*host_curve, bridge->first);
  outline.push_back(line(bridge->first.point, bridge->second.point));
  for (const auto& segment : morph_outline_from(*piece_curve, bridge->second)) outline.push_back(segment);
  outline.push_back(line(bridge->second.point, bridge->first.point));
  return std::pair{morph_path_from(outline, true, host.fill_rule),
                   morph_frame_position(mix(bridge->first.point, bridge->second.point, .5), frame)};
}

double morph_cubic_length(const Cubic& c) {
  double length{};
  Point previous = c.start;
  for (int i = 1; i <= 16; ++i) {
    const double t = i / 16.0;
    const Point next{cubic_component(c.start.x, c.c1.x, c.c2.x, c.end.x, t),
                     cubic_component(c.start.y, c.c1.y, c.c2.y, c.end.y, t)};
    length += std::hypot(next.x - previous.x, next.y - previous.y);
    previous = next;
  }
  return length;
}

// Splits an open stroke at `fraction` of its length into the parts before and after.
std::pair<std::vector<Cubic>, std::vector<Cubic>> morph_split_stroke(const CubicContour& stroke, double fraction) {
  std::vector<double> lengths;
  double total{};
  for (const auto& segment : stroke.segments) total += lengths.emplace_back(morph_cubic_length(segment));
  double target = std::clamp(fraction, 0.0, 1.0) * total;
  std::pair<std::vector<Cubic>, std::vector<Cubic>> parts;
  for (std::size_t i = 0; i < stroke.segments.size(); ++i) {
    const auto& segment = stroke.segments[i];
    if (target > lengths[i] || !parts.second.empty()) {
      (parts.second.empty() && target > lengths[i] ? parts.first : parts.second).push_back(segment);
      target -= lengths[i];
      continue;
    }
    // Arc-length position inside this cubic, from its sampled length profile.
    double t = 1.0, walked{};
    Point previous = segment.start;
    for (int k = 1; k <= 64; ++k) {
      const double u = k / 64.0;
      const Point next{cubic_component(segment.start.x, segment.c1.x, segment.c2.x, segment.end.x, u),
                       cubic_component(segment.start.y, segment.c1.y, segment.c2.y, segment.end.y, u)};
      const double step = std::hypot(next.x - previous.x, next.y - previous.y);
      if (walked + step >= target) { t = (k - 1 + (step > 0 ? (target - walked) / step : 0.0)) / 64.0; break; }
      walked += step;
      previous = next;
    }
    const auto [before, after] = split_cubic(segment, t);
    parts.first.push_back(before);
    parts.second.push_back(after);
    target = std::numeric_limits<double>::infinity();
  }
  if (parts.first.empty()) parts.first.push_back({stroke.segments.front().start, stroke.segments.front().start,
                                                  stroke.segments.front().start, stroke.segments.front().start});
  if (parts.second.empty()) parts.second.push_back({stroke.segments.back().end, stroke.segments.back().end,
                                                    stroke.segments.back().end, stroke.segments.back().end});
  return parts;
}

std::vector<Cubic> morph_reversed(std::vector<Cubic> segments) {
  std::ranges::reverse(segments);
  for (auto& segment : segments) segment = {segment.end, segment.c2, segment.c1, segment.start};
  return segments;
}

}  // namespace

// An open stroke missing from some stops that starts near an end of a stroke present
// in every stop peels off that end instead of growing from a point: in the stops
// missing it, the neighbour is split where their lengths divide, and the tail beyond
// becomes the stroke (its joint end at the split). Strokes far from any end keep
// growing from a point.
void morph_split_strokes(std::vector<MorphContourTrack>& tracks) {
  const auto everywhere = [&](const MorphContourTrack& track) {
    return std::ranges::all_of(track.stops, [](const auto& stop) { return stop.has_value(); });
  };
  for (auto& piece : tracks) {
    if (piece.role != 0 || everywhere(piece)) continue;
    for (std::size_t missing = 0; missing < piece.stops.size(); ++missing) {
      if (piece.stops[missing]) continue;
      // The nearest stop with the stroke shows where it attaches.
      std::optional<std::size_t> shown;
      for (std::size_t distance = 1; !shown && distance < piece.stops.size(); ++distance) {
        if (missing >= distance && piece.stops[missing - distance]) shown = missing - distance;
        else if (missing + distance < piece.stops.size() && piece.stops[missing + distance]) shown = missing + distance;
      }
      if (!shown) break;
      const auto piece_curve = cubics(*piece.stops[*shown]);
      if (!piece_curve || piece_curve->closed) break;
      struct Joint { MorphContourTrack* host; bool host_end, piece_end; double distance, host_length; };
      std::optional<Joint> joint;
      for (auto& host : tracks) {
        if (&host == &piece || host.role != 0 || !everywhere(host) || host.parent != piece.parent) continue;
        const auto host_curve = cubics(*host.stops[*shown]);
        if (!host_curve || host_curve->closed) continue;
        double length{};
        for (const auto& segment : host_curve->segments) length += morph_cubic_length(segment);
        for (const bool host_end : {false, true})
          for (const bool piece_end : {false, true}) {
            const Point a = host_end ? host_curve->segments.back().end : host_curve->segments.front().start;
            const Point b = piece_end ? piece_curve->segments.back().end : piece_curve->segments.front().start;
            const double distance = std::hypot(a.x - b.x, a.y - b.y);
            if (!joint || distance < joint->distance) joint = Joint{&host, host_end, piece_end, distance, length};
          }
      }
      if (!joint) break;
      double piece_length{};
      for (const auto& segment : piece_curve->segments) piece_length += morph_cubic_length(segment);
      const auto bounds = joint->host->stops[*shown]->bounds;
      // Attached: the gap is small next to the neighbour and the stroke itself.
      if (joint->distance > 0.25 * std::max({bounds.width, bounds.height, piece_length})) break;
      const auto host_curve = cubics(*joint->host->stops[missing]);
      if (!host_curve || host_curve->closed) break;
      // The neighbour may be drawn the other way in this stop: its attached end is
      // the end in the same place within its bounds.
      const auto shown_curve = cubics(*joint->host->stops[*shown]);
      const auto place = [](Point p, Rect frame) { return morph_frame_position(p, frame); };
      const auto gap = [](Point a, Point b) { return std::hypot(a.x - b.x, a.y - b.y); };
      const auto here = joint->host->stops[missing]->bounds;
      const Point shown_start = place(shown_curve->segments.front().start, bounds);
      const Point shown_end = place(shown_curve->segments.back().end, bounds);
      const Point start = place(host_curve->segments.front().start, here), end = place(host_curve->segments.back().end, here);
      const bool flipped = gap(start, shown_end) + gap(end, shown_start) < gap(start, shown_start) + gap(end, shown_end);
      const bool attached_end = joint->host_end != flipped;
      const double share = piece_length / std::max(piece_length + joint->host_length, 1.0e-12);
      auto [front, back] = morph_split_stroke(*host_curve, attached_end ? 1.0 - share : share);
      // The tail at the attached end becomes the stroke; its joint end sits at the split.
      auto tail = attached_end ? std::move(back) : std::move(front);
      auto rest = attached_end ? std::move(front) : std::move(back);
      if (attached_end == joint->piece_end) tail = morph_reversed(std::move(tail));
      const auto fill_rule = joint->host->stops[missing]->fill_rule;
      joint->host->stops[missing] = morph_path_from(rest, false, fill_rule);
      piece.stops[missing] = morph_path_from(tail, false, fill_rule);
    }
    if (everywhere(piece)) piece.oriented = true;
  }
}

// A closed contour missing from some stops (a counter or a separate piece) joins a
// host contour present in every stop with a zero-width bridge in the stops where it
// exists, so it opens out of the host's outline instead of growing from a point
// across it. Counters join their container; separate pieces join the nearest piece
// under the same parent. Without a usable host or bridge it keeps growing from a
// point.
void morph_bridge_unmatched(std::vector<MorphContourTrack>& tracks, const std::vector<CanonicalPath>& sources,
                            const std::vector<bool>& allowed) {
  const auto everywhere = [&](std::size_t index) {
    return std::ranges::all_of(tracks[index].stops, [](const auto& stop) { return stop.has_value(); });
  };
  std::vector<bool> absorbed(tracks.size());
  for (std::size_t index = 0; index < tracks.size(); ++index) {
    const auto& track = tracks[index];
    if (!allowed[index] || track.role == 0 || everywhere(index) ||
        std::ranges::none_of(track.stops, [](const auto& stop) { return stop.has_value(); })) continue;
    const bool counter = track.role < 0 || (track.parent && tracks[*track.parent].role != track.role);
    std::optional<std::size_t> host;
    if (counter) {
      if (track.parent && everywhere(*track.parent) && !absorbed[*track.parent]) host = track.parent;
    } else {
      double nearest = std::numeric_limits<double>::infinity();
      for (std::size_t other = 0; other < tracks.size(); ++other) {
        if (other == index || absorbed[other] || tracks[other].role != track.role ||
            tracks[other].parent != track.parent || !everywhere(other)) continue;
        for (std::size_t stop = 0; stop < track.stops.size(); ++stop) {
          if (!track.stops[stop]) continue;
          const auto a = track.stops[stop]->bounds, b = tracks[other].stops[stop]->bounds;
          const double distance = std::hypot(a.x + a.width * .5 - b.x - b.width * .5, a.y + a.height * .5 - b.y - b.height * .5);
          if (distance < nearest) { nearest = distance; host = other; }
          break;
        }
      }
    }
    if (!host) continue;
    // Contents of the piece move to the host, which must precede them.
    if (std::ranges::any_of(std::views::iota(std::size_t{}, tracks.size()), [&](std::size_t child) {
          return tracks[child].parent == index && child < *host;
        })) continue;
    std::vector<std::optional<CanonicalPath>> merged(track.stops.size());
    std::optional<Point> previous;
    bool usable = true;
    for (std::size_t stop = 0; stop < track.stops.size() && usable; ++stop) {
      if (!track.stops[stop]) continue;
      // The bridge goes where the nearest stop missing the piece is empty, so the
      // piece opens where that drawing is already open. A stop right after another
      // bridged stop follows that bridge, so consecutive bridges correspond.
      std::optional<std::size_t> other;
      for (std::size_t distance = 1; !other && distance < track.stops.size(); ++distance) {
        if (stop >= distance && !track.stops[stop - distance]) other = stop - distance;
        else if (stop + distance < track.stops.size() && !track.stops[stop + distance]) other = stop + distance;
      }
      if (stop == 0 || !track.stops[stop - 1]) previous.reset();
      const auto& reference = sources[*other];
      const auto reference_frame = tracks[*host].stops[*other]->bounds;
      const auto placement = [&](Point from, Point to) {
        if (previous) {
          const Point middle = mix(from, to, .5);
          return std::hypot(middle.x - previous->x, middle.y - previous->y);
        }
        int filled{};
        for (int i = 1; i <= 7; ++i) {
          const Point p = mix(from, to, i / 8.0);
          filled += point_in_path(reference, {reference_frame.x + p.x * reference_frame.width,
                                              reference_frame.y + p.y * reference_frame.height});
        }
        return filled / 7.0;
      };
      std::vector<const CanonicalPath*> obstacles;
      for (std::size_t neighbour = 0; neighbour < tracks.size(); ++neighbour)
        if (neighbour != index && neighbour != *host && !absorbed[neighbour] && tracks[neighbour].stops[stop])
          obstacles.push_back(&*tracks[neighbour].stops[stop]);
      auto bridged = morph_bridged(*tracks[*host].stops[stop], *track.stops[stop], counter, placement, obstacles);
      usable = bridged.has_value();
      if (bridged) { merged[stop] = std::move(bridged->first); previous = bridged->second; }
    }
    if (!usable) continue;
    for (std::size_t stop = 0; stop < track.stops.size(); ++stop)
      if (merged[stop]) tracks[*host].stops[stop] = std::move(merged[stop]);
    for (auto& child : tracks) if (child.parent == index) child.parent = host;
    absorbed[index] = true;
  }
  // Drop absorbed tracks and renumber parents.
  std::vector<std::size_t> renumbered(tracks.size());
  std::size_t kept{};
  for (std::size_t index = 0; index < tracks.size(); ++index) renumbered[index] = absorbed[index] ? 0 : kept++;
  std::vector<MorphContourTrack> result;
  for (std::size_t index = 0; index < tracks.size(); ++index) {
    if (absorbed[index]) continue;
    result.push_back(std::move(tracks[index]));
    if (result.back().parent) result.back().parent = renumbered[*result.back().parent];
  }
  tracks = std::move(result);
}
// Crossings in sampled in-betweens of compiled stops: an outline folding over itself
// or two outlines crossing (a counter leaving its letter). Sampled linearly at seven
// frames per stop pair, cubics flattened to four chords, with a uniform grid so the
// work stays near linear.
std::size_t morph_crossings(const std::vector<CanonicalPath>& stops) {
  struct Chord final { Point a, b; std::size_t contour, index, count; };
  std::size_t total{};
  std::vector<Chord> chords;
  for (std::size_t pair = 0; pair + 1 < stops.size(); ++pair)
    for (int frame = 1; frame <= 7; ++frame) {
      const double t = frame / 8.0;
      chords.clear();
      std::size_t contour{}, first{};
      Point current{};
      Rect bounds{};
      bool initial = true;
      const auto point = [&](std::size_t e, std::size_t p) {
        return mix(stops[pair].elements[e].points[p], stops[pair + 1].elements[e].points[p], t);
      };
      for (std::size_t e = 0; e < stops[pair].elements.size(); ++e) {
        const auto verb = stops[pair].elements[e].verb;
        if (verb == PathVerb::move) {
          for (auto it = chords.begin() + std::ptrdiff_t(first); it != chords.end(); ++it) it->count = chords.size() - first;
          if (e > 0) ++contour;
          first = chords.size();
          current = point(e, 0);
        } else if (verb == PathVerb::cubic) {
          const Cubic c{current, point(e, 0), point(e, 1), point(e, 2)};
          Point previous = current;
          for (int i = 1; i <= 4; ++i) {
            const double u = i / 4.0;
            const Point next{cubic_component(c.start.x, c.c1.x, c.c2.x, c.end.x, u),
                             cubic_component(c.start.y, c.c1.y, c.c2.y, c.end.y, u)};
            chords.push_back({previous, next, contour, chords.size() - first, 0});
            include(next, bounds, initial);
            previous = next;
          }
          current = c.end;
        }
      }
      for (auto it = chords.begin() + std::ptrdiff_t(first); it != chords.end(); ++it) it->count = chords.size() - first;
      if (chords.empty()) continue;
      constexpr int cells = 32;
      const double width = std::max(bounds.width, 1.0e-9) / cells, height = std::max(bounds.height, 1.0e-9) / cells;
      std::vector<std::vector<std::size_t>> grid(cells * cells);
      for (std::size_t i = 0; i < chords.size(); ++i) {
        const auto cell = [&](double v, double origin, double size) { return std::clamp(int((v - origin) / size), 0, cells - 1); };
        const int x0 = cell(std::min(chords[i].a.x, chords[i].b.x), bounds.x, width), x1 = cell(std::max(chords[i].a.x, chords[i].b.x), bounds.x, width);
        const int y0 = cell(std::min(chords[i].a.y, chords[i].b.y), bounds.y, height), y1 = cell(std::max(chords[i].a.y, chords[i].b.y), bounds.y, height);
        for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) grid[std::size_t(y * cells + x)].push_back(i);
      }
      std::set<std::pair<std::size_t, std::size_t>> seen;
      for (const auto& bucket : grid)
        for (std::size_t m = 0; m < bucket.size(); ++m)
          for (std::size_t n = m + 1; n < bucket.size(); ++n) {
            const auto& a = chords[bucket[m]];
            const auto& b = chords[bucket[n]];
            if (a.contour == b.contour) {
              const auto gap = a.index > b.index ? a.index - b.index : b.index - a.index;
              if (gap < 2 || gap + 1 >= a.count) continue;
            }
            if (morph_segments_cross(a.a, a.b, b.a, b.b) && seen.emplace(bucket[m], bucket[n]).second) ++total;
          }
    }
  return total;
}
// Mean squared travel of every point between consecutive stops, relative to the
// drawing size: how far the correspondence moves the outline.
double morph_travel(const std::vector<CanonicalPath>& stops) {
  Rect bounds{};
  bool first = true;
  for (const auto& stop : stops) for (const auto& element : stop.elements)
    for (std::size_t p = 0; p < (element.verb == PathVerb::cubic ? 3U : element.verb == PathVerb::move ? 1U : 0U); ++p)
      include(element.points[p], bounds, first);
  const double scale = std::max({bounds.width, bounds.height, 1.0e-9});
  double total{};
  std::size_t count{};
  for (std::size_t pair = 0; pair + 1 < stops.size(); ++pair)
    for (std::size_t e = 0; e < stops[pair].elements.size(); ++e) {
      const auto& a = stops[pair].elements[e];
      const auto& b = stops[pair + 1].elements[e];
      for (std::size_t p = 0; p < (a.verb == PathVerb::cubic ? 3U : a.verb == PathVerb::move ? 1U : 0U); ++p) {
        total += ((b.points[p].x - a.points[p].x) * (b.points[p].x - a.points[p].x) +
                  (b.points[p].y - a.points[p].y) * (b.points[p].y - a.points[p].y)) / (scale * scale);
        ++count;
      }
    }
  return count ? total / double(count) : 0.0;
}
}  // namespace vecto::core
