        const auto* source = document.find_artboard(group->composition->source);
        if (!source) { warning = EvaluationWarning{node, "Artboard source is missing", false}; return {}; }
        const Rect bounds{0, 0, source->width, source->height};
        const auto matrix = node_matrix;
        manipulation_proxies.push_back({owner, bounds, matrix, {}});
        std::optional<EvaluationWarning> composition_warning;
        auto input = evaluate_composition(document, *group, trim_frame_ / document.timeline(artboard.id).fps,
            view_scale_ * std::max(std::hypot(matrix.a, matrix.b), std::hypot(matrix.c, matrix.d)), composition_warning);
        if (composition_warning) { warning = std::move(composition_warning); return {}; }
        if (input) {
          DrawItem item;
          item.owner = owner; item.source = owner != node ? node : Uuid{};
          item.artboard_owner = artboard.id; item.artboard_transform = artboard.transform;
          item.world_matrix = matrix; item.transform = decompose(matrix).value_or(TransformIntent{});
          item.path = transform_canonical_path(std::make_shared<CanonicalPath>(make_rounded_rectangle_path(source->width, source->height, 0)),
              AffineTransform{1, 0, 0, 1, source->width * .5, source->height * .5});
          item.local_bounds = bounds; item.transformed_bounds = transformed_bounds(bounds, matrix);
          item.visual_bounds = item.transformed_bounds; item.paint_visible = node_paint_visible;
          item.filter_input = std::move(input); item.composition_input = true;
          apply_appearance_program(document, node, item, &composition_warning);
          if (composition_warning) set_nonfatal(std::move(*composition_warning));
          own_items.push_back(std::move(item)); ++update.scene_items_rebuilt;
        }
