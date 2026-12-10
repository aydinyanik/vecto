// Appearance-only hierarchy modifier. Sample the Field in modifier coordinates
// along every contour, while preserving the exact canonical curve and transform.
      if (bend.kind == DeformerKind::stroke_width) {
        const bool uniform_fields = !deformation_fields.empty() && field_sampler.constant_per_member;
        for (std::size_t ordinal = 0; ordinal < items.size(); ++ordinal) {
          auto& item = items[ordinal];
          const auto stroke = [](const auto& entry) { return entry.kind == AppearanceEntryKind::stroke; };
          if (!item.path || (!std::ranges::any_of(item.appearance_program, stroke) &&
              !std::ranges::any_of(item.style_program, [&](const auto& style) {
                return std::ranges::any_of(style.entries, stroke);
              }))) continue;
          const auto member = field_sample_index(item, ordinal, items.size());
          double width_scale = bend.stroke_width_scale;
          if (uniform_fields) {
            const auto result = field_sampler.evaluate(width_scale, {}, 0, {}, member,
                                                       kModifierFieldInfluence);
            width_scale = std::lerp(1.0, std::clamp(result.value, 0.0, 1000.0),
                                    result.mask_weight());
          }
          // Index/Random Fields do not vary along a curve. Keep ordinary strokes
          // on the uniform renderer instead of allocating dense width profiles.
          // Brushes use the base width for placement; zero widths need coverage
          // semantics rather than the renderer's zero-width hairline behavior.
          const auto scalable = [&](const auto& entry) {
            return !stroke(entry) || (entry.brush_family == BrushFamily::none && entry.stroke_width > 0.0);
          };
          const bool uniform = (deformation_fields.empty() && width_scale > 0.0) || (uniform_fields && width_scale > 0.0 &&
              std::ranges::all_of(item.appearance_program, scalable) &&
              std::ranges::all_of(item.style_program, [&](const auto& style) {
                return std::ranges::all_of(style.entries, scalable);
              }));
          std::shared_ptr<geometry::StrokeWidthModulation> modulation;
          if (!uniform) {
            bool hit{};
            const auto table = arc_length_cache_.get(item.path, quality_, &hit);
            if (hit) ++update.arc_length_cache_hits;
            else { ++update.arc_length_cache_misses; ++update.arc_length_table_builds; }
            modulation = std::make_shared<geometry::StrokeWidthModulation>();
            modulation->contours.resize(table->contours.size());
            const auto relative = compose(*bend_inverse, item.world_matrix);
            // Document-space density is stable across viewport zoom. Quality
            // tiers and an explicit per-contour ceiling bound Field work.
            const double scale = std::max(std::hypot(item.world_matrix.a, item.world_matrix.b),
                                          std::hypot(item.world_matrix.c, item.world_matrix.d));
            const double spacing = quality_ == EvaluationQuality::final ? 0.5 :
                quality_ == EvaluationQuality::interactive ? 4.0 : 2.0;
            const double budget = quality_ == EvaluationQuality::final ? 8192.0 :
                quality_ == EvaluationQuality::interactive ? 512.0 : 2048.0;
            std::size_t first_element{};
            for (std::size_t ci = 0; ci < table->contours.size(); ++ci) {
              const auto& contour = table->contours[ci];
              const auto count = static_cast<std::size_t>(std::clamp(
                  std::ceil(contour.length * scale / spacing), 32.0, budget));
              auto& samples = modulation->contours[ci];
              samples.reserve(count + 1);
              for (std::size_t i = 0; i <= count; ++i) {
                const double u = static_cast<double>(i) / count;
                const auto at = geometry::path_coordinate_at(*table, ci, u);
                const auto result = field_sampler.evaluate(bend.stroke_width_scale,
                    transform_point(relative, at.point), 0,
                    {item.path.get(), first_element + at.segment + 1, nullptr, {}, 0,
                     item.instance_selections}, member, kModifierFieldInfluence);
                const double value = std::lerp(1.0, std::clamp(result.value, 0.0, 1000.0),
                                               result.mask_weight());
                samples.push_back({u, value, value});
                modulation->maximum = std::max(modulation->maximum, value);
              }
              if (contour.closed && !samples.empty()) samples.back().left = samples.back().right = samples.front().left;
              // Selection provenance uses the source path's element numbering.
              while (++first_element < item.path->elements.size() &&
                     item.path->elements[first_element].verb != PathVerb::move) {}
            }
          }
          const auto apply = [&](auto& entries) {
            for (auto& entry : entries) if (stroke(entry)) {
              if (modulation) entry.stroke_width_modulations.push_back(modulation);
              else entry.stroke_width *= width_scale;
              entry.brush_coverage.reset();
            }
          };
          apply(item.appearance_program);
          for (auto& style : item.style_program) apply(style.entries);
          update_appearance_visual_bounds(item);
        }
        return items;
      }
