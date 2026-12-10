      for (const auto& entry : paint_item.appearance_program) {
        SkAutoCanvasRestore entry_restore(&canvas, text_entry_clip);
        if (text_entry_clip) detail::apply_item_clip(canvas, paint_item, metrics, &entry);
        if (detail::draw_path_length_stroke(canvas, paint_item, entry, metrics)) continue;
        const float entry_alpha = static_cast<float>(
            (paint_item.stale ? 0.55 : 1.0) * entry.opacity * core::particle_paint_opacity(paint_item));
        if (entry.kind == core::AppearanceEntryKind::fill && !entry.tag &&
            entry.material.type == core::FillMaterialType::solid &&
            paint_item.text_paint_plan && !paint_item.text_paint_plan->batches.empty()) {
          paint.setStyle(SkPaint::kFill_Style);
          detail::apply_blend_mode(paint, entry.blend_mode);
          for (const auto& batch : paint_item.text_paint_plan->batches) {
            if (!batch.path) continue;
            set_working_color(paint, batch.color);
            paint.setAlphaf(paint.getAlphaf() * entry_alpha);
            bool cached{};
            if (entry.blend_mode == core::BlendMode::normal && text_raster_cache &&
                paint_item.text_paint_plan->batches.size() == 1 &&
                batch.kind == core::TextBatchKind::aggregate &&
                path_is_shared(batch.path.get(), true)) {
              const float alpha = static_cast<float>(
                  (paint_item.stale ? 0.55 : 1.0) * entry.opacity);
              cached = text_raster_cache->draw_solid_fill(
                  canvas, batch.path, batch.color, alpha, device_scale, metrics);
            }
            if (!cached)
              canvas.drawPath(detail::cached_sk_path(batch.path, metrics), paint);
            ++metrics.draw_calls;
          }
          continue;
        }
        // Coherent particles are raster-batched before this per-item path. A
        // rotating/tinted singleton would churn transform/color-keyed rasters;
        // draw its shared canonical vector path at the exact instance pose.
        // The same holds for a shape with its own Set Appearance fill values.
        const bool own_fill_values = paint_item.graph_appearance_values &&
            (paint_item.graph_appearance_values->fill_color || paint_item.graph_appearance_values->fill_opacity);
        if (!paint_item.particle_instance && !paint_item.particle_paint && !own_fill_values &&
            scene.quality != core::EvaluationQuality::final && text_raster_cache &&
            entry.kind == core::AppearanceEntryKind::fill && !entry.tag &&
            entry.material.type == core::FillMaterialType::solid &&
            entry.blend_mode == core::BlendMode::normal && !entry.blend_paint &&
            !entry.path_length_material && entry.sdf_sources.empty() &&
            path_is_shared(paint_item.path.get(), false) &&
            text_raster_cache->draw_solid_fill(canvas, paint_item.path, core::particle_paint_color(paint_item, entry.color),
                entry_alpha, device_scale, metrics)) {
          ++metrics.draw_calls;
          continue;
        }
        detail::apply_material_paint(entry, paint_item, canvas, paint, scene.quality, metrics);
        detail::apply_blend_mode(paint, entry.blend_mode);
        paint.setAlphaf(paint.getAlphaf() * entry_alpha);
        if (entry.kind == core::AppearanceEntryKind::stroke) {
          paint.setStyle(SkPaint::kStroke_Style);
          paint.setStrokeWidth(static_cast<SkScalar>(entry.stroke_width *
              (entry.stroke_alignment == core::StrokeAlignment::center ? 1.0 : 2.0)));
          paint.setStrokeCap(detail::sk_stroke_cap(entry.stroke_cap));
          paint.setStrokeJoin(detail::sk_stroke_join(entry.stroke_join));
          paint.setStrokeMiter(static_cast<SkScalar>(entry.miter_limit));
          if (!entry.dash_pattern.empty()) {
            std::vector<SkScalar> intervals;
            intervals.reserve(entry.dash_pattern.size() * 2U);
            for (const auto part : entry.dash_pattern)
              intervals.push_back(static_cast<SkScalar>(part));
            if ((intervals.size() & 1U) != 0U) {
              const std::size_t count = intervals.size();
              for (std::size_t index = 0; index < count; ++index) {
                const auto value = intervals[index];
                intervals.push_back(value);
              }
            }
            paint.setPathEffect(SkDashPathEffect::Make(
                SkSpan<const SkScalar>(intervals.data(), intervals.size()),
                static_cast<SkScalar>(entry.dash_offset)));
          } else {
            paint.setPathEffect(nullptr);
          }
        } else {
          paint.setStyle(SkPaint::kFill_Style);
          paint.setPathEffect(nullptr);
        }
        const auto& appearance_path = detail::cached_sk_path(paint_item.path, metrics);
        if (entry.kind == core::AppearanceEntryKind::stroke &&
            detail::draw_mesh_stroke(canvas, appearance_path, paint,
                entry.stroke_alignment, paint_item.independent_stroke_contours, metrics)) continue;
        if (!paint_item.particle_paint && entry.kind == core::AppearanceEntryKind::stroke && text_raster_cache &&
            entry.material.type == core::FillMaterialType::solid &&
            scene.quality == core::EvaluationQuality::preview &&
            text_raster_cache->draw_stroke(canvas, paint_item.path, paint, core::particle_paint_color(paint_item, entry.color),
                entry.stroke_alignment, device_scale, metrics)) {
          ++metrics.draw_calls;
          continue;
        }
        const bool aligned_stroke = entry.kind == core::AppearanceEntryKind::stroke &&
            entry.stroke_alignment != core::StrokeAlignment::center;
        if (aligned_stroke) {
          canvas.save();
          canvas.clipPath(appearance_path,
              entry.stroke_alignment == core::StrokeAlignment::inside
                  ? SkClipOp::kIntersect : SkClipOp::kDifference, true);
        }
        const auto* material_mesh = entry.kind == core::AppearanceEntryKind::fill
            ? entry.material_mesh.get() : nullptr;
        detail::draw_material_mesh_or_path(
            canvas, material_mesh, paint_item.path, paint, metrics);
        if (aligned_stroke) canvas.restore();
      }
      paint.setStyle(SkPaint::kFill_Style);
      paint.setShader(nullptr);
