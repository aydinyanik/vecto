  if (bend && bend_world)
    append_slice_extend_guides(editor_.frame.scene(),*bend,*bend_world,current_projection().scale,overlay);
  if (overlay.show_handles && field && field_world) {
    const auto& local = field_layout.local_bounds;
    const std::array<core::Point, 4> corners{{{local.x, local.y},
        {local.x + local.width, local.y}, {local.x + local.width, local.y + local.height},
        {local.x, local.y + local.height}}};
    for (std::size_t index = 0; index < corners.size(); ++index)
      overlay.world_quad[index] = core::transform_point(*field_world, corners[index]);
  }
  if (overlay.show_handles && !selection_transform_.multiple() && !bend && !field && selected_geometry) {
    const auto& local = selected_geometry->local_bounds;
    const std::array<core::Point, 4> corners{{{local.x, local.y},
        {local.x + local.width, local.y}, {local.x + local.width, local.y + local.height},
        {local.x, local.y + local.height}}};
    for (std::size_t index = 0; index < corners.size(); ++index)
      overlay.world_quad[index] = selected_geometry->to_world(corners[index]);
  }
