        BlendIntent value;
        std::string source_a;
        std::string source_b;
        std::string start_anchor_a;
        std::string start_anchor_b;
        if (!read_common(node, value) || !read_children(node, value.children) ||
            !read_string(node, "source_a", source_a, error) ||
            !read_string(node, "source_b", source_b, error) ||
            !read_string(node, "start_anchor_a", start_anchor_a, error) ||
            !read_string(node, "start_anchor_b", start_anchor_b, error))
          return invalid(error);
        if (!source_a.empty()) value.source_a = Uuid{source_a};
        if (!source_b.empty()) value.source_b = Uuid{source_b};
        if (!start_anchor_a.empty()) value.start_anchor_a = Uuid{start_anchor_a};
        if (!start_anchor_b.empty()) value.start_anchor_b = Uuid{start_anchor_b};
        const auto* properties = node.member("properties");
        // The modes and reversals are fields of the record.
        double count{};
        if (!read_number(*properties, kBlendIntermediateCount, count, error) ||
            count < 0.0 || count > 998.0 || std::floor(count) != count)
          return invalid(error.empty() ? "Blend properties are invalid" : error);
        value.intermediate_count = static_cast<std::uint32_t>(count);
        value.fill_profile.clear(); value.stroke_profile.clear(); value.shape_profile.clear();
        if (!read_record_profile(properties->member("blend.fill_profile"), value.fill_profile, value.id,
                                 "profile.blend-fill.point.*.") ||
            !read_record_profile(properties->member("blend.stroke_profile"), value.stroke_profile, value.id,
                                 "profile.blend-stroke.point.*.") ||
            !read_record_profile(properties->member("blend.shape_profile"), value.shape_profile, value.id,
                                 "profile.blend-shape.point.*.") ||
            !valid_trim_profile(value.fill_profile, 1.0) ||
            !valid_trim_profile(value.stroke_profile, 1.0) ||
            !valid_trim_profile(value.shape_profile, 1.0)) return invalid("Invalid Blend transition curve");
        if (const auto* distance = properties->member(kBlendDistance)) {
          if (distance->kind != Json::Kind::number ||
              !is_finite(distance->number) || distance->number < 0.000001 ||
              distance->number > 1000000.0)
            return invalid("Blend distance is invalid");
          value.distance = distance->number;
        }
        if (const auto* spine = properties->member(kBlendSpine)) {
          if (spine->kind != Json::Kind::string)
            return invalid("Blend spine reference is invalid");
          if (!spine->string.empty()) value.spine = Uuid{spine->string};
        }
        for (const auto& [name, destination] : {
                 std::pair{"blend.start_index_a", &value.start_index_a},
                 std::pair{"blend.start_index_b", &value.start_index_b}}) {
          if (const auto* member = properties->member(name)) {
            if (member->kind != Json::Kind::number || member->number < 0.0 ||
                member->number > (std::numeric_limits<std::uint32_t>::max)() ||
                std::floor(member->number) != member->number)
              return invalid("Blend start index is invalid");
            *destination = static_cast<std::uint32_t>(member->number);
          }
        }
        const auto* pairs = node.member("segment_pairs");
        if (!expect_kind(pairs, Json::Kind::array, "Blend segment_pairs", error))
          return invalid(error);
        for (const auto& pair_json : pairs->array) {
          BlendSegmentPair pair;
          if (pair_json.kind != Json::Kind::object ||
              !read_string(pair_json, "source_a", pair.source_a, error) ||
              !read_string(pair_json, "source_b", pair.source_b, error))
            return invalid(error.empty() ? "Blend segment pair is invalid" : error);
          value.segment_pairs.push_back(std::move(pair));
        }
        if (!read_effector_assignments(node.member("effector_assignments"),
                                       value.effectors, value.id))
          return invalid(error.empty()
              ? "Blend Effector assignments are invalid" : error);
        decoded.append(decoded.blends_, std::move(value));
