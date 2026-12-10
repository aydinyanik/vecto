  for (auto& generate : generate_modifiers_) {
    for (auto* ref : {&generate.halftone.source, &generate.halftone.custom_shape, &generate.circle_packing.target, &generate.maze.cutters, &generate.maze.solution_source,
                      &generate.puzzle.outline_shape, &generate.puzzle.cut_lines, &generate.puzzle.tab_profile})
      if (*ref && contains_id(erased, **ref)) ref->reset();
    std::erase_if(generate.halftone.shapes, [&](const Uuid& shape) { return contains_id(erased, shape); });
  }
