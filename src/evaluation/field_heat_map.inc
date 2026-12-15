bool operator==(const FieldHeatMapCurvature& a, const FieldHeatMapCurvature& b) {
  if (!a.prepared || !b.prepared) return !a.prepared && !b.prepared;
  const auto& x = *a.prepared->analysis();
  const auto& y = *b.prepared->analysis();
  return x.key() == y.key() &&
      a.prepared->settings() == b.prepared->settings();
}

namespace {
// At most what one FX parameter stacks: each layer nests another program in the read shader.
constexpr std::size_t kMaximumHeatMapGrowthLayers = 8;

// The Field's Reveal in world space, as a Mask layer that replaces everything under it. Reveal
// whatever the Field's Output is: the overlay shows where the front has reached.
std::shared_ptr<const EvaluatedGrowthParameter> growth_reveal_parameter(EvalContext eval, const Document& document,
    const FieldIntent& field, const FieldHeatMapGrowthInputs& inputs) {
  // Like their consumers, the GPU map cannot read a Field's remapped output.
  if (!identity_field_remap(field.remap)) return {};
  eval.authored = inputs.authored ? inputs.authored : &document;
  eval.sampled = &document;
  eval.quality = inputs.quality;
  eval.rendered_sources = inputs.rendered_sources;
  const auto prepared = PreparedGrowthField::prepare(eval, document, field, AffineTransform{});
  if (!prepared) return {};
  const auto to_owner = inverse(prepared->owner_to_solve);
  if (!to_owner) return {};
  auto parameter = std::make_shared<EvaluatedGrowthParameter>();
  parameter->input = prepared->input;
  parameter->output = GrowthOutput::reveal;
  parameter->clock = prepared->clock;
  parameter->trail_length = prepared->settings.trail_length;
  parameter->softness = prepared->settings.softness;
  parameter->push = prepared->settings.push;
  parameter->direction_smoothing = prepared->settings.direction_smoothing;
  parameter->owner_to_solve = prepared->owner_to_solve;
  parameter->solve_to_owner = *to_owner;
  parameter->invert = field.invert;
  parameter->base = 1;
  return parameter;
}

// Bottom first, as a consumer's stack: the first replaces, the rest keep the strongest.
std::shared_ptr<const EvaluatedGrowthParameter> growth_heat_map_stack(const FieldHeatMapRequest& input) {
  std::shared_ptr<const EvaluatedGrowthParameter> stack;
  std::size_t count = 0;
  for (const auto& source : input.sources) {
    if (!source.growth.parameter || count == kMaximumHeatMapGrowthLayers) continue;
    auto layer = std::make_shared<EvaluatedGrowthParameter>(*source.growth.parameter);
    layer->blend = stack ? FieldBlendMode::maximum : FieldBlendMode::replace;
    layer->below = std::move(stack);
    stack = std::move(layer);
    ++count;
  }
  return stack;
}
}  // namespace

