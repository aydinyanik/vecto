// Included in the Echo evaluator's anonymous namespace.
DrawItem filter_echo_owner(const EvaluatedScene& scene, const EvaluatedPaintScope& scope) {
  DrawItem item;
  item.owner = item.source = scope.owner;
  if (scope.begin < scope.end) item.artboard_owner = scene.items[scope.begin].artboard_owner;
  else if (scene.layers_3d) {
    const auto index = static_cast<std::size_t>(&scope - scene.paint_scopes.data());
    const auto nested = layer_3d_capture_scopes(scene, index);
    for (const auto& layer : scene.layers_3d->layers)
      if (layer.boundary_scope == index || std::ranges::find(nested, layer.boundary_scope) != nested.end()) {
        item.artboard_owner = layer.key.artboard; break;
      }
  }
  if (item.artboard_owner.empty() && !scene.artboards.empty()) item.artboard_owner = scene.artboards.front().id;
  item.local_bounds = scope.input_bounds;
  item.visual_bounds = scope.visual_bounds;
  item.style_program = scope.filters;
  item.reached_artwork_input = scope.reaches_artwork;
  return item;
}
DrawItem historical_filter_input(const EvaluatedScene& scene, std::size_t scope_index,
                                const EvaluatedEffect& effect, bool strip = true) {
  const auto& scope = scene.paint_scopes[scope_index];
  auto item = filter_echo_owner(scene, scope);
  auto input = std::make_shared<EvaluatedScene>();
  input->paint_identity = std::make_shared<const std::uint8_t>(0);
  input->quality = scene.quality;
  input->full_redraw = false;
  input->items = std::vector<DrawItem>(scene.items.begin() + scope.begin, scene.items.begin() + scope.end);
  Layer3DSceneRemap remap;
  remap.items.resize(scene.items.size()); remap.paint_scopes.resize(scene.paint_scopes.size());
  for (std::size_t i = scope.begin; i < scope.end; ++i) remap.items[i] = i - scope.begin;
  const auto strip_temporal = [&](auto& styles) {
    for (auto& style : styles) {
      for (auto& fx : style.effects)
        if ((fx.type == EffectType::auto_gain && fx.auto_gain.use_reference_frame) || fx.type == EffectType::echo || fx.type == EffectType::motion_blur || fx.type == EffectType::temporal_shift || fx.type == EffectType::datamosh || fx.type == EffectType::organic_flow || fx.type == EffectType::ink_bleed || is_grid_simulation(fx.type) || fx.type == EffectType::video_denoise || fx.type == EffectType::deflicker) {
          fx.enabled = false; fx.echo_samples.clear(); fx.motion_blur_layers = {}; fx.temporal_samples.clear(); fx.temporal_ready = false;
          fx.motion_blur_snapshots.clear();
          fx.datamosh_source.reset();
        } else if (fx.type == EffectType::nan_cleanup && fx.nan_cleanup.method == NanCleanupMethod::frames) {
          // A captured frame repairs its own defects without reading further frames.
          fx.nan_cleanup.method = NanCleanupMethod::neighbors; fx.temporal_samples.clear();
        }
      std::erase_if(style.entries.edit(), [&](const auto& entry) {
        return (effect.echo_content == EchoContent::fill_only && entry.kind == AppearanceEntryKind::stroke) ||
            (effect.echo_content == EchoContent::stroke_only && entry.kind == AppearanceEntryKind::fill);
      });
    }
  };
  for (auto& child : input->items) {
    if (strip) strip_temporal(child.style_program);
    const auto excluded = [&](const auto& entry) {
      return (effect.echo_content == EchoContent::fill_only && entry.kind == AppearanceEntryKind::stroke) ||
          (effect.echo_content == EchoContent::stroke_only && entry.kind == AppearanceEntryKind::fill);
    };
    std::erase_if(child.appearance_program.edit(), excluded);
    std::erase_if(child.appearance_layers.edit(), excluded);
    if (effect.echo_content == EchoContent::stroke_only) child.image_pixels.reset();
    child.composite_scopes.clear();
  }
  for (const auto i : layer_3d_capture_scopes(scene, scope_index)) {
    auto nested = scene.paint_scopes[i];
    remap.paint_scopes[i] = input->paint_scopes.size();
    nested.begin -= scope.begin; nested.end -= scope.begin;
    if (strip) strip_temporal(nested.filters);
    input->paint_scopes.push_back(std::move(nested));
  }
  // Tight transparent pseudo-board supplies only evaluated input, not the real
  // artboard backdrop. Its transform is removed by the usual world-space draw.
  EvaluatedArtboard board;
  board.id = item.artboard_owner;
  board.width = scope.input_bounds.width; board.height = scope.input_bounds.height;
  board.transform.position = {scope.input_bounds.x, scope.input_bounds.y};
  board.world_bounds = input->artboard_bounds = scope.input_bounds;
  board.color = Color{0,0,0,0};
  input->artboards.push_back(board);
  remap.retained_artboards.push_back(board.id);
  remap_layer_3d_capture(scene, *input, remap);
  item.filter_input = std::move(input);
  return item;
}
