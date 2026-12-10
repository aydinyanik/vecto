#include "puzzle_internal.hpp"

#include "point_math.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace vecto::geometry::puzzle_detail {
namespace {

using point_math::add;
using point_math::dot;
using point_math::length;
using point_math::mul;
using point_math::sub;

// Lattice jitter stays below half a cell so neighboring crossings never swap.
constexpr double kJitterReach = 0.45;
constexpr int kLloydIterations = 3;

double extension(const LayoutFrame& frame) {
  const auto& bounds = frame.region->bounds;
  return std::max(bounds.width, bounds.height) * 0.05 + frame.snap * 1000.0;
}

ArrangementInput open_input(Polyline points, std::uint64_t origin, CutClip clip) {
  ArrangementInput input;
  input.contour.points = std::move(points);
  input.contour.closed = false;
  input.origin = origin;
  input.kind = EdgeKind::cut;
  input.clip = clip;
  return input;
}

// ---- Voronoi cells by half-plane clipping ----

struct Cell final {
  Polyline points;
  std::vector<std::int32_t> labels;  // label[k]: neighbor across edge k -> k + 1, or -1
};

Cell rectangle_cell(core::Rect box) {
  Cell cell;
  cell.points = {{box.x, box.y},
                 {box.x + box.width, box.y},
                 {box.x + box.width, box.y + box.height},
                 {box.x, box.y + box.height}};
  cell.labels.assign(4, -1);
  return cell;
}

// Keeps the side of the bisector between `site` and `other` that contains `site`.
void clip_cell(Cell& cell, Point site, Point other, std::int32_t label) {
  const Point normal = sub(other, site);
  const Point middle = point_math::midpoint(site, other);
  const auto side = [&](Point point) { return dot(sub(point, middle), normal); };
  // Most visited sites lie beyond the cell: their bisector misses it entirely.
  if (std::ranges::all_of(cell.points, [&](Point point) { return side(point) <= 0.0; })) {
    return;
  }
  thread_local Cell result;
  result.points.clear();
  result.labels.clear();
  const std::size_t count = cell.points.size();
  for (std::size_t index = 0; index < count; ++index) {
    const Point current = cell.points[index];
    const Point next = cell.points[(index + 1) % count];
    const double current_side = side(current);
    const double next_side = side(next);
    const bool current_inside = current_side <= 0.0;
    const bool next_inside = next_side <= 0.0;
    const auto crossing = [&] {
      const double t = current_side / (current_side - next_side);
      return point_math::lerp(current, next, t);
    };
    if (current_inside) {
      result.points.push_back(current);
      result.labels.push_back(cell.labels[index]);
      if (!next_inside) {
        result.points.push_back(crossing());
        result.labels.push_back(label);
      }
    } else if (next_inside) {
      result.points.push_back(crossing());
      result.labels.push_back(cell.labels[index]);
    }
  }
  std::swap(cell, result);
}

class SiteGrid final {
 public:
  // `reach` caps each cell to a square around its site. Sites cover the layout densely,
  // so only the parts of a cell outside the layout (where walls are discarded) can reach
  // that far; without the cap, cells along a curved outline would extend into the empty
  // corners of `box` and visit nearly every site.
  SiteGrid(const std::vector<Point>& sites, core::Rect box, double reach)
      : sites_(sites), box_(box), reach_(reach) {
    const double per_axis = std::ceil(std::sqrt(static_cast<double>(sites.size())));
    columns_ = static_cast<std::int64_t>(std::max(1.0, per_axis));
    rows_ = columns_;
    cell_width_ = std::max(box.width / static_cast<double>(columns_), 1e-12);
    cell_height_ = std::max(box.height / static_cast<double>(rows_), 1e-12);
    buckets_.resize(static_cast<std::size_t>(columns_ * rows_));
    for (std::uint32_t index = 0; index < sites.size(); ++index) {
      buckets_[bucket(column(sites[index].x), row(sites[index].y))].push_back(index);
    }
  }

