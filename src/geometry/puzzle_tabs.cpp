#include "puzzle_internal.hpp"

#include "point_math.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <unordered_map>

namespace vecto::geometry::puzzle_detail {
namespace {

using point_math::add;
using point_math::cross;
using point_math::dot;
using point_math::length;
using point_math::mul;
using point_math::sub;

constexpr std::array<double, 3> kTabScales{1.0, 0.75, 0.5};
// Fraction of the edge kept straight at each end, so tabs never reach a corner.
constexpr double kEndMargin = 0.08;
// A tab narrower than this fraction of the puzzle's typical tab is removed rather than
// drawn as a tiny knob (on short edges, or after shrinking to fit).
constexpr double kMinimumTabFraction = 0.6;
// Quarter-ellipse handle length.
constexpr double kArc = 0.5523;

// Shoulder half-width of the classic tab in knob widths.
double classic_shoulder(double neck) {
  return neck * 0.5 + 0.3;
}

// Maps tab-local (u along the chord, v towards the knob) into the edge frame.
struct TabFrame final {
  Point origin{};
  Point along{};
  Point across{};

  [[nodiscard]] Point map(double u, double v) const {
    return add(origin, add(mul(along, u), mul(across, v)));
  }
};

// Rounded knob on a neck, symmetric about the tab axis. Units are knob widths;
// the base runs from -shoulder to +shoulder along the chord.
std::vector<EdgeSegment> classic_tab(Point p0, Point p1, double side, double neck,
                                     double height) {
  const double shoulder = classic_shoulder(neck);
  const Point chord = sub(p1, p0);
  const double chord_length = length(chord);
  const double width = chord_length / (2.0 * shoulder);
  const Point unit = mul(chord, 1.0 / chord_length);
  const Point normal{-unit.y, unit.x};
  const TabFrame frame{point_math::midpoint(p0, p1), mul(unit, width), mul(normal, width * side)};
  const double n = neck * 0.5;
  const double h = height;
  const double neck_y = 0.3 * h;
  const double radius_y = 0.38 * h;
  const double head_y = h - radius_y;
  const double flare = 0.6 * (shoulder - n);
  const auto cubic = [&](double x1, double y1, double x2, double y2, double x3, double y3) {
    return EdgeSegment{true, frame.map(x1, y1), frame.map(x2, y2), frame.map(x3, y3)};
  };
  std::vector<EdgeSegment> segments;
  segments.push_back(cubic(-shoulder + flare, 0.0, -n, neck_y - 0.25 * h, -n, neck_y));
  segments.push_back(cubic(-n, neck_y + 0.15 * h, -0.5, head_y - 0.18 * h, -0.5, head_y));
  segments.push_back(cubic(-0.5, head_y + kArc * radius_y, -0.5 * kArc, h, 0.0, h));
  segments.push_back(cubic(0.5 * kArc, h, 0.5, head_y + kArc * radius_y, 0.5, head_y));
  segments.push_back(cubic(0.5, head_y - 0.18 * h, n, neck_y + 0.15 * h, n, neck_y));
  segments.push_back(cubic(n, neck_y - 0.25 * h, shoulder - flare, 0.0, shoulder, 0.0));
  // The last anchor is exactly p1 so the edge continues without a seam.
  segments.back().end = p1;
  return segments;
}

// A Custom profile normalized so its first point is (0, 0) and its last (1, 0).
struct Profile final {
  std::vector<EdgeSegment> segments;
};

std::optional<Profile> make_profile(const core::CanonicalPath& path) {
  Profile profile;
  Point first{};
  Point current{};
  bool started = false;
  std::vector<EdgeSegment> raw;
  for (const auto& element : path.elements) {
    if (element.verb == core::PathVerb::move) {
      if (started) {
        break;
      }
      first = element.points[0];
      current = first;
      started = true;
    } else if (!started) {
      continue;
    } else if (element.verb == core::PathVerb::line) {
      raw.push_back({false, {}, {}, element.points[0]});
      current = element.points[0];
    } else if (element.verb == core::PathVerb::quadratic) {
      const Point control = element.points[0];
      const Point end = element.points[1];
      raw.push_back({true, add(current, mul(sub(control, current), 2.0 / 3.0)),
                     add(end, mul(sub(control, end), 2.0 / 3.0)), end});
      current = end;
    } else if (element.verb == core::PathVerb::cubic) {
      raw.push_back({true, element.points[0], element.points[1], element.points[2]});
      current = element.points[2];
    } else {
      break;
    }
  }
  if (raw.empty()) {
    return std::nullopt;
  }
  const Point chord = sub(raw.back().end, first);
  const double squared = dot(chord, chord);
  if (!(squared > 0.0) || !std::isfinite(squared)) {
    return std::nullopt;
  }
  const auto normalize = [&](Point point) {
    const Point offset = sub(point, first);
    return Point{dot(offset, chord) / squared, cross(chord, offset) / squared};
  };
  for (const auto& segment : raw) {
    profile.segments.push_back({segment.cubic, normalize(segment.control1),
                                normalize(segment.control2), normalize(segment.end)});
  }
  profile.segments.back().end = {1.0, 0.0};
  return profile;
}

std::vector<EdgeSegment> custom_tab(Point p0, Point p1, double side, const Profile& profile,
                                    double height_scale) {
  const Point chord = sub(p1, p0);
  const Point normal{-chord.y, chord.x};
  const TabFrame frame{p0, chord, mul(normal, side * height_scale)};
  std::vector<EdgeSegment> segments;
  for (const auto& segment : profile.segments) {
    segments.push_back({segment.cubic, frame.map(segment.control1.x, segment.control1.y),
                        frame.map(segment.control2.x, segment.control2.y),
                        frame.map(segment.end.x, segment.end.y)});
  }
  segments.back().end = p1;
  return segments;
}

struct TabPlacement final {
  EdgePath path;
  Polyline tab;  // flattened tab from p0 to p1
  Polyline before;
  Polyline after;
};

// Replaces the stretch [from, to] of the polyline with the tab segments.
TabPlacement place(const Polyline& points, double from, double to, Point p0, Point p1,
                   std::vector<EdgeSegment> tab, double tolerance) {
  TabPlacement placement;
  placement.path.start = points.front();
  placement.before.push_back(points.front());
  double travelled = 0.0;
  std::size_t index = 1;
  for (; index < points.size(); ++index) {
    travelled += length(sub(points[index], points[index - 1]));
    if (travelled >= from) {
      break;
    }
    placement.path.segments.push_back({false, {}, {}, points[index]});
    placement.before.push_back(points[index]);
  }
  placement.path.segments.push_back({false, {}, {}, p0});
  placement.before.push_back(p0);
  EdgePath tab_path{p0, tab};
  flatten_edge_path(tab_path, tolerance, placement.tab);
  placement.path.segments.insert(placement.path.segments.end(), tab.begin(), tab.end());
  placement.after.push_back(p1);
  for (; index < points.size(); ++index) {
    if (travelled > to) {
      placement.path.segments.push_back({false, {}, {}, points[index]});
      placement.after.push_back(points[index]);
    }
    if (index + 1 < points.size()) {
      travelled += length(sub(points[index + 1], points[index]));
    }
  }
  if (placement.after.size() == 1 || placement.after.back().x != points.back().x ||
      placement.after.back().y != points.back().y) {
    placement.path.segments.push_back({false, {}, {}, points.back()});
    placement.after.push_back(points.back());
  }
  return placement;
}

class TabBuilder final {
 public:
  explicit TabBuilder(const TabContext& context)
      : context_(context),
        arrangement_(*context.arrangement),
        chains_(context.chains->chains),
        intent_(*context.intent) {
    paths_.resize(chains_.size());
    flats_.resize(chains_.size());
    boxes_.resize(chains_.size());
    face_chains_.resize(arrangement_.faces.size());
    for (std::uint32_t index = 0; index < chains_.size(); ++index) {
      const auto& chain = chains_[index];
      const auto points = chain_points(arrangement_, chain);
      paths_[index] = polyline_edge_path(points);
      flats_[index] = points;
      boxes_[index] = points_bounds(points);
      if (chain.left >= 0) {
        face_chains_[static_cast<std::size_t>(chain.left)].push_back(index);
      }
      if (chain.right >= 0 && chain.right != chain.left) {
        face_chains_[static_cast<std::size_t>(chain.right)].push_back(index);
      }
    }
    if (intent_.tab_style == core::PuzzleTabStyle::custom && context.input->tab_profile) {
      profile_ = make_profile(*context.input->tab_profile);
    }
  }

