#include "blend_range.hpp"

#include "vecto/core/document_intents.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace vecto::core {
namespace {

constexpr double kEdgeTolerance = 1e-9;

bool same_progress(double left, double right) noexcept {
  return std::abs(left - right) < kEdgeTolerance;
}

// The wrap cell [cell, cell + 1] a mapped position belongs to. A position on a
// boundary stays with the steps it connects to in the direction of travel.
double wrap_cell(double position, double direction, bool first) noexcept {
  const double nearest = std::round(position);
  if (!same_progress(position, nearest)) return std::floor(position);
  const bool arriving_upward = !first && direction > 0.0;
  const bool leaving_downward = first && direction < 0.0;
  return arriving_upward || leaving_downward ? nearest - 1.0 : nearest;
}

// Appends the steps of `span` that lie on the part [first, last] of the chain, plus
// its limits when `exact_edges` asks for them. `place_of` turns chain progress into
// the place the step occupies.
template <typename PlaceOf>
void append_chain_part(double first, double last, BlendRangeSpan span, std::size_t intervals,
                       bool exact_edges, PlaceOf place_of, std::vector<BlendRangeSample>& result) {
  const double from = std::max(first, span.start);
  const double to = std::min(last, span.end);
  if (from > to) return;
  if (exact_edges && to - from <= kEdgeTolerance) return;
  const double width = span.end - span.start;
  const double count = static_cast<double>(intervals);
  bool starts_run = !result.empty();
  const auto append = [&](double t) {
    result.push_back({t, place_of(span.start + width * t), 0.0, starts_run});
    starts_run = false;
  };
  const double from_t = (from - span.start) / width;
  const double to_t = (to - span.start) / width;
  const auto first_step = static_cast<std::size_t>(
      std::max(0.0, std::ceil(from_t * count - kEdgeTolerance)));
  const auto last_step = static_cast<std::size_t>(
      std::min(count, std::floor(to_t * count + kEdgeTolerance)));
  const auto grid_t = [&](std::size_t step) { return static_cast<double>(step) / count; };
  const bool has_grid = first_step <= last_step;
  if (exact_edges && (!has_grid || !same_progress(grid_t(first_step), from_t))) append(from_t);
  if (has_grid) {
    for (std::size_t step = first_step; step <= last_step; ++step) append(grid_t(step));
  }
  if (exact_edges && (!has_grid || !same_progress(grid_t(last_step), to_t))) append(to_t);
}

void append_cut_samples(const BlendRange& range, BlendRangeSpan span, std::size_t intervals,
                        bool exact_edges, std::vector<BlendRangeSample>& result) {
  const double length = std::abs(range.end - range.start);
  if (length <= kEdgeTolerance) return;
  const double position = std::min(range.start, range.end) + range.offset;
  const auto place_of = [](double chain) { return chain; };
  if (!range.wrap) {
    const double first = std::max(position, 0.0);
    const double last = std::min(position + length, 1.0);
    if (last - first <= kEdgeTolerance) return;
    append_chain_part(first, last, span, intervals, exact_edges, place_of, result);
    return;
  }
  const double first = position - std::floor(position);
  if (length >= 1.0 - kEdgeTolerance) {
    append_chain_part(0.0, 1.0, span, intervals, exact_edges, place_of, result);
  } else if (first + length <= 1.0) {
    append_chain_part(first, first + length, span, intervals, exact_edges, place_of, result);
  } else {
    append_chain_part(0.0, first + length - 1.0, span, intervals, exact_edges, place_of, result);
    append_chain_part(first, 1.0, span, intervals, exact_edges, place_of, result);
  }
}

void append_mapped_samples(const BlendRange& range, BlendRangeSpan span, std::size_t intervals,
                           bool exact_edges, std::vector<BlendRangeSample>& result) {
  const double origin = range.start + range.offset;
  const double travel = range.end - range.start;
  const double width = span.end - span.start;
  const auto position_of = [&](double t) { return origin + travel * (span.start + width * t); };
  if (travel == 0.0) {
    const double cell = origin >= 0.0 && origin <= 1.0 ? 0.0 : std::floor(origin);
    if (!range.wrap && cell != 0.0) return;
    for (std::size_t step = 0; step <= intervals; ++step) {
      const double t = static_cast<double>(step) / static_cast<double>(intervals);
      result.push_back({t, origin - cell, cell, false});
    }
    return;
  }
  if (!range.wrap) {
    // Steps that slide past an end of the chain or spine disappear.
    const double at_zero = -origin / travel;
    const double at_one = (1.0 - origin) / travel;
    const double first = std::max(std::min(at_zero, at_one), 0.0);
    const double last = std::min(std::max(at_zero, at_one), 1.0);
    if (last - first <= kEdgeTolerance) return;
    const auto place_of = [&](double chain) {
      return std::clamp(origin + travel * chain, 0.0, 1.0);
    };
    append_chain_part(first, last, span, intervals, exact_edges, place_of, result);
    return;
  }
  double cell = wrap_cell(position_of(0.0), travel, true);
  double previous_t = 0.0;
  bool starts_run = false;
  for (std::size_t step = 0; step <= intervals; ++step) {
    const double t = static_cast<double>(step) / static_cast<double>(intervals);
    const double position = position_of(t);
    const double next_cell = wrap_cell(position, travel, step == 0);
    if (next_cell != cell) {
      if (exact_edges) {
        const double boundary = travel > 0.0 ? next_cell : cell;
        const double previous = position_of(previous_t);
        const double crossing = previous_t +
            (boundary - previous) / (position - previous) * (t - previous_t);
        if (!same_progress(result.back().t, crossing))
          result.push_back({crossing, boundary - cell, cell, false});
        result.push_back({crossing, boundary - next_cell, next_cell, true});
      } else {
        starts_run = true;
      }
      cell = next_cell;
    }
    result.push_back({t, std::clamp(position - cell, 0.0, 1.0), cell, starts_run});
    starts_run = false;
    previous_t = t;
  }
}

}  // namespace

