  std::vector<DrawItem> maze_cutter_items;
  bool maze_rectangle_fallback = generate.children.empty();
  if (generate.kind == GenerateModifierKind::maze && generate.maze.cutters) {
    maze_cutter_items = geometry(*generate.maze.cutters);
    std::erase_if(items, [&](const DrawItem& item) { return maze_cutter_item(document,generate,item); });
    maze_rectangle_fallback = std::ranges::all_of(generate.children, [&](const Uuid& child) {
      return maze_descendant(document,child,*generate.maze.cutters);
    });
  }
  const std::size_t maze_source_count = items.size();
  items.insert(items.end(), maze_cutter_items.begin(), maze_cutter_items.end());
  std::vector<CanonicalPath> local_cutters;
  for (const auto& item : maze_cutter_items) if (item.path) {
    const auto path = transform_canonical_path(item.path,compose(*generate_inverse,item.world_matrix));
    if (path) local_cutters.push_back(*path);
  }
