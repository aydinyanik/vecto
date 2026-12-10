// Shared temporal scheduling; Motion Blur retains transforms, never old geometry.
bool temporal_effect(EffectType type, bool gain_reference = false) {
  return type == EffectType::edge_smoothing || type == EffectType::nan_cleanup || type == EffectType::color_simplify || type == EffectType::ink_lines || (type == EffectType::auto_gain && gain_reference) || type == EffectType::echo || type == EffectType::motion_blur || type == EffectType::temporal_shift || type == EffectType::datamosh || type == EffectType::organic_flow || type == EffectType::ink_bleed || is_grid_simulation(type) || type == EffectType::video_denoise || type == EffectType::deflicker;
}

Rect motion_blur_input_bounds(const EchoRequest& request) {
  const auto& effect = *request.effect;
  Rect input = request.owner->local_bounds;
  if (!request.filter_scope) {
    auto copy = *request.owner;
    bool found{};
    for (std::size_t i = 0; i < copy.style_program.size(); ++i) {
      auto& effects = copy.style_program[i].effects;
      const auto at = std::ranges::find_if(effects, [&](const auto& fx) {
        return fx.effect == effect.effect && fx.tag == effect.tag;
      });
      if (at == effects.end()) continue;
      cut_fx_graph_at_input(effects, at, effect);
      copy.style_program.resize(i + 1);
      found = true;
      break;
    }
    const auto inv = inverse(copy.world_matrix);
    if (!found || !inv) return {};
    update_appearance_visual_bounds(copy);
    input = transformed_bounds(copy.visual_bounds, *inv);
  } else {
    bool done{};
    for (const auto& style : request.owner->style_program) {
      for (const auto& fx : style.effects) {
        if (fx.effect == effect.effect && fx.tag == effect.tag) { done = true; break; }
        if (effect.fx_graph_input && effect.group == fx.effect) {
          // An FX Graph member's input: the part of the graph that feeds it.
          input = fx_graph_input_bounds(input, *effect.fx_graph_input, style.effects);
          done = true;
          break;
        }
        input = effect_visual_bounds(input, fx, {});
      }
      if (done) break;
    }
  }
  return input;
}

void append_motion_blur_sample(const EchoRequest& request,
                              const AffineTransform& relative) {
  // Bounds are resolved in stack order after all temporal requests complete.
  auto& samples = request.age < 0 ? request.effect->motion_blur_layers[static_cast<std::size_t>(-request.age - 1)] : request.effect->echo_samples;
  samples.push_back({{}, relative, {}, 1.0, 0.0});
}

void update_motion_blur_bounds(DrawItem& item, bool layer) {
  // Static particle paint remains shared across the complete population. Only
  // detach a batch when this pass actually has motion-blur samples to update.
  if (item.particle_instance && std::ranges::none_of(item.style_program.view(), [](const auto& style) {
        return std::ranges::any_of(style.effects, [](const auto& fx) {
          return fx.type==EffectType::motion_blur && !fx.echo_samples.empty();
        });
      })) return;
  for (auto& style : item.style_program)
    for (auto& fx : style.effects) {
      if (fx.type != EffectType::motion_blur || fx.echo_samples.empty()) continue;
      // Object + deformation placed and bounded its taps from the captured pictures.
      if (fx.motion_blur_mode == MotionBlurMode::deformation) continue;
      const auto identity = [](const auto& sample) {
        const auto& m = sample.to_owner;
        return std::abs(m.a - 1) < 1e-10 && std::abs(m.d - 1) < 1e-10 &&
            std::abs(m.b) < 1e-10 && std::abs(m.c) < 1e-10 &&
            std::abs(m.tx) < 1e-10 && std::abs(m.ty) < 1e-10;
      };
      const bool stationary = std::ranges::all_of(fx.echo_samples, identity) &&
          std::ranges::all_of(fx.motion_blur_layers, [&](const auto& layer) {
            return std::ranges::all_of(layer, identity);
          });
      // With no affine motion this is an exact pass-through, including odd
      // dimensions/subpixel edges; do not introduce an unnecessary raster phase.
      if (stationary) { fx.echo_samples.clear(); fx.motion_blur_layers = {}; continue; }
      const auto input = motion_blur_input_bounds({&item, &fx, 0, 0,
          layer ? std::optional<std::size_t>{0} : std::nullopt});
      for (auto& sample : fx.echo_samples)
        sample.owner_bounds = transformed_bounds(input, sample.to_owner);
      for (auto& blur_layer : fx.motion_blur_layers)
        for (auto& sample : blur_layer)
          sample.owner_bounds = transformed_bounds(input, sample.to_owner);
    }
}
