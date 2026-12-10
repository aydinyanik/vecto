    appearance_color_session_ = std::make_unique<AppearanceColorEditSession>(
        editor_, [this] {
          auto selected = selected_entries();
          if (selected.empty()) if (const auto current = selected_entry()) selected.push_back(*current);
          if (selected.empty() && current_entry_) selected.push_back(*current_entry_);
          return selected;
        }, [this](const core::ActionResult& result) { complete(result); },
        [this] { previewed_(); refresh(); }, [this] { changed_(); refresh(); },
        [this](QString message) { fail(std::move(message)); });
