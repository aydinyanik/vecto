#include "circle_packing_evaluator.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "circle_packing_layout.hpp"
#include "generated_selection_evaluation.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>

namespace vecto::core {
namespace {
using namespace circle_packing_detail;
struct ReferenceStamp {
  std::shared_ptr<const CanonicalPath> path;
  AffineTransform relative;
  friend bool operator==(const ReferenceStamp&, const ReferenceStamp&) = default;
};
struct WorkingSet {
  std::vector<ReferenceStamp> reference;
  Boundary boundary;
  CirclePackingIntent settings;
  std::vector<Circle> circles;
  Rect fallback_bounds;
  std::shared_ptr<const CanonicalPath> fallback_path;
  bool ready{};
};
struct Source {
  std::vector<const DrawItem*> items;
  Rect bounds;
  AffineTransform normalize;
};
bool within(const Document& document, const Uuid& node, const Uuid& root) {
  for (std::optional<Uuid> cursor{node}; cursor; cursor = document.parent_of(*cursor))
    if (*cursor == root) return true;
  return false;
}
}
struct CirclePackingCache {
  // Four bounded working sets; each has <=100000 flattened vertices and 2000 circles.
  std::map<std::string, WorkingSet> entries;
};
std::vector<DrawItem> evaluate_circle_packing(const EvalContext& eval, const Document& document,
    const GenerateModifierIntent& generator, const Uuid& owner, AffineTransform world,
    const std::vector<DrawItem>& input, const GeometryReferenceResolver& geometry, const AppearanceProbeResolver& probe, double time_seconds,
    const SoundAudioResolver& audio, std::optional<EvaluationWarning>& warning,
    std::shared_ptr<CirclePackingCache>& storage) {
  const auto fail = [&](std::string message) {
    warning = EvaluationWarning{generator.id, std::move(message), false};
    return std::vector<DrawItem>{};
  };
  const auto& p = generator.circle_packing;
  const bool apollonian_pattern = p.pattern == CirclePackingPattern::apollonian;
  const bool fixed_layout = apollonian_pattern || p.layout == CirclePackingLayout::stable;
  const auto inv = inverse(world);
  if (!inv || !valid_circle_packing_intent(p)) return fail("Circle Packer has invalid settings");
  if (!p.target || !geometry) return fail("Choose a closed Target Curve for Circle Packer");
  const auto target = geometry(*p.target);
  std::vector<ReferenceStamp> reference;
  for (const auto& item : target) if (item.path) reference.push_back({item.path, compose(*inv, item.world_matrix)});
  if (!storage) storage = std::make_shared<CirclePackingCache>();
  auto key = document.id().text()+"/"+generator.id.text();
  if (!storage->entries.contains(key) && storage->entries.size() >= 4) storage->entries.erase(storage->entries.begin());
  auto& cache = storage->entries[key];
  if (cache.reference != reference) {
    cache.reference = std::move(reference);
    cache.boundary = make_boundary(target, *inv);
    cache.ready = false;
  }
  if (cache.boundary.contours.empty()) return fail("Target Curve needs closed vector contours; holes are preserved");
  const auto radius_layers = field_layers_for_target(generator.field_assignments, "circle_packing.radius");
  const auto mask_layers = field_layers_for_target(generator.field_assignments, "circle_packing.mask");
  const auto radius = radius_layers.empty() ? FieldStackSampler{} : prepare_field_stack_sampler(eval, document, *inv, radius_layers);
  const auto mask = mask_layers.empty() ? FieldStackSampler{} : prepare_field_stack_sampler(eval, document, *inv, mask_layers);
  if ((!radius_layers.empty() && !radius) || (!mask_layers.empty() && !mask))
    return fail("Circle Packer Field is unavailable");
  auto settings = p;
  settings.source_seed = 0; settings.source_mode = CirclePackingSource::iterate;
  settings.fit = CirclePackingFit::diameter; settings.orientation = CirclePackingOrientation::unchanged;
  settings.order = CirclePackingOrder::large_first;
  if (apollonian_pattern) {
    settings.layout = CirclePackingLayout::stable; settings.sizes = CirclePackingSizes::mixed;
    settings.maximum_radius = CirclePackingIntent{}.maximum_radius;
    settings.gap = settings.size_bias = settings.boundary_bias = 0;
  } else settings.nesting_depth = CirclePackingIntent{}.nesting_depth;
  if (!cache.ready || cache.settings != settings ||
      (!fixed_layout && (!radius_layers.empty() || !mask_layers.empty()))) {
    cache.circles = apollonian_pattern ? apollonian(cache.boundary, generator) : pack(cache.boundary, generator, radius, mask);
    cache.settings = settings; cache.ready = true;
  }
  const auto& circles = cache.circles;
  if (circles.empty()) return fail(apollonian_pattern ? "No Apollonian circles fit: reduce Minimum Radius or Boundary Margin" :
      "No circles fit: reduce Radius, Gap, or Boundary Margin");
  if (apollonian_pattern && std::ranges::max(circles, {}, &Circle::nesting_level).nesting_level < p.nesting_depth)
    warning = EvaluationWarning{generator.id,
        "Nesting Depth is limited by Minimum Radius or Maximum Circles; lower the radius or increase the count", false};
  std::map<std::uint32_t, Source> grouped;
  for (const auto& item : input) {
    if (!item.path || item.path->elements.empty() ||
        within(document, item.source, *p.target) || within(document, item.owner, *p.target) ||
        within(document, item.instance_source_root, *p.target)) continue;
    auto& source = grouped[item.instance_source_index];
    const auto bounds = transformed_bounds(item.local_bounds, compose(*inv, item.world_matrix));
    source.bounds = source.items.empty() ? bounds : united(source.bounds, bounds);
    source.items.push_back(&item);
  }
  DrawItem fallback;
  if (grouped.empty()) {
    const auto source = std::ranges::find_if(target, [](const auto& item) { return item.path && !item.path->elements.empty(); });
    if (source == target.end()) return fail("Target Curve has no circle appearance source");
    const auto& bounds = source->local_bounds;
    const auto diameter = std::max(bounds.width, bounds.height);
    if (diameter <= 1e-12) return fail("Target Curve has empty source bounds");
    if (!cache.fallback_path || cache.fallback_bounds != bounds) {
      const auto path = std::make_shared<const CanonicalPath>(make_rounded_rectangle_path(diameter, diameter, diameter/2));
      cache.fallback_path = transform_canonical_path(path,
          {1, 0, 0, 1, bounds.x+bounds.width/2, bounds.y+bounds.height/2});
      cache.fallback_bounds = bounds;
    }
    // Keep the resolved source paints, materials and stroke widths in source
    // coordinates, so uniform instance scaling treats geometry and paint alike.
    fallback = *source;
    fallback.path = cache.fallback_path; fallback.local_bounds = cache.fallback_path->bounds;
    fallback.world_matrix = world;
    grouped[0] = {{&fallback}, fallback.local_bounds, {}};
  }
  std::vector<Source> sources;
  const bool built_in = grouped.size() == 1 && grouped.begin()->second.items.front() == &fallback;
  for (auto& [index, source] : grouped) {
    const auto& b = source.bounds;
    const auto extent = !built_in && p.fit == CirclePackingFit::contain ? std::hypot(b.width, b.height) : std::max(b.width, b.height);
    if (extent <= 1e-12) continue;
    source.normalize = {1/extent, 0, 0, 1/extent, -(b.x+b.width/2)/extent, -(b.y+b.height/2)/extent};
    sources.push_back(std::move(source));
  }
  if (sources.empty()) return fail("Circle Packer source geometry has empty bounds");
  std::size_t source_items = 0;
  for (const auto& source : sources) source_items += source.items.size();
  if (source_items*circles.size() > 262144) return fail("Circle Packer exceeds its 262144-item output budget");
  std::vector<std::uint32_t> order(circles.size());
  std::iota(order.begin(), order.end(), 0);
  const auto& bounds = cache.boundary.bounds;
  const Point center{bounds.x+bounds.width/2, bounds.y+bounds.height/2};
  const auto sort_key = [&](const Circle& c) {
    switch (p.order) {
      case CirclePackingOrder::large_first: return -c.radius;
      case CirclePackingOrder::center_out: return std::hypot(c.center.x-center.x, c.center.y-center.y);
      case CirclePackingOrder::edge_in: return c.boundary_distance;
      case CirclePackingOrder::left_right: return c.center.x;
      case CirclePackingOrder::random: return random_unit(p.seed, c.identity, 13);
    }
    return 0.0;
  };
  std::stable_sort(order.begin(), order.end(), [&](auto a, auto b) { return sort_key(circles[a]) < sort_key(circles[b]); });
  std::vector<AffineTransform> placements;
  std::vector<bool> visible;
  placements.reserve(order.size()); visible.reserve(order.size());
  for (const auto id : order) {
    const auto& c = circles[id];
    const auto size = 2*c.radius*(fixed_layout ? field_value(radius, generator, c.center, id) : 1);
    const auto angle = p.orientation == CirclePackingOrientation::boundary_tangent ? c.tangent : 0;
    placements.push_back({std::cos(angle)*size, std::sin(angle)*size, -std::sin(angle)*size,
        std::cos(angle)*size, c.center.x, c.center.y});
    visible.push_back(size > 1e-6 && (!fixed_layout ||
        random_unit(p.seed, id, 9) < field_value(mask, generator, c.center, id)));
  }
  const auto largest = apollonian_pattern ? std::ranges::max(circles, {}, &Circle::radius).radius : p.maximum_radius;
  const auto source_for = [&](std::uint32_t id, std::uint32_t count) {
    if (p.source_mode == CirclePackingSource::random)
      return std::min(count-1, std::uint32_t(random_unit(p.source_seed, id)*count));
    if (p.source_mode == CirclePackingSource::size_bands) {
      const auto low = std::min(p.minimum_radius, largest);
      const auto ratio = largest > low ? (circles[id].radius-low)/(largest-low) : 0;
      return std::min(count-1, std::uint32_t(std::clamp(ratio, 0.0, 1.0)*count));
    }
    return id%count;
  };
  const auto anchor = [&](std::uint32_t, std::uint32_t source, GeneratedMemberAnchor which) {
    const auto& s = sources[source];
    // The shared effector evaluator applies the occurrence transform itself.
    return resolve_generated_member_anchor(transformed_bounds(s.bounds, s.normalize), std::nullopt, which);
  };
  const GeneratorEffectorContext context{generator.cloner_effectors, generator.cloner_components,
      static_cast<std::int32_t>(p.seed), source_for, anchor, {}, generator.id};
  auto effected = evaluate_generator_effectors(eval, document, context, *inv, placements, order,
      static_cast<std::uint32_t>(sources.size()), probe, time_seconds, audio);
  if (!effected.complete) return fail(effected.warning.value_or("Circle Packer effectors could not be evaluated"));
  if (effected.warning) warning = EvaluationWarning{generator.id, *effected.warning, false};
  if (apollonian_pattern && p.nesting_depth) {
    // Reveal order controls member indexes, not occlusion: paint each enclosing
    // circle behind its descendants even for Random or Edge-to-Center reveal.
    std::stable_sort(effected.occurrences.begin(), effected.occurrences.end(), [&](const auto& a, const auto& b) {
      return circles[order[a.occurrence_index]].radius > circles[order[b.occurrence_index]].radius;
    });
  }
  std::vector<DrawItem> output;
  for (const auto& occurrence : effected.occurrences) {
    const auto index = occurrence.occurrence_index;
    if (index >= order.size() || !visible[index]) continue;
    const auto& source = sources[occurrence.source_index];
    const auto delta = compose(world, compose(occurrence.transform, compose(source.normalize, *inv)));
    for (const auto* original : source.items) {
      auto item = *original;
      if (item.source.text().empty()) item.source = original->owner;
      item.owner = owner; item.artboard_owner = document.owning_artboard(generator.id)->id;
      item.world_matrix = compose(delta, original->world_matrix);
      item.transform = decompose(item.world_matrix).value_or(TransformIntent{});
      item.generated_instance = true; item.instance_index = order[index];
      item.instance_source_index = occurrence.source_index;
      item.member_index = index; item.member_count = static_cast<std::uint32_t>(order.size());
      for (auto& scope : item.composite_scopes) {
        scope.object = Uuid{scope.object.text() + "/circle-packing/"+generator.id.text()+"/"+std::to_string(order[index])};
        if (scope.clip || scope.shape_clip) scope.clip_to_world = compose(delta, scope.clip_to_world);
      }
      apply_effector_appearance(item, occurrence);
      item.transformed_bounds = transformed_bounds(item.local_bounds, item.world_matrix);
      item.visual_bounds = padded(item.transformed_bounds, 1.0);
      if (item.appearance_resolved) update_appearance_visual_bounds(item);
      select_generated_member(item, generator, index);
      output.push_back(std::move(item));
    }
  }
  return output;
}
} // namespace vecto::core