  [[nodiscard]] Cell cell_of(std::uint32_t index) const {
    const Point site = sites_[index];
    const double left = std::max(box_.x, site.x - reach_);
    const double top = std::max(box_.y, site.y - reach_);
    const double right = std::min(box_.x + box_.width, site.x + reach_);
    const double bottom = std::min(box_.y + box_.height, site.y + reach_);
    Cell cell = rectangle_cell({left, top, std::max(right - left, 0.0), std::max(bottom - top, 0.0)});
    const auto x = column(site.x);
    const auto y = row(site.y);
    const double step = std::min(cell_width_, cell_height_);
    const auto maximum_ring = std::max(columns_, rows_);
    for (std::int64_t ring = 0; ring <= maximum_ring; ++ring) {
      // Sites beyond this ring are at least ring * step away; stop once the
      // cell's farthest corner is closer than half of that.
      double reach = 0.0;
      for (const Point corner : cell.points) {
        reach = std::max(reach, length(sub(corner, site)));
      }
      if (ring > 1 && static_cast<double>(ring - 1) * step > 2.0 * reach) {
        break;
      }
      visit_ring(x, y, ring, [&](std::uint32_t other) {
        const Point neighbor = sites_[other];
        if (other != index && length(sub(neighbor, site)) > 1e-12 && !cell.points.empty()) {
          clip_cell(cell, site, neighbor, static_cast<std::int32_t>(other));
        }
      });
      if (cell.points.empty()) {
        break;
      }
    }
    return cell;
  }

 private:
  template <class Visit>
  void visit_ring(std::int64_t x, std::int64_t y, std::int64_t ring, Visit&& visit) const {
    for (auto dy = -ring; dy <= ring; ++dy) {
      for (auto dx = -ring; dx <= ring; ++dx) {
        if (std::max(std::abs(dx), std::abs(dy)) != ring) {
          continue;
        }
        const auto cx = x + dx;
        const auto cy = y + dy;
        if (cx < 0 || cy < 0 || cx >= columns_ || cy >= rows_) {
          continue;
        }
        for (const auto other : buckets_[bucket(cx, cy)]) {
          visit(other);
        }
      }
    }
  }
  [[nodiscard]] std::int64_t column(double x) const {
    const double value = std::floor((x - box_.x) / cell_width_);
    return static_cast<std::int64_t>(std::clamp(value, 0.0, static_cast<double>(columns_ - 1)));
  }
  [[nodiscard]] std::int64_t row(double y) const {
    const double value = std::floor((y - box_.y) / cell_height_);
    return static_cast<std::int64_t>(std::clamp(value, 0.0, static_cast<double>(rows_ - 1)));
  }
  [[nodiscard]] std::size_t bucket(std::int64_t x, std::int64_t y) const {
    return static_cast<std::size_t>(y * columns_ + x);
  }

  const std::vector<Point>& sites_;
  core::Rect box_;
  double reach_{};
  std::int64_t columns_{1};
  std::int64_t rows_{1};
  double cell_width_{1.0};
  double cell_height_{1.0};
  std::vector<std::vector<std::uint32_t>> buckets_;
};

std::vector<Point> seeded_sites(const Region& layout, const core::PuzzleIntent& intent) {
  std::vector<Point> sites;
  const auto& box = layout.bounds;
  const std::uint64_t attempts = std::uint64_t{intent.piece_count} * 64U;
  for (std::uint64_t attempt = 0; attempt < attempts && sites.size() < intent.piece_count;
       ++attempt) {
    const Point candidate{box.x + box.width * unit_random(attempt, intent.seed, 11),
                          box.y + box.height * unit_random(attempt, intent.seed, 12)};
    if (region_contains(layout, candidate)) {
      sites.push_back(candidate);
    }
  }
  return sites;
}

core::Rect expanded(core::Rect box, double margin) {
  return {box.x - margin, box.y - margin, box.width + margin * 2.0, box.height + margin * 2.0};
}

}  // namespace

