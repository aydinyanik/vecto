#include "vecto/core/evaluator.hpp"
#include "vecto/geometry/grid_split.hpp"
#include "vecto/geometry/path_reverse.hpp"
#include "vecto/core/work_pool.hpp"

#include "include/core/SkPath.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkStrokeRec.h"
#include "include/effects/SkDashPathEffect.h"
#include "include/pathops/SkPathOps.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <numeric>
#include <ranges>

namespace vecto::core {
namespace {

std::size_t used_points(PathVerb verb) noexcept {
  switch (verb) {
    case PathVerb::move:
    case PathVerb::line: return 1;
    case PathVerb::quadratic: return 2;
    case PathVerb::cubic: return 3;
    case PathVerb::close: return 0;
  }
  return 0;
}

// `origin` is subtracted before the float cast (PathOps works in float).
SkPath to_sk_path(const CanonicalPath& source, Point origin = {}) {
  const auto x = [&](const Point& point) { return static_cast<float>(point.x - origin.x); };
  const auto y = [&](const Point& point) { return static_cast<float>(point.y - origin.y); };
  SkPathBuilder builder;
  builder.setFillType(source.fill_rule == FillRule::even_odd
                          ? SkPathFillType::kEvenOdd
                          : SkPathFillType::kWinding);
  for (const auto& element : source.elements) {
    switch (element.verb) {
      case PathVerb::move:
        builder.moveTo(x(element.points[0]), y(element.points[0]));
        break;
      case PathVerb::line:
        builder.lineTo(x(element.points[0]), y(element.points[0]));
        break;
      case PathVerb::quadratic:
        builder.quadTo(x(element.points[0]), y(element.points[0]),
                       x(element.points[1]), y(element.points[1]));
        break;
      case PathVerb::cubic:
        builder.cubicTo(x(element.points[0]), y(element.points[0]),
                        x(element.points[1]), y(element.points[1]),
                        x(element.points[2]), y(element.points[2]));
        break;
      case PathVerb::close: builder.close(); break;
    }
  }
  return builder.detach();
}

// `origin` is added back to every point (see to_sk_path).
CanonicalPath from_sk_path(const SkPath& source, Point origin = {}) {
  CanonicalPath output;
  output.fill_rule = source.getFillType() == SkPathFillType::kEvenOdd ||
          source.getFillType() == SkPathFillType::kInverseEvenOdd
      ? FillRule::even_odd : FillRule::non_zero;
  SkPath::Iter iterator(source, false);
  SkPoint points[4];
  for (;;) {
    const auto verb = iterator.next(points);
    if (verb == SkPath::kDone_Verb) break;
    PathElement element;
    switch (verb) {
      case SkPath::kMove_Verb:
        element.verb = PathVerb::move;
        element.points[0] = {points[0].x(), points[0].y()};
        break;
      case SkPath::kLine_Verb:
        element.verb = PathVerb::line;
        element.points[0] = {points[1].x(), points[1].y()};
        break;
      case SkPath::kQuad_Verb:
        element.verb = PathVerb::quadratic;
        element.points[0] = {points[1].x(), points[1].y()};
        element.points[1] = {points[2].x(), points[2].y()};
        break;
      case SkPath::kConic_Verb: {
        // PathOps may emit conics. Converting the exact rational segment is not
        // representable in CanonicalPath, so ask Skia for two quadratics.
        SkPoint quadratics[5];
        const int count = SkPath::ConvertConicToQuads(
            points[0], points[1], points[2], iterator.conicWeight(), quadratics, 1);
        for (int index = 0; index < count; ++index) {
          PathElement quadratic;
          quadratic.verb = PathVerb::quadratic;
          quadratic.points[0] = {quadratics[index * 2 + 1].x(),
                                 quadratics[index * 2 + 1].y()};
          quadratic.points[1] = {quadratics[index * 2 + 2].x(),
                                 quadratics[index * 2 + 2].y()};
          output.elements.push_back(quadratic);
        }
        continue;
      }
      case SkPath::kCubic_Verb:
        element.verb = PathVerb::cubic;
        element.points[0] = {points[1].x(), points[1].y()};
        element.points[1] = {points[2].x(), points[2].y()};
        element.points[2] = {points[3].x(), points[3].y()};
        break;
      case SkPath::kClose_Verb: element.verb = PathVerb::close; break;
      case SkPath::kDone_Verb: continue;
    }
    output.elements.push_back(element);
  }
  const auto bounds = source.computeTightBounds();
  if (!bounds.isEmpty()) {
    output.bounds = {bounds.x(), bounds.y(), bounds.width(), bounds.height()};
  }
  if (origin.x != 0.0 || origin.y != 0.0) {
    for (auto& element : output.elements)
      for (std::size_t index = 0; index < used_points(element.verb); ++index)
        element.points[index] = {element.points[index].x + origin.x, element.points[index].y + origin.y};
    output.bounds.x += origin.x;
    output.bounds.y += origin.y;
  }
  return output;
}

// Float PathOps loses precision far from the origin: the float step passes the
// Final tolerance near 5e5 units. Operands that reach that far are moved next to
// the origin (an integer offset) and moved back afterwards. Nearer operands keep
// the unshifted conversion, so ordinary documents get bit-identical results.
Point pathops_origin(const std::vector<std::shared_ptr<const CanonicalPath>>& operands) {
  constexpr double kNear = 65536.0;
  double min_x = std::numeric_limits<double>::infinity(), min_y = min_x;
  double max_x = -min_x, max_y = -min_x;
  for (const auto& operand : operands)
    for (const auto& element : operand->elements)
      for (std::size_t index = 0; index < used_points(element.verb); ++index) {
        const auto& point = element.points[index];
        min_x = std::min(min_x, point.x); max_x = std::max(max_x, point.x);
        min_y = std::min(min_y, point.y); max_y = std::max(max_y, point.y);
      }
  if (!(min_x >= -kNear && max_x <= kNear && min_y >= -kNear && max_y <= kNear) &&
      std::isfinite(min_x + max_x + min_y + max_y))
    return {std::round((min_x + max_x) * 0.5), std::round((min_y + max_y) * 0.5)};
  return {};
}

void count_path(const CanonicalPath& path, std::size_t& contours,
                std::size_t& segments) noexcept {
  for (const auto& element : path.elements) {
    if (element.verb == PathVerb::move) ++contours;
    else if (element.verb != PathVerb::close) ++segments;
  }
}

bool apply(const SkPath& left, const SkPath& right, SkPathOp operation,
           SkPath& output) {
  if (!left.isFinite() || !right.isFinite()) return false;
  // Grid Split's interior cells need no edge intersection work. Use Skia's
  // conservative filled-area test, not bounds, so holes/concavities still clip.
  SkRect cell;
  if (operation == kIntersect_SkPathOp &&
      ((right.isRect(&cell) && left.conservativelyContainsRect(cell)) ||
       (left.isRect(&cell) && right.conservativelyContainsRect(cell)))) {
    SkPathBuilder rectangle;
    rectangle.setFillType(SkPathFillType::kEvenOdd);
    rectangle.addRect(cell);
    output = rectangle.detach();
    return true;
  }
  return Op(left, right, operation, &output) && output.isFinite();
}

bool separated(const Rect& left, const Rect& right) noexcept {
  return left.x + left.width < right.x || right.x + right.width < left.x ||
      left.y + left.height < right.y || right.y + right.height < left.y;
}

std::vector<Rect> conservative_contour_bounds(const CanonicalPath& path) {
  std::vector<Rect> bounds;
  double minimum_x = 0.0, minimum_y = 0.0, maximum_x = 0.0, maximum_y = 0.0;
  bool active = false;
  auto include = [&](Point point) {
    if (!active) {
      minimum_x = maximum_x = point.x;
      minimum_y = maximum_y = point.y;
      active = true;
      return;
    }
    minimum_x = std::min(minimum_x, point.x);
    minimum_y = std::min(minimum_y, point.y);
    maximum_x = std::max(maximum_x, point.x);
    maximum_y = std::max(maximum_y, point.y);
  };
  auto finish = [&]() {
    if (!active) return;
    bounds.push_back({minimum_x, minimum_y, maximum_x - minimum_x,
                      maximum_y - minimum_y});
    active = false;
  };
  for (const auto& element : path.elements) {
    if (element.verb == PathVerb::move) finish();
    switch (element.verb) {
      case PathVerb::move:
      case PathVerb::line: include(element.points[0]); break;
      case PathVerb::quadratic:
        include(element.points[0]); include(element.points[1]); break;
      case PathVerb::cubic:
        include(element.points[0]); include(element.points[1]); include(element.points[2]); break;
      case PathVerb::close: break;
    }
  }
  finish();
  return bounds;
}

bool contours_separated(const CanonicalPath& left, const std::vector<Rect>& left_contours,
                        const CanonicalPath& right,
                        const std::vector<Rect>& right_contours) {
  if (separated(left.bounds, right.bounds)) return true;
  return std::ranges::all_of(left_contours, [&](const Rect& left_bounds) {
    return std::ranges::all_of(right_contours, [&](const Rect& right_bounds) {
      return separated(left_bounds, right_bounds);
    });
  });
}

std::shared_ptr<const CanonicalPath> trivial_disjoint_result(
    const std::vector<std::shared_ptr<const CanonicalPath>>& operands,
    BooleanMode mode, FillRule compound_fill_rule) {
  if (operands.empty()) return {};
  if (mode == BooleanMode::compound) {
    auto output = std::make_shared<CanonicalPath>();
    output->fill_rule = compound_fill_rule;
    output->elements.reserve(std::accumulate(
        operands.begin(), operands.end(), std::size_t{},
        [](std::size_t total, const auto& operand) {
          return total + operand->elements.size();
        }));
    bool first = true;
    for (const auto& operand : operands) {
      output->elements.insert(output->elements.end(), operand->elements.begin(),
                              operand->elements.end());
      if (first) {
        output->bounds = operand->bounds;
      } else {
        const auto& a = output->bounds;
        const auto& b = operand->bounds;
        const double x = std::min(a.x, b.x);
        const double y = std::min(a.y, b.y);
        output->bounds = {x, y, std::max(a.x + a.width, b.x + b.width) - x,
                         std::max(a.y + a.height, b.y + b.height) - y};
      }
      first = false;
    }
    return output;
  }
  std::vector<std::vector<Rect>> contour_bounds;
  contour_bounds.reserve(operands.size());
  for (const auto& operand : operands)
    contour_bounds.push_back(conservative_contour_bounds(*operand));
  const auto operands_separated = [&](std::size_t left, std::size_t right) {
    return contours_separated(*operands[left], contour_bounds[left],
                              *operands[right], contour_bounds[right]);
  };
  if (mode == BooleanMode::difference && std::ranges::all_of(
          std::views::iota(std::size_t{1}, operands.size()), [&](std::size_t index) {
            return operands_separated(0, index);
          })) return operands.front();
  bool pairwise_disjoint = true;
  for (std::size_t left = 0; pairwise_disjoint && left < operands.size(); ++left) {
    for (std::size_t right = left + 1; right < operands.size(); ++right) {
       if (!operands_separated(left, right)) {
        pairwise_disjoint = false; break;
      }
    }
  }
  if (mode == BooleanMode::intersection && !pairwise_disjoint) return {};
  if (mode == BooleanMode::intersection && operands.size() > 1)
    return std::make_shared<const CanonicalPath>();
  if (!pairwise_disjoint || (mode != BooleanMode::union_ && mode != BooleanMode::xor_))
    return {};
  if (!std::ranges::all_of(operands, [&](const auto& operand) {
        return operand->fill_rule == operands.front()->fill_rule;
      })) return {};
  auto output = std::make_shared<CanonicalPath>();
  output->fill_rule = operands.front()->fill_rule;
  output->elements.reserve(std::accumulate(
      operands.begin(), operands.end(), std::size_t{},
      [](std::size_t total, const auto& operand) {
        return total + operand->elements.size();
      }));
  for (const auto& operand : operands) {
    output->elements.insert(output->elements.end(), operand->elements.begin(),
                            operand->elements.end());
    output->bounds = output->bounds.empty() ? operand->bounds
                                            : united(output->bounds, operand->bounds);
  }
  return output;
}

}  // namespace

BooleanPathOperationResult evaluate_boolean_paths(
    const std::vector<std::shared_ptr<const CanonicalPath>>& operands,
    BooleanMode mode, const BooleanEvaluationOptions& options) {
  // Path-only callers carry no cutter travel; Punch removes like Difference.
  if (mode == BooleanMode::punch) mode = BooleanMode::difference;
  BooleanPathOperationResult result;
  std::vector<std::shared_ptr<const CanonicalPath>> eligible;
  eligible.reserve(operands.size());
  bool first_operand = true;
  bool empty_result = false;
  for (const auto& operand : operands) {
    if (!operand) continue;
    if (operand->elements.empty()) {
      empty_result = empty_result || mode == BooleanMode::intersection ||
          (mode == BooleanMode::difference && first_operand);
    } else {
      count_path(*operand, result.input_contours, result.input_segments);
      eligible.push_back(operand);
    }
    first_operand = false;
  }
  if (empty_result || eligible.empty()) {
    result.path = std::make_shared<const CanonicalPath>();
    return result;
  }
  if (auto trivial = trivial_disjoint_result(
          eligible, mode, options.compound_fill_rule)) {
    count_path(*trivial, result.result_contours, result.result_segments);
    result.path = std::move(trivial);
    return result;
  }
  std::vector<SkPath> paths;
  paths.reserve(eligible.size());
  const auto origin = pathops_origin(eligible);
  for (const auto& operand : eligible) paths.push_back(to_sk_path(*operand, origin));
  // Union and xor results grow with every operand. Both are associative, so
  // operands combine in a balanced tree: each PathOp sees inputs of similar
  // size instead of one growing result against every remaining operand. The
  // pairs of one level are independent and combine concurrently. An
  // intersection only shrinks, so it stays sequential and stops once empty.
  const auto reduce = [](std::vector<SkPath> level, SkPathOp operation, SkPath& output) {
    if (operation == kIntersect_SkPathOp) {
      output = std::move(level.front());
      for (std::size_t index = 1; index < level.size() && !output.isEmpty(); ++index) {
        SkPath combined;
        if (!apply(output, level[index], operation, combined)) return false;
        output = std::move(combined);
      }
      return true;
    }
    while (level.size() > 1) {
      const std::size_t pairs = level.size() / 2;
      std::vector<SkPath> next(pairs);
      std::vector<unsigned char> applied(pairs);
      std::size_t points{};
      for (const auto& path : level) points += static_cast<std::size_t>(path.countPoints());
      parallel_work(pairs, points * 256, [&](std::size_t pair) {
        applied[pair] = apply(level[pair * 2], level[pair * 2 + 1], operation, next[pair]);
      });
      if (std::ranges::find(applied, 0) != applied.end()) return false;
      if (level.size() % 2 != 0) next.push_back(std::move(level.back()));
      level = std::move(next);
    }
    output = std::move(level.front());
    return true;
  };
  const auto combine = [mode, &reduce](const std::vector<SkPath>& input,
                                       SkPath& output) {
    if (mode == BooleanMode::difference && input.size() > 1) {
      SkPath rest;
      if (!reduce({input.begin() + 1, input.end()}, kUnion_SkPathOp, rest)) return false;
      SkPath difference;
      if (!apply(input.front(), rest, kDifference_SkPathOp, difference)) return false;
      output = std::move(difference);
      return true;
    }
    const SkPathOp operation = mode == BooleanMode::intersection
        ? kIntersect_SkPathOp : mode == BooleanMode::xor_
        ? kXOR_SkPathOp : kUnion_SkPathOp;
    return reduce(input, operation, output);
  };

  SkPath output;
  bool valid = combine(paths, output);
  if (!valid) {
    // Parametric primitives can temporarily become self-intersecting while a
    // handle is dragged. Normalize only disposable PathOps input, then retry;
    // authoritative primitive/path intent and canonical source curves remain
    // untouched.
    std::vector<SkPath> normalized;
    normalized.reserve(paths.size());
    for (const auto& path : paths) {
      SkPath simplified;
      if (!path.isFinite() || !Simplify(path, &simplified) ||
          !simplified.isFinite()) {
        normalized.clear();
        break;
      }
      normalized.push_back(std::move(simplified));
    }
    valid = normalized.size() == paths.size() && combine(normalized, output);
  }
  if (!valid) {
    result.warning = "Skia PathOps rejected non-finite or topologically invalid input";
    return result;
  }
  auto canonical = std::make_shared<CanonicalPath>(from_sk_path(output, origin));
  count_path(*canonical, result.result_contours, result.result_segments);
  result.path = std::move(canonical);
  return result;
}

CanonicalPath expand_canonical_stroke(const CanonicalPath& path, double width,
                                      StrokeCap cap, StrokeJoin join,
                                      double miter_limit,
                                      const std::vector<double>& dash_pattern,
                                      double dash_offset) {
  if (!std::isfinite(width) || width <= 0.0 || !std::isfinite(miter_limit) ||
      !std::isfinite(dash_offset)) return {};
  SkStrokeRec stroke(SkStrokeRec::kFill_InitStyle);
  stroke.setStrokeStyle(static_cast<SkScalar>(width));
  const auto sk_cap = cap == StrokeCap::round ? SkPaint::kRound_Cap
      : cap == StrokeCap::square ? SkPaint::kSquare_Cap : SkPaint::kButt_Cap;
  const auto sk_join = join == StrokeJoin::round ? SkPaint::kRound_Join
      : join == StrokeJoin::bevel ? SkPaint::kBevel_Join : SkPaint::kMiter_Join;
  stroke.setStrokeParams(sk_cap, sk_join,
                         static_cast<SkScalar>(std::max(1.0, miter_limit)));
  SkPath source = to_sk_path(path);
  if (!dash_pattern.empty()) {
    std::vector<SkScalar> intervals;
    intervals.reserve(dash_pattern.size() * 2U);
    for (const double part : dash_pattern) {
      if (!std::isfinite(part) || part <= 0.0) return {};
      intervals.push_back(static_cast<SkScalar>(part));
    }
    if ((intervals.size() & 1U) != 0U) {
      const std::size_t count = intervals.size();
      for (std::size_t index = 0; index < count; ++index)
        intervals.push_back(intervals[index]);
    }
    auto dash = SkDashPathEffect::Make(
        SkSpan<const SkScalar>(intervals.data(), intervals.size()),
        static_cast<SkScalar>(dash_offset));
    SkPathBuilder dashed;
    if (!dash || !dash->filterPath(&dashed, source, &stroke)) return {};
    source = dashed.detach();
  }
  SkPathBuilder output;
  if (!stroke.applyToPath(&output, source)) return {};
  return from_sk_path(output.detach());
}

namespace {

Point segment_point(Point from, const PathElement& element, double t) {
  const double u = 1.0 - t;
  const auto& p = element.points;
  switch (element.verb) {
    case PathVerb::quadratic:
      return {u * u * from.x + 2.0 * u * t * p[0].x + t * t * p[1].x,
              u * u * from.y + 2.0 * u * t * p[0].y + t * t * p[1].y};
    case PathVerb::cubic:
      return {u * u * u * from.x + 3.0 * u * u * t * p[0].x +
                  3.0 * u * t * t * p[1].x + t * t * t * p[2].x,
              u * u * u * from.y + 3.0 * u * u * t * p[0].y +
                  3.0 * u * t * t * p[1].y + t * t * t * p[2].y};
    default:
      return {u * from.x + t * p[0].x, u * from.y + t * p[0].y};
  }
}

// One contour: a point on its first segment and twice its signed area.
// Curves are sampled, which is enough for the sign.
struct ContourShape {
  SkPath shape;
  SkRect bounds;
  SkPoint probe;
  double area = 0.0;
};

ContourShape contour_shape(CanonicalPath contour) {
  ContourShape result;
  Point start{};
  Point previous{};
  const auto to = [&](Point next) {
    result.area += previous.x * next.y - next.x * previous.y;
    previous = next;
  };
  bool probed = false;
  for (const auto& element : contour.elements) {
    if (element.verb == PathVerb::move) {
      start = previous = element.points[0];
      continue;
    }
    if (element.verb == PathVerb::close) {
      to(start);
      continue;
    }
    const Point from = previous;
    if (!probed) {
      const auto middle = segment_point(from, element, 0.5);
      result.probe = SkPoint::Make(static_cast<float>(middle.x),
                                   static_cast<float>(middle.y));
      probed = true;
    }
    if (element.verb == PathVerb::line) {
      to(element.points[0]);
      continue;
    }
    for (int index = 1; index <= 8; ++index)
      to(segment_point(from, element, index / 8.0));
  }
  to(start);
  contour.fill_rule = FillRule::even_odd;
  result.shape = to_sk_path(contour);
  result.bounds = result.shape.getBounds();
  return result;
}

// Simplify output never crosses itself, so a contour inside an odd number of
// other contours is a hole. Holes get the opposite direction of filled
// contours, which keeps the even-odd result under the non-zero rule. Skia's
// AsWinding left the Albert Sans "d" counter wound like its outline (the
// counter's right side lies on the stem edge), filling the hole.
CanonicalPath wound_by_nesting(const CanonicalPath& simplified) {
  std::vector<CanonicalPath> contours;
  for (const auto& element : simplified.elements) {
    if (element.verb == PathVerb::move || contours.empty())
      contours.emplace_back();
    contours.back().elements.push_back(element);
  }
  std::vector<ContourShape> shapes;
  shapes.reserve(contours.size());
  for (const auto& contour : contours)
    shapes.push_back(contour_shape(contour));

  CanonicalPath output;
  output.fill_rule = FillRule::non_zero;
  output.bounds = simplified.bounds;
  for (std::size_t index = 0; index < contours.size(); ++index) {
    const auto& shape = shapes[index];
    int depth = 0;
    for (std::size_t other = 0; other < contours.size(); ++other) {
      const auto& outer = shapes[other];
      // Only a larger contour can enclose this one.
      if (other == index || std::abs(outer.area) <= std::abs(shape.area))
        continue;
      if (outer.bounds.contains(shape.probe.x(), shape.probe.y()) &&
          outer.shape.contains(shape.probe.x(), shape.probe.y()))
        ++depth;
    }
    const bool hole = depth % 2 == 1;
    const bool positive = shape.area > 0.0;
    const auto oriented = positive == !hole
        ? contours[index]
        : geometry::reverse_path(contours[index]);
    output.elements.insert(output.elements.end(),
                           oriented.elements.begin(), oriented.elements.end());
  }
  return output;
}

}  // namespace

BooleanPathOperationResult normalize_canonical_fill(const CanonicalPath& path) {
  BooleanPathOperationResult result;
  count_path(path, result.input_contours, result.input_segments);
  const auto source = to_sk_path(path);
  SkPath simplified;
  if (!source.isFinite() || !Simplify(source, &simplified) ||
      !simplified.isFinite()) {
    result.warning = "Glyph contour overlap resolution failed; retaining source outlines";
    return result;
  }
  auto canonical = std::make_shared<CanonicalPath>(
      wound_by_nesting(from_sk_path(simplified)));
  count_path(*canonical, result.result_contours, result.result_segments);
  result.path = std::move(canonical);
  return result;
}

bool robust_boolean_backend_available() noexcept { return true; }

}  // namespace vecto::core

