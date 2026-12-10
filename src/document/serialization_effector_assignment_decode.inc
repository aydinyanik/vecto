    // Each assignment's strength is a field of its Effector assignment record.
    auto read_effector_assignments =
        [&](const Json* encoded, std::vector<EffectorAssignment>& assignments, const Uuid& owner) {
          if (!expect_kind(encoded, Json::Kind::array,
                           "effector assignments", error))
            return false;
          for (const auto& item : encoded->array) {
            EffectorAssignment assignment;
            if (item.kind != Json::Kind::object ||
                !read_string(item, "effector", assignment.effector_id,
                             error))
              return false;
            records.push_back({AuthoredRecord::effector_assignment, owner, {assignment.effector_id}, &item});
            const auto read_optional = [&](std::string_view key,
                                           std::optional<Uuid>& output) {
              const auto* value = item.member(key);
              if (!value) return false;
              if (value->kind == Json::Kind::null) return true;
              if (value->kind != Json::Kind::string) return false;
              output = Uuid{value->string};
              return true;
            };
            if (!read_optional("selection", assignment.selection_id) ||
                !read_optional("weight_map", assignment.weight_map_id))
              return false;
            const auto* anchor = item.member("member_anchor");
            if (!anchor || anchor->kind != Json::Kind::string) return false;
            const auto parsed = parse_generated_member_anchor(anchor->string);
            if (!parsed) return false;
            assignment.member_anchor = *parsed;
            if (const auto* grouping = item.member("text_grouping")) {
              if (grouping->kind != Json::Kind::string) return false;
              const auto grouping_parsed = parse_text_effector_grouping(grouping->string);
              if (!grouping_parsed) return false;
              assignment.text_grouping = *grouping_parsed;
            }
            assignments.push_back(std::move(assignment));
          }
          return true;
        };
