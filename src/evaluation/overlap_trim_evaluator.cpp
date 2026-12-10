#include "overlap_trim_evaluator.hpp"
#include "effector_field_evaluator.hpp"

#include "vecto/geometry/generate.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {
namespace {
constexpr std::size_t kSegmentBudget = 100'000;
constexpr std::size_t kPairBudget = 20'000;

struct Member final {
  DrawItem item;
  std::shared_ptr<const CanonicalPath> silhouette;
  AffineTransform to_modifier;
  double stroke_radius{};
  std::size_t group{};
  double gap{};
};

double outward_width(double width, StrokeAlignment alignment) {
  return alignment == StrokeAlignment::inside ? 0.0 :
      width * (alignment == StrokeAlignment::outside ? 1.0 : 0.5);
}

double stroke_radius(const DrawItem& item) {
  double result{};
  for (const auto& entry : item.appearance_program)
    if (entry.kind == AppearanceEntryKind::stroke)
      result = std::max(result, outward_width(entry.stroke_width, entry.stroke_alignment));
  for (const auto& layer : item.appearance_layers)
    result = std::max(result, layer.stroke_width * 0.5);
  if (item.text_paint_plan)
    for (const auto& batch : item.text_paint_plan->batches)
      if (batch.stroke) result = std::max(result, batch.stroke->width * 0.5);
  return result;
}

// Split by shaped cluster, not Unicode bytes or individual combining-mark glyphs.
std::vector<DrawItem> text_members(const DrawItem& source) {
  if (!source.text_paint_plan || !source.text_layout) return {source};
  std::vector<DrawItem> output;
  const auto append = [&](TextPaintBatch batch) {
    if (!batch.path || batch.path->elements.empty()) return;
    auto item = source;
    item.path = batch.path;
    item.local_bounds = batch.path->bounds;
    item.text_layout.reset();
    auto plan = std::make_shared<TextPaintPlan>();
    plan->batches.push_back(std::move(batch));
    item.text_paint_plan = std::move(plan);
    output.push_back(std::move(item));
  };
  for (const auto& batch : source.text_paint_plan->batches) {
    if (batch.kind == TextBatchKind::isolated_glyph) { append(batch); continue; }
    const auto& glyphs = source.text_layout->glyphs;
    for (std::size_t start = batch.glyph_start; start < std::min(batch.glyph_end, glyphs.size());) {
      std::size_t end = start + 1;
      while (end < std::min(batch.glyph_end, glyphs.size()) &&
             glyphs[end].byte_start == glyphs[start].byte_start && glyphs[end].byte_end == glyphs[start].byte_end) ++end;
      auto path = std::make_shared<CanonicalPath>();
      for (auto index = start; index < end; ++index) {
        if (!glyphs[index].outline) continue;
        const auto& outline = *glyphs[index].outline;
        path->bounds = path->elements.empty() ? outline.bounds : united(path->bounds, outline.bounds);
        path->elements.insert(path->elements.end(), outline.elements.begin(), outline.elements.end());
      }
      auto member = batch;
      member.kind = TextBatchKind::isolated_glyph;
      member.glyph_start = start; member.glyph_end = end;
      member.byte_start = glyphs[start].byte_start; member.byte_end = glyphs[start].byte_end;
      member.path = std::move(path);
      append(std::move(member));
      start = end;
    }
  }
  return output;
}

std::shared_ptr<const CanonicalPath> expanded(
    const std::shared_ptr<const CanonicalPath>& path, double distance, EvaluationQuality quality) {
  if (distance <= 0.0) return path;
  GenerateModifierIntent offset;
  offset.kind = GenerateModifierKind::path_offset;
  offset.distance = distance;
  geometry::GenerateEvaluationContext context;
  context.quality = quality;
  auto result = geometry::evaluate_generate({*path}, offset, kSegmentBudget, context);
  if (result.overflow || result.paths.size() != 1) return {};
  return std::make_shared<const CanonicalPath>(std::move(result.paths.front().path));
}

bool overlaps(Rect a, Rect b, double padding) {
  return a.x - padding <= b.x + b.width && b.x - padding <= a.x + a.width &&
      a.y - padding <= b.y + b.height && b.y - padding <= a.y + a.height;
}
}  // namespace