namespace vecto::geometry {

GridCellClipper prepare_grid_cell_clipper(const core::CanonicalPath& input,
    core::GridSplitOutput output_mode, core::GridSplitFit fit) {
  using namespace core;
  auto source = to_sk_path(input);
  const auto bounds = source.computeTightBounds();
  // Control hulls conservatively locate every source boundary, including holes
  // and implicit closing lines. Interior cells without any boundary need only a
  // point containment test; ambiguous cells retain exact PathOps.
  std::vector<SkRect> edges;
  SkPath::Iter iter(source, true);
  SkPoint points[4];
  for (auto verb = iter.next(points); verb != SkPath::kDone_Verb; verb = iter.next(points)) {
    if (verb == SkPath::kMove_Verb || verb == SkPath::kClose_Verb) continue;
    const int count = verb == SkPath::kLine_Verb ? 2 : verb == SkPath::kCubic_Verb ? 4 : 3;
    auto edge = SkRect::MakeLTRB(points[0].x(), points[0].y(), points[0].x(), points[0].y());
    for (int i = 1; i < count; ++i)
      edge = SkRect::MakeLTRB(std::min(edge.left(), points[i].x()), std::min(edge.top(), points[i].y()),
          std::max(edge.right(), points[i].x()), std::max(edge.bottom(), points[i].y()));
    edges.push_back(edge);
  }
  return [source = std::move(source), bounds, edges = std::move(edges), output_mode, fit,
      simplified = std::optional<SkPath>{}, tried_simplify = false](const GridCell& cell) mutable -> CanonicalPath {
    const auto& b = cell.path.bounds;
    const auto rect = SkRect::MakeLTRB(static_cast<float>(b.x), static_cast<float>(b.y),
                                       static_cast<float>(b.x + b.width), static_cast<float>(b.y + b.height));
    if (!source.isFinite() || rect.isEmpty()) return {};
    const bool whole = output_mode == GridSplitOutput::whole_cells;
    if (whole && fit == GridSplitFit::bounding_box)
      return bounds.contains(rect) ? cell.path : CanonicalPath{};
    const bool center_inside = source.contains(rect.centerX(), rect.centerY());
    if (whole && fit == GridSplitFit::center_inside)
      return center_inside ? cell.path : CanonicalPath{};
    if (whole && (!bounds.contains(rect) || !center_inside)) return {};
    if (!SkRect::Intersects(bounds, rect)) return {};
    const bool contained = source.conservativelyContainsRect(rect) || (center_inside &&
        std::ranges::none_of(edges, [&](const auto& edge) {
          return edge.right() > rect.left() && edge.left() < rect.right() &&
              edge.bottom() > rect.top() && edge.top() < rect.bottom();
        }));
    SkPathBuilder builder;
    builder.setFillType(SkPathFillType::kEvenOdd);
    builder.addRect(rect);
    const auto boundary = builder.detach();
    if (contained) return whole ? cell.path : from_sk_path(boundary);
    SkPath result;
    const auto perform = [&](const SkPath& shape) {
      return whole ? apply(boundary, shape, kDifference_SkPathOp, result)
                   : apply(shape, boundary, kIntersect_SkPathOp, result);
    };
    if (!perform(source)) {
      if (!tried_simplify) { simplified = Simplify(source); tried_simplify = true; }
      if (!simplified || !perform(*simplified)) return {};
    }
    if (whole) return result.isEmpty() ? cell.path : CanonicalPath{};
    return from_sk_path(result);
  };
}

}  // namespace vecto::geometry
