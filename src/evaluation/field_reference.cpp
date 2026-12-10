#include "field_reference.hpp"

#include "vecto/core/document_algorithms.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace vecto::core::field_reference {
namespace {

Point midpoint(Point a, Point b) noexcept { return {(a.x + b.x) / 2.0, (a.y + b.y) / 2.0}; }
double distance_line_squared(Point point, Point start, Point end) noexcept {
  const double dx = end.x - start.x, dy = end.y - start.y, squared = dx * dx + dy * dy;
  if (squared == 0.0) return std::pow(point.x - start.x, 2.0) + std::pow(point.y - start.y, 2.0);
  const double t = std::clamp(((point.x - start.x) * dx + (point.y - start.y) * dy) / squared, 0.0, 1.0);
  return std::pow(point.x - start.x - t * dx, 2.0) + std::pow(point.y - start.y - t * dy, 2.0);
}
void flatten_cubic(Point start, Point c1, Point c2, Point end, std::vector<Point>& output,
                   double tolerance, std::vector<PieceTangents>* tangents = nullptr, int depth = 0) {
  if (std::max(distance_line_squared(c1, start, end), distance_line_squared(c2, start, end)) <= tolerance * tolerance ||
      depth >= 12) {
    output.push_back(end);
    if (tangents) {
      // A leaf's control polygon holds the curve's exact end directions; coincident
      // control points fall through to the next distinct one.
      const auto direction = [](std::initializer_list<Point> from, Point to) {
        for (const auto point : from) if (point != to) return Point{to.x - point.x, to.y - point.y};
        return Point{};
      };
      tangents->push_back({direction({start}, c1 != start ? c1 : c2 != start ? c2 : end),
                           direction({c2, c1, start}, end)});
    }
    return;
  }
  const auto a = midpoint(start, c1), b = midpoint(c1, c2), c = midpoint(c2, end);
  const auto d = midpoint(a, b), e = midpoint(b, c), split = midpoint(d, e);
  flatten_cubic(start, a, d, split, output, tolerance, tangents, depth + 1);
  flatten_cubic(split, e, c, end, output, tolerance, tangents, depth + 1);
}
Point unit(Point value, Point fallback) noexcept {
  const double length = std::hypot(value.x, value.y);
  return length > 0.0 ? Point{value.x / length, value.y / length} : fallback;
}

struct FillCounts { int crossings{}; int winding{}; };
// Crossing test of one edge for a ray towards +x; shared by every path so
// indexed and full scans count identically.
void count_edge(Point point, Point start, Point end, FillCounts& result) noexcept {
  if ((start.y > point.y) == (end.y > point.y)) return;
  const double x = start.x + (point.y - start.y) * (end.x - start.x) / (end.y - start.y);
  if (x <= point.x) return;
  ++result.crossings; result.winding += end.y > start.y ? 1 : -1;
}
FillCounts polygon_fill_counts(Point point, const std::vector<const std::vector<Point>*>& polygons,
    std::size_t excluded = std::numeric_limits<std::size_t>::max()) noexcept {
  FillCounts result;
  for (std::size_t polygon_index = 0; polygon_index < polygons.size(); ++polygon_index) {
    if (polygon_index == excluded) continue;
    const auto& polygon = *polygons[polygon_index];
    for (std::size_t index = 0; index < polygon.size(); ++index)
      count_edge(point, polygon[index], polygon[(index + 1) % polygon.size()], result);
  }
  return result;
}
double polygon_signed_area(const std::vector<Point>& polygon) noexcept {
  double twice_area{};
  for (std::size_t index = 0; index < polygon.size(); ++index) {
    const auto& point = polygon[index]; const auto& next = polygon[(index + 1) % polygon.size()];
    twice_area += point.x * next.y - next.x * point.y;
  }
  return twice_area / 2.0;
}
bool on_edge(Point point, Point start, Point end) noexcept {
  const double cross = (end.x - start.x) * (point.y - start.y) - (end.y - start.y) * (point.x - start.x);
  return std::abs(cross) <= 1e-9 && point.x >= std::min(start.x, end.x) - 1e-9 &&
      point.x <= std::max(start.x, end.x) + 1e-9 && point.y >= std::min(start.y, end.y) - 1e-9 &&
      point.y <= std::max(start.y, end.y) + 1e-9;
}
// A point exactly on a closed boundary is inside when the side it bounds is
// filled; probing the interior side decides it with the full polygon set.
bool filled_boundary(std::size_t polygon_index,
    const std::vector<const std::vector<Point>*>& polygons, FillRule rule) noexcept {
  const auto& polygon = *polygons[polygon_index]; const double area = polygon_signed_area(polygon);
  double scale = 1.0;
  for (const auto& point : polygon) scale = std::max({scale, std::abs(point.x), std::abs(point.y)});
  for (std::size_t index = 0; index < polygon.size(); ++index) {
    const auto& start = polygon[index]; const auto& end = polygon[(index + 1) % polygon.size()];
    const double dx = end.x - start.x, dy = end.y - start.y, length = std::hypot(dx, dy);
    if (length == 0.0) continue;
    const double interior = area >= 0.0 ? 1.0 : -1.0;
    const Point probe{(start.x + end.x) / 2.0 - dy / length * scale * 1e-7 * interior,
                      (start.y + end.y) / 2.0 + dx / length * scale * 1e-7 * interior};
    const auto other = polygon_fill_counts(probe, polygons, polygon_index);
    if (rule == FillRule::even_odd) return other.crossings % 2 == 0;
    return other.winding + (area < 0.0 ? -1 : 1) != 0;
  }
  return false;
}
int clamped_cell(double value, double origin, double size, int count) noexcept {
  const double cell = std::floor((value - origin) / size);
  if (!(cell > 0.0)) return 0;
  return cell >= count - 1 ? count - 1 : static_cast<int>(cell);
}

}  // namespace

