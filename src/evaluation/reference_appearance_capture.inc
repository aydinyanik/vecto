    if (capture_root && capture_scene) {
      if (document.owning_artboard(*capture_root) != &artboard) continue;
      FilterLayerScopePlan scope_plan(document, nonfatal_warning);
      const auto roots = scope_plan.roots(*capture_root);
      EvaluatedScene result;
      result.artboards = next.artboards;
      result.artboard_bounds = next.artboard_bounds;
      result.artboard_width = artboard.width; result.artboard_height = artboard.height;
      result.quality = quality_;
      result.full_redraw = true;
      for (const auto& root : roots) {
        if (excluded && root == *excluded) continue;
        const auto world = document.world_matrix(root);
        if (!world) return false;
        auto branch = evaluate_node(root, *world, {}, true, false, false, true);
        if (warning || (nonfatal_warning && !capture_keeps_nonfatal_)) return false;
        append_evaluated_occurrences(result.occurrences, branch.occurrences, result.items.size(), 0);
        std::move(branch.items).move_into(result.items.edit());
      }
      for (auto& item : result.items) prepare_path_length_materials(item, update, nonfatal_warning);
      bind_sdf_material_sources(document, result, &nonfatal_warning);
      bind_path_blur_sources(eval_context(), document, result, &nonfatal_warning);
      for (auto& item : result.items) bind_effect_fields(eval_context(), document, item, result.quality);
      build_filter_layer_scopes(eval_context(), document, result, nonfatal_warning, nullptr, nullptr, &scope_plan);
      bind_mask_sources(document, result, nonfatal_warning);
      publish_layer_3d_capture(document, result, roots, excluded, eval_context().authored);
      *capture_scene = std::move(result);
      return !warning && (!nonfatal_warning || capture_keeps_nonfatal_);
    }
