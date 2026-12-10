void apply_channels(State& state, const EffectorIntent& effector, const EffectorChannels& channels,
                    Point anchor, std::uint32_t index, double amount, double random_phase,
                    const NoiseEffectorSampling* noise, Point sample_point,
                    const AffineTransform* effector_frame,
                    const AffineTransform* effector_inverse,
                    const SoundChannelInfluences* sound, const DistributionLayout* layout) noexcept {
  const bool random = effector.kind == EffectorKind::random;
  const auto factor = [&](std::uint32_t channel) { return amount * (random ?
      phased_random(effector.random_seed, index, channel, random_phase, effector.random_loop_phase) :
      noise ? noise->sample(channel, sample_point) : sound ? (*sound)[channel] : 1.0); };
  const Point position = effector.position_enabled
      ? Point{channels.position.x * factor(0), channels.position.y * factor(1)} : Point{};
  const double rotation = effector.rotation_enabled ? channels.rotation * factor(2) : 0.0;
  Point scale{1.0, 1.0};
  if (effector.scale_enabled) {
    scale.x = std::max(0.000001, 1.0 + channels.scale.x * factor(3));
    scale.y = std::max(0.000001, 1.0 + channels.scale.y * factor(effector.uniform_scale ? 3 : 4));
  }
  if (effector.transform_space == GeneratedMemberTransformSpace::distribution && layout) {
    double orientation{};
    const auto moved = layout->shift(sample_point, position, effector.wrap_along, effector.wrap_across, &orientation);
    if (layout->kind == DistributionLayout::Kind::path && !layout->follow_tangent) orientation = 0;
    TransformIntent alignment; alignment.rotation = orientation;
    state.matrix = compose(affine_from(alignment), state.matrix);
    const auto rotated_anchor = transform_point(state.matrix, anchor);
    state.matrix.tx += moved.x - rotated_anchor.x;
    state.matrix.ty += moved.y - rotated_anchor.y;
    transform_about(state, anchor, rotation, scale);
  } else if (effector_frame && effector_inverse) {
    TransformIntent delta;
    delta.position = position; delta.rotation = rotation; delta.scale = scale;
    state.matrix = compose(*effector_frame, compose(affine_from(delta), compose(*effector_inverse, state.matrix)));
  } else {
    state.matrix.tx += position.x; state.matrix.ty += position.y;
    transform_about(state, anchor, rotation, scale);
  }
  // Depth outputs (channels 14-17) only matter inside a 3D Layer.
  if (effector.position_enabled && channels.position_z != 0.0)
    state.depth.position_z += channels.position_z * factor(14);
  if (effector.rotation_enabled && channels.rotation_x != 0.0)
    state.depth.rotation_x += channels.rotation_x * factor(15);
  if (effector.rotation_enabled && channels.rotation_y != 0.0)
    state.depth.rotation_y += channels.rotation_y * factor(16);
  if (effector.scale_enabled) {
    const double scale_z = effector.uniform_scale
        ? (channels.scale.x != 0.0 ? channels.scale.x * factor(3) : 0.0)
        : (channels.scale_z != 0.0 ? channels.scale_z * factor(17) : 0.0);
    if (scale_z != 0.0) state.depth.scale_z *= std::max(0.000001, 1.0 + scale_z);
  }
  state.density = clamp01(state.density + channels.legacy_density * factor(5));
  state.source_offset += channels.source_offset * factor(6);
  state.time_offset += channels.time_offset * factor(12);
  state.draw_order += channels.draw_order * factor(13);
  state.opacity = clamp01(state.opacity + channels.opacity * factor(7));
  state.value = clamp01(state.value + channels.value * factor(11));
  state.hue += channels.hue * factor(8); state.saturation += channels.saturation * factor(9); state.lightness += channels.lightness * factor(10);
}