Reference::Reference(std::vector<Contour> contours, FillRule fill_rule)
    : contours_(std::move(contours)), fill_rule_(fill_rule) {
  for (const auto& contour : contours_) total_length_ += contour.length;
  build_grid();
  build_bands();
}

void Reference::build_grid() {
  double offset = 0.0;
  Rect bounds{};
  bool first = true;
  for (std::uint32_t contour = 0; contour < contours_.size(); ++contour) {
    for (std::uint32_t piece = 0; piece < contours_[contour].pieces.size(); ++piece) {
      pieces_.push_back({contour, piece, offset});
      for (const auto point : {contours_[contour].pieces[piece].start, contours_[contour].pieces[piece].end}) {
        if (first) { bounds = {point.x, point.y, 0.0, 0.0}; first = false; continue; }
        const double right = std::max(bounds.x + bounds.width, point.x);
        const double bottom = std::max(bounds.y + bounds.height, point.y);
        bounds.x = std::min(bounds.x, point.x); bounds.y = std::min(bounds.y, point.y);
        bounds.width = right - bounds.x; bounds.height = bottom - bounds.y;
      }
    }
    offset += contours_[contour].length;
  }
  if (pieces_.empty()) return;
  // A single cell preserves exact full scans when the accelerated grid is unsafe.
  const auto full_scan = [&] {
    columns_ = rows_ = 1;
    cell_ = 1.0;
    grid_origin_ = {};
    cell_start_ = {0, static_cast<std::uint32_t>(pieces_.size())};
    cell_pieces_.resize(pieces_.size());
    for (std::uint32_t index = 0; index < pieces_.size(); ++index) {
      cell_pieces_[index] = index;
    }
  };
  if (!std::isfinite(bounds.x) || !std::isfinite(bounds.y) ||
      !std::isfinite(bounds.width) || !std::isfinite(bounds.height)) {
    full_scan();
    return;
  }
  // About two pieces per cell, with at most 4n cells.
  const double count = static_cast<double>(pieces_.size());
  const double extent = std::max(bounds.width, bounds.height);
  const double area = std::max(bounds.width * bounds.height, extent * extent / count);
  cell_ = extent > 0.0 ? std::sqrt(area / std::max(1.0, count / 2.0)) : 1.0;
  columns_ = std::max(1, static_cast<int>(std::min(4096.0, std::ceil(bounds.width / cell_))));
  rows_ = std::max(1, static_cast<int>(std::min(4096.0, std::ceil(bounds.height / cell_))));
  while (static_cast<double>(columns_) * rows_ > 4.0 * count + 16.0) {
    cell_ *= 2.0;
    columns_ = std::max(1, static_cast<int>(std::ceil(bounds.width / cell_)));
    rows_ = std::max(1, static_cast<int>(std::ceil(bounds.height / cell_)));
  }
  grid_origin_ = {bounds.x, bounds.y};
  const auto cells = static_cast<std::size_t>(columns_) * static_cast<std::size_t>(rows_);
  const auto range = [&](const Piece& piece) {
    return std::array{
        clamped_cell(std::min(piece.start.x, piece.end.x), grid_origin_.x, cell_, columns_),
        clamped_cell(std::max(piece.start.x, piece.end.x), grid_origin_.x, cell_, columns_),
        clamped_cell(std::min(piece.start.y, piece.end.y), grid_origin_.y, cell_, rows_),
        clamped_cell(std::max(piece.start.y, piece.end.y), grid_origin_.y, cell_, rows_)};
  };
  std::uint64_t references = 0;
  for (const auto& ref : pieces_) {
    const auto [x0, x1, y0, y1] = range(contours_[ref.contour].pieces[ref.piece]);
    references += static_cast<std::uint64_t>(x1 - x0 + 1) *
        static_cast<std::uint64_t>(y1 - y0 + 1);
    if (references > std::numeric_limits<std::uint32_t>::max()) {
      full_scan();
      return;
    }
  }
  cell_start_.assign(cells + 1, 0);
  for (const auto& ref : pieces_) {
    const auto [x0, x1, y0, y1] = range(contours_[ref.contour].pieces[ref.piece]);
    for (int y = y0; y <= y1; ++y)
      for (int x = x0; x <= x1; ++x) ++cell_start_[static_cast<std::size_t>(y) * columns_ + x + 1];
  }
  for (std::size_t index = 1; index < cell_start_.size(); ++index) cell_start_[index] += cell_start_[index - 1];
  cell_pieces_.resize(cell_start_.back());
  auto fill = cell_start_;
  for (std::uint32_t index = 0; index < pieces_.size(); ++index) {
    const auto& ref = pieces_[index];
    const auto [x0, x1, y0, y1] = range(contours_[ref.contour].pieces[ref.piece]);
    for (int y = y0; y <= y1; ++y)
      for (int x = x0; x <= x1; ++x) cell_pieces_[fill[static_cast<std::size_t>(y) * columns_ + x]++] = index;
  }
}

