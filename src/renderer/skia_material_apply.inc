template <typename Entry>
void apply(const Entry& entry, const core::DrawItem& item, SkCanvas& canvas,
           SkPaint& paint, core::EvaluationQuality quality,
           SceneDrawMetrics& metrics) {
  static const bool sdf_effect_warmed = sdf_material_effect(core::GradientExtendMode::pad) != nullptr;
  (void)sdf_effect_warmed;
  if (entry.kind == core::AppearanceEntryKind::fill &&
      entry.material.type == core::FillMaterialType::index_gradient) {
    const auto& m = entry.material;
    set_working_color(paint, geometry::to_document_color(core::sample_index_gradient(
        m.stops, item.member_index, item.member_count, core::gradient_ramp_window(m), m.index_spacing,
        m.index_reverse, m.extend, m.interpolation, m.longest_hue_route)));
    return;
  }
  if (entry.kind == core::AppearanceEntryKind::fill &&
      entry.material.type == core::FillMaterialType::data_gradient) {
    if (auto shader = data_gradient_shader(entry.material, item.data_field.get())) {
      paint.setColor(SK_ColorWHITE);
      paint.setShader(std::move(shader));
      ++metrics.material_shader_updates;
      return;
    }
    // No channel on this item: the ramp's Min color, as everywhere else.
    set_working_color(paint, geometry::to_document_color(
        core::sample_data_fill_material(entry.material, entry.material.data_low)));
    return;
  }
  if (entry.kind == core::AppearanceEntryKind::fill && entry.material.type == core::FillMaterialType::curvature) {
    sk_sp<SkShader> shader;
    const auto device = canvas.getLocalToDeviceAs3x3();
    const double device_scale = std::sqrt(std::abs(double(device.getScaleX()) * device.getScaleY() -
                                                   double(device.getSkewX()) * device.getSkewY()));
    if (auto coordinate = curvature_coordinate_shader(entry.material, item, material_geometry(entry, item),
                                                      entry.sdf_sources, quality, device_scale))
      shader = ramp_coordinate_shader(entry.material, std::move(coordinate));
    if (shader) {
      paint.setColor(SK_ColorWHITE);
      paint.setShader(std::move(shader));
      ++metrics.material_shader_updates;
      return;
    }
    // Nothing to analyse: the ramp's no-influence color (start, or the Signed midpoint).
    set_working_color(paint, geometry::to_document_color(core::sample_curvature_fill_material(entry.material, 0.0, 0.0)));
    return;
  }
  if (entry.kind == core::AppearanceEntryKind::fill && entry.material.type == core::FillMaterialType::thickness) {
    auto values = thickness_values_shader(entry.material, item, material_geometry(entry, item), entry.sdf_sources, canvas);
    if (values.failed) ++metrics.material_mapping_fallbacks;
    if (auto shader = thickness_ramp_shader(entry.material, std::move(values))) {
      paint.setColor(SK_ColorWHITE);
      paint.setShader(std::move(shader));
      ++metrics.material_shader_updates;
      return;
    }
    // Nothing to measure: the ramp's Min color, as everywhere else.
    set_working_color(paint, geometry::to_document_color(
        core::sample_thickness_fill_material(entry.material, entry.material.thickness.min_thickness)));
    return;
  }
  if (entry.kind == core::AppearanceEntryKind::fill && entry.material.type == core::FillMaterialType::pattern) {
    sk_sp<SkShader> shader;
    if constexpr (requires { entry.pattern_tile; })
      shader = pattern_material_shader(canvas, entry.pattern_tile, entry.material, item.world_matrix, metrics);
    paint.setShader(shader);
    paint.setColor(shader ? SK_ColorWHITE : SK_ColorTRANSPARENT);
    if (shader) ++metrics.material_shader_updates;
    return;
  }
  if constexpr (requires { entry.path_length_material; }) {
    if (entry.kind == core::AppearanceEntryKind::stroke && entry.path_length_material &&
        entry.path_length_material->mode == core::PathGradientMode::index) {
      const auto& m = *entry.path_length_material;
      set_working_color(paint, geometry::to_document_color(core::sample_index_gradient(
          m.stops, item.member_index, item.member_count, core::gradient_ramp_window(m), m.index_spacing,
          m.reverse, m.extend, m.interpolation, m.longest_hue_route)));
      return;
    }
  }
  if constexpr (requires { entry.blend_paint; }) {
    if (entry.kind == core::AppearanceEntryKind::fill && entry.blend_paint) {
      if (auto shader = runtime_blend_paint_shader(
              *entry.blend_paint, quality, canvas)) {
        paint.setColor(SK_ColorWHITE);
        paint.setShader(std::move(shader));
        ++metrics.material_shader_updates;
        return;
      }
    }
  }
  if (entry.material.type == core::FillMaterialType::solid) {
    set_working_color(paint, core::particle_paint_color(item, entry.color));
    return;
  }
  if (entry.material.type == core::FillMaterialType::unknown ||
      (entry.material.type != core::FillMaterialType::freeform_gradient && entry.material.stops.empty()) ||
      (entry.material.type != core::FillMaterialType::sdf_gradient &&
       entry.mapping_bounds.empty())) {
    paint.setShader(nullptr);
    paint.setColor(SK_ColorTRANSPARENT);
    return;
  }
  if (auto shader = runtime_material_shader(
          entry.material, entry.color, entry.mapping_bounds, entry.mapping_world,
          quality, canvas)) {
    paint.setColor(SK_ColorWHITE);
    paint.setShader(std::move(shader));
    ++metrics.material_shader_updates;
    return;
  }
  if (entry.material.type != core::FillMaterialType::sdf_gradient &&
      entry.material.type != core::FillMaterialType::freeform_gradient)
    throw std::runtime_error("GPU gradient shader creation failed");
  auto& retained = cache();
  const auto geometry = material_geometry(entry, item);
  const core::Rect raster_bounds = entry.material_mesh
      ? entry.material_mesh->rest_domain
      : geometry ? geometry->bounds : item.local_bounds;
  const auto raster_dimensions = material_raster_dimensions(
      raster_bounds, entry.material, quality);
  const bool wants_sdf_distance_field =
      entry.material.type == core::FillMaterialType::sdf_gradient &&
      entry.material.stops.size() <= 256U;
  const core::AffineTransform cache_world =
      entry.material.mapping_space == core::MappingSpace::world
          ? entry.mapping_world : core::AffineTransform{};
  const auto matches = [&](const MaterialTile& value) {
    if (!value.sdf_distance_field && value.cmyk_identity != core::cmyk_conversion_identity()) return false;
    if (!value.image || value.raster_bounds != raster_bounds ||
        value.image->width() != raster_dimensions.width ||
        value.image->height() != raster_dimensions.height) return false;
    if (entry.material.type != core::FillMaterialType::sdf_gradient)
      return value.material == entry.material && value.solid == entry.color &&
          value.mapping_bounds == entry.mapping_bounds && value.world == cache_world &&
          value.quality == quality;
    if (value.material.type != core::FillMaterialType::sdf_gradient ||
        value.sdf_distance_field != wants_sdf_distance_field) return false;
    if (!wants_sdf_distance_field && value.material != entry.material) return false;
    if (wants_sdf_distance_field &&
        !same_sdf_distance_geometry(value.material, entry.material)) return false;
    if (!entry.material.sdf_source) return value.geometry.lock() == geometry;
    if (value.sdf_sources.size() != entry.sdf_sources.size()) return false;
    for (std::size_t index = 0; index < value.sdf_sources.size(); ++index)
      if (value.sdf_sources[index].path.lock() != entry.sdf_sources[index].path ||
          value.sdf_sources[index].source_to_local !=
              entry.sdf_sources[index].source_to_local) return false;
    return true;
  };
  const auto find_match = [&] {
    const auto reverse = std::find_if(retained.entries.rbegin(),
                                      retained.entries.rend(), matches);
    if (reverse == retained.entries.rend()) return retained.entries.end();
    auto normal = reverse.base();
    return --normal;
  };
  auto found = find_match();
  if (found == retained.entries.end()) {
    ++metrics.material_tile_cache_misses;
    bool sdf_distance_field{};
    float sdf_distance_scale{1.0F};
    std::size_t bytes{};
    auto image = build_tile(entry.material, entry.color, raster_bounds,
                            entry.mapping_bounds, entry.mapping_world, quality,
                            geometry, entry.sdf_sources, raster_dimensions,
                            sdf_distance_field, sdf_distance_scale, bytes, metrics);
    if (!image) {
      paint.setShader(nullptr);
      paint.setColor(SK_ColorTRANSPARENT);
      return;
    }
    std::vector<CachedSdfSource> cached_sources;
    cached_sources.reserve(entry.sdf_sources.size());
    for (const auto& source : entry.sdf_sources)
      cached_sources.push_back({source.path, source.source_to_local});
    retained.entries.push_back({entry.material, entry.color, raster_bounds,
        entry.mapping_bounds, cache_world, quality,
        entry.material.type == core::FillMaterialType::sdf_gradient &&
                !entry.material.sdf_source
            ? std::weak_ptr<const core::CanonicalPath>{geometry}
            : std::weak_ptr<const core::CanonicalPath>{},
        std::move(cached_sources), sdf_distance_field, sdf_distance_scale,
        std::move(image), bytes, ++retained.sequence, core::cmyk_conversion_identity()});
    retained.bytes += bytes;
    found = retained.entries.end() - 1;
  } else {
    ++metrics.material_tile_cache_hits;
    found->sequence = ++retained.sequence;
  }
  constexpr std::size_t budget = 8U * 1024U * 1024U;
  while (retained.bytes > budget || retained.entries.size() > 4096U) {
    const auto victim = std::ranges::min_element(
        retained.entries, {}, [](const MaterialTile& value) { return value.sequence; });
    if (victim == retained.entries.end()) break;
    retained.bytes -= victim->bytes;
    retained.entries.erase(victim);
    ++metrics.material_tile_cache_evictions;
  }
  found = find_match();
  if (found == retained.entries.end()) {
    paint.setShader(nullptr);
    paint.setColor(SK_ColorTRANSPARENT);
    return;
  }
  SkMatrix image_to_local;
  image_to_local.setScaleTranslate(
      static_cast<float>(raster_bounds.width / found->image->width()),
      static_cast<float>(raster_bounds.height / found->image->height()),
      static_cast<float>(raster_bounds.x),
      static_cast<float>(raster_bounds.y));
  auto image_shader = found->image->makeShader(
      SkTileMode::kClamp, SkTileMode::kClamp,
      SkSamplingOptions(SkFilterMode::kLinear), &image_to_local);
  if (found->sdf_distance_field)
    image_shader = sdf_distance_shader(entry.material, std::move(image_shader),
                                       found->sdf_distance_scale, canvas);
  if (!image_shader) {
    paint.setShader(nullptr);
    paint.setColor(SK_ColorTRANSPARENT);
    return;
  }
  paint.setColor(SK_ColorWHITE);
  paint.setShader(std::move(image_shader));
  if (found->sdf_distance_field) ++metrics.material_shader_updates;
  metrics.material_tile_cache_entries = retained.entries.size();
  metrics.material_tile_cache_bytes = retained.bytes;
}
