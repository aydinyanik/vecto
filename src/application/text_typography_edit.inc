          TextTypographyValue input;
          if (const auto* value = std::get_if<double>(&edit.value)) input = *value;
          else if (const auto* flag_value = std::get_if<bool>(&edit.value)) input = *flag_value;
          else if (const auto* string_value = std::get_if<std::string>(&edit.value)) input = *string_value;
          else if (const auto* alignment_value = std::get_if<TextAlignment>(&edit.value)) input = std::string(text_alignment_name(*alignment_value));
          else return failure("invalid typography value");
          const auto addresses = text_typography_addresses(*this, edit.id);
          bool applied{};
          for (const auto& address : addresses) {
            if (address.owner != id) continue;
            const auto range = text_property_range(text_copy, address.property);
            const bool typing = range && range->start == range->end && session_.text_edit &&
                session_.text_edit->owner == id && !text_typography_property(edit.id)->paragraph;
            const auto* track = session_.document.find_container_animation_track(id, address.property);
            const auto* inherited = track ? nullptr : text_inherited_track(session_.document, address);
            const bool keyed = track ? track->enabled : inherited || timeline_.auto_key;
            auto value = input;
            if (auto* number = std::get_if<double>(&value)) {
              const auto* displayed = session.evaluated_document().find_text(id);
              auto current = typing ? text_typing_value(*this, displayed ? *displayed : text_copy, edit.id)
                  : text_typography_value(displayed ? *displayed : text_copy, edit.id,
                      range ? range->start : 0);
              if (const auto* previous = std::get_if<double>(&current))
                *number = edited_number(*previous, *number, edit.mode);
            }
            if (!valid_text_typography_value(edit.id, value)) return failure("typography value is outside its supported range");
            if (keyed) {
              if (!capture_text_property_range(text_copy, address.property)) return failure("invalid text formatting range");
              if (inherited && std::ranges::none_of(typography_inherited_tracks, [&](const auto& pending) {
                    return pending.owner == id && pending.property == address.property;
                  })) {
                typography_inherited_tracks.push_back(*inherited);
                typography_inherited_tracks.back().property = address.property;
              }
              typography_keys.push_back({{}, id, address.property,
                  std::visit([](const auto& v) -> AnimationValue { return v; }, value)});
            } else if (typing) {
              if (!set_text_style_typography_value(*typography_typing, edit.id, value))
                return failure("typing attributes are invalid");
            } else if (!set_text_typography_value(text_copy, edit.id, value,
                range ? std::optional{std::pair{range->start, range->end}} : std::nullopt))
              return failure("typography edit failed atomically");
            applied = true;
          }
          if (session_.text_edit && session_.text_edit->owner == id &&
              session_.text_edit->selection_start() != session_.text_edit->selection_end()) typography_typing = TextStyleOverride{};
          if (!applied) return failure("no editable typography target");
