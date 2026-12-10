      if (track.property.starts_with("composition.")) {
        const auto* group = find_group(track.owner);
        if (!group || !group->composition) return false;
        if (const auto* spec = composition_number(track.property)) {
          const auto* value = std::get_if<double>(&key.value);
          if (!value || !std::isfinite(*value) || *value < spec->low || *value > spec->high) return false;
        } else if (track.property == "composition.playback") {
          const auto* value = std::get_if<std::string>(&key.value);
          if (!value || std::ranges::find(kCompositionPlaybackNames, *value) == kCompositionPlaybackNames.end()) return false;
        } else if (!composition_boolean(*group->composition, track.property) || !std::holds_alternative<bool>(key.value)) return false;
      }
