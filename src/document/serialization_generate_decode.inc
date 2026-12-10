      } else if (type == "generate") {
        GenerateModifierIntent value;
        if (!read_common(node, value) || !read_children(node, value.children)) return invalid(error);
        const auto* properties = node.member("properties");
        if (!properties) return invalid("missing Generate properties");
        value.trim.count_profile.clear(); value.trim.length_profile.clear(); value.trim.speed_profile.clear();
        if (!read_record_profile(properties->member("trim.count_profile"), value.trim.count_profile, value.id,
                                 "profile.trim-count.point.*.") ||
            !read_record_profile(properties->member("trim.length_profile"), value.trim.length_profile, value.id,
                                 "profile.trim-length.point.*.") ||
            !read_record_profile(properties->member("trim.speed_profile"), value.trim.speed_profile, value.id,
                                 "profile.trim-speed.point.*.") ||
            !valid_trim_intent(value.trim)) return invalid("invalid Trim profile");
        std::string kind;
        if (!read_string(*properties, kGenerateKind, kind, error) ||
            !read_number(*properties, kGridWidth, value.grid_width, error) ||
            !read_number(*properties, kGridHeight, value.grid_height, error) ||
            !read_owned_noise(properties->member("flow.noise"), value.trail_noise, AuthoredRecord::node_noise, value.id,
                              "profile.flow-noise-remap.point.*.")) return invalid(error);
        const auto parsed_kind = parse_generate_modifier_kind(kind);
        if (!parsed_kind) return invalid("generate properties are invalid");
        value.kind = *parsed_kind;
#include "serialization_cloner_decode.inc"
#include "serialization_particle_decode.inc"
        if (value.kind == GenerateModifierKind::trail &&
            (!read_record_profile(properties->member("trail.thickness_remap"), value.trail.thickness_remap, value.id,
                                  "profile.trail-thickness.point.*.") ||
             !read_record_profile(properties->member("trail.speed_remap"), value.trail.speed_remap, value.id,
                                  "profile.trail-speed.point.*.")))
          return invalid("Invalid Trail remap");
        if (value.kind == GenerateModifierKind::packing) {
          std::string scale, mask;
          if (!read_string(*properties, "packing.scale_field", scale, error) ||
              !read_string(*properties, "packing.mask_field", mask, error) ||
              (!scale.empty() && !is_uuid_v7(scale)) || (!mask.empty() && !is_uuid_v7(mask)))
            return invalid("Invalid Packing fields");
          if (!scale.empty()) value.packing.scale_field = Uuid{scale};
          if (!mask.empty()) value.packing.mask_field = Uuid{mask};
        }
        if (value.kind == GenerateModifierKind::halftone &&
            !read_record_profile(properties->member("halftone.remap"), value.halftone.remap, value.id,
                                 "profile.halftone-remap.point.*."))
          return invalid("Invalid Halftone remap");
        // Files before Shape Set have no list: it decodes empty.
        if (value.kind == GenerateModifierKind::halftone)
          if (const auto* shapes = properties->member("halftone.shapes")) {
            if (shapes->kind != Json::Kind::array) return invalid("Invalid Halftone Shape Set");
            for (const auto& shape : shapes->array) {
              if (shape.kind != Json::Kind::string || !is_uuid_v7(shape.string))
                return invalid("Invalid Halftone Shape Set");
              value.halftone.shapes.emplace_back(shape.string);
            }
          }
        if (!read_field_assignments(node.member("modifier_field_assignments"),
                                    value.field_assignments, value.id)) return invalid(error);
        const auto* assignments = node.member("effector_assignments");
        if (!expect_kind(assignments, Json::Kind::array, "effector assignments", error))
          return invalid(error);
        const auto* resources = node.member("component_resources");
        if (!expect_kind(resources, Json::Kind::array, "component resources", error))
          return invalid(error);
        for (const auto& encoded : resources->array) {
          ComponentResourceIntent resource; double domain{}, kind_number{};
          if (encoded.kind != Json::Kind::object ||
              !read_string(encoded, "id", resource.id, error) ||
              !is_uuid_v7(resource.id.text()) || !identities.insert(resource.id.text()).second ||
              !read_string(encoded, "name", resource.name, error) ||
              !read_number(encoded, "domain", domain, error) ||
              !read_number(encoded, "kind", kind_number, error) || domain < 0 || domain > 2 ||
              kind_number < 0 || kind_number > 1 || std::floor(domain) != domain || std::floor(kind_number) != kind_number)
            return invalid("component resource header is invalid");
          resource.domain = static_cast<ComponentDomain>(static_cast<unsigned>(domain));
          resource.kind = static_cast<ComponentResourceKind>(static_cast<unsigned>(kind_number));
          const auto read_strings = [&](std::string_view key, std::vector<std::string>& output) {
            const auto* values = encoded.member(key);
            if (!values || values->kind != Json::Kind::array) return false;
            for (const auto& item : values->array) {
              if (item.kind != Json::Kind::string) return false;
              output.push_back(item.string);
            }
            return true;
          };
          const auto* weights = encoded.member("weights");
          if (!read_strings("topology", resource.topology_ids) ||
              !read_strings("members", resource.member_ids) ||
              !expect_kind(weights, Json::Kind::array, "component weights", error)) return invalid(error);
          for (const auto& item : weights->array) {
            ComponentWeight weight;
            if (item.kind != Json::Kind::object ||
                !read_string(item, "component", weight.component_id, error) ||
                !read_number(item, "value", weight.value, error)) return invalid(error);
            resource.weights.push_back(std::move(weight));
          }
          value.cloner_components.push_back(std::move(resource));
        }
        if (!read_effector_assignments(assignments, value.cloner_effectors, value.id))
          return invalid("effector assignment is invalid");
        // A fill's color is a field of the Generate record.
        const auto read_fill = [&](std::string_view key, FillIntent& fill) {
          const auto* encoded = node.member(key);
          return expect_kind(encoded, Json::Kind::object, key, error) &&
              read_string(*encoded, "id", fill.id, error) &&
              is_uuid_v7(fill.id.text()) && identities.insert(fill.id.text()).second;
        };
        if (!read_fill("primary_fill", value.primary_fill) ||
            !read_fill("secondary_fill", value.secondary_fill) ||
            !read_fill("tertiary_fill", value.tertiary_fill))
          return invalid("generate fill is invalid");
        migrate_packing_field_references(value);
        decoded.append(decoded.generate_modifiers_, std::move(value));
