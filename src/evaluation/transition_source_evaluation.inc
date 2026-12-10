namespace {
void bind_transition_sources(const EvalContext& eval, const Document& document, std::vector<EvaluatedStyleProgram>& styles,
                             EvaluationQuality quality, const ImagePixelResolver& images) {
  for (auto& style : styles) for (auto& effect : style.effects) {
    if (effect.type != EffectType::transition) continue;
    effect.transition_segments.clear();
    effect.transition_even_odd = false;
    effect.transition_image.reset();
    effect.warning.reset();
    if (!effect.enabled) continue;
    const auto& settings = effect.transition;
    if (settings.mode == TransitionMode::luma && settings.luma == TransitionLuma::image) {
      const auto* image = effect.transition_luma_source ? document.raster.find_image(*effect.transition_luma_source) : nullptr;
      if (image && images) effect.transition_image = images(*image);
      if ((!effect.transition_image || !has_cpu_pixels(*effect.transition_image)) &&
          (!effect.transition_luma_source || !document.find_fx_branch_source(*effect.transition_luma_source)))
        effect.warning = "Transition Luma needs an available Image map";
    }
    if (settings.mode != TransitionMode::shape || settings.shape != TransitionShape::custom) continue;
    const auto path = effect.transition_shape_source
        ? evaluated_curve_reference(eval, document, *effect.transition_shape_source, {}, quality) : nullptr;
    if (!path || path->elements.empty()) {
      effect.warning = "Transition Custom Shape needs an evaluated curve";
      continue;
    }
    // A reusable control shape is fitted to the effect frame. Its evaluated
    // rotation/shear affect the silhouette; its scene translation is irrelevant.
    const AffineTransform world{};
    effect.transition_even_odd = path->fill_rule == FillRule::even_odd;
    const auto bounds = transformed_bounds(path->bounds, world);
    const double extent = std::max({bounds.width, bounds.height, 1.0e-9});
    const AffineTransform normalize{1 / extent, 0, 0, 1 / extent,
        -(bounds.x + bounds.width * .5) / extent, -(bounds.y + bounds.height * .5) / extent};
    std::vector<CanonicalPath> contours;
    for (const auto& element : path->elements) {
      if (element.verb == PathVerb::move) contours.emplace_back();
      if (!contours.empty()) contours.back().elements.push_back(element);
    }
    const std::size_t budget = quality == EvaluationQuality::interactive ? 48 :
        quality == EvaluationQuality::preview ? 96 : 128;
    if (contours.empty() || contours.size() * 3 > budget) {
      effect.warning = "Transition Custom Shape exceeds the current quality's contour budget";
      continue;
    }
    const auto per_contour = budget / contours.size();
    for (const auto& contour : contours) {
      const bool closed = contour.elements.back().verb == PathVerb::close;
      const auto dense = flatten_path_blur_source(contour, compose(normalize, world), quality);
      const auto count = std::min(dense.size(), per_contour);
      for (std::size_t i = 0; i < count; ++i) {
        const auto first = i * dense.size() / count;
        const auto last = (i + 1) * dense.size() / count - 1;
        effect.transition_segments.push_back({dense[first].from, dense[last].to, closed});
      }
    }
    if (effect.transition_segments.empty()) effect.warning = "Transition Custom Shape is empty";
  }
}
} // namespace
