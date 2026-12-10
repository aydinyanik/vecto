        InstanceIntent value;
        if (!read_common(node, value) ||
            !read_children(node, value.children))
          return invalid(error);
        // INSTANCE-002 overrides (instance_override_codec.hpp); validation checks
        // their targets once every node is decoded.
        if (const auto* overrides = node.member("overrides")) {
          const auto string_member = [](const Json& item, std::string_view key) -> const Json* {
            const auto* member = item.kind == Json::Kind::object ? item.member(key) : nullptr;
            return member && member->kind == Json::Kind::string ? member : nullptr;
          };
          if (overrides->kind != Json::Kind::array) return invalid("Instance overrides are invalid");
          for (const auto& item : overrides->array) {
            const auto* id = string_member(item, "id");
            const auto* property = string_member(item, "property");
            const auto* type_name = string_member(item, "type");
            const auto* path = item.kind == Json::Kind::object ? item.member("path") : nullptr;
            const auto* stored = item.kind == Json::Kind::object ? item.member("value") : nullptr;
            // A reference type is never an override's; it reads as invalid below.
            const auto value_type = type_name ? parse_animation_value_type(type_name->string).value_or(AnimationValueType::reference)
                                        : AnimationValueType::reference;
            if (!id || !is_uuid_v7(id->string) || !property || !stored || !path ||
                path->kind != Json::Kind::array)
              return invalid("Instance override is invalid");
            std::optional<AnimationValue> parsed;
            if (value_type == AnimationValueType::number && stored->kind == Json::Kind::number && std::isfinite(stored->number))
              parsed = stored->number;
            else if (value_type == AnimationValueType::integer && stored->kind == Json::Kind::number &&
                     std::isfinite(stored->number) && stored->number == std::floor(stored->number) &&
                     stored->number >= -0x1p63 && stored->number < 0x1p63)
              parsed = static_cast<std::int64_t>(stored->number);
            else if (value_type == AnimationValueType::boolean && stored->kind == Json::Kind::boolean)
              parsed = stored->boolean;
            else if (value_type == AnimationValueType::text && stored->kind == Json::Kind::string)
              parsed = stored->string;
            else if (value_type == AnimationValueType::color && stored->kind == Json::Kind::string)
              if (const auto color = decoded_color(stored->string)) parsed = *color;
            if (!parsed) return invalid("Instance override value is invalid");
            InstanceOverride entry{Uuid{id->string}, {}, property->string, std::move(*parsed)};
            for (const auto& step : path->array) {
              if (step.kind != Json::Kind::string || !is_uuid_v7(step.string))
                return invalid("Instance override path is invalid");
              entry.path.emplace_back(step.string);
            }
            value.overrides.push_back(std::move(entry));
          }
        }
        decoded.append(decoded.instances_, std::move(value));