std::optional<std::vector<std::shared_ptr<const CanonicalPath>>> trim_overlap_paths(
    std::span<const OverlapTrimMember> members, EvaluationQuality quality, const char*& failure) {
  const auto fail = [&](const char* detail) -> std::optional<std::vector<std::shared_ptr<const CanonicalPath>>> {
    failure = detail;
    return std::nullopt;
  };
  std::size_t segments{};
  for (const auto& member : members) {
    const auto& elements = member.silhouette->elements;
    if (std::ranges::count(elements, PathVerb::move, &PathElement::verb) !=
        std::ranges::count(elements, PathVerb::close, &PathElement::verb))
      return fail("Overlap Trim requires closed silhouettes; source is shown");
    segments += elements.size();
    if (segments > kSegmentBudget) return fail("Overlap Trim geometry budget exceeded; source is shown");
  }
  if (members.size() > 1 && members.size() > kPairBudget / (members.size() - 1) * 2)
    return fail("Overlap Trim member budget exceeded; source is shown");
  std::vector<std::shared_ptr<const CanonicalPath>> output;
  output.reserve(members.size());
  std::size_t pairs{}, boolean_work{};
  // A front overlapped by several backs is offset once per distinct padding: the
  // offset is deterministic for the same silhouette, distance and quality.
  struct Cutter final {
    double padding{};
    std::shared_ptr<const CanonicalPath> path;
  };
  std::vector<Cutter> cutters(members.size());
  const BooleanEvaluationOptions options{.quality = quality,
      .tolerance = quality == EvaluationQuality::final ? 0.01 : 0.25};
  for (std::size_t back = 0; back < members.size(); ++back) {
    cutters[back].path.reset();  // a member is a front only for earlier backs, all done now
    auto path = members[back].silhouette;
    for (std::size_t front = back + 1; front < members.size(); ++front) {
      if (path->elements.empty()) break;
      if (++pairs > kPairBudget) return fail("Overlap Trim pair budget exceeded; source is shown");
      if (members[back].group == members[front].group) continue;
      if (!members[front].visible) continue;
      if (members[front].silhouette->elements.empty()) continue;
      const double padding = members[back].gap + members[front].stroke_radius + members[back].stroke_radius;
      if (!overlaps(path->bounds, members[front].silhouette->bounds, padding)) continue;
      auto& memo = cutters[front];
      if (!memo.path || memo.padding != padding) {
        memo.path = expanded(members[front].silhouette, padding, quality);
        memo.padding = padding;
      }
      const auto& cutter = memo.path;
      if (!cutter) return fail("Overlap Trim offset failed; source is shown");
      boolean_work += path->elements.size() + cutter->elements.size();
      if (boolean_work > kSegmentBudget * 20)
        return fail("Overlap Trim Boolean work budget exceeded; source is shown");
      auto cut = evaluate_boolean_paths({path, cutter}, BooleanMode::difference, options);
      if (cut.warning || !cut.path) return fail("Overlap Trim Boolean failed; source is shown");
      if (cut.path->elements.size() > kSegmentBudget)
        return fail("Overlap Trim output budget exceeded; source is shown");
      path = std::move(cut.path);
      if (path->elements.empty()) break;
    }
    output.push_back(std::move(path));
  }
  return output;
}

