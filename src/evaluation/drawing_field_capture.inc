std::optional<EvaluatedScene> RectangleEvaluator::capture_reference_scene(Document sampled,
    const Uuid& source, const Uuid& consumer, double frame, std::string& error, const Uuid* solving_field) const {
  const auto* board = sampled.owning_artboard(source);
  if (!board || !sampled.object_of(source) || appearance_probe_depth_ >= 8) {
    error = "source is unavailable or cyclic"; return {};
  }
  for (std::optional<Uuid> cursor{consumer}; cursor; cursor = sampled.parent_of(*cursor))
    if (*cursor == source) { error = "source cannot contain its consumer"; return {}; }
  sampled.mutable_object_of(source)->visibility = Visibility::on;
  RectangleEvaluator capture;
  capture.quality_ = quality_;
  capture.image_pixels_ = image_pixels_; capture.sound_audio_ = sound_audio_; capture.data_tables_ = data_tables_;
  capture.trim_frame_ = frame;
  capture.available_font_families_ = available_font_families_;
  capture.font_environment_generation_ = font_environment_generation_;
  capture.output_fonts_ = output_fonts_;
  capture.appearance_probe_depth_ = appearance_probe_depth_ + 1;
  capture.appearance_probe_renderer_ = appearance_probe_renderer_;
  capture.solving_fields_ = solving_fields_;
  if (solving_field) {
    capture.solving_fields_.push_back(*solving_field);
    capture.capture_keeps_nonfatal_ = true;
  }
  // The calling walk's inputs, timed at `frame` on the visible copy; diagnostics are discarded.
  EvalDiagnostics diagnostics;
  auto eval = eval_context();
  if (!eval.authored) eval.authored = &sampled;
  eval.sampled = &sampled; eval.frame = frame; eval.diagnostics = &diagnostics;
  eval.audio = [this](const auto& input) { return sound_audio(input); };
  eval.drawings = [&capture](const Document& input, const Uuid& id, double time, Rect& bounds) {
    return capture.drawing_field_pixels(input, id, time, bounds);
  };
  eval.rendered_sources = [&capture](const Document& input, const RenderedSourceRequest& request, std::string& failure) {
    return capture.rendered_field_source(input, request, failure);
  };
  EvaluationMetrics metrics;
  std::optional<EvaluationWarning> warning, nonfatal;
  std::optional<Rect> dirty;
  EvaluatedScene scene;
  if (!capture.rebuild_scene(eval, sampled, board->id, metrics, warning, nonfatal, dirty,
          &source, nullptr, &scene, &consumer) || warning || (nonfatal && !solving_field)) {
    error = warning ? warning->detail : nonfatal ? nonfatal->detail : "source could not be evaluated";
    return {};
  }
  return scene;
}

std::shared_ptr<const ImagePixels> RectangleEvaluator::drawing_field_pixels(const Document& document,
    const Uuid& source, double frame, Rect& bounds) const {
  if (!appearance_probe_renderer_ || appearance_probe_depth_ >= 8) return {};
  if (!appearance_probe_cache_) appearance_probe_cache_ = std::make_shared<AppearanceProbeCache>();
  auto& entries = appearance_probe_cache_->drawings;
  for (const auto& entry : entries)
    if (entry.document == document.id() && entry.source == source && entry.frame == frame &&
        entry.revision == document.mutation_revision()) { bounds = entry.bounds; return entry.pixels; }
  std::string error;
  auto scene = capture_reference_scene(document, source, {}, frame, error);
  if (!scene) return {};
  for (auto& entry : entries)
    if (entry.document == document.id() && entry.source == source && same_reference_scene(*entry.scene, *scene)) {
      entry.revision = document.mutation_revision(); entry.frame = frame;
      bounds = entry.bounds; return entry.pixels;
    }
  std::optional<Rect> extent;
  for (const auto& item : scene->items) if (item.paint_visible) {
    const auto& r = item.visual_bounds;
    if (!(r.width > 0 && r.height > 0)) continue;
    if (!extent) extent = r;
    else {
      const double x = std::min(extent->x, r.x), y = std::min(extent->y, r.y);
      *extent = {x, y, std::max(extent->x + extent->width, r.x + r.width) - x,
          std::max(extent->y + extent->height, r.y + r.height) - y};
    }
  }
  auto pixels = std::make_shared<ImagePixels>();
  bounds = extent.value_or(Rect{});
  if (extent) {
    // One sample/document unit, coarsened to a bounded, camera-independent grid.
    const double scale = std::min(1.0, 256.0 / std::max(bounds.width, bounds.height));
    pixels->width = static_cast<std::uint32_t>(std::clamp(std::ceil(bounds.width * scale), 1.0, 256.0));
    pixels->height = static_cast<std::uint32_t>(std::clamp(std::ceil(bounds.height * scale), 1.0, 256.0));
    std::vector<Point> positions; positions.reserve(std::size_t(pixels->width) * pixels->height);
    for (std::uint32_t y = 0; y < pixels->height; ++y)
      for (std::uint32_t x = 0; x < pixels->width; ++x)
        positions.push_back({bounds.x + (x + .5) * bounds.width / pixels->width,
            bounds.y + (y + .5) * bounds.height / pixels->height});
    const auto result = appearance_probe_renderer_(*scene, positions);
    if (result.warning || result.colors.size() != positions.size()) return {};
    pixels->half_rgba.reserve(result.colors.size());
    for (const auto& color : result.colors) {
      const auto linear = color_in_space(color, ColorSpace::linear_srgb);
      pixels->half_rgba.push_back(float_to_half_pixel({float(linear.red * linear.alpha), float(linear.green * linear.alpha),
          float(linear.blue * linear.alpha), float(linear.alpha)}));
    }
  }
  if (entries.size() == 8) entries.erase(entries.begin());
  entries.push_back({document.id(), source, document.mutation_revision(), frame, bounds, pixels,
      std::make_shared<const EvaluatedScene>(std::move(*scene))});
  return pixels;
}
