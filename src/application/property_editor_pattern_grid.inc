        const auto* pattern_property = pattern_grid_property(edit.id);
        if (primitive_source->kind == PrimitiveKind::pattern_grid &&
            (pattern_property || edit.id == kPrimitiveWidth || edit.id == kPrimitiveHeight)) {
          const bool boolean = pattern_property && pattern_property->boolean;
          const auto* toggle = std::get_if<bool>(&edit.value);
          if (boolean && (!toggle || edit.mode != PropertyEditMode::absolute))
            return failure("Pattern Grid constraint requires a Boolean value");
          const double boolean_number = toggle && *toggle ? 1.0 : 0.0;
          const auto* input = boolean ? &boolean_number : std::get_if<double>(&edit.value);
          if (!input || !is_finite(*input)) return failure("Pattern Grid requires a finite number");
          const auto* track = candidate.find_container_animation_track(id, edit.id);
          const bool keyed = track ? track->enabled : timeline_.auto_key;
          const auto* shown = keyed ? session.evaluated_document().find_primitive(id) : primitive_source;
          if (!shown) shown = primitive_source;
          const double before = pattern_property ? pattern_property->read(shown->pattern_grid)
              : edit.id == kPrimitiveWidth ? shown->width : shown->height;
          const double number = edited_number(before, *input, edit.mode);
          if (pattern_property ? !valid_pattern_grid_value(*pattern_property, number)
                               : (!is_finite(number) || number < 0 || number > 1000000))
            return failure("Pattern Grid value is outside its supported range");
          if (keyed) {
            AnimationValue value = boolean ? AnimationValue{number != 0} : pattern_property && pattern_property->discrete
                ? AnimationValue{static_cast<std::int64_t>(number)} : AnimationValue{number};
            primitive_keys.push_back({{}, id, edit.id, value});
          } else {
            auto primitive = *primitive_source;
            if (pattern_property) pattern_property->write(primitive.pattern_grid, number);
            else (edit.id == kPrimitiveWidth ? primitive.width : primitive.height) = number;
            if (!candidate.replace_primitive(id, std::move(primitive)))
              return failure("Pattern Grid edit failed atomically");
          }
          continue;
        }
