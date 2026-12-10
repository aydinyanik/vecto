// Included inside color_exposure_editor.inc's private namespace. Whole-color
// replacement and exposure share the same channel routing as numeric edits.
std::optional<ActionResult> stage_color_component_edit(Document& candidate,
    const AnimationPropertyAddress& address, Color current, Color next,
    std::optional<std::pair<ColorAnimationComponent, double>> requested,
    bool auto_key, double frame, AnimationInterpolation interpolation, const Document& component_source,
    std::optional<double> powerless_hue) {
  bool has_components = requested.has_value();
  for (const auto channel : kColorAnimationComponents)
    has_components |= candidate.find_base_animation_track(address.owner,
        color_component_animation_property(address.property, channel)) != nullptr;
  if (!has_components) return {};
  const auto base = application::color_edit_value(component_source, address);
  if (!base) return failure("Color component source is missing");
  const auto* compound = candidate.find_base_animation_track(address.owner, address.property);
  const bool compound_keyed = compound ? compound->enabled : auto_key && !requested;
  Color compound_color = *base;
  if (const auto* source_track = component_source.find_base_animation_track(address.owner, address.property);
      source_track && source_track->enabled)
    if (const auto value = sample_track(*source_track, frame)) compound_color = std::get<Color>(*value);
  auto base_channels = animation_oklch(*base), compound_channels = animation_oklch(compound_color);
  auto current_channels = animation_oklch(current), next_channels = animation_oklch(next);
  bool base_changed{}, base_rgb{}, compound_changed{}, compound_rgb{};
  for (const auto channel : kColorAnimationComponents) {
    if (requested && channel != requested->first) continue;
    const auto property = color_component_animation_property(address.property, channel);
    const auto* track = candidate.find_base_animation_track(address.owner, property);
    const bool scalar_keyed = track ? track->enabled : requested && auto_key;
    double previous = color_component(current_channels, channel);
    if (track && track->enabled)
      if (const auto value = sample_track(*track, frame)) previous = std::get<double>(*value);
    double value = requested ? requested->second : color_component(next_channels, channel);
    if (!requested && channel == ColorAnimationComponent::hue)
      value = previous + color_hue_delta(previous, value, ColorHueRoute::shortest);
    if (std::abs(value - previous) <= 1e-7 * std::max({1.0, std::abs(value), std::abs(previous)})) continue;
    if (requested && channel == ColorAnimationComponent::chroma && value > 1e-6 && powerless_hue) {
      const auto hue_property = color_component_animation_property(address.property, ColorAnimationComponent::hue);
      const auto* hue_track = candidate.find_base_animation_track(address.owner, hue_property);
      const bool explicit_hue = hue_track && hue_track->enabled && sample_track(*hue_track, frame).has_value();
      auto& destination = scalar_keyed ? (compound && compound->enabled ? compound_channels : base_channels)
          : (compound_keyed && !track ? compound_channels : base_channels);
      if (!explicit_hue && destination.chroma < 1e-6) {
        if (!valid_color_component_value(ColorAnimationComponent::hue, *powerless_hue))
          return failure("Invalid powerless color hue");
        if (scalar_keyed) {
          if (hue_track && !hue_track->enabled)
            return failure("Keyed chroma needs its neutral hue, but the hue track is disabled");
          // Neutral RGB cannot carry a hue into later sampled chroma; the
          // existing scalar hue channel preserves it without tinting the base.
          if (!candidate.upsert_animation_key(address.owner, hue_property, frame, *powerless_hue, interpolation,
                  std::nullopt, false))
            return failure("Powerless color hue key rejected atomically");
        } else destination.hue = *powerless_hue;
      }
    }
    if (scalar_keyed) {
      if (!candidate.upsert_animation_key(address.owner, property, frame, value, interpolation, std::nullopt, false))
        return failure("Color component key rejected atomically");
    } else if (compound_keyed && !track) {
      color_component(compound_channels, channel) = value;
      compound_changed = true; compound_rgb |= channel != ColorAnimationComponent::alpha;
    } else {
      color_component(base_channels, channel) = value;
      base_changed = true; base_rgb |= channel != ColorAnimationComponent::alpha;
    }
  }
  const auto assembled = [](Color original, OklchColor channels, bool rgb) {
    auto result = rgb ? color_in_space(animation_rgb(channels), original.space) : original;
    result.alpha = channels.alpha;
    return result;
  };
  if (base_changed) {
    const auto color = assembled(*base, base_channels, base_rgb);
    if (!valid_color(color) || (!set_exposure_base(candidate, address, color, false) && color != *base))
      return failure("Color component base edit rejected atomically");
  }
  if (compound_changed && !candidate.upsert_animation_key(address.owner, address.property, frame,
      assembled(compound_color, compound_channels, compound_rgb), interpolation, std::nullopt, false))
    return failure("Compound color key rejected atomically");
  // A 3D color's channels are staged together and checked once, so a valid final
  // color is not refused for an intermediate channel combination (CORE-035).
  if (!rendering_colors_fit(candidate, address.owner, address.property))
    return failure("Color edit leaves the 3D rendering space; nothing was changed");
  return success();
}
