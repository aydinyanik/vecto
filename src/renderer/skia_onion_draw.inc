      // Onion skin: each ghost drawing composites as one tinted layer on the
      // board, beneath the artwork, in its side's tint (red previous, green next by default). The layer is
      // bounded to the ghost's own artwork, not the whole board.
      for (const auto& ghost : scene.onion_ghosts) {
        // Shift-and-trace moves the ghost in world space: board <- trace <- world.
        const auto to_board = core::compose(*board_inverse, ghost.trace);
        float x0 = SK_ScalarInfinity, y0 = SK_ScalarInfinity, x1 = -SK_ScalarInfinity, y1 = -SK_ScalarInfinity;
        for (const auto& item : ghost.items) {
          if (item.artboard_owner != board.id) continue;
          const auto& v = item.visual_bounds;
          for (const auto corner : {core::Point{v.x, v.y}, core::Point{v.x + v.width, v.y},
                                    core::Point{v.x, v.y + v.height}, core::Point{v.x + v.width, v.y + v.height}}) {
            const auto p = core::transform_point(to_board, corner);
            x0 = std::min(x0, static_cast<float>(p.x)); y0 = std::min(y0, static_cast<float>(p.y));
            x1 = std::max(x1, static_cast<float>(p.x)); y1 = std::max(y1, static_cast<float>(p.y));
          }
        }
        if (!(x0 <= x1 && y0 <= y1)) continue;
        auto bounds = SkRect::MakeLTRB(x0, y0, x1, y1);
        bounds.outset(2, 2);
        // A plain working-space color: set_working_color() paints through a shader.
        const auto tint = working_color(ghost.tint);
        SkPaint layer;
        layer.setAlphaf(static_cast<float>(ghost.opacity));
        layer.setColorFilter(SkColorFilters::Blend(tint, nullptr, SkBlendMode::kSrcIn));
        canvas.saveLayer(&bounds, &layer);
        for (const auto& item : ghost.items)
          if (item.artboard_owner == board.id) draw_item(item, to_board);
        canvas.restore();
        ++metrics.draw_calls;
      }
