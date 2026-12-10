#include "text_effector_evaluator.hpp"
#include "vecto/core/base_paint.hpp"

#include "effector_field_evaluator.hpp"
#include "generated_draw_order.hpp"
#include "vecto/core/text_effector.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/evaluated_shared_vector.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <limits>
#include <unordered_map>

namespace vecto::core {
namespace {

struct TextMember final {
  std::size_t glyph_start{};
  std::size_t glyph_end{};
  std::size_t byte_start{};
  std::size_t byte_end{};
  std::uint32_t word_index{(std::numeric_limits<std::uint32_t>::max)()};
  std::shared_ptr<const CanonicalPath> path;
  Rect fallback_bounds{};
  Point pivot{};
  Point baseline_start{};
  Point baseline_end{};
  Color color{};
  bool visible{true};
  std::uint32_t line_index{};
  AffineTransform transform{};
  std::optional<StrokeIntent> stroke{};
  double draw_order{};  // summed Effector Draw Order places
};

struct MemberGroup final {
  std::vector<std::size_t> members;
};

void include_bounds(Rect candidate, Rect& result, bool& has_bounds) noexcept {
  if (candidate.empty()) return;
  result = has_bounds ? united(result, candidate) : candidate;
  has_bounds = true;
}

std::shared_ptr<const CanonicalPath> join_glyphs(
    const EvaluatedTextLayout& layout, std::size_t start, std::size_t end) {
  if (end == start + 1 && layout.glyphs[start].outline)
    return layout.glyphs[start].outline;
  auto result = std::make_shared<CanonicalPath>();
  bool has_bounds{};
  for (std::size_t index = start; index < end; ++index) {
    const auto& outline = layout.glyphs[index].outline;
    if (!outline) continue;
    result->elements.insert(result->elements.end(), outline->elements.begin(),
                            outline->elements.end());
    include_bounds(outline->bounds, result->bounds, has_bounds);
  }
  return result;
}

Color color_for_glyph(const TextPaintPlan& plan, std::size_t glyph,
                      Color fallback) noexcept {
  const auto found = std::ranges::find_if(plan.batches, [&](const auto& batch) {
    return batch.glyph_start <= glyph && glyph < batch.glyph_end;
  });
  return found == plan.batches.end() ? fallback : found->color;
}

const EvaluatedTextLine* line_for(const EvaluatedTextLayout& layout,
                                  std::size_t byte) noexcept {
  const auto found = std::ranges::find_if(layout.lines, [&](const auto& line) {
    return line.byte_start <= byte && byte < line.byte_end;
  });
  return found == layout.lines.end() ? nullptr : &*found;
}

std::vector<TextMember> make_members(const TextIntent& text, Color base_color,
                                     const EvaluatedTextLayout& layout,
                                     const TextPaintPlan& plan) {
  std::vector<TextMember> result;
  result.reserve(layout.glyphs.size());
  for (std::size_t start = 0; start < layout.glyphs.size();) {
    const auto byte_start = layout.glyphs[start].byte_start;
    const auto byte_end = layout.glyphs[start].byte_end;
    std::size_t end = start + 1;
    while (end < layout.glyphs.size() &&
           layout.glyphs[end].byte_start == byte_start &&
           layout.glyphs[end].byte_end == byte_end)
      ++end;
    auto path = join_glyphs(layout, start, end);
    const auto* line = line_for(layout, byte_start);
    const Point origin = layout.glyphs[start].position;
    double advance{};
    for (std::size_t index = start; index < end; ++index)
      advance += layout.glyphs[index].advance;
    const double ascent = line ? line->ascent : text.size * 0.8;
    const double descent = line ? line->descent : text.size * 0.2;
    const double baseline = line ? line->baseline : origin.y;
    result.push_back({start, end, byte_start, byte_end,
                      layout.glyphs[start].word_index, std::move(path),
                      {origin.x, baseline - ascent, std::max(0.0, advance),
                       std::max(0.0, ascent + descent)},
                      origin, {origin.x, baseline},
                      {origin.x + advance, baseline},
                      color_for_glyph(plan, start, base_color), true});
    result.back().line_index = line ? static_cast<std::uint32_t>(line - layout.lines.data()) : 0;
    start = end;
  }
  return result;
}

std::vector<MemberGroup> groups_for(const std::vector<TextMember>& members,
                                    TextEffectorGrouping grouping) {
  std::vector<MemberGroup> groups;
  if (grouping == TextEffectorGrouping::character) {
    groups.reserve(members.size());
    for (std::size_t index = 0; index < members.size(); ++index)
      groups.push_back({{index}});
    return groups;
  }
  std::unordered_map<std::uint32_t, std::size_t> word_groups;
  word_groups.reserve(members.size());
  groups.reserve(members.size());
  for (std::size_t index = 0; index < members.size(); ++index) {
    const auto word = grouping == TextEffectorGrouping::line ? members[index].line_index : members[index].word_index;
    if (word == (std::numeric_limits<std::uint32_t>::max)()) continue;
    const auto [found, inserted] = word_groups.emplace(word, groups.size());
    if (inserted) groups.push_back({});
    groups[found->second].members.push_back(index);
  }
  return groups;
}

Rect group_bounds(const std::vector<TextMember>& members,
                  const MemberGroup& group) noexcept {
  Rect result{};
  bool has_bounds{};
  for (const auto index : group.members) {
    const auto& member = members[index];
    include_bounds(member.path && !member.path->bounds.empty()
                       ? member.path->bounds
                       : member.fallback_bounds,
                   result, has_bounds);
  }
  return result;
}

Point group_pivot(const std::vector<TextMember>& members,
                  const MemberGroup& group, GeneratedMemberAnchor anchor) noexcept {
  if (group.members.empty()) return {};
  const auto bounds = group_bounds(members, group);
  const double left = bounds.x;
  const double center_x = bounds.x + bounds.width * 0.5;
  const double right = bounds.x + bounds.width;
  const double top = bounds.y;
  const double center_y = bounds.y + bounds.height * 0.5;
  const double bottom = bounds.y + bounds.height;
  switch (anchor) {
    case GeneratedMemberAnchor::pivot:
      return members[group.members.front()].pivot;
    case GeneratedMemberAnchor::top_left: return {left, top};
    case GeneratedMemberAnchor::top_center: return {center_x, top};
    case GeneratedMemberAnchor::top_right: return {right, top};
    case GeneratedMemberAnchor::left: return {left, center_y};
    case GeneratedMemberAnchor::center: return {center_x, center_y};
    case GeneratedMemberAnchor::right: return {right, center_y};
    case GeneratedMemberAnchor::bottom_left: return {left, bottom};
    case GeneratedMemberAnchor::bottom_center: return {center_x, bottom};
    case GeneratedMemberAnchor::bottom_right: return {right, bottom};
    case GeneratedMemberAnchor::baseline: {
      double minimum = std::numeric_limits<double>::max();
      double maximum = std::numeric_limits<double>::lowest();
      double baseline{};
      for (const auto index : group.members) {
        minimum = std::min({minimum, members[index].baseline_start.x,
                            members[index].baseline_end.x});
        maximum = std::max({maximum, members[index].baseline_start.x,
                            members[index].baseline_end.x});
        baseline += (members[index].baseline_start.y +
                     members[index].baseline_end.y) * 0.5;
      }
      return {(minimum + maximum) * 0.5,
              baseline / static_cast<double>(group.members.size())};
    }
  }
  return members[group.members.front()].pivot;
}

void transform_member(TextMember& member, AffineTransform transform) {
  member.transform = compose(transform, member.transform);
  if (member.path)
    member.path = transform_canonical_path(member.path, transform);
  member.fallback_bounds = transformed_bounds(member.fallback_bounds, transform);
  member.pivot = transform_point(transform, member.pivot);
  member.baseline_start = transform_point(transform, member.baseline_start);
  member.baseline_end = transform_point(transform, member.baseline_end);
}

std::shared_ptr<const CanonicalPath> aggregate_members(
    const std::vector<TextMember>& members) {
  auto path = std::make_shared<CanonicalPath>();
  std::size_t element_count{};
  for (const auto& member : members)
    if (member.visible && member.path)
      element_count += member.path->elements.size();
  path->elements.reserve(element_count);
  bool has_bounds{};
  for (const auto& member : members) {
    if (!member.visible || !member.path) continue;
    path->elements.insert(path->elements.end(), member.path->elements.begin(),
                          member.path->elements.end());
    include_bounds(member.path->bounds, path->bounds, has_bounds);
  }
  return path;
}

std::shared_ptr<const TextPaintPlan> member_paint_plan(
    const std::vector<TextMember>& members) {
  auto plan = std::make_shared<TextPaintPlan>();
  plan->batches.reserve(members.size());
  for (const auto& member : members) {
    if (!member.visible || !member.path || member.path->elements.empty()) continue;
    plan->batches.push_back({TextBatchKind::isolated_glyph,
                            member.glyph_start, member.glyph_end,
                            member.byte_start, member.byte_end,
                            member.color, member.path, member.stroke});
  }
  return plan;
}

#include "text_effector_layout.inc"

}  // namespace

EvaluatedTextEffectorOutput evaluate_text_effectors(
    const EvalContext& eval, const Document& document, const TextIntent& text,
    const EvaluatedTextLayout& layout,
    const std::shared_ptr<const CanonicalPath>& aggregate,
    const std::shared_ptr<const TextPaintPlan>& paint_plan,
    AffineTransform text_world_inverse, const AppearanceProbeResolver& probe, double time_seconds, const SoundAudioResolver& audio, const EvaluatedTextLayout* reference, const TextEffectorPreparation* prepared) {
  const auto* stroke = base_stroke_entry(document, text.id);
  if (!paint_plan || (text.effectors.empty() && text.draw_order == GeneratedDrawOrder::automatic &&
                      !(stroke && stroke->enabled && stroke->stroke_width > 0.0)))
    return {aggregate, paint_plan, {}};
  auto members = make_members(text, base_paint(document, text.id).fill.color, layout, *paint_plan);
  std::vector<TextCaretRequest> carets;
  std::optional<std::string> sampler_warning;
  for (const auto& assignment : text.effectors) {
    const auto* effector = document.find_effector(assignment.effector_id);
    if (!effector)
      return {aggregate, paint_plan, "An assigned Text Effector is unavailable."};
    if (!effector->enabled || assignment.strength == 0) continue;
    const auto groups = groups_for(members, assignment.text_grouping);
    if (groups.empty()) continue;
    std::vector<AffineTransform> placements;
    std::vector<std::uint32_t> random_indices;
    std::vector<Point> pivots;
    std::vector<TextSourceRange> source_ranges;
    placements.reserve(groups.size());
    random_indices.reserve(groups.size());
    pivots.reserve(groups.size());
    for (std::size_t index = 0; index < groups.size(); ++index) {
      const auto pivot = group_pivot(members, groups[index], assignment.member_anchor);
      AffineTransform placement;
      placement.tx = pivot.x;
      placement.ty = pivot.y;
      placements.push_back(placement);
      random_indices.push_back(static_cast<std::uint32_t>(index));
      pivots.push_back(pivot);
      TextSourceRange range{SIZE_MAX, 0};
      for (const auto member : groups[index].members) {
        range.start = std::min(range.start, members[member].byte_start);
        range.end = std::max(range.end, members[member].byte_end);
      }
      source_ranges.push_back(range);
    }
    const std::array one_assignment{assignment};
    const GeneratorEffectorContext context{one_assignment, {}, 0, {}, {}, {}, text.id, source_ranges};
    auto evaluated = evaluate_generator_effectors(
        eval, document, context, text_world_inverse, placements, random_indices, 1,probe,time_seconds,audio);
    if (evaluated.warning && !evaluated.complete)
      return {aggregate, paint_plan, std::move(evaluated.warning)};
    if (evaluated.warning) sampler_warning = evaluated.warning;
    std::vector<const EffectorOccurrence*> occurrences(groups.size());
    for (const auto& occurrence : evaluated.occurrences)
      if (occurrence.occurrence_index < occurrences.size())
        occurrences[occurrence.occurrence_index] = &occurrence;
    if (effector->kind == EffectorKind::text)
      text_member_appearance(eval, text, *effector, assignment, members, groups, text_world_inverse, document);
    for (std::size_t index = 0; index < groups.size(); ++index) {
      if (effector->kind == EffectorKind::text && !selected_group(text, *effector, members, groups[index])) continue;
      const auto* occurrence = occurrences[index];
      if (!occurrence) {
        for (const auto member : groups[index].members)
          members[member].visible = false;
        continue;
      }
      AffineTransform remove_pivot;
      remove_pivot.tx = -pivots[index].x;
      remove_pivot.ty = -pivots[index].y;
      const auto transform = compose(occurrence->transform, remove_pivot);
      for (const auto member_index : groups[index].members) {
        auto& member = members[member_index];
        transform_member(member, transform);
        member.draw_order += occurrence->draw_order;
        DrawItem appearance;
        appearance.color = member.color;
        apply_effector_appearance(appearance, *occurrence);
        member.color = appearance.color;
        if (member.stroke) {
          appearance.color = member.stroke->color;
          apply_effector_appearance(appearance, *occurrence);
          member.stroke->color = appearance.color;
        }
      }
    }
    if (effector->kind == EffectorKind::text) {
      text_reveal(*effector, prepared, members, carets);
      if (assignment.text_grouping == TextEffectorGrouping::line && !text.path_binding)
        respond_text_lines(text, *effector, reference ? *reference : layout, members);
    }
  }
  auto mapped = transformed_text_layout(layout, members);
  for (const auto& caret : carets) append_text_caret(text, layout, caret, time_seconds, members);
  // Draw Order compares document-space character bounds, like generator members.
  const auto text_world = inverse(text_world_inverse).value_or(AffineTransform{});
  std::vector<DrawOrderMember> keys;
  keys.reserve(members.size());
  for (const auto& member : members)
    keys.push_back({transformed_bounds(member.path ? member.path->bounds : member.fallback_bounds, text_world),
                    member.draw_order});
  if (const auto order = generated_member_order(text.draw_order, keys, text.draw_order_seed); !order.empty()) {
    std::vector<TextMember> sorted;
    sorted.reserve(members.size());
    for (const auto index : order) sorted.push_back(std::move(members[index]));
    members = std::move(sorted);
  }
  return {aggregate_members(members), member_paint_plan(members), std::move(sampler_warning), std::move(mapped)};
}

}  // namespace vecto::core
