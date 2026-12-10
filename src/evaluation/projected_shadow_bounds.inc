namespace {
// Bounds of an owner-space stage walk: `rect` is the stage surface, and the visible
// content lies within `map` applied to `content`. Transparent-edge Transform FX map the
// content exactly and local FX pad it in its own space, so chained or repeated rotations
// box it once instead of boxing the previous stage's box, which grows by |cos|+|sin| per
// stage (64 repeated 4 degree turns pushed the surface past its size limit and rendered
// it a few texels wide).
struct StageBounds {
  Rect rect, content;
  AffineTransform map{};
  StageBounds() = default;
  StageBounds(Rect value) noexcept : rect(value), content(value) {}
};
StageBounds united(const StageBounds& left, const StageBounds& right) noexcept {
  StageBounds result = united(left.rect, right.rect);
  // Branches of the same mapped content (a group fed by its parent input) stay mapped.
  if (left.map == right.map) {
    result.content = united(left.content, right.content); result.map = left.map;
  }
  return result;
}

// The stage rectangle limited to the mapped content: earlier stages' surface margins are
// not passed on, so they do not accumulate across repeated passes.
StageBounds tightened(StageBounds bounds) noexcept {
  const auto content = transformed_bounds(bounds.content, bounds.map);
  const double x0 = std::max(bounds.rect.x, content.x), y0 = std::max(bounds.rect.y, content.y);
  const double x1 = std::min(bounds.rect.x + bounds.rect.width, content.x + content.width);
  const double y1 = std::min(bounds.rect.y + bounds.rect.height, content.y + content.height);
  if (x1 > x0 && y1 > y0) bounds.rect = {x0, y0, x1 - x0, y1 - y0};
  return bounds;
}

// Alpha of the Levels/Curves Alpha transfer at zero coverage (channel 4).
double alpha_transfer_at_zero(const EvaluatedEffect& effect) noexcept {
  if (effect.type == EffectType::levels) {
    const auto& alpha = effect.levels.channels[4];
    const double normalized = std::clamp(-alpha.input_black / std::max(1.0e-9, alpha.input_white - alpha.input_black), 0.0, 1.0);
    return alpha.output_black + std::pow(normalized, 1.0 / alpha.gamma) * (alpha.output_white - alpha.output_black);
  }
  const auto& alpha = effect.curves.channels[4];
  return alpha.size() < 2 ? 0.0 : alpha.front().value;
}

// How far a stage can carry coverage beyond its input's coverage. Remapping, generating
// and source-reading FX may cover any part of their rectangle (reset to it); spreading FX
// reach their bounds padding (Pixelate: one cell); the rest only change pixels that
// already have coverage. Bounds padding alone is surface margin, not coverage: scaled up
// by later repeated passes it would grow the content without bound.
enum class CoverageReach { anywhere, padding, none };
CoverageReach coverage_reach(const EvaluatedEffect& effect) noexcept {
  switch (effect.type) {
    case EffectType::projected_shadow: case EffectType::streaks: case EffectType::light_rays:
    case EffectType::spectral_refraction: case EffectType::echo: case EffectType::motion_blur:
    case EffectType::transition: case EffectType::slice: case EffectType::kaleidoscope:
    case EffectType::coordinate_space: case EffectType::recursive_repeat: case EffectType::corner_pin:
    case EffectType::lens_distortion: case EffectType::swirl: case EffectType::surface_map: case EffectType::st_map:
    case EffectType::slope_blur:
    case EffectType::fragment_shift: case EffectType::databend: case EffectType::pixel_sort:
    case EffectType::contour_lines: case EffectType::temporal_shift: case EffectType::datamosh:
    case EffectType::organic_flow: case EffectType::ink_bleed: case EffectType::sdf_blend:
    case EffectType::light_wrap: case EffectType::tone: case EffectType::speed_lines: case EffectType::lens_flare: case EffectType::rain_drops:
    case EffectType::seamless_blend: case EffectType::refine_matte: case EffectType::mask:
    case EffectType::fx_reference: case EffectType::group: case EffectType::step: case EffectType::unknown:
    case EffectType::fx_graph: case EffectType::merge:
    // Combine Channels is opaque while its Alpha input is unconnected.
    case EffectType::combine_channels:
    // Channel Shuffle can source Alpha from a color or constant channel.
    case EffectType::channel_shuffle: return CoverageReach::anywhere;
    case EffectType::gaussian_blur: case EffectType::lens_blur: case EffectType::directional_blur:
    case EffectType::focus_blur:
    case EffectType::path_blur: case EffectType::radial_blur: case EffectType::drop_shadow:
    case EffectType::outer_glow: case EffectType::exponential_glow: case EffectType::bloom:
    case EffectType::halation: case EffectType::erode_dilate: case EffectType::neighborhood_filter:
    case EffectType::chromatic_aberration: case EffectType::noise_deform: case EffectType::kuwahara:
    case EffectType::bevel_emboss: case EffectType::edge_smoothing: case EffectType::pixelate:
    case EffectType::reaction_diffusion: case EffectType::lenia:
    // Outside/centered strokes, the Distance ramp and edge ink paint past the silhouette.
    case EffectType::stroke: case EffectType::distance: case EffectType::ink_lines:
      return CoverageReach::padding;
    // The Alpha transfer of Levels and Curves can raise zero coverage everywhere.
    case EffectType::levels: case EffectType::curves:
      return alpha_transfer_at_zero(effect) <= 0.0 ? CoverageReach::none : CoverageReach::anywhere;
    // Sharpening clamps its negative lobe; color, grain, dither and inner FX keep zero coverage.
    default: return CoverageReach::none;
  }
}

// The smallest stretch of the map's linear part: content-space padding covering `distance`.
double smallest_stretch(const AffineTransform& m) noexcept {
  const double sum = m.a*m.a + m.b*m.b + m.c*m.c + m.d*m.d, det = m.a*m.d - m.b*m.c;
  return std::sqrt(std::max(0.0, (sum - std::sqrt(std::max(0.0, sum*sum - 4*det*det))) * .5));
}

template<class Effects>
StageBounds stage_bounds(const StageBounds& input, const EvaluatedEffect& stage, const Effects& effects,
                         AffineTransform matrix) noexcept {
  StageBounds output = effect_visual_bounds(input.rect, stage, matrix);
  // A graph source's content is what it draws (procedural-materials.md 4.4).
  if (!(matrix == AffineTransform{}) || object_graph_source_effect(stage.type)) return output;
  const auto keep = [&] { output.content = input.content; output.map = input.map; return output; };
  if (!stage.enabled || !has_effect_opacity(stage)) return keep();
  if (stage.type != EffectType::transform) {
    const auto reach = coverage_reach(stage);
    if (reach == CoverageReach::anywhere) return output;
    if (reach == CoverageReach::none) return keep();
    const auto& r = output.rect; const auto& i = input.rect;
    // Pixelate averages whole cells, spreading coverage up to a cell beyond its input.
    const double cell = stage.type == EffectType::pixelate ? stage.pixelate_size : 0.0;
    const double grow = std::max({cell, i.x - r.x, i.y - r.y, r.x + r.width - i.x - i.width, r.y + r.height - i.y - i.height});
    if (grow <= 0) return keep();
    const double stretch = smallest_stretch(input.map);
    if (stretch < 1.0e-6) return output;
    const double pad = grow / stretch;
    output.content = {input.content.x - pad, input.content.y - pad, input.content.width + 2*pad, input.content.height + 2*pad};
    output.map = input.map;
    return output;
  }
  const auto& t = stage.transform;
  const auto fields = position_fields(stage);
  if (t.wrap || t.edge != RasterTransformEdge::transparent || !fields) return output;
  const auto* range = &fields->range;
  const auto frame = stage.transform_source_bounds.empty() ? input.rect : stage.transform_source_bounds;
  auto map = compose(positioned_transform(*fields, frame), input.map);
  output.rect = united(input.rect, widened(transformed_bounds(input.content, map), *range));
  // A per-pixel position spread pads the content in its own space, centered in the range.
  const double spread = .5 * std::max(range->width, range->height);
  auto content = input.content;
  if (spread > 0) {
    const double stretch = smallest_stretch(map);
    if (stretch < 1.0e-6) return output;
    map = compose(AffineTransform{1, 0, 0, 1, .5 * range->width, .5 * range->height}, map);
    content = {content.x - spread / stretch, content.y - spread / stretch,
               content.width + 2 * spread / stretch, content.height + 2 * spread / stretch};
  }
  // Stage opacity, blending and masks show the input beside the moved content.
  const bool masked = std::ranges::any_of(effects, [&](const auto& mask) {
    return mask.type == EffectType::mask && mask.enabled && mask_targets(mask.mask.target, MaskTarget::effect) &&
        (!mask.mask_target || *mask.mask_target == stage.effect);
  });
  const bool mixed = std::ranges::any_of(stage.parameter_maps, [](const auto& m) { return m.property == "opacity"; });
  if (stage.opacity >= 1 && stage.blend_mode == EffectBlendMode::normal && !masked && !mixed) {
    output.content = content; output.map = map;
  }
  return output;
}

template<class Effects>
Rect traverse_effect_bounds(Rect input, Effects& effects, AffineTransform matrix, Rect reference = {}) noexcept {
  const auto original = input;
  if (reference.empty()) reference = original;
  // The mutable traversal runs in owner space, before world-space bounds, and binds
  // each stage's domains (per pass inside repeating groups, fx_pass_view.hpp).
  constexpr bool binds = !std::is_const_v<std::remove_reference_t<decltype(*std::ranges::begin(effects))>>;
  EvaluatedEffect scratch;
  const auto scope = [&](auto&& self, std::optional<Uuid> parent, StageBounds parent_input, FxPass pass) -> StageBounds {
    auto accumulated = parent_input;
    for (auto* pointer : fx_scope_children(effects, parent, pass)) {
      auto& effect = *pointer;
      if (effect.type == EffectType::fx_graph) {
        // Each node expands its primary input; Merge takes the union; the graph reports Output.
        if (!effect.enabled || !effect.fx_graph || (!effect.branch_uncomposited && effect.group_opacity <= 0.0)) continue;
        const auto branch = effect.group_input == EffectGroupInput::parent_input ? parent_input :
            effect.group_input == EffectGroupInput::object_original ? StageBounds{original} : accumulated;
        const auto result = walk_fx_graph(*effect.fx_graph, branch, StageBounds{original}, StageBounds{},
            [&](const FxGraphStep& step, const StageBounds& input) {
              auto* found = fx_graph_step_effect(effects, step);
              if (!found) return input;
              auto& member = *found;
              const auto stage_input = matrix == AffineTransform{} ? tightened(input) : input;
              // A step inside a Repeat zone binds and reads its own pass (fx_pass_view.hpp).
              if (step.path) {
                if constexpr (binds) if (!pass.path && reads_stage_domains(member.type)) {
                  auto& slot = pass_slot(member, step.path);
                  slot.source = stage_input.rect;
                  slot.reference = reference;
                }
                auto output = stage_bounds(stage_input, pass_view(member, step.path, scratch), effects, matrix);
                if constexpr (binds) if (!pass.path && reads_stage_domains(member.type))
                  pass_slot(member, step.path).output = output.rect;
                return step.masked() ? united(output, stage_input) : output;
              }
              if constexpr (binds) if (!pass.path) bind_stage_input_domain(member, stage_input.rect, reference);
              auto output = stage_bounds(stage_input, member, effects, matrix);
              if constexpr (binds) if (!pass.path) bind_stage_output_domain(member, output.rect);
              // A masked node shows its input where the mask hides it.
              return step.masked() ? united(output, stage_input) : output;
            },
            [&](const FxGraphStep& step, const StageBounds& back, const StageBounds& front) {
              auto* found = fx_graph_step_effect(effects, step);
              if (!found || !merge_moves_front(found->transform)) return united(back, front);
              // Front moves like a Transform FX stage on Front's bounds.
              auto& merge = *found;
              if constexpr (binds) if (!pass.path) merge.transform_source_bounds = front.rect;
              const StageBounds moved{merge_front_bounds(front.rect, merge, matrix)};
              const auto output = united(back, moved);
              if constexpr (binds) if (!pass.path) merge.transform_output_bounds = output.rect;
              return output;
            },
            [&](const FxGraphStep& step) { return fx_graph_switch_port(effects, step); });
        accumulated = united(accumulated, effect.fx_graph->output_masked ? united(result, branch) : result);
        continue;
      }
      if (effect.type != EffectType::group) {
        if (matrix == AffineTransform{}) accumulated = tightened(accumulated);
        if constexpr (binds) {
          if (!pass.path) bind_stage_input_domain(effect, accumulated.rect, reference);
          else if (reads_stage_domains(effect.type)) {
            auto& slot = pass_slot(effect, pass.path); slot.source = accumulated.rect; slot.reference = reference;
          }
        }
        const auto& stage = pass.path && reads_stage_domains(effect.type) ? pass_view(effect, pass.path, scratch) : effect;
        accumulated = stage_bounds(accumulated, stage, effects, matrix);
        if constexpr (binds) {
          if (!pass.path) bind_stage_output_domain(effect, accumulated.rect);
          else if (reads_stage_domains(effect.type)) pass_slot(effect, pass.path).output = accumulated.rect;
        }
        continue;
      }
      if (!effect.enabled || (!effect.branch_uncomposited && effect.group_opacity <= 0.0)) continue;
      const auto branch = effect.group_input == EffectGroupInput::parent_input ? parent_input :
          effect.group_input == EffectGroupInput::object_original ? StageBounds{original} : accumulated;
      const auto passes = fx_repeat_passes(effect);
      const auto result = passes <= 1 ? self(self, effect.effect, branch, pass) :
          fx_repeat_bounds(effect.repeat, passes, branch, [&](std::uint32_t index, StageBounds pass_input) {
            return self(self, effect.effect, pass_input, enter_fx_pass(pass, index, passes));
          });
      accumulated = united(accumulated, result);
    }
    return accumulated;
  };
  return scope(scope, std::nullopt, original, FxPass{}).rect;
}

void bind_projected_shadow_sources(DrawItem& item) {
  if (!std::ranges::any_of(item.style_program.view(), [](const auto& style) {
        return std::ranges::any_of(style.effects, [](const auto& fx) {
          if (fx.type == EffectType::fx_reference || fx.type == EffectType::swirl || fx.type == EffectType::invert_colors) return true;
          return fx.type == EffectType::projected_shadow || fx.type == EffectType::light_rays || fx.type == EffectType::streaks || fx.type == EffectType::channel_shuffle || fx.type == EffectType::transform || fx.type == EffectType::corner_pin || fx.type == EffectType::lens_distortion || fx.type == EffectType::fragment_shift || fx.type == EffectType::pixel_sort || fx.type == EffectType::databend;
        });
      })) return;
  const auto source = item.path ? item.path->bounds : item.local_bounds;
  auto painted = source;
  const auto add_stroke = [&](const EvaluatedAppearanceEntry& entry) {
    const double r = stroke_outward_extent(entry);
    painted = united(painted, Rect{source.x-r, source.y-r, source.width+2*r, source.height+2*r});
  };
  for (const auto& layer : item.appearance_layers.view()) {
    if (!layer.path) continue;
    const auto b = layer.path->bounds;
    const double r = layer.kind == AppearanceEntryKind::stroke ? stroke_outward_extent(layer) : 0;
    painted = united(painted, transformed_bounds(
        Rect{b.x-r, b.y-r, b.width+2*r, b.height+2*r}, layer.replay_transform));
  }
  for (const auto& entry : item.appearance_program.view())
    if (!entry.tag && entry.kind == AppearanceEntryKind::stroke) add_stroke(entry);
  for (auto& style : item.style_program) {
    for (const auto& entry : style.entries.view())
      if (entry.kind == AppearanceEntryKind::stroke) add_stroke(entry);
    painted = traverse_effect_bounds(painted, style.effects, {}, source);
  }
}
}  // namespace
