        if (group->perspective && group->perspective->role == PerspectiveRole::plane) {
          const auto grid = perspective_ancestor(document, node, PerspectiveRole::grid);
          const auto mapping = grid && !invalid_perspective_grids.contains(*grid)
              ? perspective_plane_mapping(document, node) : std::nullopt;
          const bool hidden = hidden_perspective_planes.contains(node);
          // Nested linked planes own their visibility and projection independently.
          const auto already_projected = [&](const auto& entry) {
            return std::ranges::any_of(entry.modifier_mappings, [&](const auto& existing) {
              return existing.projective && perspective_ancestor(document, existing.modifier, PerspectiveRole::grid) == grid;
            });
          };
          const auto face_bounds = perspective_face_bounds(document, node);
          if (face_bounds && !hidden) {
            if (!perspective_face_cache_.contains(node) && perspective_face_cache_.size() >= 4096)
              perspective_face_cache_.erase(perspective_face_cache_.begin());
            auto& boundary = perspective_face_cache_[node];
            if (!boundary.second || boundary.first != *face_bounds)
              boundary = {*face_bounds, rectangle_path(*face_bounds)};
            DrawItem face{owner, boundary.second, {},
                          decompose(node_matrix).value_or(TransformIntent{}),
                          {0.65, 0.68, 0.74, 1.0}, artboard.id};
            face.source = node;
            face.world_matrix = node_matrix;
            face.local_bounds = *face_bounds;
            face.transformed_bounds = transformed_bounds(face.local_bounds, node_matrix);
            face.paint_visible = node_paint_visible;
            apply_appearance_program(document, node, face, &nonfatal_warning);
            update_appearance_visual_bounds(face);
            items.insert(items.begin(), std::move(face));
          }
          if (hidden) {
            std::erase_if(items, [&](const auto& item) { return !already_projected(item); });
            std::erase_if(manipulation_proxies, [&](const auto& proxy) { return !already_projected(proxy); });
          } else if (mapping && !items.empty()) {
            for (auto& item : items) prepare_path_length_materials(item, update, nonfatal_warning);
            // Evaluation adapter only: no cage or convergences enter source state.
            static const BendIntent prototype;
            auto projection = prototype;
            projection.id = node;
            projection.kind = DeformerKind::perspective;
            projection.perspective_horizontal = 1.0;
            // A nested linked plane owns its own projection. Its parent plane
            // consumes only the remaining flat artwork, never the same surface twice.
            const auto record = evaluated_modifier_mapping(document, projection, node_matrix);
            for (auto& proxy : manipulation_proxies) if (!already_projected(proxy)) {
              proxy.modifier_mappings.push_back(record);
            }
            std::vector<DrawItem> flat;
            std::vector<std::size_t> slots;
            for (std::size_t i = 0; i < items.size(); ++i) if (!already_projected(items[i])) {
              items[i].perspective_source_item = std::make_shared<const DrawItem>(items[i]);
              slots.push_back(i); flat.push_back(std::move(items[i]));
            }
            if (!flat.empty()) {
              flat = apply_bend(projection, node_matrix, std::move(flat));
              for (std::size_t i = 0; i < flat.size(); ++i) items[slots[i]] = std::move(flat[i]);
            }
          } else if (group->enabled && !mapping) {
            const auto grid_owner = perspective_ancestor(document, node, PerspectiveRole::grid);
            if (!grid_owner || document.enabled_of(*grid_owner).value_or(false))
              set_nonfatal({node, "Perspective plane has no valid projection; source is shown", false});
          }
        }
