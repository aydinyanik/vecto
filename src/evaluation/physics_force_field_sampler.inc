double sample_force_fields(const std::vector<PhysicsForceField>& fields,Point point,std::uint32_t key) {
  return PhysicsForceFieldSampler{fields}(point,key);
}

PhysicsForceFieldSampler::PhysicsForceFieldSampler(std::span<const PhysicsForceField> fields, std::optional<double> frame,
    std::span<const std::vector<PhysicsForceField>> sampled_history)
    : fields_(fields) {
  if(fields.size()>to_fields_.size()){valid_=false;return;}
  const auto spatial_frame = [&](const PhysicsForceField& field, std::optional<double> time) {
    const auto transform = time && !field.motion.empty() ? sample_physics_spatial_transform(field.motion, *time) :
        field.spatial_transform.value_or(spatial_matrix(field.transform));
    auto result = spatial_field_frame(transform, field.canvas_transform);
    if (field.assignment.kind == FieldLayerKind::source && field.assignment.enabled && field.intent.enabled) {
      if (!result && !spatial_field_nonpositional(field.intent.kind))
        spatial_warning_ = "Spatial particle Force assignment disabled: the Field's spatial transform is singular";
    }
    return result;
  };
  std::vector<FieldAssignment> layers;layers.reserve(fields.size());
  for(std::size_t i=0;i<fields.size();++i) {
    layers.push_back(fields[i].assignment);
    const auto inverse_transform=inverse(fields[i].transform);
    if(!inverse_transform){valid_=false;return;}
    to_fields_[i]=*inverse_transform;
    spatial_frames_.push_back(spatial_frame(fields[i], frame));
  }
  program_=FieldLayerProgram{layers};
  if (!frame) return;
  std::vector<AnimationTrack> tracks;
  for (const auto& field : fields) {
    tracks.insert(tracks.end(), field.layer_tracks.begin(), field.layer_tracks.end());
    tracks.insert(tracks.end(),field.noise_tracks.begin(),field.noise_tracks.end());
    for (const auto* track : {&field.strength_track, &field.blend_track})
      if (*track) tracks.push_back(**track);
    for (const auto& input : field.motion) tracks.insert(tracks.end(), input.tracks.begin(), input.tracks.end());
  }
  auto count = field_echo_history_frames(layers, tracks);
  if (count > kMaxFieldHistoryFrames) { valid_ = false; return; }
  if (!count) return;
  double start = *frame; bool animated = false;
  for (const auto& track : tracks) if (track.enabled && !track.keys.empty()) {
    start = std::min(start, track.keys.front().frame); animated = true;
  }
  const bool evolving=std::ranges::any_of(fields,[](const auto& field){return
      (field.noise_base.use_w && field.noise_base.speed!=0) ||
      std::ranges::any_of(field.noise_tracks,[](const auto& t){return t.property.ends_with("speed");});});
  if (!animated && !evolving && sampled_history.empty()) return;
  if(!evolving&&sampled_history.empty())count = std::min(count, static_cast<std::size_t>(std::ceil(*frame - start)) + 1);
  if(!sampled_history.empty()&&sampled_history.size()<count){valid_=false;return;}
  history_programs_.push_back(program_);
  for (std::size_t age = 1; age <= count; ++age) {
    auto& past = sampled_history.empty()?history_.emplace_back(fields.begin(), fields.end()):
        history_.emplace_back(sampled_history[age-1]);
    auto& inverses = history_inverses_.emplace_back();
    auto& spatial_inverses = spatial_history_.emplace_back();
    std::vector<FieldAssignment> sampled;
    const double time = *frame - age;
    for (auto& field : past) {
      for (const auto& track : field.layer_tracks) if (const auto value = sample_track(track, time))
        set_field_layer_property(field.assignment, track.property, *value);
      if (field.strength_track) if (const auto value = sample_track(*field.strength_track, time))
        if (const auto* n = std::get_if<double>(&*value)) field.assignment.strength = std::clamp(*n, 0., 1.);
      if (field.blend_track) if (const auto value = sample_track(*field.blend_track, time))
        if (const auto* n = std::get_if<std::int64_t>(&*value)) field.assignment.blend_mode = FieldBlendMode(std::clamp(*n, std::int64_t{0}, std::int64_t{10}));
      sample_physics_field_noise(field,time);
      spatial_inverses.push_back(spatial_frame(field, time));
      if (!field.motion.empty()) {
        field.transform = {};
        for (const auto& input : field.motion) {
          auto transform = input.base;
          for (const auto& track : input.tracks) if (const auto value = sample_track(track, time)) {
            if (track.property == kSpatialEnabled || spatial_number(track.property)) continue;
            const auto* n = std::get_if<double>(&*value); if (!n) continue;
            if (track.property == kTransformPositionX) transform.position.x = *n;
            if (track.property == kTransformPositionY) transform.position.y = *n;
            if (track.property == kTransformRotation) transform.rotation = *n;
            if (track.property == kTransformScaleX) transform.scale.x = *n;
            if (track.property == kTransformScaleY) transform.scale.y = *n;
            if (track.property == kTransformOriginX) transform.origin.x = *n;
            if (track.property == kTransformOriginY) transform.origin.y = *n;
            transform.affine.reset();
          }
          field.transform = compose(field.transform, affine_from(transform));
        }
      }
      const auto inv = inverse(field.transform);
      if (!inv) { valid_ = false; return; }
      inverses.push_back(*inv); sampled.push_back(field.assignment);
      // Retain only the sampled intent, not a copy of every track per frame.
      field.motion.clear(); field.layer_tracks.clear();
      field.noise_tracks.clear(); field.strength_track.reset(); field.blend_track.reset();
    }
    history_programs_.emplace_back(std::move(sampled));
  }
  history_plan_ = FieldLayerProgram::prepare_history(history_programs_);
}