  std::vector<EdgePath> build() {
    if (intent_.tab_style == core::PuzzleTabStyle::none) {
      return std::move(paths_);
    }
    minimum_knob_ = minimum_knob();
    std::unordered_map<std::uint64_t, std::uint32_t> occurrences;
    for (std::uint32_t index = 0; index < chains_.size(); ++index) {
      const auto& chain = chains_[index];
      if (chain.outline || chain.left < 0 || chain.right < 0 || chain.left == chain.right) {
        continue;
      }
      const auto left = static_cast<std::size_t>(chain.left);
      const auto right = static_cast<std::size_t>(chain.right);
      if (!arrangement_.faces[left].piece || !arrangement_.faces[right].piece) {
        continue;
      }
      const auto low = std::min(context_.face_keys[left], context_.face_keys[right]);
      const auto high = std::max(context_.face_keys[left], context_.face_keys[right]);
      std::uint64_t key = combine_hash(combine_hash(low, high), chain.origin);
      key = combine_hash(key, occurrences[key]++);
      add_tab(index, key);
    }
    return std::move(paths_);
  }

 private:
  [[nodiscard]] bool shared_piece_edge(const Chain& chain) const {
    return !chain.outline && chain.left >= 0 && chain.right >= 0 && chain.left != chain.right &&
        arrangement_.faces[static_cast<std::size_t>(chain.left)].piece &&
        arrangement_.faces[static_cast<std::size_t>(chain.right)].piece;
  }

