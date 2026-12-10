// Prepared once per assignment: no settings/remap copies in the member loop.
struct NoiseEffectorSampling {
  struct Channel {
    ScalarNoiseSettings first;
    ScalarNoiseSettings second;
    bool active{};
  };
  std::array<Channel, 18> channels;
  AffineTransform mapping;
  double mix{};
  std::size_t work{};

  NoiseEffectorSampling(const EffectorIntent& effector, AffineTransform owner_inverse,
                        AffineTransform world) {
    const auto size=effector.shader_size;
    mapping=compose(scalar_noise_mapping_transform(effector.shader_noise.mapping,
        {-size.x/2,-size.y/2,size.x,size.y},world),
        inverse(compose(owner_inverse,world)).value_or(AffineTransform{}));
    const auto& c = effector.channels;
    const std::array active{
        effector.position_enabled && c.position.x != 0.0,
        effector.position_enabled && c.position.y != 0.0,
        effector.rotation_enabled && c.rotation != 0.0,
        effector.scale_enabled && c.scale.x != 0.0,
        effector.scale_enabled && !effector.uniform_scale && c.scale.y != 0.0,
        c.legacy_density != 0.0, c.source_offset != 0.0, c.opacity != 0.0,
        c.hue != 0.0, c.saturation != 0.0, c.lightness != 0.0, c.value != 0.0, c.time_offset != 0.0, c.draw_order != 0.0,
        effector.position_enabled && c.position_z != 0.0,
        effector.rotation_enabled && c.rotation_x != 0.0,
        effector.rotation_enabled && c.rotation_y != 0.0,
        effector.scale_enabled && !effector.uniform_scale && c.scale_z != 0.0};
    const double phase = effector.shader_phase;
    const double unit = std::fmod(std::fmod(phase, 1.0) + 1.0, 1.0);
    const bool loop = effector.shader_loop_phase;
    const int first = loop ? (unit <= 0.5 ? 0 : 1) : static_cast<int>(std::floor(phase));
    const int second = loop ? (unit <= 0.5 ? 1 : 0) : first + 1;
    mix = loop ? (unit <= 0.5 ? unit * 2.0 : (unit - 0.5) * 2.0) : phase - first;
    for (std::uint32_t i = 0; i < channels.size(); ++i) {
      if (!active[i]) continue;
      auto& channel = channels[i];
      channel.active = true;
      channel.first = channel.second = effector.shader_noise;
      // Stable channel identities keep X/Y independent and unaffected by toggles.
      const auto seed = static_cast<std::int32_t>(hash32(
          static_cast<std::uint32_t>(effector.shader_noise.seed) ^ ((i + 1) * 0x85ebca6bu)));
      channel.first.seed = phase_seed(seed, first);
      channel.second.seed = phase_seed(seed, second);
      work += scalar_noise_sample_work(effector.shader_noise) * (mix == 0.0 ? 1 : 2);
    }
  }

  double sample(std::uint32_t index, Point point) const noexcept {
    const auto& channel = channels[index];
    if (!channel.active) return 0.0;
    point=transform_point(mapping,point);
    const auto a = sample_scalar_noise(channel.first, {1,1}, point);
    if (!a) return 0.0;
    if (mix == 0.0) return *a;
    const auto b = sample_scalar_noise(channel.second, {1,1}, point);
    return b ? std::clamp(*a + (*b - *a) * mix, -1.0, 1.0) : 0.0;
  }
};
