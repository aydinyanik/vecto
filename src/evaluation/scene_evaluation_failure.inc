    restore_particle_publication();
    if (derived_warning->owner && !previous_particle_scene) {
      const auto found = item_indices_.find(*derived_warning->owner);
      if (found != item_indices_.end() && found->second < scene_.items.size()) {
        scene_.items[found->second].stale = true;
      }
    }
    update.last_duration_ms = std::chrono::duration<double, std::milli>(
                                  std::chrono::steady_clock::now() - started).count();
    totals_.updates++;
    totals_.last_duration_ms = update.last_duration_ms;
    totals_.cumulative_duration_ms += update.last_duration_ms;
    return {&scene_, std::nullopt, std::move(derived_warning), update};