  // The typical tab: Tab Size times the median shared-edge length, scaled down to
  // the smallest knob that is still drawn.
  [[nodiscard]] double minimum_knob() const {
    std::vector<double> lengths;
    for (std::uint32_t index = 0; index < chains_.size(); ++index) {
      if (shared_piece_edge(chains_[index])) {
        lengths.push_back(polyline_length(flats_[index], false));
      }
    }
    if (lengths.empty()) {
      return 0.0;
    }
    const auto middle = lengths.begin() + static_cast<std::ptrdiff_t>(lengths.size() / 2);
    std::ranges::nth_element(lengths, middle);
    return kMinimumTabFraction * intent_.tab_size * *middle;
  }

  double field(std::string_view property, double base, Point point, std::uint32_t index,
               double high) const {
    if (!context_.input->context) {
      return base;
    }
    const double value = context_.input->context->value(property, base, point, index);
    return std::isfinite(value) ? std::clamp(value, 0.0, high) : base;
  }

  void add_tab(std::uint32_t chain_index, std::uint64_t key) {
    const Polyline points = flats_[chain_index];
    const double total = polyline_length(points, false);
    if (total < std::max(intent_.minimum_edge, context_.snap * 1000.0)) {
      return;
    }
    const Point middle = point_at_length(points, false, total * 0.5);
    const auto sample = static_cast<std::uint32_t>(key);
    double size = field(kPuzzleTabSize, intent_.tab_size, middle, sample, 1.0);
    double height = field(kPuzzleTabHeight, intent_.tab_height, middle, sample, 3.0);
    const double variation = field(kPuzzleTabVariation, intent_.tab_variation, middle, sample, 1.0);
    const auto jitter = [&](unsigned channel) {
      return (unit_random(key, intent_.seed, channel) - 0.5) * variation;
    };
    size *= 1.0 + jitter(21) * 0.5;
    height *= 1.0 + jitter(22) * 0.5;
    const double position = std::clamp(intent_.tab_position + jitter(23) * 0.3, 0.0, 1.0);
    const double side = unit_random(key, intent_.seed, 24) < 0.5 ? 1.0 : -1.0;
    if (size <= 0.0 || height <= 0.0) {
      return;
    }
    for (const double scale : kTabScales) {
      if (try_tab(chain_index, points, total, size * scale, height, position, side)) {
        return;
      }
    }
  }

