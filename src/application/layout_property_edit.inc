        if (candidate.effective_lock(id, LockScope::transform)) return failure("Layout is locked");
        const auto* track = candidate.find_container_animation_track(id, edit.id);
        const bool keyed = track ? track->enabled : timeline_.auto_key;
        const auto base = layout_animation_base(keyed ? session.evaluated_document() : candidate, id, edit.id);
        if (!base) return failure("Layout channel is unavailable");
        AnimationValue value;
        if (const auto* number = std::get_if<double>(&edit.value)) {
          double result = *number;
          const auto initial = std::get_if<double>(&*base) ? std::get<double>(*base) :
              std::get_if<std::int64_t>(&*base) ? static_cast<double>(std::get<std::int64_t>(*base)) : 0;
          if (edit.mode == PropertyEditMode::add) result += initial;
          if (edit.mode == PropertyEditMode::multiply) result *= initial;
          if (!std::isfinite(result)) return failure("Layout requires a finite value");
          if (std::holds_alternative<std::int64_t>(*base)) {
            if (result < 1 || result > 4096 || result != std::floor(result)) return failure("Columns must be an integer from 1 to 4096");
            value = static_cast<std::int64_t>(result);
          } else value = result;
        } else if (const auto* flag = std::get_if<bool>(&edit.value)) value = *flag;
        else if (const auto* text_value = std::get_if<std::string>(&edit.value)) value = *text_value;
        else return failure("Unsupported Layout value");
        if (keyed) {
          if (!animation_component_editable(candidate, {id, edit.id})) return failure("Layout animation is locked");
          primitive_keys.push_back({{}, id, edit.id, value});
        } else if (!candidate.set_layout_property(id, edit.id, value)) return failure("Invalid Layout value");