std::vector<ArrangementInput> grid_lines(const LayoutFrame& frame,
                                         const core::PuzzleIntent& intent,
                                         const GenerateEvaluationContext* context) {
  std::vector<ArrangementInput> lines;
  if (!frame.layout || frame.layout->empty()) {
    return lines;
  }
  const auto& box = frame.layout->bounds;
  const auto& outer = frame.region->bounds;
  const double margin = extension(frame);
  const std::uint32_t columns = intent.columns;
  const std::uint32_t rows = intent.rows;
  const double width = box.width / columns;
  const double height = box.height / rows;
  const auto lattice = [&](std::uint32_t i, std::uint32_t j) {
    const Point base{box.x + width * i, box.y + height * j};
    if (i == 0 || j == 0 || i == columns || j == rows) {
      return base;
    }
    const auto index = static_cast<std::uint32_t>(j * (columns + 1) + i);
    double amount = intent.jitter;
    if (context) {
      amount = context->value(kPuzzleJitter, intent.jitter, base, index);
      amount = std::isfinite(amount) ? std::clamp(amount, 0.0, 1.0) : intent.jitter;
    }
    const std::uint64_t key = (std::uint64_t{i} << 32U) | j;
    const double dx = (unit_random(key, intent.seed, 1) - 0.5) * 2.0 * amount * kJitterReach;
    const double dy = (unit_random(key, intent.seed, 2) - 0.5) * 2.0 * amount * kJitterReach;
    return Point{base.x + dx * width, base.y + dy * height};
  };
  for (std::uint32_t i = 1; i < columns; ++i) {
    Polyline points;
    points.push_back({box.x + width * i, outer.y - margin});
    for (std::uint32_t j = 1; j < rows; ++j) {
      points.push_back(lattice(i, j));
    }
    points.push_back({box.x + width * i, outer.y + outer.height + margin});
    lines.push_back(open_input(std::move(points), make_origin(OriginTag::vertical, i), frame.clip));
  }
  for (std::uint32_t j = 1; j < rows; ++j) {
    Polyline points;
    points.push_back({outer.x - margin, box.y + height * j});
    for (std::uint32_t i = 1; i < columns; ++i) {
      points.push_back(lattice(i, j));
    }
    points.push_back({outer.x + outer.width + margin, box.y + height * j});
    lines.push_back(
        open_input(std::move(points), make_origin(OriginTag::horizontal, j), frame.clip));
  }
  return lines;
}

std::vector<ArrangementInput> irregular_walls(const LayoutFrame& frame,
                                              const core::PuzzleIntent& intent) {
  std::vector<ArrangementInput> walls;
  if (!frame.layout || frame.layout->empty()) {
    return walls;
  }
  auto sites = seeded_sites(*frame.layout, intent);
  if (sites.size() < 2) {
    return walls;
  }
  const core::Rect box = expanded(frame.region->bounds, extension(frame));
  // Four average site spacings (an upper bound: the layout is at most its bounding box).
  const auto& layout_bounds = frame.layout->bounds;
  const double spacing = std::sqrt(layout_bounds.width * layout_bounds.height / static_cast<double>(sites.size()));
  const double reach = 4.0 * spacing;
  // Lloyd relaxation evens out the cell sizes; centroids leaving the region stay put.
  for (int iteration = 0; iteration < kLloydIterations; ++iteration) {
    const SiteGrid grid(sites, box, reach);
    std::vector<Point> relaxed = sites;
    for (std::uint32_t index = 0; index < sites.size(); ++index) {
      const Cell cell = grid.cell_of(index);
      if (cell.points.size() < 3) {
        continue;
      }
      const Point centroid = area_centroid(cell.points);
      if (region_contains(*frame.layout, centroid)) {
        relaxed[index] = centroid;
      }
    }
    sites = std::move(relaxed);
  }
  const SiteGrid grid(sites, box, reach);
  for (std::uint32_t index = 0; index < sites.size(); ++index) {
    const Cell cell = grid.cell_of(index);
    const std::size_t count = cell.points.size();
    for (std::size_t edge = 0; edge < count; ++edge) {
      const auto other = cell.labels[edge];
      if (other <= static_cast<std::int32_t>(index)) {
        continue;
      }
      const std::uint64_t pair = (std::uint64_t{index} << 20U) | static_cast<std::uint64_t>(other);
      walls.push_back(open_input({cell.points[edge], cell.points[(edge + 1) % count]},
                                 make_origin(OriginTag::cell_wall, pair), frame.clip));
    }
  }
  return walls;
}

