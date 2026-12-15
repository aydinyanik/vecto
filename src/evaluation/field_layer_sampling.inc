// A planar source's position for a 3D query: it projects along the Field's local Z.
Point spatial_field_position(const PreparedField& prepared, SpatialPoint point) noexcept {
  const auto local = prepared.spatial->to_local.map(point);
  return transform_point(prepared.transform, {local.x, local.y});
}
double remap_field_source(const FieldIntent& field, double raw) noexcept {
  if (raw < 0.0) return 0.0;
  const double input = field.invert ? 1.0 - raw : raw;
  return clamp01(field.kind == FieldKind::automata_data || identity_field_remap(field.remap) ? input
      : evaluate_spline_profile(field.remap, input).value_or(0.0));
}
// Whole Object and Per Object layers read one site for every point of their scope.
void field_read_site(const PreparedField& prepared, Point& point, SelectionSample& sample) noexcept {
  if (prepared.point_sampling == FieldPointSampling::whole_object) {
    point = sample.whole_object;
    sample = {};
  } else if (prepared.point_sampling == FieldPointSampling::per_object && sample.object) {
    point = *sample.object;
    sample = {};
  }
}
// Object Field: no value where no object reaches keeps a Value layer's incoming value;
// a Mask reads zero there. Values fade by their weight; Masks carry it in the signal.
std::optional<FieldSourceSample> object_field_source(const PreparedField& prepared, Point point, SelectionSample sample) noexcept {
  const auto& field = *prepared.intent;
  const bool value = prepared.assignment.mode == FieldLayerMode::value;
  const auto sampled = !prepared.object ? std::nullopt
      : sample.spatial_position ? prepared.object->sample_artboard({sample.spatial_position->x, sample.spatial_position->y})
      : prepared.object->sample(point);
  if (!sampled || !(sampled->weight > 0)) return value ? std::nullopt : std::optional<FieldSourceSample>{0.0};
  const auto signal = [&](double native) { return remap_field_source(field, object_field_signal(field.object, native)); };
  const double scalar = signal(sampled->scalar);
  const Point vector{signal(sampled->vector.x), signal(sampled->vector.y)};
  if (value) return FieldSourceSample{scalar, vector, sampled->weight};
  const double mask = field.object.attribute == ObjectFieldAttribute::coverage ? 1.0 : sampled->weight;
  return FieldSourceSample{scalar * mask, {vector.x * mask, vector.y * mask}};
}
// Path Field curve data, with the same contract: distance only sets the contribution, so a
// Value keeps its units and fades from the incoming value, and a Mask reads the two multiplied.
// A 3D consumer reads the curve's own plane, and its height off that plane fades it.
std::optional<FieldSourceSample> path_field_source(const PreparedField& prepared, Point point, SelectionSample sample) noexcept {
  const auto& field = *prepared.intent;
  const bool value = prepared.assignment.mode == FieldLayerMode::value;
  std::optional<PathFieldValue> sampled;
  std::optional<PathFieldReach> reach;
  if (prepared.parameters) reach = PathFieldReach{
      field_parameter_at(prepared, kFieldPathRadiusInput, point, 0, sample, {}),
      field_parameter_at(prepared, kFieldPathInnerRadiusInput, point, 0, sample, {})};
  if (!prepared.path_data) {
  } else if (sample.spatial_position && prepared.path_frame) {
    const auto on_plane = prepared.path_frame->plane_from_world.map(*sample.spatial_position);
    const auto local = transform_point(prepared.path_frame->field_from_plane, {on_plane.x, on_plane.y});
    sampled = prepared.path_data->sample_world(transform_point(prepared.world, local), on_plane.z, reach);
  } else {
    sampled = prepared.path_data->sample_world(prepared.path_data->world_of(point), 0.0, reach);
  }
  if (!sampled) return value ? std::nullopt : std::optional<FieldSourceSample>{0.0};
  const auto signal = [&](double native) { return remap_field_source(field, prepared.path_data->signal(native)); };
  const double scalar = signal(sampled->scalar);
  const Point vector{signal(sampled->vector.x), signal(sampled->vector.y)};
  if (value) return FieldSourceSample{scalar, vector, sampled->weight};
  return FieldSourceSample{scalar * sampled->weight, {vector.x * sampled->weight, vector.y * sampled->weight}};
}
[[nodiscard]] inline bool reads_path_field_data(const PreparedField& prepared) noexcept {
  return prepared.intent && prepared.intent->kind == FieldKind::path &&
      prepared.intent->path_data.output != PathFieldOutput::influence;
}
// The row ordinal a Data Source Field reads (9.2). A consumer passing its own members (an
// Effector's clones) reads their index, flattened under the enclosing copies for Final Clone;
// a consumer re-evaluated per copy (route B) reads the copy's ordinal from the chain.
[[nodiscard]] inline std::uint32_t data_source_ordinal(const PreparedField& prepared, FieldSampleIndex member) noexcept {
  std::uint64_t ordinal = member.index;
  if (member.count > 1) {
    if (prepared.clone_ordinal && prepared.clone_final) ordinal = *prepared.clone_ordinal * member.count + member.index;
  } else if (prepared.clone_ordinal) {
    ordinal = *prepared.clone_ordinal;
  }
  return static_cast<std::uint32_t>(std::min<std::uint64_t>(ordinal, std::numeric_limits<std::uint32_t>::max()));
}
// Data Source Field (data-sources.md 9.2-9.4): the member's row, in native units.
std::optional<FieldSourceSample> data_source_field_source(const PreparedField& prepared, FieldSampleIndex member) noexcept {
  if (!prepared.data_source) return std::nullopt;
  return sample_data_source_field(*prepared.data_source, *prepared.intent, data_source_ordinal(prepared, member));
}
std::optional<double> field_source_sample(const PreparedField& prepared, Point point,
    std::uint32_t index, SelectionSample sample, FieldSampleIndex member) noexcept {
  if (!prepared.intent || !prepared.intent->enabled || !prepared.assignment.enabled) return std::nullopt;
  if (prepared.intent->kind == FieldKind::data_source) {
    const auto sampled = data_source_field_source(prepared, member);
    return sampled ? std::optional{sampled->scalar} : std::nullopt;
  }
  if (reads_path_field_data(prepared)) {
    const auto sampled = path_field_source(prepared, point, sample);
    return sampled ? std::optional{sampled->scalar} : std::nullopt;
  }
  if (prepared.intent->kind == FieldKind::object) {
    const auto sampled = object_field_source(prepared, point, sample);
    return sampled ? std::optional{sampled->scalar} : std::nullopt;
  }
  if ((prepared.intent->kind == FieldKind::automata_data && (!sample.automata || !sample.owner || sample.automata->sample(prepared.intent->id, *sample.owner, sample.occurrence) < 0)) || (prepared.intent->kind == FieldKind::particle_property && !sample.particle) ||
      (prepared.intent->kind == FieldKind::point && !prepared.points &&
        !(sample.particle && prepared.intent->point_reference && sample.particle->point_source(*prepared.intent->point_reference)))) return std::nullopt;
  return remap_field_source(*prepared.intent, raw_field(prepared, point, index, sample, member));
}

