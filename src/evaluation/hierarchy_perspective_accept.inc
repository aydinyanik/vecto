      if (const auto* grid = document.find_group(node); grid && grid->perspective &&
          grid->perspective->role == PerspectiveRole::grid && grid->enabled) {
        if (invalid_perspective_grids.contains(node)) {
          const auto previous = perspective_last_valid_.find(node);
          const bool retained = previous != perspective_last_valid_.end() &&
              previous->second.structural_fingerprint == structure_fingerprint &&
              previous->second.parent_matrix == parent_matrix;
          std::erase_if(next.perspective_planes, [&](const auto& plane) { return plane.grid == node; });
          if (retained) {
            branch.items = DrawItemRuns{previous->second.items};
            branch.manipulation_proxies = previous->second.manipulation_proxies;
            next.perspective_planes.insert(next.perspective_planes.end(), previous->second.planes.begin(), previous->second.planes.end());
          } else {
            // First invalid evaluation: consistently reveal the flat sources.
            for (auto& item : branch.items.edit()) if (const auto source = item.perspective_source_item) {
              // Assignment replaces this owning member before finishing the copy.
              // Keep the source alive until every display field has been restored.
              item = *source;
            }
            for (auto& proxy : branch.manipulation_proxies) {
              std::erase_if(proxy.modifier_mappings, [&](const auto& mapping) {
                return perspective_ancestor(document, mapping.modifier, PerspectiveRole::grid) == node;
              });
              const auto inv = inverse(proxy.world_matrix);
              std::optional<Rect> bounds;
              if (inv) for (const auto& item : branch.items.edit()) {
                auto source = std::optional<Uuid>{item.source.text().empty() ? item.owner : item.source};
                while (source && *source != proxy.owner) source = document.parent_of(*source);
                if (!source) continue;
                const auto local_bounds = transformed_bounds(item.local_bounds, compose(*inv, item.world_matrix));
                bounds = bounds ? united(*bounds, local_bounds) : local_bounds;
              }
              if (bounds) proxy.local_bounds = *bounds;
            }
          }
          for (auto& item : branch.items.edit()) item.stale = true;
          next.stale_perspective_grids.push_back(node);
          set_nonfatal({node, retained
              ? "Perspective projection is invalid; the complete rig retains its last valid view. Adjust the grid before drawing."
              : "Perspective projection is invalid; flat sources are shown. Adjust the grid before drawing.", retained});
        } else {
          std::size_t elements{};
          const auto& rig_items = branch.items.edit();
          for (const auto& item : rig_items) if (item.path) elements += item.path->elements.size();
          if (rig_items.size() <= 16384 && elements <= 1048576) {
            if (!perspective_last_valid_.contains(node) && perspective_last_valid_.size() >= 32)
              perspective_last_valid_.erase(perspective_last_valid_.begin());
            auto& cached = perspective_last_valid_[node];
            cached.parent_matrix = parent_matrix;
            cached.structural_fingerprint = structure_fingerprint;
            cached.items = rig_items;
            cached.manipulation_proxies = branch.manipulation_proxies;
            cached.planes.clear();
            for (const auto& plane : next.perspective_planes) if (plane.grid == node) cached.planes.push_back(plane);
          }
        }
      }
