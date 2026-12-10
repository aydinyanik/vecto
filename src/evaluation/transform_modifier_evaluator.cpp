#include "transform_modifier_evaluator.hpp"

#include "../geometry/primitive_point_geometry.hpp"
#include "effector_field_evaluator.hpp"
#include "modifier_input_evaluation.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/rect_geometry.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>

namespace vecto::core {
namespace {

#define VECTO_TRANSFORM_MODIFIER_COUNT(M, L, LOW, HIGH, D) +1
constexpr std::size_t kChannelCount = 0 VECTO_TRANSFORM_MODIFIER_NUMBERS(VECTO_TRANSFORM_MODIFIER_COUNT);
#undef VECTO_TRANSFORM_MODIFIER_COUNT
// One prepared stack per parameter, in X-macro order; empty where no layer targets it.
using Channels = std::array<std::optional<FieldStackSampler>, kChannelCount>;

AffineTransform transform_matrix(const TransformModifierIntent& t, Point center) noexcept {
  return transform_modifier_matrix(t, center);
}

// Scale is neutral at 100%, every other parameter at zero; a Mask fades toward neutral.
TransformModifierIntent sampled_settings(const Channels& channels, const TransformModifierIntent& base, Point point,
                                         const SelectionSample& sample) {
  auto settings = base;
  std::size_t index = 0;
#define VECTO_TRANSFORM_MODIFIER_SAMPLE(M, L, LOW, HIGH, D)                                              \
  if (const auto& sampler = channels[index++]) {                                                         \
    const auto result = sampler->evaluate(base.M, point, 0, sample, {}, "transform_modifier." #M);       \
    settings.M = std::clamp(D + (result.value - D) * std::clamp(result.mask, 0.0, 1.0), LOW, HIGH);      \
  }
  VECTO_TRANSFORM_MODIFIER_NUMBERS(VECTO_TRANSFORM_MODIFIER_SAMPLE)
#undef VECTO_TRANSFORM_MODIFIER_SAMPLE
  return settings;
}

Point map_vector(const AffineTransform& m, Point v) noexcept { return {m.a * v.x + m.c * v.y, m.b * v.x + m.d * v.y}; }

// `m` applied with `weight` of its effect: 0 keeps a point, 1 moves it fully.
AffineTransform weighted(const AffineTransform& m, double weight) noexcept {
  if (weight >= 1.0) return m;
  if (weight <= 0.0) return {};
  const auto mix = [weight](double identity, double value) { return identity + (value - identity) * weight; };
  return {mix(1.0, m.a), mix(0.0, m.b), mix(0.0, m.c), mix(1.0, m.d), mix(0.0, m.tx), mix(0.0, m.ty)};
}

// Each point moves by the map read at its own un-driven position. Fast moves only the
// existing points (handles with their anchor), keeping the path's structure; Smooth
// rebuilds every segment with adaptive Hermite spans, as Per Point primitives do.
// `weights` (one per element, or empty for all 1) scale each endpoint's movement; a
// segment between two endpoints that do not move is kept as it is.
template <class Map>
CanonicalPath map_path_per_point(const CanonicalPath& input, Map&& map, bool smooth,
                                 std::span<const double> weights = {}) {
  const auto weight = [&](std::size_t element) { return weights.empty() ? 1.0 : weights[element]; };
  const auto moved = [&](Point point, double w) { return w <= 0.0 ? point : transform_point(weighted(map(point), w), point); };
  if (!smooth) {
    auto output = input;
    Point last{}, start{};
    double last_weight = 1.0, start_weight = 1.0;
    for (std::size_t index = 0; index < output.elements.size(); ++index) {
      auto& p = output.elements[index].points;
      const double w = weight(index);
      switch (output.elements[index].verb) {
        case PathVerb::move: start = last = p[0]; start_weight = last_weight = w; p[0] = moved(p[0], w); break;
        case PathVerb::line: last = p[0]; last_weight = w; p[0] = moved(p[0], w); break;
        case PathVerb::quadratic: {
          last = p[1];
          last_weight = w;
          p[0] = moved(p[0], w);
          p[1] = moved(p[1], w);
          break;
        }
        case PathVerb::cubic: {
          const auto from = weighted(map(last), last_weight), to = weighted(map(p[2]), w);
          last = p[2];
          last_weight = w;
          p[0] = transform_point(from, p[0]);
          p[1] = transform_point(to, p[1]);
          p[2] = transform_point(to, p[2]);
          break;
        }
        case PathVerb::close: last = start; last_weight = start_weight; break;
      }
    }
    update_point_field_bounds(output);
    return output;
  }
  CanonicalPath output;
  output.fill_rule = input.fill_rule;
  double w0 = 1.0, w1 = 1.0;
  // A segment `curve(t)` -> {point, d/dt} on [0, 1], each sample moved by the map read at
  // `read_t`; the difference adds how the map changes along it to the tangent.
  const auto append = [&](auto curve) {
    const auto piece = [&](double t, double read_t) {
      const auto m = weighted(map(curve(read_t).first), w0 + (w1 - w0) * read_t);
      const auto [point, slope] = curve(t);
      return std::pair{transform_point(m, point), map_vector(m, slope)};
    };
    append_adaptive_hermite(output, [&](double t, int side) {
      return with_value_change(piece, t, side, kPointFieldDifferenceStep, 0.0, 1.0);
    }, 0.0, 1.0, 1, std::nullopt);
  };
  const auto line = [&](Point a, Point b) {
    const Point d{b.x - a.x, b.y - a.y};
    append([a, d](double t) { return std::pair{Point{a.x + d.x * t, a.y + d.y * t}, d}; });
  };
  Point last{}, start{};
  double last_weight = 1.0, start_weight = 1.0;
  for (std::size_t index = 0; index < input.elements.size(); ++index) {
    const auto& element = input.elements[index];
    const auto& p = element.points;
    const auto first = output.elements.size();
    w0 = last_weight;
    w1 = weight(index);
    if (element.verb != PathVerb::move && element.verb != PathVerb::close && w0 <= 0.0 && w1 <= 0.0) {
      output.elements.push_back(element);  // Held in place on both ends.
      last = element.verb == PathVerb::cubic ? p[2] : element.verb == PathVerb::quadratic ? p[1] : p[0];
      last_weight = 0.0;
      inherit_selection(input, index, output, first);
      continue;
    }
    switch (element.verb) {
      case PathVerb::move:
        start = last = p[0];
        start_weight = last_weight = w1;
        output.elements.push_back({PathVerb::move, {{moved(p[0], w1), {}, {}}}});
        break;
      case PathVerb::line: line(last, p[0]); last = p[0]; last_weight = w1; break;
      case PathVerb::quadratic: {
        const Point a = last, c = p[0], b = p[1];
        append([a, c, b](double t) {
          const double u = 1.0 - t;
          return std::pair{Point{u * u * a.x + 2 * u * t * c.x + t * t * b.x, u * u * a.y + 2 * u * t * c.y + t * t * b.y},
                           Point{2 * u * (c.x - a.x) + 2 * t * (b.x - c.x), 2 * u * (c.y - a.y) + 2 * t * (b.y - c.y)}};
        });
        last = b;
        last_weight = w1;
        break;
      }
      case PathVerb::cubic: {
        const Point a = last, c1 = p[0], c2 = p[1], b = p[2];
        append([a, c1, c2, b](double t) {
          const double u = 1.0 - t;
          const double k0 = u * u * u, k1 = 3 * u * u * t, k2 = 3 * u * t * t, k3 = t * t * t;
          const double d0 = 3 * u * u, d1 = 6 * u * t, d2 = 3 * t * t;
          return std::pair{Point{k0 * a.x + k1 * c1.x + k2 * c2.x + k3 * b.x, k0 * a.y + k1 * c1.y + k2 * c2.y + k3 * b.y},
                           Point{d0 * (c1.x - a.x) + d1 * (c2.x - c1.x) + d2 * (b.x - c2.x),
                                 d0 * (c1.y - a.y) + d1 * (c2.y - c1.y) + d2 * (b.y - c2.y)}};
        });
        last = b;
        last_weight = w1;
        break;
      }
      case PathVerb::close:
        // The closing edge bends with the map too.
        w1 = start_weight;
        if (last.x != start.x || last.y != start.y) line(last, start);
        output.elements.push_back({PathVerb::close, {}});
        last = start;
        last_weight = start_weight;
        break;
    }
    inherit_selection(input, index, output, first);
  }
  update_point_field_bounds(output);
  return output;
}

// Vector paths and text glyphs; media, rasters and shared instances keep their pixels and move rigidly.
bool deformable(const DrawItem& item) noexcept {
  return item.path && item.image_key.empty() && !item.image_pixels &&
      !item.image_plate && !item.video_retime && !item.paint_raster && !item.raster_warp && !item.particle_batch &&
      !item.continuous_blend_owner && !item.spatial_card && !item.perspective_source_to_world &&
      item.clone_occurrences.empty() && !item.filter_input;
}

// Per element 1, or 0 where the Input marks it Unaffected; empty when the item is wholly selected.
std::vector<double> input_weights(const DrawItem& item, const Uuid& owner) {
  if (!item.path) return {};
  std::vector<double> weights;
  for (const auto& span : item.path->selections) {
    if (span.selection.owner != owner || span.selection.key != kUnaffectedOutput) continue;
    if (weights.empty()) weights.assign(item.path->elements.size(), 1.0);
    std::fill(weights.begin() + static_cast<std::ptrdiff_t>(std::min(span.first, weights.size())),
              weights.begin() + static_cast<std::ptrdiff_t>(std::min(span.end, weights.size())), 0.0);
  }
  return weights;
}

// Item-local bounds of the selected endpoints and their handles.
Rect selected_bounds(const CanonicalPath& path, const std::vector<double>& weights) {
  CanonicalPath selected;
  for (std::size_t index = 0; index < path.elements.size(); ++index)
    if (weights[index] > 0.0 && path.elements[index].verb != PathVerb::close) selected.elements.push_back(path.elements[index]);
  update_point_field_bounds(selected);
  return selected.bounds;
}

void place_rigidly(DrawItem& item, AffineTransform delta) {
  item.world_matrix = compose(delta, item.world_matrix);
  item.transform = decompose(item.world_matrix).value_or(TransformIntent{});
  for (auto& scope : item.composite_scopes)
    if (scope.clip || scope.shape_clip) scope.clip_to_world = compose(delta, scope.clip_to_world);
  for (auto& occurrence : item.clone_occurrences)
    occurrence.source_to_world = compose(delta, occurrence.source_to_world);
  item.transformed_bounds = transformed_bounds(item.local_bounds, item.world_matrix);
}

}  // namespace

bool transform_modifier_per_point(const GenerateModifierIntent& generate) noexcept {
  return std::ranges::any_of(generate.field_assignments, [](const FieldAssignment& layer) {
    return layer.kind == FieldLayerKind::source && layer.enabled && layer.point_sampling == FieldPointSampling::per_point;
  });
}

Point transform_modifier_pivot(const TransformModifierIntent& t, Point center) noexcept {
  if (t.pivot_mode == TransformModifierPivot::fixed) return {t.pivot_x, t.pivot_y};
  return {center.x + t.pivot_x, center.y + t.pivot_y};
}

// Owner-space map pivoting about `center` plus the pivot offset, as the Transform FX does,
// or about the Pivot point itself in Fixed mode.
AffineTransform transform_modifier_matrix(const TransformModifierIntent& t, Point center) noexcept {
  const double angle = t.rotation * std::numbers::pi / 180.0;
  const double sx = t.scale_x, sy = t.uniform_scale ? sx : t.scale_y;
  const double a = std::cos(angle) * sx, b = std::sin(angle) * sx;
  const double c = -std::sin(angle) * sy, d = std::cos(angle) * sy;
  const auto [px, py] = transform_modifier_pivot(t, center);
  return {a, b, c, d, px + t.position_x - a * px - c * py, py + t.position_y - b * px - d * py};
}

Point transform_modifier_center(std::span<const Rect> boxes) noexcept {
  constexpr double inf = std::numeric_limits<double>::infinity();
  double left = inf, top = inf, right = -inf, bottom = -inf;
  for (const auto& box : boxes) {
    left = std::min(left, box.x);
    top = std::min(top, box.y);
    right = std::max(right, box.x + box.width);
    bottom = std::max(bottom, box.y + box.height);
  }
  return {(left + right) * 0.5, (top + bottom) * 0.5};
}

std::vector<DrawItem> apply_transform_modifier(const EvalContext& eval, const Document& document,
    const GenerateModifierIntent& generate, AffineTransform generate_matrix, std::vector<DrawItem> items,
    bool output_paint_visible, std::optional<EvaluationWarning>& nonfatal_warning) {
  if (items.empty()) return items;
  const auto generate_inverse = inverse(generate_matrix);
  if (!generate_inverse) {
    nonfatal_warning = EvaluationWarning{generate.id, "Transform needs an invertible modifier transform", false};
    return items;
  }
  // Unpadded bounds of each input and of the whole input in modifier-local space;
  // zero-area items still count.
  std::vector<Rect> boxes;
  boxes.reserve(items.size());
  std::vector<Point> centers;
  centers.reserve(items.size());
  // Partly selected inputs (Input tab) pivot about, and move, only their selected parts.
  std::vector<std::vector<double>> weights;
  weights.reserve(items.size());
  for (const auto& item : items) {
    weights.push_back(input_weights(item, generate.id));
    const auto box = transformed_bounds(weights.back().empty() ? item.local_bounds : selected_bounds(*item.path, weights.back()),
                                        compose(*generate_inverse, item.world_matrix));
    centers.push_back({box.x + box.width * 0.5, box.y + box.height * 0.5});
    boxes.push_back(box);
  }
  const Point center = transform_modifier_center(boxes);
  const auto& base = generate.transform_modifier;
  const Point pivot = transform_modifier_pivot(base, center);

  // Default reads Whole Object. Any Per Object layer turns each input about its own pivot;
  // any Per Point layer bends vector paths, Fast when one of those layers is.
  auto layers = generate.field_assignments;
  bool per_object = false, per_point = false, smooth = true;
  for (auto& layer : layers) {
    if (layer.point_sampling == FieldPointSampling::automatic) layer.point_sampling = FieldPointSampling::whole_object;
    if (layer.kind != FieldLayerKind::source || !layer.enabled) continue;
    per_object |= layer.point_sampling == FieldPointSampling::per_object;
    if (layer.point_sampling != FieldPointSampling::per_point) continue;
    per_point = true;
    smooth &= layer.point_detail == FieldPointDetail::smooth;
  }
  Channels channels;
  bool fields = false;
  if (!layers.empty()) {
    std::size_t index = 0;
    bool prepared = true;
    const auto prepare = [&](std::string_view property) {
      auto& channel = channels[index++];
      auto vector = field_vector_component(property);
      const auto targeted = field_layers_for_target(layers, vector ? vector->property : property);
      if (targeted.empty() || !prepared) return;
      auto sampler = prepare_field_stack_sampler(eval, document, *generate_inverse, targeted);
      if (!sampler) { prepared = false; return; }
#define VECTO_TRANSFORM_MODIFIER_BIND(M, L, LOW, HIGH, D) sampler.bind_vector_component("transform_modifier." #M, base.M);
      VECTO_TRANSFORM_MODIFIER_NUMBERS(VECTO_TRANSFORM_MODIFIER_BIND)
#undef VECTO_TRANSFORM_MODIFIER_BIND
      channel = std::move(sampler);
      fields = true;
    };
#define VECTO_TRANSFORM_MODIFIER_PREPARE(M, L, LOW, HIGH, D) prepare("transform_modifier." #M);
    VECTO_TRANSFORM_MODIFIER_NUMBERS(VECTO_TRANSFORM_MODIFIER_PREPARE)
#undef VECTO_TRANSFORM_MODIFIER_PREPARE
    if (!prepared) {
      nonfatal_warning = EvaluationWarning{generate.id, "Modifier Field stack could not be prepared; source is shown", false};
      return items;
    }
  }
  per_object &= fields;
  per_point &= fields;

  SelectionSample sample;
  sample.whole_object = pivot;
  const auto whole = sampled_settings(channels, base, pivot, sample);
  for (std::size_t index = 0; index < items.size(); ++index) {
    auto& item = items[index];
    item.modifiers.push_back(generate.id);
    item.modifier_mappings.push_back({generate.id,
        {-generate.grid_width * 0.5, -generate.grid_height * 0.5, generate.grid_width, generate.grid_height},
        generate_matrix});
    item.paint_visible = item.paint_visible && output_paint_visible;
    // Rigid inputs read at their pivot (Per Object) or their center (Per Point).
    const Point own = per_object ? centers[index] : center;
    sample.object = base.pivot_mode == TransformModifierPivot::fixed ? centers[index]
        : Point{centers[index].x + base.pivot_x, centers[index].y + base.pivot_y};
    const auto settings = !per_object && !per_point ? whole
        : sampled_settings(channels, base, per_point ? centers[index] : *sample.object, sample);
    const auto modifier_delta = [&](const TransformModifierIntent& at) {
      return compose(generate_matrix, compose(transform_matrix(at, own), *generate_inverse));
    };
    const auto to_modifier = compose(*generate_inverse, item.world_matrix);
    const auto from_modifier = inverse(to_modifier);
    if ((!per_point || !deformable(item) || !from_modifier) && !weights[index].empty() && deformable(item) &&
        from_modifier) {
      const auto local = compose(*from_modifier, compose(transform_matrix(settings, own), to_modifier));
      item.path = std::make_shared<const CanonicalPath>(
          map_path_per_point(*item.path, [&](Point) { return local; }, false, weights[index]));
      item.local_bounds = item.path->bounds;
      if (item.role == DrawRole::stroke && item.stroke) item.local_bounds = padded(item.local_bounds, item.stroke->width * 0.5);
      item.transformed_bounds = transformed_bounds(item.local_bounds, item.world_matrix);
    } else if (!per_point || !deformable(item) || !from_modifier) {
      place_rigidly(item, modifier_delta(settings));
    } else {
      // Item-local map of the transform read at a local point.
      const auto local_map = [&](Point local) {
        const auto at = sampled_settings(channels, base, transform_point(to_modifier, local), sample);
        return compose(*from_modifier, compose(transform_matrix(at, own), to_modifier));
      };
      const auto input_path = item.path;
      item.path = std::make_shared<const CanonicalPath>(map_path_per_point(*input_path, local_map, smooth, weights[index]));
      // Text paints its glyph batches, which bend like the outline, as deformers do.
      if (item.text_paint_plan) {
        auto plan = std::make_shared<TextPaintPlan>(*item.text_paint_plan);
        for (auto& batch : plan->batches)
          if (batch.path)
            batch.path = batch.path == input_path ? item.path
                : std::make_shared<const CanonicalPath>(map_path_per_point(*batch.path, local_map, smooth));
        item.text_paint_plan = std::move(plan);
      }
      if (item.local_clip_path)
        item.local_clip_path = std::make_shared<const CanonicalPath>(map_path_per_point(*item.local_clip_path, local_map, smooth));
      if (!item.appearance_layers.empty()) {
        std::vector<EvaluatedAppearanceLayer> mapped(item.appearance_layers.begin(), item.appearance_layers.end());
        for (auto& layer : mapped) {
          if (!layer.path) continue;
          const auto replayed = transform_canonical_path(layer.path, layer.replay_transform);
          if (!replayed) continue;
          layer.path = std::make_shared<const CanonicalPath>(map_path_per_point(*replayed, local_map, smooth));
          layer.replay_transform = {};
          layer.geometry_fingerprint = path_fingerprint(*layer.path).low;
        }
        item.appearance_layers = std::move(mapped);
      }
      item.local_bounds = item.path->bounds;
      if (item.role == DrawRole::stroke && item.stroke) item.local_bounds = padded(item.local_bounds, item.stroke->width * 0.5);
      // Outer clips follow the item's center.
      const auto delta = modifier_delta(settings);
      for (auto& scope : item.composite_scopes)
        if (scope.clip || scope.shape_clip) scope.clip_to_world = compose(delta, scope.clip_to_world);
      item.transformed_bounds = transformed_bounds(item.local_bounds, item.world_matrix);
      if (item.source.text().empty()) item.source = item.owner;
    }
    item.visual_bounds = padded(item.transformed_bounds, 1.0);
    if (item.appearance_resolved) update_appearance_visual_bounds(item);
  }
  return items;
}

}  // namespace vecto::core