void Reference::build_bands() {
  std::vector<Edge> edges;
  for (std::uint32_t contour = 0; contour < contours_.size(); ++contour) {
    const auto& polygon = contours_[contour].polygon;
    if (!contours_[contour].closed || polygon.size() < 3) continue;
    const auto index = static_cast<std::uint32_t>(closed_.size());
    closed_.push_back(contour);
    for (std::size_t point = 0; point < polygon.size(); ++point)
      edges.push_back({polygon[point], polygon[(point + 1) % polygon.size()], index});
  }
  if (edges.empty()) return;
  double low = edges.front().start.y, high = low;
  for (const auto& edge : edges) {
    low = std::min({low, edge.start.y, edge.end.y});
    high = std::max({high, edge.start.y, edge.end.y});
  }
  if (!std::isfinite(low) || !std::isfinite(high)) {
    // Non-finite geometry: one band holding every edge keeps the full scan.
    bands_ = 1; band_origin_ = 0.0; band_height_ = 1.0;
    band_start_ = {0, static_cast<std::uint32_t>(edges.size())};
    band_edges_ = std::move(edges);
    return;
  }
  bands_ = std::clamp(static_cast<int>(edges.size() / 4), 1, 4096);
  band_origin_ = low;
  band_height_ = high > low ? (high - low) / bands_ : 1.0;
  // The boundary test accepts points within 1e-9 of an edge, so edges cover that margin.
  const auto band_range = [&](const Edge& edge) {
    return std::pair{
        clamped_cell(std::min(edge.start.y, edge.end.y) - 1e-9, band_origin_, band_height_, bands_),
        clamped_cell(std::max(edge.start.y, edge.end.y) + 1e-9, band_origin_, band_height_, bands_)};
  };
  band_start_.assign(static_cast<std::size_t>(bands_) + 1, 0);
  for (const auto& edge : edges) {
    const auto [first, last] = band_range(edge);
    for (int band = first; band <= last; ++band) ++band_start_[static_cast<std::size_t>(band) + 1];
  }
  for (std::size_t index = 1; index < band_start_.size(); ++index) band_start_[index] += band_start_[index - 1];
  band_edges_.resize(band_start_.back());
  auto fill = band_start_;
  for (const auto& edge : edges) {
    const auto [first, last] = band_range(edge);
    for (int band = first; band <= last; ++band) band_edges_[fill[static_cast<std::size_t>(band)]++] = edge;
  }
}

