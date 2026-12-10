namespace {
#include "field_history_tracks.inc"
bool prepare_field_sources(const EvalContext& eval, const Document& document, const Document& selection_document,
    AffineTransform owner_inverse, const std::vector<FieldAssignment>& assignments,
    std::vector<PreparedField>& prepared, bool snapshot, double frame, std::size_t depth) {
  for (const auto& assignment : assignments) {
    PreparedField item;
    if (!prepare_field_source(eval, document, selection_document, owner_inverse, assignment, item, snapshot, frame, depth)) return false;
    prepared.push_back(std::move(item));
  }
  return true;
}
struct PreparedFieldHistory {
  std::vector<std::vector<PreparedField>> sources;
  std::vector<FieldLayerProgram> programs;
  FieldLayerProgram::HistoryPlan plan;
  std::string spatial_warning;
  template <typename Value>
  TypedFieldLayerResult<Value> sample_typed(Value base, Point point, std::uint32_t index, SelectionSample selection,
      FieldSampleIndex member, std::string_view target) const {
    if (selection.spatial_position && !spatial_warning.empty()) return {base, 0, false, true, false, 0, true, false};
    if (programs.size() == 1) return programs.front().evaluate_typed(base, [&](std::size_t layer) {
      const auto scalar = field_weighted_source_sample(sources.front()[layer], point, index, selection, member);
      if constexpr (std::is_same_v<Value, Point>) return field_vector_source_sample(sources.front()[layer], point, index, scalar, selection);
      else return scalar;
    }, target);
    return FieldLayerProgram::evaluate_typed_history(programs, plan, base, [&](std::size_t age, std::size_t layer) {
      const auto scalar = field_weighted_source_sample(sources[age][layer], point, index, selection, member);
      if constexpr (std::is_same_v<Value, Point>) return field_vector_source_sample(sources[age][layer], point, index, scalar, selection);
      else return scalar;
    }, target);
  }
  FieldLayerResult sample(double base, Point point, std::uint32_t index, SelectionSample selection,
                          FieldSampleIndex member, std::string_view target) const {
    if (selection.spatial_position && !spatial_warning.empty()) return {base, 0, false, true};
    if (programs.size() == 1) return sample_field_layers(sources.front(), programs.front(), base, point, index, selection, member, target);
    return FieldLayerProgram::evaluate_history(programs, plan, base, [&](std::size_t age, std::size_t layer) {
      return field_weighted_source_sample(sources[age][layer], point, index, selection, member);
    }, target);
  }
};
FieldStackSampler prepare_field_stack_at(const EvalContext& eval, const Document& document, const Document& selection_document,
    AffineTransform owner_inverse, const std::vector<FieldAssignment>& assignments,
    bool snapshot, double frame, std::size_t depth) {
  if (depth > kMaxTimeFieldDepth) return {};
  auto prepared = std::make_shared<PreparedFieldHistory>();
  const auto* authored = eval.authored;
  const bool timed = authored && (eval.sampled == &document || snapshot);
  auto count = timed ? field_echo_history_frames(assignments, authored->composed_read_animation_tracks()) : 0;
  if (count > kMaxFieldHistoryFrames) {
    eval.warn("Echo exceeds the combined 4096-frame evaluation budget. Reduce History Frames, Spring Time or the number of Echo layers.");
    return {};
  }
  const auto tracks = count ? field_history_tracks(*authored, assignments) : std::vector<FieldHistoryTrack>{};
  const auto evolving = count ? evolving_history_fields(*authored,assignments) : std::vector<const FieldIntent*>{};
  bool clock_source = false, population_source = false;
  for (const auto& assignment : assignments) if (const auto* field = document.find_field(assignment.field_id))
    visit_field_sources(document, *field, [&](const auto& source) {
      clock_source |= source.kind == FieldKind::time || source.kind == FieldKind::sound || source.kind == FieldKind::optical_flow || source.kind == FieldKind::depth_ai;
      if ((source.kind == FieldKind::image || source.kind == FieldKind::color_range) && source.image_reference)
        if (const auto* group = document.find_group(*source.image_reference); group && group->drawing_sheet) clock_source = true;
      population_source |= source.kind == FieldKind::point || source.kind == FieldKind::particle_property;
      if (timed) if (const auto* type = authored->find_raw_only_animation_track(source.id, kFieldKind))
        clock_source |= type->enabled && !type->keys.empty();
    });
  if (count && population_source) {
    eval.warn("Echo requires historical population snapshots for Point and Particle Property Fields; use Previous Tick for particle feedback.");
    return {};
  }
  if (tracks.empty() && evolving.empty() && !clock_source) count = 0;
  else if(evolving.empty() && !clock_source) {
    double start = frame;
    for (const auto& binding : tracks) start = std::min(start, binding.track->keys.front().frame);
    // Before the first relevant key every input is constant, so that one
    // equilibrium sample replaces an arbitrarily long identical pre-roll.
    count = std::min(count, static_cast<std::size_t>(std::ceil(frame - start)) + 1);
  }
  prepared->sources.resize(count + 1);
  prepared->programs.reserve(count + 1);
  if (!prepare_field_sources(eval, document, selection_document, owner_inverse, assignments, prepared->sources[0], snapshot, frame, depth)) return {};
  // Narrow Optical Flow Vector2 bounds to this frame's movement extent.
  auto layers = assignments;
  if (count == 0) for (std::size_t i = 0; i < layers.size(); ++i) {
    auto& layer = layers[i];
    auto& field = prepared->sources[0][i];
    if (!field.intent || field.intent->kind != FieldKind::optical_flow || field.intent->invert ||
        !identity_field_remap(field.intent->remap) || layer.kind != FieldLayerKind::source ||
        layer.mode != FieldLayerMode::value || layer.value_type != FieldValueType::vector2 || !field.optical_flow.valid) continue;
    const auto extent = optical_flow_field_extent(field.optical_flow);
    const auto narrow = [](double& low, double& high, double limit) {
      const double a = std::min(low, high), b = std::max(low, high);
      low = std::clamp(-limit, a, b); high = std::clamp(limit, a, b);
    };
    narrow(layer.vector_low.x, layer.vector_high.x, extent.x);
    narrow(layer.vector_low.y, layer.vector_high.y, extent.y);
    field.assignment = layer;
  }
  prepared->programs.emplace_back(layers);
  if (count) {
    // Reuse one document; freeze sample sites while resampling historical sources.
    Document past = *authored;
    for (std::size_t age = 1; age <= count; ++age) {
      auto aged_layers = assignments;
      std::vector<AnimationSample> samples; samples.reserve(tracks.size());
      for (const auto& binding : tracks) if (const auto value = sample_track(*binding.track, frame - age)) {
        const auto& track = *binding.track;
        if (binding.layer) set_field_layer_property(aged_layers[*binding.layer], track.property, *value);
        else samples.push_back({track.id, track.owner, track.property, *value});
      }
      sample_history_noise(*authored,evolving,frame-age,samples);
      apply_animation_samples(past, samples, authored->mutation_revision(), {});
      if (!prepare_field_sources(eval, past, selection_document, owner_inverse, aged_layers, prepared->sources[age], true, frame - age, depth)) return {};
      prepared->programs.emplace_back(std::move(aged_layers));
    }
  }
  prepared->plan = FieldLayerProgram::prepare_history(prepared->programs);
  for (const auto& source_frame : prepared->sources) for (const auto& field : source_frame)
    if (const auto issue = spatial_field_source_warning(field); !issue.empty()) prepared->spatial_warning = issue;
  FieldStackSampler result{[prepared](Point point, std::uint32_t index, SelectionSample sample, FieldSampleIndex member) {
    return prepared->sample(1, point, index, sample, member, {}).mask_weight();
  }};
  result.has_values = prepared->programs.front().has_values();
  for (const auto& program : prepared->programs) {
    result.has_vector_values |= program.has_type(FieldValueType::vector2);
    result.has_color_values |= program.has_type(FieldValueType::color);
  }
  result.parallel_samples = true; // Immutable snapshots; history scratch is thread-local.
  result.spatial_warning = prepared->spatial_warning;
  set_field_sampling_traits(result, prepared->sources);
  for (std::size_t i = 0; i < assignments.size(); ++i) {
    const auto& field = prepared->sources.front()[i];
    const auto work = field_source_work(field) * (count ? prepared->plan.inputs[i] : 1U) *
        (result.has_vector_values && field.intent && field.intent->kind == FieldKind::noise ? 2U : 1U);
    result.sample_work += work;
    result.history_sample_work += count ? work : field.parameters.history_sample_work;
  }
  result.maximum_value = [prepared](double base) {
    return prepared->programs.size() == 1 ? prepared->programs.front().maximum_value(base)
        : FieldLayerProgram::history_value_bounds(prepared->programs, prepared->plan, base).second;
  };
  result.minimum_value = [prepared](double base) {
    return prepared->programs.size() == 1 ? prepared->programs.front().minimum_value(base)
        : FieldLayerProgram::history_value_bounds(prepared->programs, prepared->plan, base).first;
  };
  if (result.has_vector_values) result.component_bounds = [prepared](double base, std::string_view property) {
    std::vector<FieldLayerProgram> projected;
    projected.reserve(prepared->programs.size());
    for (const auto& program : prepared->programs) projected.push_back(program.component_projection(property));
    if (projected.size() == 1) return std::pair{projected.front().minimum_value(base), projected.front().maximum_value(base)};
    return FieldLayerProgram::history_value_bounds(projected, FieldLayerProgram::prepare_history(projected), base);
  };
  result.layers = [prepared](double base, Point point, std::uint32_t index, SelectionSample sample,
                             FieldSampleIndex member, std::string_view target) {
    return prepared->sample(base, point, index, sample, member, target);
  };
  result.source_access.programs = {prepared, &prepared->programs};
  result.source_access.sample = [prepared](std::size_t age, std::size_t layer, Point point) {
    return field_weighted_source_sample(prepared->sources[age][layer], point, 0, {}, {});
  };
  {
    auto access = std::make_shared<FieldStackSampler::PassAccess>();
    access->separable = count == 0;
    access->layers = prepared->programs.front().layers();
    for (std::size_t i = 0; i < assignments.size(); ++i) {
      const auto* intent = prepared->sources[0][i].intent;
      const bool reads = intent && intent->kind == FieldKind::index && intent->index_population == IndexFieldPopulation::repeat_iteration;
      access->iteration_sources.push_back(reads && access->layers[i].kind == FieldLayerKind::source);
      if (intent) visit_field_sources(document, *intent, [&](const FieldIntent& source) {
        access->nested_iteration |= &source != intent && source.kind == FieldKind::index &&
            source.index_population == IndexFieldPopulation::repeat_iteration;
      });
    }
    if (access->separable) {
      access->sample = [prepared](std::size_t layer, Point point) {
        return field_weighted_source_sample(prepared->sources[0][layer], point, 0, {}, {});
      };
      access->iteration = [prepared](std::size_t layer, FieldSampleIndex pass) {
        auto source = prepared->sources[0][layer];
        source.repeat = {pass.index, pass.count, false};
        return field_weighted_source_sample(source, {}, 0, {}, {});
      };
    }
    result.pass_access = std::move(access);
  }
  const auto typed = [prepared](auto base, Point point, std::uint32_t index, SelectionSample sample,
      FieldSampleIndex member, std::string_view target) {
    return prepared->sample_typed(base, point, index, sample, member, target);
  };
  result.vectors = typed; result.colors = typed;
  return result;
}
} // namespace

FieldStackSampler prepare_field_stack_sampler(const EvalContext& eval, const Document& document, AffineTransform owner_inverse,
    const std::vector<FieldAssignment>& assignments, bool snapshot) {
  return prepare_field_stack_at(eval, document, document, owner_inverse, assignments, snapshot, eval.frame_of(document), 0);
}
