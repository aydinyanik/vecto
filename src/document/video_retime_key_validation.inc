      if (is_video_retime_property(track.property)) {
        const auto* image = raster.find_image(track.owner);
        if (!image || !image->video) return false;
        if (const auto* spec = video_retime_number(track.property)) {
          const auto* value = std::get_if<double>(&key.value);
          if (!value || !std::isfinite(*value) || *value < spec->low || *value > spec->high) return false;
        } else if (video_retime_bool(track.property)) {
          if (!std::holds_alternative<bool>(key.value)) return false;
        } else {
          const auto* value = std::get_if<std::string>(&key.value);
          if (!value || !parse_video_retime_choice(track.property, *value)) return false;
        }
      }
