      const auto typed_field_value = [&](std::string_view target, auto base) {
        if constexpr (std::is_same_v<decltype(base), Color>)
          if (!prepared.field_program.has_type(FieldValueType::color) && !prepared.echo_fields.has_color_values)
            return TypedFieldLayerResult<Color>{base};
        const auto stable = occurrence < context.stable_members.size() ? context.stable_members[occurrence] : occurrence;
        const FieldSampleIndex member{stable, context.stable_member_count ? context.stable_member_count : static_cast<std::uint32_t>(placements.size())};
        if (prepared.echo_fields) {
          if constexpr (std::is_same_v<decltype(base), Point>)
            return prepared.echo_fields.vectors(base, point, random_index, selection, member, target);
          else return prepared.echo_fields.colors(base, point, random_index, selection, member, target);
        }
        return prepared.field_program.evaluate_typed(base, [&](std::size_t i) {
          if (!source_sampled[i]) {
            source_sampled[i] = true;
            source_values[i] = field_weighted_source_sample(prepared.fields[i], point, random_index, selection, member);
          }
          if constexpr (std::is_same_v<decltype(base), Point>)
            return field_vector_source_sample(prepared.fields[i], point, random_index, source_values[i], selection);
          else return source_values[i];
        }, target);
      };