FieldHeatMapRequest capture_field_heat_map(const Document& document,
    std::span<const Uuid> selection, Rect visible_world,
    const ImagePixelResolver& images, std::uint32_t longest_edge,
    const EvalContext::Drawings& drawings, double frame, const FieldHeatMapGrowthInputs& growth,
    std::uint32_t maximum_edge) {
  FieldHeatMapRequest result;
  EvalContext eval;
  eval.images = images;
  eval.drawings = drawings; eval.frame = frame;
  // The overlay never waits: frames still being analyzed show no movement yet.
  eval.optical_flow = [](const ImageIntent& image, const OpticalFlowAnalysisKey& key, double seconds, std::uint8_t parts) {
    const auto analysis = request_optical_flow_analysis(image.video_source, key);
    return analysis ? analysis->grid(seconds, false, parts) : nullptr;
  };
  eval.depth_ai = [images](const ImageIntent& image, const DepthAiAnalysisKey& key, double seconds) -> std::shared_ptr<const ImagePixels> {
    const auto analysis = image.video ? request_depth_ai_analysis(image.video_source, key) : request_depth_ai_analysis(images(image), key);
    return analysis ? analysis->pixels(seconds, false) : nullptr;
  };
  if (visible_world.empty() || !std::isfinite(visible_world.x) ||
      !std::isfinite(visible_world.y) || !std::isfinite(visible_world.width) ||
      !std::isfinite(visible_world.height)) return result;
  for (const auto& id : selection) {
    const auto* field = document.find_field(id);
    if (!field || !field->enabled || field->kind == FieldKind::index || field->kind == FieldKind::time || field->kind == FieldKind::sound ||
        field->kind == FieldKind::random || field->kind == FieldKind::selection_set || field->kind == FieldKind::particle_property) continue;
    const auto world = document.world_matrix(id);
    const auto to_field = world ? inverse(*world) : std::nullopt;
    if (!to_field) continue;
    FieldHeatMapSource source{*field, *world};
    if (field->kind == FieldKind::growth) {
      source.growth.parameter = growth_reveal_parameter(eval, document, *field, growth);
      if (!source.growth.parameter) continue;
    }
    if (field->kind == FieldKind::point) {
      if (!field->point_reference) continue;
      source.points=prepare_point_field(eval,document,*field->point_reference,field->population.include_handles);
      const auto* board=document.owning_artboard(id);
      const auto to_board=inverse(board?affine_from(board->transform):AffineTransform{});
      if (!source.points || !to_board) continue;
      source.point_to_artboard=*to_board;
    }
    if (field->kind == FieldKind::object) {
      // The displayed frame's own tracks give keyed motion; the overlay shows the Mask signal.
      auto objects = eval;
      objects.authored = &document; objects.sampled = &document;
      const auto* board = document.owning_artboard(id);
      source.objects = {PreparedObjectField::prepare(objects, document, *field, {},
          board ? affine_from(board->transform) : AffineTransform{}, frame, true), document.mutation_revision(), frame, {}};
      if (!source.objects.prepared) continue;
      for (const auto& object : field->object_sources)
        source.objects.worlds.push_back(document.world_matrix(object).value_or(AffineTransform{}));
    }
    if (field->kind == FieldKind::curvature) {
      const auto* board = document.owning_artboard(id);
      source.curvature.prepared = PreparedCurvatureField::prepare(eval, document, *field, {},
          board ? affine_from(board->transform) : AffineTransform{});
      if (!source.curvature.prepared) continue;
    }
    if (field->kind == FieldKind::path && field->path_reference) {
      // Curve data reads the curve in world units; Influence in the Field's own.
      const bool curve_data = field->path_data.output != PathFieldOutput::influence;
      const auto path = path_field_curve_reference(eval, document, *field->path_reference,
          curve_data ? AffineTransform{} : *to_field);
      if (!path) continue;
      source.path = *path;
      source.path_to_field = {};
    }
    if (field->kind == FieldKind::image || field->kind == FieldKind::color_range || field->kind == FieldKind::depth_ai) {
      const auto image = prepare_image_field(eval, document, {}, *field, frame);
      if (!image.pixels && !image.paint) continue;
      source.image = image.pixels;
      source.paint = image.paint;
      source.world_to_image = image.owner_to_image;
      source.image_bounds = image.bounds;
      source.image_depth = image.depth;
    }
    if (field->kind == FieldKind::optical_flow) source.optical_flow = prepare_optical_flow_field(eval, document, {}, *field, frame);
    if (field_accepts_parameter_inputs(field->kind) && !field->fields.empty())
      if (auto parameters = prepare_field_stack_sampler(eval, document, {}, field->fields, true)) {
        source.parameters.sampler = std::make_shared<const FieldStackSampler>(std::move(parameters));
        source.parameters.revision = document.mutation_revision();
        source.parameters.frame = frame;
        visit_field_sources(document, *field, [&](const FieldIntent& nested) {
          source.parameters.sources.emplace_back(nested, document.world_matrix(nested.id).value_or(AffineTransform{}));
        });
      }
    result.sources.push_back(std::move(source));
  }
  if (result.sources.empty()) return result;
  result.world_bounds = visible_world;
  // Bound total source samples as well as texture size. Preserve viewport aspect.
  const double edge = std::max(1.0, std::clamp(longest_edge, 1u, std::clamp(maximum_edge, 1u, kFieldHeatMapMaximumEdge)) /
      std::sqrt(static_cast<double>(result.sources.size())));
  const double scale = edge / std::max(visible_world.width, visible_world.height);
  result.width = std::max(1u, static_cast<std::uint32_t>(visible_world.width * scale));
  result.height = std::max(1u, static_cast<std::uint32_t>(visible_world.height * scale));
  return result;
}

