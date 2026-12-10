// One parameter of a Field, read through the Field's own layers at this sample.
double field_parameter_at(const PreparedField& prepared, const FieldParameterSpec& spec, Point point,
    std::uint32_t index, const SelectionSample& sample, const FieldSampleIndex& member) noexcept {
  const double base = field_parameter_base(*prepared.intent, spec.slot);
  const double driven = prepared.parameters.evaluate(base, point, index, sample, member, spec.property).weighted();
  return std::isfinite(driven) ? std::clamp(driven, spec.low, spec.high) : base;
}

// A Noise Field's domain at this sample: Offset, Scale X/Y and Rotation read through its own
// layers where they drive them, the authored values elsewhere.
ScalarNoiseDomain driven_noise_domain(const PreparedField& prepared, Point point, std::uint32_t index,
    const SelectionSample& sample, const FieldSampleIndex& member) noexcept {
  const auto& field = *prepared.intent;
  auto domain = scalar_noise_domain(field.noise);
  if (!prepared.parameters) return domain;
  for (const auto* spec : {&kFieldNoiseOffsetXInput, &kFieldNoiseOffsetYInput, &kFieldNoiseScaleXInput,
                           &kFieldNoiseScaleYInput, &kFieldNoiseRotationInput}) {
    if (!field_drives_parameter(field, spec->property)) continue;
    const double value = field_parameter_at(prepared, *spec, point, index, sample, member);
    switch (spec->slot) {
      case FieldParameterSlot::noise_offset_x: domain.offset_x = value; break;
      case FieldParameterSlot::noise_offset_y: domain.offset_y = value; break;
      case FieldParameterSlot::noise_scale_x: domain.scale_x = value; break;
      case FieldParameterSlot::noise_scale_y: domain.scale_y = value; break;
      default: domain.rotation = value; break;
    }
  }
  return domain;
}

// A shape, Noise or Path Influence Field whose own layers drive its parameters. Nothing here
// runs for a Field without layers: it reads its authored settings through raw_field below.
std::optional<double> driven_field(const PreparedField& prepared, Point point, std::uint32_t index,
    const SelectionSample& sample, const FieldSampleIndex& member) noexcept {
  const auto& field = *prepared.intent;
  if (!spatial_field_has_shape(field.kind) && field.kind != FieldKind::noise && field.kind != FieldKind::path) return std::nullopt;
  const auto parameter = [&](const FieldParameterSpec& spec) {
    return field_parameter_at(prepared, spec, point, index, sample, member);
  };
  const auto to_field = prepared.inverse_transform ? prepared.inverse_transform : inverse(prepared.transform);
  if (spatial_field_has_shape(field.kind)) {
    Point size = field.size;
    if (field.kind == FieldKind::radial) size.x = size.y = parameter(kFieldDiameter);
    else if (field.kind == FieldKind::linear) size.x = parameter(kFieldWidth);
    else size = {parameter(kFieldSizeXInput), parameter(kFieldSizeYInput)};
    if (sample.spatial_position) {
      if (!prepared.spatial) return -1.0;
      return spatial_shape_value(field.kind, size, field.depth, prepared.spatial->to_local.map(*sample.spatial_position));
    }
    if (!to_field) return 0.0;
    const auto local = transform_point(*to_field, point);
    return spatial_shape_value(field.kind, size, field.depth, {local.x, local.y, 0.0});
  }
  if (field.kind == FieldKind::noise) {
    const auto domain = driven_noise_domain(prepared, point, index, sample, member);
    if (sample.spatial_position) {
      if (!prepared.spatial) return -1.0;
      return spatial_noise_field(field, *prepared.spatial, prepared.spatial->to_local.map(*sample.spatial_position),
          field.noise.seed, &domain);
    }
    if (!to_field) return 0.0;
    const auto map = scalar_noise_mapping_transform(field.noise.mapping,
        {-field.size.x / 2, -field.size.y / 2, field.size.x, field.size.y}, prepared.world);
    const auto q = transform_point(map, transform_point(*to_field, point));
    const auto value = sample_scalar_noise(field.noise, {1, 1}, q, field.noise.seed, domain);
    return value ? clamp01((*value + 1.0) / 2.0) : 0.0;
  }
  if (field.kind == FieldKind::path) {
    if (!prepared.reference) return -1.0;
    const double radius = parameter(kFieldPathRadiusInput);
    if (sample.spatial_position) {
      if (!prepared.path_frame) return -1.0;
      if (prepared.path_spline)
        return prepared.path_spline->value(field, radius,
            path_field_point(*prepared.path_frame, *sample.spatial_position)).value_or(-1.0);
      const auto on_plane = prepared.path_frame->plane_from_world.map(*sample.spatial_position);
      const auto plane = transform_point(prepared.path_frame->field_from_plane, {on_plane.x, on_plane.y});
      return path_field_value_within(*prepared.reference, field, radius, plane, on_plane.z).value_or(-1.0);
    }
    if (!to_field) return 0.0;
    return path_field_value_within(*prepared.reference, field, radius, transform_point(*to_field, point)).value_or(-1.0);
  }
  return std::nullopt;
}

