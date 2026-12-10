  if (generate.kind == GenerateModifierKind::circle_packing) {
    auto result = evaluate_circle_packing(eval_context(), document, generate, owner, generate_matrix, items, geometry, appearance_probe_resolver(document, generate.id),
        trim_frame_ / document.timeline(artboard.id).fps, sound_audio_resolver(), nonfatal_warning, circle_packing_cache_);
    for (auto& item : result) item.paint_visible = output_paint_visible;
    ++update.generate_evaluations;
    update.scene_items_rebuilt += result.size();
    return result;
  }