std::vector<ArrangementInput> user_cut_lines(const LayoutFrame& frame,
                                             const PuzzleLayoutInput& input) {
  std::vector<ArrangementInput> cuts;
  const double reach = std::max(frame.tolerance * 2.0, frame.snap * 1000.0);
  for (std::size_t path = 0; path < input.cut_lines.size(); ++path) {
    auto contours = flatten_contours(input.cut_lines[path], frame.tolerance);
    for (std::size_t index = 0; index < contours.size(); ++index) {
      auto& contour = contours[index];
      auto& points = contour.points;
      // Open strokes reach slightly past their ends so a stroke drawn up to the
      // outline still cuts through it.
      if (!contour.closed) {
        const Point first = sub(points[0], points[1]);
        const Point last = sub(points[points.size() - 1], points[points.size() - 2]);
        const double first_length = length(first);
        const double last_length = length(last);
        if (first_length > 0.0) {
          points.front() = add(points.front(), mul(first, reach / first_length));
        }
        if (last_length > 0.0) {
          points.back() = add(points.back(), mul(last, reach / last_length));
        }
      }
      ArrangementInput cut;
      cut.contour = std::move(contour);
      cut.origin = make_origin(OriginTag::cut_line, (std::uint64_t{path} << 20U) | index);
      cut.kind = EdgeKind::cut;
      cut.clip = frame.clip;
      cuts.push_back(std::move(cut));
    }
  }
  return cuts;
}

std::vector<Point> equal_length_points(const Region& inner, std::uint32_t count) {
  std::vector<Point> points;
  double total = 0.0;
  for (const auto& ring : inner.rings) {
    total += polyline_length(ring, true);
  }
  if (total <= 0.0 || count == 0) {
    return points;
  }
  for (const auto& ring : inner.rings) {
    const double ring_length = polyline_length(ring, true);
    auto share = static_cast<std::uint32_t>(
        std::llround(static_cast<double>(count) * ring_length / total));
    // One cut would only slit the ring; keep a whole ring piece or cut it twice.
    if (share == 1) {
      share = count == 1 ? 0 : 2;
    }
    for (std::uint32_t index = 0; index < share; ++index) {
      const double at = ring_length * static_cast<double>(index) / share;
      points.push_back(point_at_length(ring, true, at));
    }
  }
  return points;
}

std::vector<ArrangementInput> ring_cuts(const Region& region, std::span<const Point> starts,
                                        double border_width, double snap) {
  std::vector<ArrangementInput> cuts;
  const double cell = std::max(border_width * 2.0, snap * 1e6);
  std::unordered_map<std::uint64_t, std::vector<std::pair<Point, Point>>> accepted;
  const auto cell_key = [&](std::int64_t x, std::int64_t y) {
    return combine_hash(mix_hash(static_cast<std::uint64_t>(x)), static_cast<std::uint64_t>(y));
  };
  const auto cell_of = [&](double value) {
    return static_cast<std::int64_t>(std::floor(value / cell));
  };
  for (std::size_t index = 0; index < starts.size(); ++index) {
    const Point start = starts[index];
    const auto nearest = nearest_on_region(region, start);
    if (nearest.distance <= snap || nearest.distance > border_width * 3.0 + snap) {
      continue;
    }
    const Point end = nearest.point;
    const auto x0 = cell_of(std::min(start.x, end.x));
    const auto x1 = cell_of(std::max(start.x, end.x));
    const auto y0 = cell_of(std::min(start.y, end.y));
    const auto y1 = cell_of(std::max(start.y, end.y));
    bool crossing = false;
    for (auto y = y0; y <= y1 && !crossing; ++y) {
      for (auto x = x0; x <= x1 && !crossing; ++x) {
        const auto found = accepted.find(cell_key(x, y));
        if (found == accepted.end()) {
          continue;
        }
        for (const auto& [a, b] : found->second) {
          if (segments_touch(start, end, a, b)) {
            crossing = true;
            break;
          }
        }
      }
    }
    if (crossing) {
      continue;
    }
    for (auto y = y0; y <= y1; ++y) {
      for (auto x = x0; x <= x1; ++x) {
        accepted[cell_key(x, y)].emplace_back(start, end);
      }
    }
    // The start lies on the inner contour; the outer end overshoots the outline
    // and is clipped there.
    const Point direction = mul(sub(end, start), 1.0 / nearest.distance);
    const double reach = std::max(nearest.distance * 0.05, snap * 1000.0);
    Polyline points{start, add(end, mul(direction, reach))};
    cuts.push_back(open_input(std::move(points), make_origin(OriginTag::border_cut, index),
                              CutClip::region));
  }
  return cuts;
}