double raw_field(const PreparedField& prepared, Point point, std::uint32_t index,
    SelectionSample sample = {}, FieldSampleIndex member = {}) noexcept {
  const auto& field = *prepared.intent; if (field.kind == FieldKind::automata_data) return sample.automata && sample.owner ? sample.automata->sample(field.id, *sample.owner, sample.occurrence) : -1.0;
  if (field.kind == FieldKind::particle_property)
    return sample.particle ? sample_particle_property(field.population, *sample.particle) : -1.0;
  if (field.kind == FieldKind::point) {
    const auto* points = prepared.points.get();
    if (sample.particle && field.point_reference)
      if (const auto* population=sample.particle->point_source(*field.point_reference)) points=population;
    if (!points) return -1.0;
    const auto site = transform_point(prepared.point_to_artboard, point);
    auto settings = field.population;
    if (prepared.parameters) settings.radius = field_parameter_at(prepared, kFieldPointRadiusInput, point, index, sample, member);
    return points->sample(sample.spatial_position.value_or(SpatialPoint{site.x,site.y,0}), settings,
        sample.particle ? &sample.particle->particle.id : nullptr);
  }
  if (prepared.parameters)
    if (const auto driven = driven_field(prepared, point, index, sample, member)) return *driven;
  if (field.kind == FieldKind::object) return -1.0; // object_field_source owns its sampling
  if (field.kind == FieldKind::growth) return -1.0; // Solved on the GPU; only FX parameters read it.
  if (field.kind == FieldKind::curvature) {
    if (!prepared.curvature) return -1.0;
    return sample.spatial_position ? prepared.curvature->sample_artboard({sample.spatial_position->x, sample.spatial_position->y})
                                   : prepared.curvature->sample(point);
  }
  if (field.kind == FieldKind::sound) return prepared.sound_value;
  if (field.kind == FieldKind::time) {
    auto settings = field.time;
    if (prepared.parameters) visit_time_field_parameters(settings, field.time,
        [&](auto property, auto, auto& value, auto base, double low, double high) {
      auto result = prepared.parameters.evaluate(double(base), point, index, sample, member, property).weighted();
      if (!std::isfinite(result)) return;
      result = std::clamp(result, low, high);
      using T = std::remove_cvref_t<decltype(value)>;
      if constexpr (std::is_integral_v<T>) result = std::round(result);
      value = static_cast<T>(result);
    });
    return sample_time_field(settings, prepared.seconds, index, member);
  }
  if (field.kind == FieldKind::index && field.index_population == IndexFieldPopulation::repeat_iteration)
    return local_field(field, {}, index, nullptr, prepared.repeat.members ? member
        : FieldSampleIndex{prepared.repeat.index, prepared.repeat.count});
  if (field.kind == FieldKind::index || field.kind == FieldKind::random)
    return local_field(field, {}, index, nullptr, member);
  if (field.kind == FieldKind::selection_set)
    return sample_selection_field(prepared.selection.get(), sample, prepared.document);
  if (sample.spatial_position) {
    if (!prepared.spatial) return -1.0;
    const auto local = prepared.spatial->to_local.map(*sample.spatial_position);
    if (field.kind == FieldKind::noise)
      return spatial_noise_field(field, *prepared.spatial, local, field.noise.seed);
    if (spatial_field_has_shape(field.kind)) return spatial_shape_field(field, local);
    if (field.kind == FieldKind::path) {
      // The curve keeps its own plane, wherever the Field sits.
      if (!prepared.reference || !prepared.path_frame) return -1.0;
      // A 3D Spline off its plane is searched point by point; it has no inside.
      if (prepared.path_spline)
        return prepared.path_spline->value(field, field.path_radius,
            path_field_point(*prepared.path_frame, *sample.spatial_position)).value_or(-1.0);
      const auto on_plane = prepared.path_frame->plane_from_world.map(*sample.spatial_position);
      const auto plane = transform_point(prepared.path_frame->field_from_plane, {on_plane.x, on_plane.y});
      return path_field_value(*prepared.reference, field, plane, on_plane.z).value_or(-1.0);
    }
    // Planar sources project through the volume along the Field's local Z.
    const Point plane{local.x, local.y};
    if (field.kind == FieldKind::optical_flow) {
      const auto flow = sample_optical_flow_field(prepared.optical_flow, transform_point(prepared.transform, plane));
      return flow ? optical_flow_output(field.optical_flow, *flow) : -1.0;
    }
    if (field.kind == FieldKind::image || field.kind == FieldKind::color_range || field.kind == FieldKind::depth_ai)
      return sample_image_field(prepared.image, field.image_channel, transform_point(prepared.transform, plane),
          field.kind == FieldKind::color_range ? &field.color_range : nullptr);
    return local_field(field, plane, index, prepared.reference ? &*prepared.reference : nullptr, member, prepared.world);
  }
  if (field.kind == FieldKind::image || field.kind == FieldKind::color_range || field.kind == FieldKind::depth_ai)
    return sample_image_field(prepared.image, field.image_channel, point, field.kind == FieldKind::color_range ? &field.color_range : nullptr);
  if (field.kind == FieldKind::optical_flow) {
    const auto flow = sample_optical_flow_field(prepared.optical_flow, point);
    return flow ? optical_flow_output(field.optical_flow, *flow) : -1.0;
  }
  const auto to_field = prepared.inverse_transform ? prepared.inverse_transform : inverse(prepared.transform);
  if (!to_field) return 0.0;
  return local_field(field, transform_point(*to_field, point), index,
      prepared.reference ? &*prepared.reference : nullptr, member, prepared.world);
}
