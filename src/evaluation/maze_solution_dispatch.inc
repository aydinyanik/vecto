  if (generate.kind == GenerateModifierKind::maze_solution) {
    std::vector<DrawItem> output;
    if (!generate.maze.solution_source) return output;
    const auto source = geometry(*generate.maze.solution_source);
    for (const auto& input : source) {
      if (!input.maze_solution) continue;
      DrawItem item{owner, input.maze_solution, {},
          decompose(generate_matrix).value_or(TransformIntent{}), {220,45,55,255}, artboard.id};
      item.world_matrix = generate_matrix; item.paint_visible = output_paint_visible;
      item.local_bounds = item.path->bounds;
      item.modifiers.push_back(generate.id);
      apply_appearance_program(document, generate.id, item, &nonfatal_warning);
      ++update.appearance_resolutions;
      item.transformed_bounds = transformed_bounds(item.local_bounds, generate_matrix);
      item.visual_bounds = padded(item.transformed_bounds, 1.0);
      update_appearance_visual_bounds(item);
      output.push_back(std::move(item));
      ++update.scene_items_rebuilt;
      break; // Every wall paint pass shares the same complete solution.
    }
    return output;
  }
