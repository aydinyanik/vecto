const auto draw_entries = [&](SkCanvas& canvas,
                              const std::vector<core::EvaluatedAppearanceEntry>& entries) {
  canvas.save();
  canvas.scale(static_cast<float>(raster_scale), static_cast<float>(raster_scale));
  canvas.translate(static_cast<float>(-bounds.x), static_cast<float>(-bounds.y));
  SkPaint paint;
  for (const auto& original_entry : entries) {
    const auto category = original_entry.kind == core::AppearanceEntryKind::fill ? core::MaskTarget::fill : core::MaskTarget::stroke;
    auto coverage = mask_stack(category, original_entry.entry, core::MaskPlacement::output);
    auto entry = original_entry;
    if (coverage) entry.blend_mode = core::BlendMode::normal;
    MaskedAppearanceLayer mask_layer(canvas, std::move(coverage), original_entry.blend_mode);
    SkAutoCanvasRestore entry_restore(&canvas, true);
    apply_item_clip(canvas, item, metrics, &entry);
    if (draw_path_length_stroke(canvas, item, entry, metrics)) continue;
    apply_entry_paint(entry, item, canvas, paint, quality, metrics);
    const auto& path = cached_sk_path(item.path, metrics);
    if (entry.kind == core::AppearanceEntryKind::stroke &&
        draw_mesh_stroke(canvas, path, paint, entry.stroke_alignment,
            item.independent_stroke_contours, metrics)) continue;
    const bool aligned = entry.kind == core::AppearanceEntryKind::stroke &&
        entry.stroke_alignment != core::StrokeAlignment::center;
    if (aligned) {
      canvas.save();
      canvas.clipPath(path, entry.stroke_alignment == core::StrokeAlignment::inside
          ? SkClipOp::kIntersect : SkClipOp::kDifference, true);
    }
    const bool mesh_drawn = entry.kind == core::AppearanceEntryKind::fill &&
        draw_material_parameter_mesh(canvas, entry.material_mesh.get(),
                                     item.path, paint, metrics);
    if (!mesh_drawn) {
      canvas.drawPath(path, paint);
      ++metrics.draw_calls;
    }
    if (aligned) canvas.restore();
  }
  canvas.restore();
};