bool Reference::inside(Point point) const noexcept {
  if (band_edges_.empty()) return false;
  const auto band = static_cast<std::size_t>(clamped_cell(point.y, band_origin_, band_height_, bands_));
  FillCounts counts;
  auto boundary = std::numeric_limits<std::uint32_t>::max();
  for (auto index = band_start_[band]; index < band_start_[band + 1]; ++index) {
    const auto& edge = band_edges_[index];
    if (edge.polygon < boundary && on_edge(point, edge.start, edge.end)) boundary = edge.polygon;
    count_edge(point, edge.start, edge.end, counts);
  }
  if (boundary != std::numeric_limits<std::uint32_t>::max()) {
    std::vector<const std::vector<Point>*> polygons;
    polygons.reserve(closed_.size());
    for (const auto contour : closed_) polygons.push_back(&contours_[contour].polygon);
    return filled_boundary(boundary, polygons, fill_rule_);
  }
  return fill_rule_ == FillRule::even_odd ? counts.crossings % 2 == 1 : counts.winding != 0;
}

Nearest Reference::nearest(Point point, double limit, bool regions_only, double low, double high) const noexcept {
  return find(point, limit, regions_only, low, high).nearest;
}

CurvePoint Reference::closest(Point point, double limit, bool regions_only, double low, double high) const noexcept {
  const auto found = find(point, limit, regions_only, low, high);
  if (found.index == std::numeric_limits<std::uint32_t>::max()) return {};
  const auto& ref = pieces_[found.index];
  const auto& contour = contours_[ref.contour];
  const auto& piece = contour.pieces[ref.piece];
  const Point chord{piece.end.x - piece.start.x, piece.end.y - piece.start.y};
  auto tangent = unit(chord, {1.0, 0.0});
  if (ref.piece < contour.tangents.size()) {
    const auto& ends = contour.tangents[ref.piece];
    tangent = unit({ends.start.x + (ends.end.x - ends.start.x) * found.ratio,
                    ends.start.y + (ends.end.y - ends.start.y) * found.ratio}, tangent);
  }
  return {found.nearest.distance_squared, found.nearest.length,
          {piece.start.x + chord.x * found.ratio, piece.start.y + chord.y * found.ratio}, tangent,
          found.ratio <= 0.0 || found.ratio >= 1.0};
}

