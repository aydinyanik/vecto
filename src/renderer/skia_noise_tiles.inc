// Noise is pointwise: keep its full owner bounds for sampling, but rasterize only
// visible, object-anchored tiles. Reuse the retained-artwork tile/cache approach
// so camera translation never changes pixels or keys of an existing tile.
// A Material texture (MAT-013) renders whole, never as view tiles.
if (!tile_bounds && !wrap && !material_texture && (bounds.width * raster_scale > 512 || bounds.height * raster_scale > 512)) {
  bool has_noise{}, pointwise = true;
  for (const auto& style : item.style_program) for (const auto& effect : style.effects) {
    if (!effect_is_active(effect)) continue;
    if (effect.type == core::EffectType::noise) has_noise = true;
    else if (effect.type != core::EffectType::group && effect.type != core::EffectType::fx_graph) pointwise = false;
  }
  // Other filters can depend on pixels outside a tile (blur, distortion, etc.).
  if (has_noise && pointwise) {
    // Reserve the item's playback address even when no tile intersects the clip.
    PlaybackEffect tiles(0, 0);
    const auto visible = target.getLocalClipBounds();
    const double left = std::max(bounds.x, double(visible.left()));
    const double top = std::max(bounds.y, double(visible.top()));
    const double right = std::min(bounds.x + bounds.width, double(visible.right()));
    const double bottom = std::min(bounds.y + bounds.height, double(visible.bottom()));
    if (right <= left || bottom <= top) { tiles.retain_children(); return true; }
    // A tile's raster is its own texels, the two-pixel gutters on both sides and at most one
    // texel of grid snap: 512 at most. The playback cache keeps one F16 texture per tile and
    // frame, and Ganesh gives each its own allocation. Above 2 MiB the driver backs such an
    // allocation with whole 2 MiB pages (measured on NVIDIA), so a 516 px tile held 4 MiB of
    // video memory where a 512 px one holds 2 MiB.
    constexpr double kTileTexels = 512.0 - 2.0 * 2.0 - 1.0;
    const double step = kTileTexels / raster_scale;
    const auto first_x = std::int64_t(std::floor(left / step)), last_x = std::int64_t(std::ceil(right / step));
    const auto first_y = std::int64_t(std::floor(top / step)), last_y = std::int64_t(std::ceil(bottom / step));
    // Visible tiles are child dependencies; a pan may change their set/order.
    // Rotated or skewed tiles cannot snap to device pixels. An antialiased shared edge
    // gives both neighbors partial coverage, and the backdrop shows through. Assign
    // each pixel center to exactly one tile instead, with the same half-open edges.
    // Interpolated local coordinates differ per tile quad and could put an edge pixel
    // in both tiles or neither, so snap to the shared device pixel center first.
    static const auto core_mask = SkRuntimeEffect::MakeForShader(SkString(R"(
      uniform float4 core;
      uniform float4 device_x, device_y, device_w, owner_x, owner_y, owner_w;
      half4 main(float2 p) {
        float3 l = float3(p, 1);
        float3 d = float3(floor(float2(dot(device_x.xyz, l), dot(device_y.xyz, l)) /
                                dot(device_w.xyz, l)) + 0.5, 1);
        float2 q = float2(dot(owner_x.xyz, d), dot(owner_y.xyz, d)) / dot(owner_w.xyz, d);
        return half4(q.x >= core.x && q.x < core.z && q.y >= core.y && q.y < core.w ? 1.0 : 0.0);
      }
    )"));
    if (!core_mask.effect) throw std::runtime_error(std::string("Noise tile mask shader: ") + core_mask.errorText.c_str());
    SkMatrix to_owner;
    const bool invertible = device.invert(&to_owner);
    for (auto y = first_y; y < last_y; ++y) for (auto x = first_x; x < last_x; ++x) {
      const double x0 = std::max(bounds.x, x * step), y0 = std::max(bounds.y, y * step);
      const double x1 = std::min(bounds.x + bounds.width, (x + 1) * step);
      const double y1 = std::min(bounds.y + bounds.height, (y + 1) * step);
      const core::Rect tile{x0, y0, x1 - x0, y1 - y0};
      target.save();
      // The renderer supplies two-pixel gutters; clip the core to avoid blending
      // translucent input twice where neighboring tiles overlap. Object edges stay
      // with the tile's own coverage, so the clip extends past them.
      const double outside = step;
      const auto edge = SkRect::MakeLTRB(
          static_cast<float>(x0 > bounds.x ? x0 : x0 - outside),
          static_cast<float>(y0 > bounds.y ? y0 : y0 - outside),
          static_cast<float>(x1 < bounds.x + bounds.width ? x1 : x1 + outside),
          static_cast<float>(y1 < bounds.y + bounds.height ? y1 : y1 + outside));
      if (device.preservesAxisAlignment()) {
        // Surfaces that always antialias (Dynamic MSAA) give both neighbors partial
        // coverage of a fractional shared edge, leaving a visible seam. Snap interior
        // edges to device pixels.
        const auto local = target.getLocalToDevice();
        target.resetMatrix();
        target.clipRect(SkRect::Make(device.mapRect(edge).round()));
        target.setMatrix(local);
      } else if (invertible) {
        std::array<float, 28> uniforms{edge.left(), edge.top(), edge.right(), edge.bottom()};
        for (int i = 0; i < 9; ++i) {
          uniforms[4 + i / 3 * 4 + i % 3] = device[i];
          uniforms[16 + i / 3 * 4 + i % 3] = to_owner[i];
        }
        target.clipShader(core_mask.effect->makeShader(SkData::MakeWithCopy(uniforms.data(), sizeof(uniforms)), {}));
      }
      const bool painted = draw_live_effect_region(target, item, quality, metrics,
          force_raster, supplied_input, input_identity, input_index, &tile, source_grid, scope_sources, nullptr);
      target.restore();
      if (!painted) return false;
    }
    tiles.retain_children();
    return true;
  }
}
