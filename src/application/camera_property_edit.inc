        const auto current = camera_property_value(candidate, id, edit.id);
        if (!current) return failure("This object does not support the spatial property");
        AnimationValue value;
        if (const auto* n = std::get_if<double>(&edit.value)) {
          const auto* base = std::get_if<double>(&*current);
          if (!base) return failure("Spatial parameter requires a numeric value");
          value = edited_number(*base, *n, edit.mode);
        } else if (const auto* b = std::get_if<bool>(&edit.value)) value = *b;
        else if (const auto* s = std::get_if<std::string>(&edit.value)) value = *s;
        else return failure("Invalid spatial parameter value");
        if (!set_camera_property(candidate, id, edit.id, value)) {
          // Name the rule the edit broke (camera_intent.hpp camera_refusal).
          auto lens = camera_of(candidate, id) ? std::optional<CameraIntent>(*camera_of(candidate, id)) : std::nullopt;
          const auto* spec = camera_number(edit.id);
          if (lens && spec && std::holds_alternative<double>(value)) (*lens).*spec->member = std::get<double>(value);
          const auto reason = lens ? camera_refusal(*lens) : std::string_view{};
          return failure(reason.empty() ? "Invalid camera value" : std::string(reason));
        }
