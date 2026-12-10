#include "modifier_input_evaluation.hpp"

#include "vecto/core/object_output.hpp"
#include "vecto/core/rect_geometry.hpp"

#include <algorithm>

namespace vecto::core {
namespace {

bool endpoint(const PathElement& element) noexcept { return element.verb != PathVerb::close; }

// [first, end) element ranges of each contour.
std::vector<std::pair<std::size_t, std::size_t>> contour_ranges(const CanonicalPath& path) {
  std::vector<std::pair<std::size_t, std::size_t>> ranges;
  for (std::size_t index = 0; index < path.elements.size(); ++index)
    if (index == 0 || path.elements[index].verb == PathVerb::move) {
      if (!ranges.empty()) ranges.back().second = index;
      ranges.push_back({index, path.elements.size()});
    }
  return ranges;
}

// Appends elements [first, end) of `input`, with the sets, anchors and sources over them.
void copy_range(const CanonicalPath& input, std::size_t first, std::size_t end, CanonicalPath& output) {
  const auto base = output.elements.size();
  output.elements.insert(output.elements.end(), input.elements.begin() + static_cast<std::ptrdiff_t>(first),
                         input.elements.begin() + static_cast<std::ptrdiff_t>(end));
  const auto clip = [&](auto& spans, const auto& source) {
    for (auto span : source) {
      const auto from = std::max(span.first, first), to = std::min(span.end, end);
      if (from >= to) continue;
      span.first = from - first + base;
      span.end = to - first + base;
      spans.push_back(std::move(span));
    }
  };
  clip(output.selections, input.selections);
  clip(output.point_anchors, input.point_anchors);
  clip(output.contour_sources, input.contour_sources);
  for (auto span : input.cubic_sources)
    if (span.element >= first && span.element < end) {
      span.element = span.element - first + base;
      output.cubic_sources.push_back(span);
    }
}

void update_bounds(CanonicalPath& path) noexcept {
  bool first = true;
  double left{}, top{}, right{}, bottom{};
  for (const auto& element : path.elements) {
    const int count = element.verb == PathVerb::cubic ? 3 : element.verb == PathVerb::quadratic ? 2 :
        element.verb == PathVerb::close ? 0 : 1;
    for (int index = 0; index < count; ++index) {
      const auto p = element.points[static_cast<std::size_t>(index)];
      if (first) { left = right = p.x; top = bottom = p.y; first = false; }
      else { left = std::min(left, p.x); top = std::min(top, p.y); right = std::max(right, p.x); bottom = std::max(bottom, p.y); }
    }
  }
  path.bounds = first ? Rect{} : Rect{left, top, right - left, bottom - top};
}

// The contours of `path` whose element mask equals `keep`.
CanonicalPath contours_where(const CanonicalPath& path, const std::vector<std::uint8_t>& mask, bool keep) {
  CanonicalPath result;
  result.fill_rule = path.fill_rule;
  for (const auto& [first, end] : contour_ranges(path))
    if ((mask[first] != 0) == keep) copy_range(path, first, end, result);
  update_bounds(result);
  return result;
}

// Marks the runs of elements whose mask is 0.
void mark(CanonicalPath& path, const std::vector<std::uint8_t>& mask, const SelectionSetRef& marker) {
  for (std::size_t index = 0; index < mask.size();) {
    if (mask[index]) { ++index; continue; }
    const auto first = index;
    while (index < mask.size() && !mask[index]) ++index;
    path.selections.push_back({marker, first, index});
  }
}

// Replaces an item's path; text glyph batches painting the outline follow it.
void replace_path(DrawItem& item, CanonicalPath path) {
  const auto shared = std::make_shared<const CanonicalPath>(std::move(path));
  if (item.text_paint_plan && std::ranges::any_of(item.text_paint_plan->batches, [&](const auto& batch) {
        return batch.path == item.path; })) {
    auto plan = std::make_shared<TextPaintPlan>(*item.text_paint_plan);
    for (auto& batch : plan->batches)
      if (batch.path == item.path) batch.path = shared;
    item.text_paint_plan = std::move(plan);
  }
  item.path = shared;
}

void strip(DrawItem& item, const SelectionSetRef& marker) {
  std::erase(item.instance_selections, marker);
  if (!item.path || std::ranges::none_of(item.path->selections, [&](const auto& span) { return span.selection == marker; }))
    return;
  auto path = *item.path;
  std::erase_if(path.selections, [&](const auto& span) { return span.selection == marker; });
  replace_path(item, std::move(path));
}

}  // namespace

std::optional<InputRestriction> InputRestriction::compile(const Document& document, const Uuid& modifier,
                                                          std::span<const DrawItem> items) {
  // A disabled modifier passes everything through.
  const auto* input = modifier_input_restricts(document, modifier) ? modifier_input(document, modifier) : nullptr;
  const auto* object = document.object_of(modifier);
  if (!input || !object || !object->enabled || !modifier_input_active(*input)) return std::nullopt;
  // Sets present in the input, each resolved to its set and owner names once.
  std::vector<SelectionSetRef> present;
  const auto add = [&](const SelectionSetRef& ref) {
    if (ref.owner != modifier && std::ranges::find(present, ref) == present.end()) present.push_back(ref);
  };
  for (const auto& item : items) {
    for (const auto& ref : item.instance_selections) add(ref);
    if (item.path)
      for (const auto& span : item.path->selections) add(span.selection);
  }
  auto result = compile_rows(document, modifier, *input, present);
  result.unselected_ = input->unselected;
  result.contour_match_ = modifier_input_per_contour(document, modifier) ? input->contour_match : InputContourMatch::any_point;
  result.publish_ = object_selection_enabled(document, modifier, kUnaffectedOutput);
  return result;
}

InputRestriction InputRestriction::compile_rows(const Document& document, const Uuid& owner, const ModifierInput& input,
                                                std::span<const SelectionSetRef> present) {
  std::vector<std::pair<std::string, std::string_view>> names;
  names.reserve(present.size());
  for (const auto& ref : present) names.emplace_back(selection_set_display_name(document, ref), document.name_of(ref.owner));
  InputRestriction result;
  result.owner_ = owner;
  for (const auto& row : input.rows) {
    if (!row.enabled) continue;
    if (result.rows_.empty()) result.start_full_ = row.operation == InputOperation::subtract;
    Row compiled{row.operation, row.invert, {}};
    const bool any_object = row.object_pattern.find_first_not_of(" \t") == std::string::npos;
    for (std::size_t index = 0; index < present.size(); ++index)
      if (!names[index].first.empty() && name_pattern_matches(row.set_pattern, names[index].first) &&
          (any_object || name_pattern_matches(row.object_pattern, names[index].second)))
        compiled.sets.push_back(present[index]);
    result.rows_.push_back(std::move(compiled));
  }
  return result;
}

bool InputRestriction::combine(std::span<const std::uint8_t> row_members) const noexcept {
  bool member = start_full_;
  for (std::size_t index = 0; index < rows_.size(); ++index) {
    const bool value = (row_members[index] != 0) != rows_[index].invert;
    switch (rows_[index].operation) {
      case InputOperation::add: member = member || value; break;
      case InputOperation::subtract: member = member && !value; break;
      case InputOperation::intersect: member = member && value; break;
      case InputOperation::exclude: member = member != value; break;
    }
  }
  return member;
}

bool InputRestriction::item(std::span<const SelectionSetRef> item_sets) const {
  std::vector<std::uint8_t> rows(rows_.size());
  for (std::size_t index = 0; index < rows_.size(); ++index)
    rows[index] = std::ranges::any_of(item_sets, [&](const auto& ref) {
      return std::ranges::find(rows_[index].sets, ref) != rows_[index].sets.end();
    });
  return combine(rows);
}

std::vector<std::uint8_t> InputRestriction::elements(const CanonicalPath& path,
                                                     std::span<const SelectionSetRef> item_sets) const {
  const auto count = path.elements.size();
  // Row-major membership: row r of element e at [e * rows + r].
  std::vector<std::uint8_t> rows(count * rows_.size());
  for (std::size_t row = 0; row < rows_.size(); ++row) {
    const auto& sets = rows_[row].sets;
    const auto contains = [&](const SelectionSetRef& ref) { return std::ranges::find(sets, ref) != sets.end(); };
    const auto fill = [&](std::size_t first, std::size_t end) {
      for (auto element = first; element < std::min(end, count); ++element) rows[element * rows_.size() + row] = 1;
    };
    if (std::ranges::any_of(item_sets, contains)) fill(0, count);
    for (const auto& span : path.selections)
      if (contains(span.selection)) fill(span.first, span.end);
  }
  std::vector<std::uint8_t> result(count);
  for (std::size_t element = 0; element < count; ++element)
    result[element] = combine(std::span{rows}.subspan(element * rows_.size(), rows_.size()));
  // A close carries no point; it shares the membership before it, keeping runs whole.
  for (std::size_t element = 1; element < count; ++element)
    if (!endpoint(path.elements[element])) result[element] = result[element - 1];
  return result;
}

std::vector<std::uint8_t> InputRestriction::contours(const CanonicalPath& path, const std::vector<std::uint8_t>& elements,
                                                     bool any_point) const {
  std::vector<std::uint8_t> result(elements.size());
  for (const auto& [first, end] : contour_ranges(path)) {
    bool any = false, all = true;
    for (auto element = first; element < end; ++element)
      if (endpoint(path.elements[element])) {
        any = any || elements[element];
        all = all && elements[element];
      }
    std::fill(result.begin() + static_cast<std::ptrdiff_t>(first), result.begin() + static_cast<std::ptrdiff_t>(end),
              !any_point && contour_match_ == InputContourMatch::all_points ? all && any : any);
  }
  return result;
}

bool input_unaffected(const CanonicalPath& path, const Uuid& owner, std::size_t element) {
  return std::ranges::any_of(path.selections, [&](const auto& span) {
    return element >= span.first && element < span.end && span.selection.owner == owner &&
           span.selection.key == kUnaffectedOutput;
  });
}

void append_contours(CanonicalPath& path, const CanonicalPath& extra) {
  if (extra.elements.empty()) return;
  copy_range(extra, 0, extra.elements.size(), path);
  update_bounds(path);
}

std::vector<DrawItem> restore_residual(std::vector<DrawItem> items,
                                       std::span<const std::shared_ptr<const CanonicalPath>> residual, bool processed) {
  std::vector<DrawItem> result;
  for (std::size_t index = 0; index < items.size(); ++index) {
    auto& item = items[index];
    const auto* rest = index < residual.size() ? residual[index].get() : nullptr;
    if (!rest) {
      if (processed) result.push_back(std::move(item));
      continue;
    }
    auto path = processed && item.path ? *item.path : CanonicalPath{};
    if (processed && item.path) append_contours(path, *rest);
    else path = *rest;
    item.local_bounds = path.bounds;
    if (item.role == DrawRole::stroke && item.stroke) item.local_bounds = padded(item.local_bounds, item.stroke->width * 0.5);
    item.transformed_bounds = transformed_bounds(item.local_bounds, item.world_matrix);
    item.visual_bounds = padded(item.transformed_bounds, 1.0);
    replace_path(item, std::move(path));
    result.push_back(std::move(item));
  }
  return result;
}

namespace input_detail {

Partition partition(const InputRestriction& restriction, InputUnit unit, std::vector<DrawItem> items) {
  Partition result;
  const bool keep = restriction.unselected() == InputUnselected::keep;
  const auto marker = restriction.marker();
  const auto pass = [&](std::size_t index, DrawItem item) {
    if (!keep) return;
    if (restriction.publishes_unaffected()) item.instance_selections.push_back(marker);
    result.unaffected.emplace_back(index, std::move(item));
  };
  const auto process = [&](std::size_t index, DrawItem item, std::shared_ptr<const CanonicalPath> residual = {}) {
    result.processed_at.push_back(index);
    result.input.items.push_back(std::move(item));
    result.input.residual.push_back(std::move(residual));
  };
  for (std::size_t index = 0; index < items.size(); ++index) {
    auto& item = items[index];
    if (!item.path || item.path->elements.empty()) {
      if (restriction.item(item.instance_selections)) process(index, std::move(item));
      else pass(index, std::move(item));
      continue;
    }
    const auto& path = *item.path;
    const auto points = restriction.elements(path, item.instance_selections);
    // Point units keep each contour holding a member; contour units select by Contour Match.
    const auto contours = restriction.contours(path, points, unit == InputUnit::point);
    const auto& selected = unit == InputUnit::point ? points : contours;
    const bool any = std::ranges::any_of(selected, [](auto value) { return value != 0; });
    const bool all = std::ranges::all_of(selected, [](auto value) { return value != 0; });
    if (!any) { pass(index, std::move(item)); continue; }
    if (all) { process(index, std::move(item)); continue; }
    if (unit == InputUnit::split_contour) {
      std::shared_ptr<const CanonicalPath> residual;
      if (keep) {
        auto rest = contours_where(path, contours, false);
        if (restriction.publishes_unaffected()) mark(rest, std::vector<std::uint8_t>(rest.elements.size()), marker);
        residual = std::make_shared<const CanonicalPath>(std::move(rest));
      }
      replace_path(item, contours_where(path, contours, true));
      process(index, std::move(item), std::move(residual));
      continue;
    }
    // Remove drops the contours left without members; the rest mark their unselected parts.
    auto marked = keep ? path : contours_where(path, contours, true);
    auto mask = keep ? selected : restriction.elements(marked, item.instance_selections);
    if (!keep && unit == InputUnit::contour) mask = restriction.contours(marked, mask);
    mark(marked, mask, marker);
    replace_path(item, std::move(marked));
    process(index, std::move(item));
  }
  return result;
}

std::vector<DrawItem> finish(const InputRestriction& restriction, const std::vector<std::size_t>& processed_at,
                             std::vector<DrawItem> output, std::vector<std::pair<std::size_t, DrawItem>> unaffected) {
  if (!restriction.publishes_unaffected())
    for (auto& item : output) strip(item, restriction.marker());
  if (unaffected.empty()) return output;
  // One output per processed item keeps the input order; otherwise unselected items follow.
  if (output.size() != processed_at.size()) {
    for (auto& [index, item] : unaffected) output.push_back(std::move(item));
    return output;
  }
  std::vector<DrawItem> merged;
  merged.reserve(output.size() + unaffected.size());
  std::size_t next = 0;
  for (auto& [index, item] : unaffected) {
    while (next < output.size() && processed_at[next] < index) merged.push_back(std::move(output[next++]));
    merged.push_back(std::move(item));
  }
  while (next < output.size()) merged.push_back(std::move(output[next++]));
  return merged;
}

}  // namespace input_detail
}  // namespace vecto::core