// The full source sample for layer programs: scalar, vector and Value weight in one query.
std::optional<FieldSourceSample> field_weighted_source_sample(const PreparedField& prepared, Point point,
    std::uint32_t index, SelectionSample sample, FieldSampleIndex member) noexcept {
  field_read_site(prepared, point, sample);
  if (prepared.intent && prepared.intent->kind == FieldKind::object && prepared.intent->enabled && prepared.assignment.enabled)
    return object_field_source(prepared, point, sample);
  if (reads_path_field_data(prepared) && prepared.intent->enabled && prepared.assignment.enabled)
    return path_field_source(prepared, point, sample);
  if (prepared.intent && prepared.intent->kind == FieldKind::data_source && prepared.intent->enabled &&
      prepared.assignment.enabled)
    return data_source_field_source(prepared, member);
  // Off the footage an Optical Flow Value keeps its incoming value, as Object Fields do;
  // a Mask reads zero there.
  if (prepared.intent && prepared.intent->kind == FieldKind::optical_flow && prepared.intent->enabled &&
      prepared.assignment.enabled && prepared.assignment.mode == FieldLayerMode::value) {
    auto position = point;
    if (sample.spatial_position && prepared.spatial)
      position = spatial_field_position(prepared, *sample.spatial_position);
    if (!(sample.spatial_position && !prepared.spatial) && !optical_flow_field_contains(prepared.optical_flow, position))
      return FieldSourceSample{0.0, {}, 0.0};
  }
  const auto scalar = field_source_sample(prepared, point, index, sample, member);
  return scalar ? std::optional<FieldSourceSample>{*scalar} : std::nullopt;
}

