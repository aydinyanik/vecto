#include "coordinate_space_evaluation.hpp"
#include "coordinate_space_mesh.hpp"
#include "effector_field_evaluator.hpp"
#include "curve_reference.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/effect_fields.hpp"
#include "vecto/core/fx_pass_view.hpp"
#include "vecto/core/rect_geometry.hpp"
#include <algorithm>
#include <cmath>
#include <utility>

namespace vecto::core {
namespace {
Rect include_entry(Rect painted, Rect source, const EvaluatedAppearanceEntry& entry) {
  if (entry.kind != AppearanceEntryKind::stroke) return painted;
  const double extent = stroke_outward_extent(entry);
  const Rect bounds = entry.perspective_stroke ? entry.perspective_stroke->output_bounds :
      entry.brush_coverage ? entry.brush_coverage->bounds :
      Rect{source.x-extent,source.y-extent,source.width+2*extent,source.height+2*extent};
  return united(painted,bounds);
}
} // namespace
void bind_coordinate_space_effects(const EvalContext& eval, const Document& document,
    std::vector<EvaluatedStyleProgram>& styles, Rect input, AffineTransform owner_inverse,
    EvaluationQuality quality, const DrawItem* image_owner) {
  if (!std::ranges::any_of(styles, [](const auto& style) {
    return std::ranges::any_of(style.effects, [](const auto& e) {return e.type == EffectType::coordinate_space;});
  })) return;
  Rect painted = input;
  if (image_owner) {
    if (image_owner->role == DrawRole::stroke && image_owner->stroke)
      painted = united(painted,padded(input,image_owner->stroke->width*.5));
    for (const auto& layer : image_owner->appearance_layers.view()) {
      if (!layer.path || layer.path->elements.empty()) continue;
      auto bounds = layer.path->bounds;
      if (layer.kind == AppearanceEntryKind::stroke) bounds = padded(bounds,stroke_outward_extent(layer));
      painted = united(painted,transformed_bounds(bounds,layer.replay_transform));
    }
    for (const auto& entry : image_owner->appearance_program.view())
      if (!entry.tag) painted = include_entry(painted,input,entry);
  }
  for (auto& style : styles) {
    for (const auto& entry : style.entries) painted = include_entry(painted,input,entry);
    const Rect original = painted;
    const auto bind = [&](EvaluatedEffect& effect, Rect frame) {
      if (effect.type != EffectType::coordinate_space) return;
      effect.coordinate_mesh = {}; effect.warning.reset();
      if (!effect.enabled || !has_effect_opacity(effect)) return;
      if (effect.coordinate_space.artwork == CoordinateArtwork::pieces &&
          effect.coordinate_space.pattern == CoordinatePattern::original_pixels && frame != input) {
        effect.warning = "Original Pixels needs the unexpanded raster input; place Coordinate Space before expanding effects";
        return;
      }
      std::vector<CoordinateGuideSegment> guide;
      CoordinateMapContext context{frame, {}, 0};
      if (effect.coordinate_space.space == CoordinateSpace::path && effect.coordinate_space_source) {
        const auto id = *effect.coordinate_space_source;
        const auto source = evaluated_curve_reference(eval, document, id, owner_inverse, quality);
        if (source) {
          for (const auto& segment : flatten_path_blur_source(*source, {}, quality)) {
            const double length = std::hypot(segment.to.x-segment.from.x, segment.to.y-segment.from.y);
            if (length > 1e-9) {
              guide.push_back({segment.from, segment.to, context.guide_length, length}); context.guide_length += length;
            }
          }
          context.guide = guide;
        }
      }
      CoordinatePixelGrid pixels;
      if (image_owner && image_owner->image_pixels) {
        const auto& image = *image_owner->image_pixels;
        pixels.columns = image.source_width ? image.source_width : image.width;
        pixels.rows = image.source_height ? image.source_height : image.height;
        if (image.orientation >= 5 && image.orientation <= 8 && image.source_width && image.source_height)
          std::swap(pixels.columns, pixels.rows);
        pixels.bounds = input;
      }
      FieldStackSampler sampler;
      if (const auto* entries = document.effects.effect_entries(style.definition))
        for (const auto& intent : *entries) if (intent.id == effect.effect && !intent.fields.empty())
          sampler = prepare_field_stack_sampler(eval, document, owner_inverse, intent.fields);
      std::vector<const CoordinateProperty*> targets;
      if (sampler) for (const auto& property : coordinate_properties()) {
        if (!property.spatial || !coordinate_property_visible(property, effect.coordinate_space)) continue;
        sampler.bind_vector_component(property.id, property.read(effect.coordinate_space));
        targets.push_back(&property);
      }
      CoordinateSettingsSampler sampled;
      if (sampler) sampled = [&](Point original, std::uint32_t id, std::uint32_t index, std::uint32_t count) {
        auto settings = effect.coordinate_space;
        for (const auto* p : targets) {
          // The unmodified point/centroid and stable original member population
          // are the entire sampling domain. Never feed mapped positions back.
          const auto result = sampler.evaluate(p->read(settings), original, id, {}, {index, count}, p->id);
          p->write(settings, std::clamp(p->neutral + (result.value-p->neutral)*result.mask_weight(), p->minimum, p->maximum));
        }
        return settings;
      };
      effect.coordinate_mesh = make_coordinate_mesh(effect.coordinate_space, context, quality, pixels, sampled, effect.warning);
    };
    EvaluatedEffect scratch;
    const auto scope = [&](auto&& self, std::optional<Uuid> parent, Rect parent_input, FxPass pass) -> Rect {
      auto accumulated = parent_input;
      for (auto* pointer : fx_scope_children(style.effects, parent, pass)) {
        auto& effect = *pointer;
        if (effect.type == EffectType::fx_graph) {
          if (!effect.enabled || !effect.fx_graph || effect.group_opacity <= 0) continue;
          const auto branch = effect.group_input == EffectGroupInput::parent_input ? parent_input :
              effect.group_input == EffectGroupInput::object_original ? original : accumulated;
          accumulated = united(accumulated, walk_fx_graph(*effect.fx_graph, branch, original, Rect{},
              [&](const FxGraphStep& step, const Rect& input) {
                auto* member = fx_graph_step_effect(style.effects, step);
                if (!member) return input;
                if (step.path && !pass.path && member->type == EffectType::coordinate_space) {
                  // Each pass of a Repeat zone maps its own incoming frame (fx_pass_view.hpp).
                  auto mesh = std::move(member->coordinate_mesh);
                  bind(*member, input);
                  pass_slot(*member, step.path).coordinate_mesh = std::exchange(member->coordinate_mesh, std::move(mesh));
                } else if (!step.path && !pass.path) {
                  bind(*member, input);
                }
                const auto output = effect_visual_bounds(input, step.path ? pass_view(*member, step.path, scratch) : *member, {});
                // A masked node shows its input where the mask hides it.
                return step.masked() ? united(output, input) : output;
              },
              [&](const FxGraphStep& step, const Rect& back, const Rect& front) {
                const auto* merge = fx_graph_step_effect(std::as_const(style.effects), step);
                if (!merge || !merge_moves_front(merge->transform)) return united(back, front);
                return united(back, merge_front_bounds(front, *merge, {}));
              },
              [&](const FxGraphStep& step) { return fx_graph_switch_port(style.effects, step); }));
          if (effect.fx_graph->output_masked) accumulated = united(accumulated, branch);
          continue;
        }
        if (effect.type != EffectType::group) {
          if (effect.type == EffectType::coordinate_space && pass.path) {
            // Each pass maps its own incoming frame (fx_pass_view.hpp).
            auto mesh = std::move(effect.coordinate_mesh);
            bind(effect, accumulated);
            pass_slot(effect, pass.path).coordinate_mesh = std::exchange(effect.coordinate_mesh, std::move(mesh));
          } else if (!pass.path) bind(effect, accumulated);
          accumulated = effect_visual_bounds(accumulated, pass.path ? pass_view(effect, pass.path, scratch) : effect, {});
          continue;
        }
        if (!effect.enabled || effect.group_opacity <= 0) continue;
        const auto branch = effect.group_input == EffectGroupInput::parent_input ? parent_input :
            effect.group_input == EffectGroupInput::object_original ? original : accumulated;
        const auto passes = fx_repeat_passes(effect);
        accumulated = united(accumulated, passes <= 1 ? self(self, effect.effect, branch, pass) :
            fx_repeat_bounds(effect.repeat, passes, branch, [&](std::uint32_t index, Rect input) {
              return self(self, effect.effect, input, enter_fx_pass(pass, index, passes));
            }));
      }
      return accumulated;
    };
    painted = scope(scope, std::nullopt, original, FxPass{});
  }
}
} // namespace vecto::core