Reference::Found Reference::find(Point point, double limit, bool regions_only, double low, double high) const noexcept {
  Nearest best;
  auto best_index = std::numeric_limits<std::uint32_t>::max();
  double best_ratio{};
  if (pieces_.empty()) return {};
  const auto visit = [&](std::uint32_t index) {
    const auto& ref = pieces_[index];
    if (regions_only && !contours_[ref.contour].closed) return;
    const auto& piece = contours_[ref.contour].pieces[ref.piece];
    const double from = ref.offset + piece.start_length;
    if (from + piece.length < low || from > high) return;
    const double first = piece.length > 0.0 ? std::max(0.0, (low - from) / piece.length) : 0.0;
    const double last = piece.length > 0.0 ? std::min(1.0, (high - from) / piece.length) : 1.0;
    const double dx = piece.end.x - piece.start.x, dy = piece.end.y - piece.start.y;
    const double squared = dx * dx + dy * dy;
    // max(min()) as before: a NaN projection clamps to the end, not NaN.
    const double ratio = squared == 0.0 ? first : std::max(first, std::min(last, ((point.x - piece.start.x) * dx +
        (point.y - piece.start.y) * dy) / squared));
    const Point nearest{piece.start.x + dx * ratio, piece.start.y + dy * ratio};
    const double candidate = std::pow(point.x - nearest.x, 2.0) + std::pow(point.y - nearest.y, 2.0);
    if (candidate < best.distance_squared || (candidate == best.distance_squared && index < best_index)) {
      best = {candidate, ref.offset + piece.start_length + piece.length * ratio};
      best_index = index;
      best_ratio = ratio;
    }
  };
  const int cx = clamped_cell(point.x, grid_origin_.x, cell_, columns_);
  const int cy = clamped_cell(point.y, grid_origin_.y, cell_, rows_);
  for (int ring = 0;; ++ring) {
    const int x0 = cx - ring, x1 = cx + ring, y0 = cy - ring, y1 = cy + ring;
    for (int y = std::max(0, y0); y <= std::min(rows_ - 1, y1); ++y)
      for (int x = std::max(0, x0); x <= std::min(columns_ - 1, x1); ++x) {
        if (y != y0 && y != y1 && x != x0 && x != x1) continue;  // ring cells only
        const auto cell = static_cast<std::size_t>(y) * columns_ + x;
        for (auto at = cell_start_[cell]; at < cell_start_[cell + 1]; ++at) visit(cell_pieces_[at]);
      }
    // Unvisited pieces lie wholly inside unvisited cells, which form up to four
    // grid strips beyond the visited block. Stop once the best distance is
    // strictly below the distance to every strip (no farther piece can win or
    // tie), or once every strip lies beyond the limit.
    const double left = grid_origin_.x, top = grid_origin_.y;
    const double right = left + columns_ * cell_, bottom = top + rows_ * cell_;
    const double block_left = left + std::max(0, x0) * cell_, block_right = left + (std::min(columns_ - 1, x1) + 1) * cell_;
    const double block_top = top + std::max(0, y0) * cell_, block_bottom = top + (std::min(rows_ - 1, y1) + 1) * cell_;
    // Strips grow by a hair so rounding at cell edges cannot overstate the bound.
    const double margin = cell_ * 1e-6;
    const auto strip = [&](double x0w, double x1w, double y0w, double y1w) {
      const double dx = std::max({x0w - margin - point.x, 0.0, point.x - x1w - margin});
      const double dy = std::max({y0w - margin - point.y, 0.0, point.y - y1w - margin});
      return dx * dx + dy * dy;
    };
    double bound = std::numeric_limits<double>::infinity();
    if (x0 > 0) bound = std::min(bound, strip(left, block_left, top, bottom));
    if (x1 < columns_ - 1) bound = std::min(bound, strip(block_right, right, top, bottom));
    if (y0 > 0) bound = std::min(bound, strip(left, right, top, block_top));
    if (y1 < rows_ - 1) bound = std::min(bound, strip(left, right, block_bottom, bottom));
    if (!std::isfinite(bound) || best.distance_squared < bound || bound > limit * limit) break;
  }
  return {best, best_index, best_ratio};
}