std::vector<DrawItem> apply_overlap_trim(const EvalContext& eval, const Document& document,
    const GenerateModifierIntent& generate,
    AffineTransform generate_matrix, const std::vector<DrawItem>& items,
    EvaluationQuality quality, std::optional<EvaluationWarning>& warning) {
  const auto fail = [&](const char* detail) {
    warning = EvaluationWarning{generate.id, detail, false};
    return items;
  };
  const auto host_inverse = inverse(generate_matrix);
  if (!host_inverse) return fail("Overlap Trim needs an invertible modifier transform; source is shown");
  std::vector<Member> members;
  std::size_t group{}, segments{};
  const DrawItem* previous{};
  for (const auto& source : items) {
    const bool shared_member = previous && !source.text_paint_plan && !previous->text_paint_plan &&
        source.member_count > 1 && source.member_count == previous->member_count &&
        source.member_index == previous->member_index && source.instance_source_root == previous->instance_source_root;
    if (!shared_member) ++group;
    for (auto item : text_members(source)) {
      if (source.text_paint_plan) ++group;
      if (!item.path || item.path->elements.empty()) continue;
      if (std::ranges::count(item.path->elements, PathVerb::move, &PathElement::verb) !=
          std::ranges::count(item.path->elements, PathVerb::close, &PathElement::verb))
        return fail("Overlap Trim requires closed silhouettes; source is shown");
      const auto to_modifier = compose(*host_inverse, item.world_matrix);
      if (!inverse(to_modifier)) return fail("Overlap Trim needs invertible source transforms; source is shown");
      const double scale = std::sqrt(to_modifier.a * to_modifier.a + to_modifier.b * to_modifier.b +
                                     to_modifier.c * to_modifier.c + to_modifier.d * to_modifier.d);
      // Spectral norm: exact for uniform scale and conservative for shear/nonuniform scale.
      const double determinant = to_modifier.a * to_modifier.d - to_modifier.b * to_modifier.c;
      const double scale_squared = scale * scale;
      const double maximum_scale = std::sqrt((scale_squared + std::sqrt(std::max(0.0,
          scale_squared * scale_squared - 4.0 * determinant * determinant))) * 0.5);
      auto silhouette = transform_canonical_path(item.path, to_modifier);
      segments += silhouette->elements.size();
      if (segments > kSegmentBudget) return fail("Overlap Trim geometry budget exceeded; source is shown");
      const double radius = stroke_radius(item) * maximum_scale;
      members.push_back({std::move(item), std::move(silhouette), to_modifier, radius, group});
    }
    previous = &source;
  }
  if (members.size() > 1 && members.size() > kPairBudget / (members.size() - 1) * 2)
    return fail("Overlap Trim member budget exceeded; source is shown");
  // A generated member may contain multiple styled items. Give all of them the
  // same read site and population index, using untrimmed modifier-local bounds.
  std::vector<Rect> group_bounds;
  std::size_t previous_group{};
  for (auto& member : members) {
    if (group_bounds.empty() || member.group != previous_group)
      group_bounds.push_back(member.silhouette->bounds);
    else
      group_bounds.back() = united(group_bounds.back(), member.silhouette->bounds);
    previous_group = member.group;
    member.group = group_bounds.size() - 1;
  }
  auto layers = field_layers_for_target(generate.field_assignments, kOverlapTrimGap);
  for (auto& layer : layers)
    if (layer.point_sampling == FieldPointSampling::automatic)
      layer.point_sampling = FieldPointSampling::per_object;
  std::optional<FieldStackSampler> sampler;
  if (!layers.empty()) {
    sampler = prepare_field_stack_sampler(eval, document, *host_inverse, layers);
    if (!*sampler) return fail("Overlap Trim Field stack could not be prepared; source is shown");
  }
  Rect whole_bounds{};
  for (std::size_t index = 0; index < group_bounds.size(); ++index)
    whole_bounds = index == 0 ? group_bounds[index] : united(whole_bounds, group_bounds[index]);
  std::size_t sampled_group = group_bounds.size();
  double sampled_gap = generate.distance;
  for (auto& member : members) {
    member.gap = generate.distance;
    if (!sampler) continue;
    if (member.group == sampled_group) { member.gap = sampled_gap; continue; }
    const auto bounds = group_bounds[member.group];
    const Point center{bounds.x + bounds.width * 0.5, bounds.y + bounds.height * 0.5};
    SelectionSample sample;
    sample.path = member.item.path.get();
    sample.owner = &member.item.source;
    sample.whole_object = {whole_bounds.x + whole_bounds.width * 0.5, whole_bounds.y + whole_bounds.height * 0.5};
    sample.object = center;
    const auto population = field_sample_index(member.item, member.group, group_bounds.size());
    auto random_index = population.index;
    if (member.item.text_paint_plan) {
      const auto& batch = member.item.text_paint_plan->batches.front();
      sample.text_range = TextSourceRange{batch.byte_start, batch.byte_end};
      random_index = static_cast<std::uint32_t>(batch.glyph_start);
    }
    sample.occurrence = random_index;
    const auto value = sampler->evaluate(generate.distance, center, random_index, sample, population, kOverlapTrimGap);
    if (!std::isfinite(value.value) || !std::isfinite(value.mask))
      return fail("Overlap Trim Field produced an invalid Gap; source is shown");
    member.gap = std::clamp(value.value * std::clamp(value.mask, 0.0, 1.0), 0.0, 1e9);
    sampled_group = member.group;
    sampled_gap = member.gap;
  }
  std::vector<OverlapTrimMember> trim;
  trim.reserve(members.size());
  for (const auto& member : members)
    trim.push_back({member.silhouette, member.stroke_radius, member.group, member.gap, member.item.paint_visible});
  const char* failure{};
  const auto trimmed = trim_overlap_paths(trim, quality, failure);
  if (!trimmed) return fail(failure);
  std::vector<DrawItem> output;
  for (std::size_t back = 0; back < members.size(); ++back) {
    auto item = std::move(members[back].item);
    item.path = transform_canonical_path((*trimmed)[back], *inverse(members[back].to_modifier));
    item.local_bounds = item.path->bounds;
    item.transformed_bounds = transformed_bounds(item.local_bounds, item.world_matrix);
    // Keep conservative effect/stroke padding from the source for dirty regions.
    item.visual_bounds = united(item.visual_bounds, item.transformed_bounds);
    for (auto& layer : item.appearance_layers) {
      const auto to_layer = inverse(layer.replay_transform);
      if (!to_layer) return fail("Overlap Trim needs invertible appearance transforms; source is shown");
      layer.path = transform_canonical_path(item.path, *to_layer);
      layer.geometry_fingerprint = 0;
      layer.clip_to_result = false;
      layer.material_mesh.reset();
    }
    if (item.text_paint_plan) {
      auto plan = std::make_shared<TextPaintPlan>(*item.text_paint_plan);
      for (auto& batch : plan->batches) batch.path = item.path;
      item.text_paint_plan = std::move(plan);
    }
    item.modifiers.push_back(generate.id);
    item.modifier_mappings.push_back({generate.id,
        {-generate.grid_width * 0.5, -generate.grid_height * 0.5, generate.grid_width, generate.grid_height},
        generate_matrix});
    if (!item.path->elements.empty()) output.push_back(std::move(item));
  }
  return output;
}
}  // namespace vecto::core
