{
  // Editor transparency decoration is not document backdrop. Spatial blending
  // and backdrop-aware stages composite on transparency above that decoration.
  const bool isolate_backdrop = board.color.alpha < 1.0 &&
      (std::ranges::any_of(scene.items, [&](const auto& item) {
        return item.artboard_owner == board.id &&
            (item.spatial_card || core::reads_effect_backdrop(item.style_program));
      }) || std::ranges::any_of(scene.paint_scopes, [&](const auto& scope) {
        return scope.begin < scene.items.size() && scene.items[scope.begin].artboard_owner == board.id &&
            core::reads_effect_backdrop(scope.filters);
      }));
  SkAutoCanvasRestore restore(&canvas, false);
  if (isolate_backdrop) canvas.saveLayer(&bounds, nullptr);
  if (!draw_retained_artwork(canvas, board, draw_artwork)) draw_artwork(canvas);
}
