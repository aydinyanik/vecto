#include "morph_evaluator.hpp"

#include "vecto/core/blend_sources.hpp"
#include "vecto/core/document_algorithms.hpp"

#include <algorithm>
#include <cmath>
#include <deque>

namespace vecto::core {
struct MorphCache final {
  struct Entry final {
    Uuid owner;
    std::size_t member{}, bytes{};
    // Immutable stop paths, shared with the evaluated sources rather than copied.
    std::vector<std::shared_ptr<const CanonicalPath>> sources;
    std::vector<AffineTransform> transforms;
    std::shared_ptr<const std::vector<CanonicalPath>> stops;
    bool spatial_fields{}, bridges{};
  };
  std::deque<Entry> entries;
  std::size_t bytes{};
};

std::shared_ptr<MorphCache> make_morph_cache() { return std::make_shared<MorphCache>(); }

namespace {
std::size_t morph_path_bytes(const CanonicalPath& path) {
  std::size_t bytes = sizeof(path) + path.elements.size() * sizeof(PathElement) +
      path.cubic_sources.size() * sizeof(CubicSourceSpan) +
      path.selections.size() * sizeof(EvaluatedSelection) + path.point_anchors.size() * sizeof(PointAnchorSource);
  for (const auto& selection : path.selections)
    bytes += selection.selection.owner.text().size() + selection.selection.key.size();
  return bytes;
}

// Same identity or same content: regenerated but unchanged sources still hit.
bool same_morph_sources(const std::vector<std::shared_ptr<const CanonicalPath>>& left,
                        const std::vector<std::shared_ptr<const CanonicalPath>>& right) {
  return std::ranges::equal(left, right, [](const auto& a, const auto& b) {
    return a == b || *a == *b;
  });
}

std::shared_ptr<const std::vector<CanonicalPath>> morph_correspondence(
    MorphCache& cache, const Uuid& owner, std::size_t member,
    const std::vector<std::shared_ptr<const CanonicalPath>>& sources, const std::vector<AffineTransform>& transforms,
    bool spatial_fields, bool bridges, EvaluationMetrics& metrics, std::string& diagnostic) {
  auto found = std::ranges::find_if(cache.entries, [&](const auto& entry) {
    return entry.owner == owner && entry.member == member;
  });
  if (found != cache.entries.end()) {
    if (same_morph_sources(found->sources, sources) && found->transforms == transforms && found->spatial_fields == spatial_fields &&
        found->bridges == bridges) {
      auto entry = std::move(*found);
      cache.entries.erase(found);
      cache.entries.push_front(std::move(entry));
      ++metrics.generate_cache_hits;
      return cache.entries.front().stops;
    }
    cache.bytes -= found->bytes;
    cache.entries.erase(found);
  }
  // Owned copies only on a miss, where the correspondence compiler needs them.
  std::vector<CanonicalPath> owned;
  owned.reserve(sources.size());
  for (const auto& source : sources) owned.push_back(*source);
  auto compiled = compile_morph_paths(owned, transforms, diagnostic, spatial_fields, bridges);
  if (compiled.empty()) return {};
  std::size_t bytes = sizeof(MorphCache::Entry) + transforms.size() * sizeof(AffineTransform);
  for (const auto& source : sources) bytes += morph_path_bytes(*source);
  for (const auto& path : compiled) bytes += morph_path_bytes(path);
  auto result = std::make_shared<const std::vector<CanonicalPath>>(std::move(compiled));
  constexpr std::size_t byte_budget = 32 * 1024 * 1024;
  if (bytes <= byte_budget) {
    while (!cache.entries.empty() && (cache.bytes + bytes > byte_budget || cache.entries.size() >= 64)) {
      cache.bytes -= cache.entries.back().bytes;
      cache.entries.pop_back();
    }
    cache.entries.push_front({owner, member, bytes, sources, transforms, result, spatial_fields, bridges});
    cache.bytes += bytes;
  }
  return result;
}

std::pair<std::size_t, double> morph_segment(double progress, std::size_t count) {
  const double position = std::clamp(progress, 0.0, 1.0) * (count - 1);
  const auto index = std::min(count - 2, std::size_t(position));
  return {index, position - index};
}
using MorphSources = std::vector<std::vector<const DrawItem*>>;

// One member's path at every stop, in owner-local space. A missing painted member
// grows from / shrinks into its stop's center. Empty `error` on success.
struct MorphMember final {
  std::vector<std::shared_ptr<const CanonicalPath>> paths;
  std::vector<AffineTransform> transforms;
  const DrawItem* prototype{};
  // A stroke would draw the zero-width bridges that let contours open out of
  // their outline, so stroked members keep growing contours from points.
  bool stroked{};
  std::string error;
};
MorphMember morph_member(const MorphSources& sources, std::size_t member, const AffineTransform& owner_inverse) {
  MorphMember result;
  for (const auto& source : sources) {
    if (member < source.size()) {
      const auto& item = *source[member];
      if (!item.style_program.empty() || !item.appearance_layers.empty()) {
        result.error = "Morph source style stacks are not yet compatible; sources are shown";
        return result;
      }
      result.stroked |= std::ranges::any_of(item.appearance_program.view(), [](const auto& entry) {
        return entry.kind == AppearanceEntryKind::stroke;
      });
      result.paths.push_back(item.path);
      result.transforms.push_back(compose(owner_inverse, item.world_matrix));
      if (!result.prototype) result.prototype = &item;
    } else {
      CanonicalPath missing;
      missing.bounds = transformed_bounds(source.front()->local_bounds,
          compose(owner_inverse, source.front()->world_matrix));
      result.paths.push_back(std::make_shared<const CanonicalPath>(std::move(missing)));
      result.transforms.emplace_back();
    }
  }
  return result;
}

std::size_t morph_member_count(const MorphSources& sources) {
  std::size_t members{};
  for (const auto& source : sources) members = std::max(members, source.size());
  return members;
}

std::vector<const DrawItem*> path_items(const std::vector<DrawItem>& items) {
  std::vector<const DrawItem*> result;
  for (const auto& item : items)
    if (item.path && !item.path->elements.empty()) result.push_back(&item);
  return result;
}

// The Morph body shared by the Morph generator and Drawing Layer tween spans: `sources`
// holds each stop's members in order; failures show `fallback_items` with a warning.
std::vector<DrawItem> morph_sources(
    const EvalContext& eval, const Document& document, const GenerateModifierIntent& morph, const Uuid& owner,
    AffineTransform world, const MorphSources& sources, const std::vector<DrawItem>& fallback_items, MorphCache& cache,
    EvaluationMetrics& metrics, std::optional<EvaluationWarning>& warning, bool visible) {
  const auto fallback = [&](std::string message) {
    warning = EvaluationWarning{morph.id, std::move(message), false};
    return fallback_items;
  };
  const auto owner_inverse = inverse(world);
  if (!owner_inverse) return fallback("Morph transform cannot be inverted");
  const auto members = morph_member_count(sources);
  if (sources.size() < 2) return fallback("Morph requires two or more vector source children");
  const auto assignments = field_layers_for_target(morph.field_assignments, kMorphProgress);
  const auto sampler = prepare_field_stack_sampler(eval, document, *owner_inverse, assignments);
  if (!assignments.empty() && !sampler) return fallback("Morph Field stack could not be prepared; sources are shown");
  const double position = std::clamp(morph.morph_progress, 0.0, 1.0) * (sources.size() - 1);
  std::vector<DrawItem> result;
  // Preserve source geometry, paint, and transforms exactly at every unmodulated stop.
  if (assignments.empty() && std::abs(position - std::round(position)) < 1.0e-12) {
    for (const auto* source : sources[std::size_t(std::round(position))]) {
      auto item = *source;
      item.owner = owner; item.source = morph.id; item.paint_visible = visible;
      result.push_back(std::move(item));
    }
    return result;
  }
  std::size_t elements{};
  for (std::size_t member = 0; member < members; ++member) {
    auto inputs = morph_member(sources, member, *owner_inverse);
    if (!inputs.error.empty()) return fallback(std::move(inputs.error));
    const DrawItem* prototype = inputs.prototype;
    std::string diagnostic;
    const auto stops = morph_correspondence(cache, morph.id, member, inputs.paths, inputs.transforms, !assignments.empty(),
                                           !inputs.stroked, metrics, diagnostic);
    if (!stops) return fallback(std::move(diagnostic));
    for (const auto& path : *stops) elements += path.elements.size();
    if (elements > 200000) return fallback("Morph exceeds its correspondence budget; sources are shown");
    const FieldSampleIndex population{static_cast<std::uint32_t>(member), static_cast<std::uint32_t>(members)};
    const auto field = [&](Point point, std::size_t element) {
      return sampler.evaluate(morph.morph_progress, point, static_cast<std::uint32_t>(element),
          {&stops->front(), element, &prototype->source, {}, prototype->instance_index, prototype->instance_selections},
          population, kMorphProgress);
    };
    DrawItem item = *prototype;
    item.owner = owner; item.source = morph.id;
    item.path = sample_morph_paths(*stops, morph.morph_progress, assignments.empty()
        ? std::function<FieldLayerResult(Point, std::size_t)>{} : field);
    item.world_matrix = world;
    item.transform = decompose(world).value_or(TransformIntent{});
    item.local_bounds = item.path->bounds;
    item.transformed_bounds = transformed_bounds(item.local_bounds, world);
    item.visual_bounds = item.transformed_bounds;
    item.text_layout.reset(); item.text_paint_plan.reset();
    item.local_clip.reset(); item.local_clip_path.reset();
    item.continuous_blend_owner.reset(); item.continuous_blend_path.reset(); item.continuous_blend_fill_progress.reset();
    item.continuous_blend_color_spline.reset();
    item.style_program.clear(); item.appearance_layers.clear();
    item.generated_instance = true;
    item.instance_index = static_cast<std::uint32_t>(member);
    item.member_index = static_cast<std::uint32_t>(member);
    item.member_count = static_cast<std::uint32_t>(members);
    item.paint_visible = visible;
    const auto bounds = stops->front().bounds;
    const auto paint = field({bounds.x + bounds.width * .5, bounds.y + bounds.height * .5}, 0);
    const auto [segment, t] = morph_segment(paint.value, sources.size());
    const std::vector<EvaluatedAppearanceEntry> empty;
    const auto appearance = [&](std::size_t stop) -> const std::vector<EvaluatedAppearanceEntry>& {
      return member < sources[stop].size() ? sources[stop][member]->appearance_program.view() : empty;
    };
    auto interpolated = interpolate_blend_appearance(appearance(segment), appearance(segment + 1), t, &diagnostic);
    if (!diagnostic.empty()) return fallback("Morph: " + diagnostic);
    item.appearance_program = paint.mask >= 1 ? std::move(interpolated) :
        interpolate_blend_appearance(appearance(0), interpolated, paint.mask_weight(), &diagnostic);
    if (!diagnostic.empty()) return fallback("Morph: " + diagnostic);
    for (auto& entry : item.appearance_program) { entry.mapping_bounds = item.local_bounds; entry.mapping_world = world; }
    if (!item.appearance_program.empty()) item.color = item.appearance_program.front().color;
    update_appearance_visual_bounds(item);
    result.push_back(std::move(item));
  }
  return result;
}

GenerateModifierIntent tween_morph(const DrawingTweenFrame& tween) {
  GenerateModifierIntent morph;
  morph.id = tween.id;
  morph.kind = GenerateModifierKind::morph;
  morph.morph_progress = tween.progress;
  return morph;
}
}  // namespace

std::vector<DrawItem> evaluate_morph(
    const EvalContext& eval, const Document& document, const GenerateModifierIntent& morph, const Uuid& owner,
    AffineTransform world, const std::vector<DrawItem>& inputs, MorphCache& cache, EvaluationMetrics& metrics,
    std::optional<EvaluationWarning>& warning, bool visible) {
  MorphSources sources;
  for (const auto& child : morph.children) {
    std::vector<const DrawItem*> source;
    for (const auto& item : inputs)
      if (item.path && !item.path->elements.empty() &&
          (item.instance_source_root == child || blend_source_contains(document, child, item.owner)))
        source.push_back(&item);
    if (!source.empty()) sources.push_back(std::move(source));
  }
  return morph_sources(eval, document, morph, owner, world, sources, inputs, cache, metrics, warning, visible);
}

std::vector<DrawItem> evaluate_drawing_tween(
    const EvalContext& eval, const Document& document, const DrawingTweenFrame& tween, const Uuid& owner,
    AffineTransform world, const std::vector<DrawItem>& from, const std::vector<DrawItem>& to, MorphCache& cache,
    EvaluationMetrics& metrics, std::optional<EvaluationWarning>& warning, bool visible) {
  MorphSources sources;
  for (const auto* cel : {&from, &to})
    if (auto items = path_items(*cel); !items.empty()) sources.push_back(std::move(items));
  if (sources.size() < 2) {
    warning = EvaluationWarning{owner, "Tweens need vector artwork on both key cels; the first is shown", false};
    return from;
  }
  auto result = morph_sources(eval, document, tween_morph(tween), owner, world, sources, from, cache, metrics, warning,
                              visible);
  if (warning && warning->owner == tween.id) warning->owner = owner;
  for (auto& item : result) item.source = owner;
  return result;
}

std::vector<TweenMatchLine> drawing_tween_match_lines(
    const DrawingTweenFrame& tween, AffineTransform world, const std::vector<DrawItem>& from,
    const std::vector<DrawItem>& to, MorphCache& cache, EvaluationMetrics& metrics, std::size_t limit) {
  std::vector<TweenMatchLine> lines;
  const auto owner_inverse = inverse(world);
  const MorphSources sources{path_items(from), path_items(to)};
  if (!owner_inverse || sources[0].empty() || sources[1].empty() || limit == 0) return lines;
  // The compiled correspondence is the one the tween drew (a cache hit); its stops share
  // topology, so element i of A lands on element i of B.
  std::vector<std::shared_ptr<const std::vector<CanonicalPath>>> compiled;
  std::size_t points{};
  for (std::size_t member = 0, members = morph_member_count(sources); member < members; ++member) {
    auto inputs = morph_member(sources, member, *owner_inverse);
    if (!inputs.error.empty()) return {};
    std::string diagnostic;
    auto stops = morph_correspondence(cache, tween.id, member, inputs.paths, inputs.transforms, false, !inputs.stroked,
                                      metrics, diagnostic);
    if (!stops || stops->size() != 2) return {};
    points += stops->front().elements.size();
    compiled.push_back(std::move(stops));
  }
  const auto end_point = [](const PathElement& element) -> std::optional<Point> {
    switch (element.verb) {
      case PathVerb::move: case PathVerb::line: return element.points[0];
      case PathVerb::quadratic: return element.points[1];
      case PathVerb::cubic: return element.points[2];
      case PathVerb::close: return std::nullopt;
    }
    return std::nullopt;
  };
  const auto stride = std::max<std::size_t>(1, (points + limit - 1) / limit);
  for (std::size_t member = 0; member < compiled.size(); ++member) {
    const auto& a = (*compiled[member])[0].elements;
    const auto& b = (*compiled[member])[1].elements;
    for (std::size_t i = 0; i < std::min(a.size(), b.size()); i += stride)
      if (const auto p = end_point(a[i]), q = end_point(b[i]); p && q)
        lines.push_back({transform_point(world, *p), transform_point(world, *q), std::uint32_t(member)});
  }
  return lines;
}
}  // namespace vecto::core