std::shared_ptr<const FieldHeatMap> sample_field_heat_map(
    const FieldHeatMapRequest& input, std::stop_token cancellation, std::uint32_t maximum_edge, bool raster_only) {
  const auto edge = std::clamp(maximum_edge, 1u, kFieldHeatMapMaximumEdge);
  if (input.sources.empty() || !input.width || !input.height ||
      input.width > edge || input.height > edge || cancellation.stop_requested()) return {};
  if (!raster_only && input.sources.size() == 1 && input.sources.front().curvature.prepared &&
      identity_field_remap(input.sources.front().field.remap)) return curvature_heat_map(input);
  std::vector<PreparedField> fields;
  fields.reserve(input.sources.size());
  // A Data Source Field varies per clone, not across the canvas: it shows as full strength (9.5).
  bool full_strength = false;
  for (const auto& source : input.sources) {
    if (cancellation.stop_requested()) return {};
    if (source.growth.parameter) continue;
    if (source.field.kind == FieldKind::data_source) {
      full_strength = true;
      continue;
    }
    PreparedField prepared{&source.field, {}, source.world};
    prepared.world = source.world;
    if (source.parameters.sampler) prepared.parameters = *source.parameters.sampler;
    prepared.points=source.points;prepared.point_to_artboard=source.point_to_artboard;
    prepared.object = source.objects.prepared;
    prepared.curvature = source.curvature.prepared;
    // Curve data shows what a Mask reads: its signal faded by distance.
    if (source.path && source.field.path_data.output != PathFieldOutput::influence)
      prepared.path_data = PreparedPathField::from_path(*source.path, source.field, {}, {});
    else if (source.path) prepared.reference = path_field_reference(*source.path, source.path_to_field, source.field);
    prepared.image = {source.image, source.paint, source.world_to_image, source.image_bounds, source.image_depth};
    prepared.optical_flow = source.optical_flow;
    fields.push_back(std::move(prepared));
  }
  auto result = std::make_shared<FieldHeatMap>();
  result->world_bounds = input.world_bounds;
  result->width = input.width;
  result->height = input.height;
  result->growth = growth_heat_map_stack(input);
  if (full_strength) {
    result->alpha.assign(static_cast<std::size_t>(input.width) * input.height, 255);
    return result;
  }
  if (fields.empty()) return result;
  result->alpha.resize(static_cast<std::size_t>(input.width) * input.height);
  for (std::uint32_t y = 0; y < input.height; ++y) {
    for (std::uint32_t x = 0; x < input.width; ++x) {
      if (cancellation.stop_requested()) return {};
      const Point world{input.world_bounds.x + (x + 0.5) * input.world_bounds.width / input.width,
                        input.world_bounds.y + (y + 0.5) * input.world_bounds.height / input.height};
      double influence{};
      for (const auto& field : fields) {
        influence = std::max(influence, field_source_sample(field, world, 0, {}, {}).value_or(0.0));
        if (influence >= 1.0) break;
      }
      result->alpha[static_cast<std::size_t>(y) * input.width + x] =
          static_cast<std::uint8_t>(std::lround(clamp01(influence) * 255.0));
    }
  }
  return result;
}
