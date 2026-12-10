      if (edit.id.starts_with("effector.sound.")) {
        const SoundObjectIntent* source = candidate.find_sound(id);
        if (!source && sound_field_property(edit.id)) source = candidate.find_field(id);
        if (!source) return failure("Invalid Sound property owner");
        const auto base = *source;
        auto next = base;
        const auto* track = session_.document.find_container_animation_track(id, edit.id);
        const bool keyed = track ? track->enabled : timeline_.auto_key;
        const auto sampled = keyed ? animation_base_value(session.evaluated_document(), id, edit.id) : std::nullopt;
        if (!visit_sound_property(next, edit.id, [&](auto& member) {
          using T = std::remove_cvref_t<decltype(member)>;
          if constexpr (std::is_enum_v<T>) {
            const auto* text = std::get_if<std::string>(&edit.value);
            if (!text || !set_sound_enum(member, *text)) return false;
          } else if constexpr (std::is_same_v<T, bool>) {
            const auto* value = std::get_if<bool>(&edit.value);
            if (!value) return false;
            member = *value;
          } else {
            const auto* value = std::get_if<double>(&edit.value);
            if (!value || !is_finite(*value)) return false;
            double current = static_cast<double>(member);
            if (sampled) {
              if (const auto* n = std::get_if<double>(&*sampled)) current = *n;
              if (const auto* n = std::get_if<std::int64_t>(&*sampled)) current = static_cast<double>(*n);
            }
            const double changed = edited_number(current, *value, edit.mode);
            if constexpr (std::is_same_v<T, std::int64_t>)
              if (!is_finite(changed) || changed < 0 || changed > 2147483647 || std::floor(changed) != changed) return false;
            member = static_cast<T>(changed);
          }
          return true;
        }) || !candidate.replace_sound(id, std::move(next))) return failure("Invalid Sound property");
        if (keyed) {
          if (!animation_component_editable(candidate, {id, edit.id})) return failure("Sound animation is locked");
          const auto value = animation_base_value(candidate, id, edit.id);
          if (!value || !candidate.replace_sound(id, base)) return failure("Sound animation edit failed atomically");
          blend_keys.push_back({{}, id, edit.id, *value});
        }
      } else