  bool try_tab(std::uint32_t chain_index, const Polyline& points, double total, double size,
               double height, double position, double side) {
    const bool custom = profile_.has_value();
    const double knob = size * total;
    double span = custom ? knob : 2.0 * classic_shoulder(intent_.tab_neck) * knob;
    const double usable = total * (1.0 - 2.0 * kEndMargin);
    span = std::min(span, usable);
    if (span <= context_.snap * 100.0) {
      return false;
    }
    // The knob actually drawn, after fitting the edge: too small means no tab at all.
    const double drawn_knob = custom ? span : span / (2.0 * classic_shoulder(intent_.tab_neck));
    if (drawn_knob < minimum_knob_) {
      return false;
    }
    const double lowest = total * kEndMargin + span * 0.5;
    const double highest = total * (1.0 - kEndMargin) - span * 0.5;
    const double center = std::clamp(position * total, lowest, std::max(lowest, highest));
    const double from = center - span * 0.5;
    const double to = center + span * 0.5;
    const Point p0 = point_at_length(points, false, from);
    const Point p1 = point_at_length(points, false, to);
    if (length(sub(p1, p0)) <= context_.snap * 100.0) {
      return false;
    }
    const double default_height = core::PuzzleIntent{}.tab_height;
    auto segments = custom ? custom_tab(p0, p1, side, *profile_, height / default_height)
                           : classic_tab(p0, p1, side, intent_.tab_neck, height);
    auto placement = place(points, from, to, p0, p1, std::move(segments), context_.tolerance);
    if (!fits(chain_index, placement)) {
      return false;
    }
    Polyline flat;
    flatten_edge_path(placement.path, context_.tolerance, flat);
    boxes_[chain_index] = points_bounds(flat);
    flats_[chain_index] = std::move(flat);
    paths_[chain_index] = std::move(placement.path);
    return true;
  }

  // The knob may not cross its own edge or any other border of the two pieces,
  // and may not swallow another border.
  bool fits(std::uint32_t chain_index, const TabPlacement& placement) const {
    const auto& tab = placement.tab;
    if (tab.size() < 3) {
      return false;
    }
    const std::span<const Point> inner_tab(tab.data() + 1, tab.size() - 2);
    if (polylines_touch(inner_tab, placement.before) ||
        polylines_touch(inner_tab, placement.after)) {
      return false;
    }
    const core::Rect box = points_bounds(tab);
    const auto& chain = chains_[chain_index];
    for (const auto face : {chain.left, chain.right}) {
      for (const auto other : face_chains_[static_cast<std::size_t>(face)]) {
        if (other == chain_index) {
          continue;
        }
        if (!rects_overlap(box, boxes_[other], context_.snap)) {
          continue;
        }
        if (polylines_touch(tab, flats_[other]) || ring_contains(tab, flats_[other].front())) {
          return false;
        }
      }
    }
    return true;
  }

  const TabContext& context_;
  const Arrangement& arrangement_;
  const std::vector<Chain>& chains_;
  const core::PuzzleIntent& intent_;
  std::optional<Profile> profile_;
  std::vector<EdgePath> paths_;
  std::vector<Polyline> flats_;
  std::vector<core::Rect> boxes_;
  std::vector<std::vector<std::uint32_t>> face_chains_;
  double minimum_knob_{};
};

}  // namespace

std::vector<EdgePath> build_edge_paths(const TabContext& context) {
  TabBuilder builder(context);
  return builder.build();
}

}  // namespace vecto::geometry::puzzle_detail