double PhysicsForceFieldSampler::operator()(Point point,std::uint32_t key) const noexcept {
  return sample_particle({point.x, point.y, 0}, key, 0, 1, false);
}

double PhysicsForceFieldSampler::sample_particle(SpatialPoint point, std::uint32_t key,
    std::uint32_t member, std::uint32_t count, bool spatial) const noexcept {
  if(!valid_)return 0;
  if(spatial&&!spatial_warning_.empty())return 0;
  const auto source = [&](std::size_t age, std::size_t i)->std::optional<double> {
    const auto& f = age ? history_[age - 1][i] : fields_[i];
    if(!f.intent.enabled)return std::nullopt;
    double raw{};
    if (spatial && f.intent.kind == FieldKind::path) {
      // The curve keeps its own plane, wherever the Field sits.
      raw = -1.0;
      if (f.path_spline && f.path_frame) {
        // A 3D Spline off its plane is searched point by point; it has no inside.
        raw = f.path_spline->value(f.intent, f.intent.path_radius, path_field_point(*f.path_frame, point)).value_or(-1.0);
      } else if (f.path_reference && f.path_frame) {
        const auto on_plane = f.path_frame->plane_from_world.map(point);
        const auto plane = transform_point(f.path_frame->field_from_plane, {on_plane.x, on_plane.y});
        raw = path_field_value(*f.path_reference, f.intent, plane, on_plane.z).value_or(-1.0);
      }
    } else if (spatial && !spatial_field_nonpositional(f.intent.kind)) {
      const auto& frame = age ? spatial_history_[age - 1][i] : spatial_frames_[i];
      if (!frame) return 0.0;
      const auto local = frame->to_local.map(point);
      if (f.intent.kind == FieldKind::noise)
        raw = spatial_noise_field(f.intent, *frame, local, f.intent.noise.seed);
      else if (spatial_field_has_shape(f.intent.kind)) raw = spatial_shape_field(f.intent, local);
      else raw = local_field(f.intent, {local.x, local.y}, key,
          nullptr, {member, count}, compose(f.canvas_transform, f.transform));
    } else raw = local_field(f.intent,transform_point(age ? history_inverses_[age - 1][i] : to_fields_[i],{point.x,point.y}),key,
        f.path_reference.get(),{member,count},compose(f.canvas_transform,f.transform));
    const double input=f.intent.invert?1-raw:raw;
    const double value=clamp01(f.intent.remap.empty()?input:evaluate_spline_profile(f.intent.remap,input).value_or(0));
    return value;
  };
  if (!history_programs_.empty()) return FieldLayerProgram::evaluate_history(history_programs_, history_plan_, 1, source).weighted();
  return program_.evaluate(1.0, [&](std::size_t i) { return source(0, i); }).weighted();
}
