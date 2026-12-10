#include "vecto/core/evaluator.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/eval_context.hpp"
#include "vecto/core/transform_prefix.hpp"
#include "vecto/geometry/boolean_punch.hpp"
#include "cache_budgets.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>
#include <utility>

namespace vecto::core {
namespace {

double boolean_tolerance(EvaluationQuality quality) noexcept {
  switch (quality) {
    case EvaluationQuality::interactive: return 0.75;
    case EvaluationQuality::preview: return 0.25;
    case EvaluationQuality::final: return 0.05;
  }
  return 0.25;
}

ContentFingerprint boolean_cache_key(
    const BooleanIntent& boolean,
    const std::vector<std::shared_ptr<const CanonicalPath>>& operands,
    const std::vector<AffineTransform>& transforms, EvaluationQuality quality,
    double tolerance, const std::vector<geometry::PunchCutter>& cutters) {
  ContentHasher stream;
  stream << boolean.id.text() << boolean.mode << boolean.compound_winding_rule << quality
         << tolerance << operands.size();
  if (boolean.mode == BooleanMode::punch) {
    stream << boolean.punch_exit << boolean.punch_output;
    for (const auto& cutter : cutters) stream << cutter.direction.x << cutter.direction.y;
  }
  for (std::size_t index = 0; index < operands.size(); ++index) {
    const auto transform = transforms[index];
    stream << path_fingerprint(*operands[index]) << operands[index]->fill_rule
           << transform.a << transform.b << transform.c << transform.d << transform.tx << transform.ty;
  }
  return stream.finish();
}

// Each owner configuration keeps only its newest result.
ContentFingerprint boolean_cache_configuration(const BooleanIntent& boolean, EvaluationQuality quality) {
  ContentHasher stream;
  stream << boolean.id.text() << boolean.mode << boolean.compound_winding_rule << quality;
  if (boolean.mode == BooleanMode::punch) stream << boolean.punch_exit << boolean.punch_output;
  return stream.finish();
}

// A Punch cutter's travel in Boolean space from the keyed transforms between the
// Boolean and the cutter: the motion arriving at this frame, else the motion
// leaving it. A cutter at rest keeps its latest earlier travel, else its next.
std::optional<Point> cutter_travel(const Document& document, const Uuid& boolean,
                                   const DrawItem& item, double frame) {
  struct Link final {
    TransformIntent transform;
    std::vector<const AnimationTrack*> tracks;
  };
  std::vector<Link> chain;  // the cutter first, up to the Boolean's child
  std::vector<double> keys;
  std::optional<Uuid> id = item.source.text().empty() ? item.owner : item.source;
  for (; id && *id != boolean; id = document.parent_of(*id)) {
    const auto* transform = document.transform_of(*id);
    if (!transform || chain.size() == 64) return std::nullopt;
    Link link{*transform, {}};
    for (const auto& track : document.composed_read_animation_tracks())
      if (track.owner == *id && track.enabled && !track.keys.empty() &&
          track.property.starts_with("transform.") &&
          animatable_property_type(document, *id, track.property) == AnimationValueType::number) {
        link.tracks.push_back(&track);
        for (const auto& key : track.keys) keys.push_back(key.frame);
      }
    chain.push_back(std::move(link));
  }
  if (!id || keys.empty()) return std::nullopt;
  const auto pivot = [&](double at) -> std::optional<Point> {
    AffineTransform world;
    Point origin;
    for (auto link = chain.rbegin(); link != chain.rend(); ++link) {
      auto transform = link->transform;
      for (const auto* track : link->tracks) {
        const auto value = sample_track(*track, at);
        const auto* number = value ? std::get_if<double>(&*value) : nullptr;
        if (!number || !std::isfinite(*number)) return std::nullopt;
        const std::string_view property = track->property;
        if (auto* prefix = transform_prefix_target(transform, property)) {
          if (!retain_transform_prefix_affine(*prefix)) return std::nullopt;
          *transform_prefix_channel(*prefix, property.substr(kTransformPrefix.size() + 37)) = *number;
        } else if (auto* channel = transform_prefix_channel(transform, property.substr(10))) {
          *channel = *number;
          transform.affine.reset();
        } else {
          return std::nullopt;
        }
      }
      world = compose(world, affine_from(transform));
      origin = transform.origin;
    }
    return transform_point(world, origin);
  };
  const auto travel = [&](double from, double to) -> std::optional<Point> {
    const auto a = pivot(from), b = pivot(to);
    if (!a || !b) return std::nullopt;
    const Point delta{b->x - a->x, b->y - a->y};
    return std::isfinite(delta.x) && std::isfinite(delta.y) && std::hypot(delta.x, delta.y) > 1e-6
        ? std::optional{delta} : std::nullopt;
  };
  if (auto value = travel(frame - 1.0, frame)) return value;
  if (auto value = travel(frame, frame + 1.0)) return value;
  std::ranges::sort(keys);
  keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
  // Bounded: a long keyed history searches only its nearest intervals.
  constexpr std::size_t kSearchedIntervals = 64;
  const auto later = static_cast<std::size_t>(std::ranges::upper_bound(keys, frame) - keys.begin());
  for (std::size_t i = later, n = 0; i > 1 && n < kSearchedIntervals; --i, ++n) {
    const double start = keys[i - 2], end = keys[i - 1];
    if (auto value = travel(std::max(start, end - 1.0), end)) return value;
    if (auto value = travel(start, end)) return value;
  }
  for (std::size_t i = std::max<std::size_t>(later, 1), n = 0; i < keys.size() && n < kSearchedIntervals; ++i, ++n) {
    const double start = std::max(keys[i - 1], frame), end = keys[i];
    if (auto value = travel(start, std::min(start + 1.0, end))) return value;
    if (auto value = travel(start, end)) return value;
  }
  return std::nullopt;
}

std::vector<EvaluatedAppearanceLayer> appearance_layers(
    const DrawItem& item, AffineTransform relative) {
  const auto path_identity = [](const std::shared_ptr<const CanonicalPath>& path) {
    return path ? path_fingerprint(*path).low : std::uint64_t{};
  };
  std::vector<EvaluatedAppearanceLayer> result;
  if (!item.appearance_layers.empty()) {
    result.reserve(item.appearance_layers.size());
    for (const auto& layer : item.appearance_layers) {
      if (!layer.path) continue;
      result.push_back(layer);
      result.back().replay_transform = compose(relative, layer.replay_transform);
      if (!result.back().geometry_fingerprint)
        result.back().geometry_fingerprint = path_identity(layer.path);
    }
    return result;
  }
  if (!item.appearance_program.empty() && item.path) {
    result.reserve(item.appearance_program.size());
    for (const auto& entry : item.appearance_program) {
      if (entry.kind == AppearanceEntryKind::fill && !entry.tag &&
          item.text_paint_plan && !item.text_paint_plan->batches.empty()) {
        for (const auto& batch : item.text_paint_plan->batches) {
          if (!batch.path) continue;
          result.push_back({item.source.text().empty() ? item.owner : item.source,
                            batch.path, batch.color, relative,
                            path_identity(batch.path), entry.kind, entry.stroke_width,
                            entry.stroke_cap, entry.opacity, true, entry.material,
                            entry.mapping_bounds, entry.mapping_world});
          result.back().blend_mode = entry.blend_mode;
          result.back().stroke_alignment = entry.stroke_alignment;
          result.back().stroke_join = entry.stroke_join;
          result.back().miter_limit = entry.miter_limit;
        }
      } else {
        result.push_back({item.source.text().empty() ? item.owner : item.source,
                          item.path, entry.color, relative,
                          path_identity(item.path), entry.kind, entry.stroke_width,
                          entry.stroke_cap, entry.opacity, true, entry.material,
                          entry.mapping_bounds, entry.mapping_world});
        result.back().blend_mode = entry.blend_mode;
        result.back().stroke_alignment = entry.stroke_alignment;
        result.back().stroke_join = entry.stroke_join;
        result.back().miter_limit = entry.miter_limit;
        result.back().dash_pattern = entry.dash_pattern;
        result.back().dash_offset = entry.dash_offset;
      }
    }
    return result;
  }
  if (item.text_paint_plan && !item.text_paint_plan->batches.empty()) {
    result.reserve(item.text_paint_plan->batches.size());
    for (const auto& batch : item.text_paint_plan->batches) {
      if (!batch.path) continue;
      result.push_back({item.source.text().empty() ? item.owner : item.source,
                        batch.path, batch.color, relative,
                        path_identity(batch.path)});
    }
    return result;
  }
  if (item.appearance_resolved) return result;
  if (item.path) {
    result.push_back({item.source.text().empty() ? item.owner : item.source,
                      item.path, item.color, relative, path_identity(item.path)});
  }
  return result;
}

void set_first(std::optional<EvaluationWarning>& target, EvaluationWarning value) {
  if (!target) target = std::move(value);
}

}  // namespace

std::vector<DrawItem> RectangleEvaluator::apply_boolean(
    const Document& document, const BooleanIntent& boolean,
    const ArtboardIntent& artboard,
    const Uuid& owner, AffineTransform boolean_matrix,
    std::vector<DrawItem> items, EvaluationMetrics& update,
    std::optional<EvaluationWarning>& warning,
    std::optional<EvaluationWarning>& nonfatal_warning) {
  if (boolean.enabled && std::ranges::any_of(items, [](const auto& item) { return !item.image_key.empty(); })) {
    nonfatal_warning = EvaluationWarning{boolean.id, "Boolean requires vector geometry; linked images pass through", false};
    return items;
  }
  ++update.flattened_rows;
  if (!boolean.enabled) {
    for (auto& item : items) {
      if (item.source.text().empty() && item.owner != owner) item.source = item.owner;
      item.owner = owner;
    }
    if (items.empty()) set_first(nonfatal_warning,
        {boolean.id, "Bypassed Boolean has no eligible child output", false});
    return items;
  }
  const auto boolean_inverse = inverse(boolean_matrix);
  if (!boolean_inverse) {
    warning = EvaluationWarning{boolean.id, "Boolean transform cannot be inverted", true};
    return {};
  }

  std::vector<std::shared_ptr<const CanonicalPath>> operand_sources;
  std::vector<std::shared_ptr<const CanonicalPath>> operands;
  std::vector<const DrawItem*> operand_items;
  std::vector<AffineTransform> relative_transforms;
  std::vector<EvaluatedAppearanceLayer> layers;
  bool stale = std::ranges::any_of(items, &DrawItem::stale);
  bool skipped_open_stroke = false;
  for (const auto& item : items) {
    if (!item.path) continue;
    // A nested Boolean's empty result is still an operand: empty minus C is empty.
    if (item.path->elements.empty() &&
        !document.find_boolean(item.source.text().empty() ? item.owner : item.source)) continue;
    if (item.role == DrawRole::stroke) {
      skipped_open_stroke = true;
      continue;
    }
    const auto relative = compose(*boolean_inverse, item.world_matrix);
    operand_sources.push_back(item.path);
    operand_items.push_back(&item);
    operands.push_back(transform_canonical_path(item.path, relative));
    relative_transforms.push_back(relative);
    auto source_layers = appearance_layers(item, relative);
    if ((boolean.mode == BooleanMode::difference || boolean.mode == BooleanMode::punch) &&
        operands.size() > 1) {
      // Subtractors contribute boundaries, not filled regions. Retaining their
      // fills would expose old operand tips when downstream Rounding adds area.
      std::erase_if(source_layers, [](const EvaluatedAppearanceLayer& layer) {
        return layer.kind == AppearanceEntryKind::fill;
      });
    }
    if (operands.size() == 1)
      layers.insert(layers.end(), std::make_move_iterator(source_layers.begin()),
                    std::make_move_iterator(source_layers.end()));
  }
  if (skipped_open_stroke) set_first(nonfatal_warning,
      {boolean.id, "Open primitive stroke is not a closed-fill Boolean operand and was skipped", false});
  if (operands.empty()) {
    set_first(nonfatal_warning,
        {boolean.id, "Boolean has no eligible operands; result is empty", false});
    active_boolean_fingerprints_[owner] = 0;
    return {};
  }

  const double tolerance = boolean_tolerance(quality_);
  std::vector<geometry::PunchCutter> cutters;
  if (boolean.mode == BooleanMode::punch) {
    const double angle = boolean.punch_direction * std::numbers::pi / 180.0;
    const Point authored{std::cos(angle), std::sin(angle)};
    const double frame = context_ ? context_->frame : 0.0;
    for (std::size_t index = 1; index < operands.size(); ++index) {
      const auto travel = boolean.punch_use_motion
          ? cutter_travel(document, boolean.id, *operand_items[index], frame) : std::nullopt;
      cutters.push_back({operands[index], travel.value_or(authored)});
    }
  }
  const auto key = boolean_cache_key(
      boolean, operand_sources, relative_transforms, quality_, tolerance, cutters);
  const auto fingerprint = key.low;
  active_boolean_fingerprints_[owner] = fingerprint;
  const std::string fallback_key = boolean.id.text() + '|' + owner.text();
  std::shared_ptr<const CanonicalPath> output;
  bool restored_last_valid = false;
  if (operands.size() == 1) {
    output = operands.front();
    set_first(nonfatal_warning,
        {boolean.id, "Boolean has fewer than two eligible operands; passing one through", false});
  } else if (const auto* cached = boolean_cache_.find(key)) {
    output = cached->output;
    ++update.boolean_cache_hits;
  } else {
    BooleanPathOperationResult result;
    if (fail_next_boolean_) {
      result.warning = std::exchange(fail_next_boolean_, std::nullopt);
    } else if (boolean.mode == BooleanMode::punch) {
      auto punched = geometry::evaluate_punch_paths(operands.front(), cutters,
          {boolean.punch_exit, boolean.punch_output, quality_, tolerance});
      result.path = std::move(punched.path);
      result.warning = std::move(punched.warning);
    } else {
      result = evaluate_boolean_paths(
          operands, boolean.mode,
          {quality_, tolerance,
           boolean.compound_winding_rule == CompoundWindingRule::even_odd
               ? FillRule::even_odd : FillRule::non_zero});
    }
    ++update.boolean_evaluations;
    ++update.boolean_cache_misses;
    update.boolean_input_contours += result.input_contours;
    update.boolean_input_segments += result.input_segments;
    update.boolean_result_contours += result.result_contours;
    update.boolean_result_segments += result.result_segments;
    if (result.warning || !result.path) {
      ++update.boolean_operation_failures;
       const auto previous = boolean_last_valid_.find(fallback_key);
      if (previous != boolean_last_valid_.end()) {
        output = previous->second.path;
        layers = previous->second.layers;
        restored_last_valid = true;
        stale = true;
        set_first(nonfatal_warning, {boolean.id,
            result.warning.value_or("Boolean operation produced no result") +
                "; showing last valid result", true});
      } else {
        std::erase_if(items, [](const DrawItem& item) { return item.role == DrawRole::stroke; });
        for (auto& item : items) {
          if (item.source.text().empty() && item.owner != owner) item.source = item.owner;
          item.owner = owner;
          item.stale = false;
        }
        set_first(nonfatal_warning, {boolean.id,
            result.warning.value_or("Boolean operation produced no result") +
                "; showing current child outputs", false});
        return items;
      }
    } else {
      output = result.path;
      const auto group = owner_group(boolean.id.text());
      const auto configuration = boolean_cache_configuration(boolean, quality_);
      // An owner with no cached entries has nothing to replace.
      if (boolean_cache_.group_size(group) != 0)
        boolean_cache_.erase_if([&](const auto& entry_key, const auto& entry) {
          return entry_key != key && entry.group == group && entry.value.configuration == configuration;
        });
      boolean_cache_.insert_bounded(key, boolean.id.text(), group, canonical_path_bytes(*output),
          BooleanCacheEntry{output, fingerprint, configuration},
          kCacheEntriesPerOwner, kBooleanCacheEntries, kBooleanCacheBytes);
    }
  }

  if (!output) return {};
  if (boolean.mode == BooleanMode::compound) {
    const auto rule = boolean.compound_winding_rule ==
            CompoundWindingRule::even_odd
        ? FillRule::even_odd : FillRule::non_zero;
    if (output->fill_rule != rule) {
      auto compound = std::make_shared<CanonicalPath>(*output);
      compound->fill_rule = rule;
      output = std::move(compound);
    }
  }
  std::optional<EvaluationWarning> appearance_warning;
  auto program = resolve_appearance(document, boolean.id, &appearance_warning);
  auto styles = resolve_style_effects(document, boolean.id, &appearance_warning);
  const auto bind_mapping = [&](EvaluatedAppearanceEntry& entry) {
    entry.mapping_bounds = output->bounds;
    entry.mapping_world = boolean_matrix;
  };
  for (auto& entry : program) bind_mapping(entry);
  for (auto& style : styles)
    for (auto& entry : style.entries) bind_mapping(entry);
  const bool has_effects = std::ranges::any_of(styles, [](const EvaluatedStyleProgram& style) {
    return std::ranges::any_of(style.effects, [](const EvaluatedEffect& effect) {
      return effect.enabled && effect.type != EffectType::unknown;
    });
  });
  ++update.appearance_resolutions;
  if (appearance_warning) set_first(nonfatal_warning, std::move(*appearance_warning));
  if (!restored_last_valid) {
    // Boolean entries override each kind independently; absent kinds inherit
    // the first operand, painted on the result rather than old operand paths.
    std::erase_if(layers, [&](const EvaluatedAppearanceLayer& layer) {
      const auto* appearance = document.appearance.appearance_of(boolean.id);
      if (appearance && std::ranges::any_of(appearance->base_entries,
          [&](const auto& entry) { return entry.enabled && entry.kind == layer.kind; }))
        return true;
      return std::ranges::any_of(program, [&](const auto& entry) {
        return entry.kind == layer.kind;
      });
    });
    for (auto& layer : layers) {
      if (const auto result_to_layer = inverse(layer.replay_transform)) {
        layer.path = transform_canonical_path(output, *result_to_layer);
        layer.geometry_fingerprint = fingerprint;
        layer.clip_to_result = layer.kind == AppearanceEntryKind::fill;
        layer.material_mesh.reset();
      }
    }
  }
  if (!restored_last_valid && !has_effects) {
    for (const auto& entry : program) {
      layers.push_back({boolean.id, output, entry.color, AffineTransform{},
                        path_fingerprint(*output).low,
                        entry.kind, entry.stroke_width, entry.stroke_cap, entry.opacity,
                        false, entry.material, output->bounds, boolean_matrix});
      layers.back().blend_mode = entry.blend_mode;
      layers.back().stroke_alignment = entry.stroke_alignment;
      layers.back().stroke_join = entry.stroke_join;
      layers.back().miter_limit = entry.miter_limit;
      layers.back().dash_pattern = entry.dash_pattern;
      layers.back().dash_offset = entry.dash_offset;
    }
  }
  DrawItem item{owner, output, {},
                decompose(boolean_matrix).value_or(TransformIntent{}),
                base_paint(document, boolean.id).fill.color, artboard.id};
  if (owner != boolean.id) item.source = boolean.id;
  item.world_matrix = boolean_matrix;
  item.local_bounds = output->bounds;
  item.transformed_bounds = transformed_bounds(item.local_bounds, boolean_matrix);
  item.appearance_resolved = layers.empty() || has_effects;
  item.appearance_layers = std::move(layers);
  if (has_effects) {
    item.appearance_program = program;
    item.style_program = styles;
  }
  update_appearance_visual_bounds(item);
  item.stale = stale;
  if (!stale) boolean_last_valid_[fallback_key] = {
      output, item.appearance_layers, fingerprint};
  while (boolean_last_valid_.size() > 4096)
    boolean_last_valid_.erase(boolean_last_valid_.begin());
  ++update.scene_items_rebuilt;
  return {std::move(item)};
}

bool RectangleEvaluator::accept_boolean_publication(
    std::uint64_t document_generation, const Uuid& owner,
    std::uint64_t fingerprint) noexcept {
  const auto active = active_boolean_fingerprints_.find(owner);
  const bool current = document_generation == document_revision_ &&
      active != active_boolean_fingerprints_.end() && active->second == fingerprint;
  if (!current) ++totals_.stale_boolean_publications_rejected;
  return current;
}

}  // namespace vecto::core