std::vector<RingCorner> ring_corners(const Region& inner, double border_width, double snap) {
  // Turns sharper than 30 degrees; flattened curves turn far less at any one point.
  constexpr double kSharpCosine = 0.8660254037844386;
  std::vector<RingCorner> corners;
  const double probe = std::max(border_width * 0.05, snap * 1000.0);
  for (const auto& ring : inner.rings) {
    const std::size_t count = ring.size();
    if (count < 3) {
      continue;
    }
    for (std::size_t index = 0; index < count; ++index) {
      const Point previous = ring[(index + count - 1) % count];
      const Point point = ring[index];
      const Point next = ring[(index + 1) % count];
      const double incoming_length = length(sub(point, previous));
      const double outgoing_length = length(sub(next, point));
      if (incoming_length <= snap || outgoing_length <= snap) {
        continue;
      }
      const Point incoming = mul(sub(point, previous), 1.0 / incoming_length);
      const Point outgoing = mul(sub(next, point), 1.0 / outgoing_length);
      if (dot(incoming, outgoing) > kSharpCosine) {
        continue;
      }
      const Point continue_incoming = incoming;
      const Point continue_outgoing = mul(outgoing, -1.0);
      // Convex: both continuations leave the inner region, into the ring.
      if (region_contains(inner, add(point, mul(continue_incoming, probe))) ||
          region_contains(inner, add(point, mul(continue_outgoing, probe)))) {
        continue;
      }
      corners.push_back({point, continue_incoming, continue_outgoing});
    }
  }
  return corners;
}

std::vector<ArrangementInput> corner_ring_cuts(const Region& region, std::span<const RingCorner> corners,
                                               double border_width, double snap) {
  std::vector<ArrangementInput> cuts;
  // Each ray stops where it first leaves the region, so it never re-enters elsewhere.
  const auto exit_distance = [&](Point start, Point direction) {
    double nearest = border_width * 3.0;
    for (const auto& ring : region.rings) {
      const std::size_t count = ring.size();
      for (std::size_t index = 0; index < count; ++index) {
        const Point a = ring[index];
        const Point b = ring[(index + 1) % count];
        const Point edge = sub(b, a);
        const double denominator = direction.x * edge.y - direction.y * edge.x;
        if (std::abs(denominator) <= 1e-12) {
          continue;
        }
        const Point offset = sub(a, start);
        const double along_ray = (offset.x * edge.y - offset.y * edge.x) / denominator;
        const double along_edge = (offset.x * direction.y - offset.y * direction.x) / denominator;
        if (along_ray > snap && along_edge >= 0.0 && along_edge <= 1.0) {
          nearest = std::min(nearest, along_ray);
        }
      }
    }
    return nearest;
  };
  std::uint64_t index = 0;
  for (const auto& corner : corners) {
    for (const Point direction : {corner.continue_incoming, corner.continue_outgoing}) {
      const double distance = exit_distance(corner.point, direction);
      if (distance > border_width * 3.0 - snap) {
        ++index;
        continue;  // no outline within reach: leave the ring uncut here
      }
      // Overshoot slightly; the arrangement clips the cut at the outline.
      const double reach = distance + std::max(distance * 0.05, snap * 1000.0);
      Polyline points{corner.point, add(corner.point, mul(direction, reach))};
      // Corner cuts follow the ordinary ring cuts in origin numbering.
      cuts.push_back(open_input(std::move(points),
                                make_origin(OriginTag::border_cut, (std::uint64_t{1} << 24U) + index),
                                CutClip::region));
      ++index;
    }
  }
  return cuts;
}

}  // namespace vecto::geometry::puzzle_detail