Reference build_reference(const CanonicalPath& geometry, AffineTransform relative, bool regions, bool closed, double tolerance,
                          bool tangents) {
  std::vector<Contour> contours;
  Contour contour; Point cursor{}, first{}; bool active = false;
  std::vector<PieceTangents> curve_tangents;
  const auto linear = [&](Point value) {
    return Point{relative.a * value.x + relative.c * value.y, relative.b * value.x + relative.d * value.y};
  };
  const auto append = [&](Point point, Contour& target, Point& from, const PieceTangents* ends = nullptr) {
    const Point transformed = transform_point(relative, point);
    const Point transformed_from = transform_point(relative, from);
    const double length = std::hypot(transformed.x - transformed_from.x,
                                     transformed.y - transformed_from.y);
    if (length > 0.0) {
      target.pieces.push_back({transformed_from, transformed, target.length, length});
      if (tangents) {
        const Point chord{(transformed.x - transformed_from.x) / length, (transformed.y - transformed_from.y) / length};
        target.tangents.push_back(ends ? PieceTangents{unit(linear(ends->start), chord), unit(linear(ends->end), chord)}
                                       : PieceTangents{chord, chord});
      }
    }
    target.length += length; target.polygon.push_back(transformed); from = point;
  };
  // Flattened cubic pieces in order, each with the curve's own end directions.
  const auto append_cubic = [&](Point c1, Point c2, Point end) {
    std::vector<Point> points;
    curve_tangents.clear();
    flatten_cubic(cursor, c1, c2, end, points, tolerance, tangents ? &curve_tangents : nullptr);
    for (std::size_t i = 0; i < points.size(); ++i)
      append(points[i], contour, cursor, tangents ? &curve_tangents[i] : nullptr);
  };
  const auto finish = [&] {
    if (active && closed && !contour.closed) {
      if (cursor != first) append(first, contour, cursor);
      contour.closed = regions;
    }
    if (active) contours.push_back(std::move(contour));
    contour = {}; active = false;
  };
  for (const auto& element : geometry.elements) {
    if (element.verb == PathVerb::move) {
      finish(); cursor = first = element.points[0]; active = true;
      contour.polygon.push_back(transform_point(relative, cursor));
    } else if (element.verb == PathVerb::line && active) {
      append(element.points[0], contour, cursor);
    } else if (element.verb == PathVerb::quadratic && active) {
      const Point c1{cursor.x + (element.points[0].x - cursor.x) * 2.0 / 3.0,
                     cursor.y + (element.points[0].y - cursor.y) * 2.0 / 3.0};
      const Point c2{element.points[1].x + (element.points[0].x - element.points[1].x) * 2.0 / 3.0,
                     element.points[1].y + (element.points[0].y - element.points[1].y) * 2.0 / 3.0};
      append_cubic(c1, c2, element.points[1]);
    } else if (element.verb == PathVerb::cubic && active) {
      append_cubic(element.points[0], element.points[1], element.points[2]);
    } else if (element.verb == PathVerb::close && active) {
      if (cursor != first) append(first, contour, cursor);
      contour.closed = regions;
    }
  }
  finish();
  return Reference(std::move(contours), geometry.fill_rule);
}

std::optional<PathSample> sample_contour(const Contour& contour, double distance, int direction) noexcept {
  if (contour.length <= 0.0) return std::nullopt;
  const double bounded = std::clamp(distance, 0.0, contour.length);
  // The first piece whose end reaches the distance, as a linear scan would find.
  const auto piece = std::ranges::partition_point(contour.pieces, [&](const Piece& value) {
    return bounded > value.start_length + value.length;
  });
  if (piece != contour.pieces.end()) {
    const double ratio = std::clamp((bounded - piece->start_length) / piece->length, 0.0, 1.0);
    const double dx = piece->end.x - piece->start.x, dy = piece->end.y - piece->start.y;
    const double length = std::hypot(dx, dy);
    return PathSample{{piece->start.x + dx * ratio, piece->start.y + dy * ratio},
                      {direction * dx / length, direction * dy / length}};
  }
  const auto& last = contour.pieces.back(); const double dx = last.end.x - last.start.x, dy = last.end.y - last.start.y;
  const double length = std::hypot(dx, dy); return PathSample{last.end, {direction * dx / length, direction * dy / length}};
}

}  // namespace vecto::core::field_reference