BlendRange blend_range_of(const BlendIntent& blend) noexcept {
  return {blend.range_start, blend.range_end, blend.range_offset, blend.range_map_full,
          blend.range_wrap};
}

bool blend_range_is_default(const BlendRange& range) noexcept {
  // Whole turns of a wrapping Offset land back on the complete Blend.
  const double rest = range.wrap ? std::round(range.offset) : 0.0;
  return range.start == 0.0 && range.end == 1.0 && same_progress(range.offset, rest);
}

double blend_range_extent_scale(const BlendRange& range) noexcept {
  return range.map_full ? std::abs(range.end - range.start) : 1.0;
}

std::vector<BlendRangeSample> blend_range_samples(
    const BlendRange& range, BlendRangeSpan span, std::size_t intervals, bool exact_edges) {
  std::vector<BlendRangeSample> result;
  result.reserve(intervals + 3);
  if (range.map_full && !blend_range_is_default(range))
    append_mapped_samples(range, span, intervals, exact_edges, result);
  else
    append_cut_samples(range, span, intervals, exact_edges, result);
  return result;
}

double blend_range_mapped_place(const BlendRange& range, double chain, double cell) noexcept {
  const double position = range.start + range.offset + (range.end - range.start) * chain;
  return std::clamp(position - cell, 0.0, 1.0);
}

BlendRangeCenterPath::BlendRangeCenterPath(std::vector<Point> centers,
                                           std::vector<BlendShapeSplineSegment> spline)
    : centers_(std::move(centers)), spline_(std::move(spline)) {}

Point BlendRangeCenterPath::at(double chain) const noexcept {
  if (centers_.empty()) return {};
  if (centers_.size() == 1) return centers_.front();
  const auto segments = centers_.size() - 1;
  const double scaled = std::clamp(chain, 0.0, 1.0) * static_cast<double>(segments);
  const auto segment = std::min(static_cast<std::size_t>(scaled), segments - 1);
  const double t = scaled - static_cast<double>(segment);
  if (spline_.size() == segments) return blend_shape_spline_center(spline_[segment], t);
  const Point& from = centers_[segment];
  const Point& to = centers_[segment + 1];
  return {from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t};
}

}  // namespace vecto::core