std::optional<FieldSourceSample> field_vector_source_sample(const PreparedField& prepared, Point point,
    std::uint32_t index, std::optional<FieldSourceSample> sampled, SelectionSample sample = {}) noexcept {
  if (!sampled) return std::nullopt;
  field_read_site(prepared, point, sample);
  // Object Fields deliver their own X/Y channels and weight with the scalar; a Data Source
  // Field its number on both axes and its color.
  if (prepared.intent->kind == FieldKind::object || prepared.intent->kind == FieldKind::data_source ||
      reads_path_field_data(prepared)) return sampled;
  FieldSourceSample result{sampled->scalar};
  result.weight = sampled->weight;
  if (prepared.assignment.mode != FieldLayerMode::value || prepared.assignment.value_type != FieldValueType::vector2) return result;
  const auto& field = *prepared.intent;
  // The X and Y streams share authored frequency/evolution/mapping, never a
  // sample value. Stream identities are stable through seeking and regrouping.
  if (field.kind == FieldKind::random) result.vector.y = remap_field_source(field, random_unit(field.random_seed, index, 103));
  // Optical Flow carries the movement itself: X and Y are its two signed components.
  if (field.kind == FieldKind::optical_flow) {
    auto position = point;
    if (sample.spatial_position) {
      if (!prepared.spatial) return std::nullopt;
      position = spatial_field_position(prepared, *sample.spatial_position);
    }
    const auto flow = sample_optical_flow_field(prepared.optical_flow, position);
    if (!flow) return result;
    const auto signal = optical_flow_vector_signal(*flow, prepared.assignment.vector_low, prepared.assignment.vector_high);
    result.vector = {remap_field_source(field, signal.x), remap_field_source(field, signal.y)};
    return result;
  }
  if (field.kind == FieldKind::noise) {
    const auto seed = static_cast<std::int32_t>(hash32(static_cast<std::uint32_t>(field.noise.seed) ^ 0x68bc21ebu));
    // The Y stream follows the same Field-driven Offset, Scale X/Y and Rotation as X.
    const auto domain = driven_noise_domain(prepared, point, index, sample, {});
    if (sample.spatial_position) {
      if (!prepared.spatial) return std::nullopt;
      result.vector.y = remap_field_source(field, spatial_noise_field(field,
          *prepared.spatial, prepared.spatial->to_local.map(*sample.spatial_position), seed, &domain));
      return result;
    }
    const auto inv = prepared.inverse_transform ? prepared.inverse_transform : inverse(prepared.transform);
    if (!inv) { result.vector.y = remap_field_source(field, 0); return result; }
    const auto map = scalar_noise_mapping_transform(field.noise.mapping,
        {-field.size.x / 2, -field.size.y / 2, field.size.x, field.size.y}, prepared.world);
    const auto q = transform_point(map, transform_point(*inv, point));
    const auto value = sample_scalar_noise(field.noise, {1, 1}, q, seed, domain);
    result.vector.y = remap_field_source(field, value ? clamp01((*value + 1) / 2) : 0);
  }
  return result;
}

FieldLayerResult sample_field_layers(const std::vector<PreparedField>& fields,
    const FieldLayerProgram& program, double base, Point point, std::uint32_t index,
    SelectionSample sample = {}, FieldSampleIndex member = {}, std::string_view target = {}) {
  return program.evaluate(base, [&](std::size_t i) {
    return field_weighted_source_sample(fields[i], point, index, sample, member);
  }, target);
}
