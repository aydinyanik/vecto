      } else if (type == "path" || type == "spline_3d") {
        // A 3D Spline is stored as a path record; its local Z arrives with the
        // point records once every node is appended.
        PathIntent value;
        if (!read_common(node, value) || !read_children(node, value.children))
          return invalid(error);
        const auto *properties = node.member("properties");
        const auto *even_odd =
            properties ? properties->member("path.even_odd") : nullptr;
        if (!expect_kind(even_odd, Json::Kind::boolean, "path.even_odd", error))
          return invalid(error);
        value.even_odd = even_odd->boolean;
        const auto *contours = node.member("contours");
        if (!expect_kind(contours, Json::Kind::array, "path contours", error))
          return invalid(error);
        const auto read_vector = [&](const Json *vector,
                                     std::optional<Point> &output) {
          if (!vector || vector->kind == Json::Kind::null) {
            output.reset();
            return true;
          }
          if (vector->kind != Json::Kind::array || vector->array.size() != 2 ||
              vector->array[0].kind != Json::Kind::number ||
              vector->array[1].kind != Json::Kind::number)
            return false;
          output = Point{vector->array[0].number, vector->array[1].number};
          return true;
        };
        // Anchor positions, handles and corner radii are path point records,
        // stored once every record is appended.
        std::uint32_t anchor_position = 0;
        for (const auto &contour_json : contours->array) {
          if (contour_json.kind != Json::Kind::object)
            return invalid("path contour must be an object");
          PathContourIntent contour;
          const auto *closed = contour_json.member("closed");
          if (!read_string(contour_json, "id", contour.id, error) ||
              !is_uuid_v7(contour.id.text()) ||
              !identities.insert(contour.id.text()).second ||
              !expect_kind(closed, Json::Kind::boolean, "path contour closed",
                           error))
            return invalid(error.empty()
                               ? "path contour id is invalid or duplicated"
                               : error);
          contour.closed = closed->boolean;
          const auto *anchors = contour_json.member("anchors");
          const auto *segments = contour_json.member("segments");
          if (!expect_kind(anchors, Json::Kind::array, "path anchors", error) ||
              !expect_kind(segments, Json::Kind::array, "path segments", error))
            return invalid(error);
          for (const auto &anchor_json : anchors->array) {
            if (anchor_json.kind != Json::Kind::object)
              return invalid("path anchor must be an object");
            PathAnchorIntent anchor;
            double point_id{};
            if (!read_number(anchor_json, "point_id", point_id, error) ||
                !std::isfinite(point_id) || point_id < 0 || point_id > UINT32_MAX ||
                std::floor(point_id) != point_id)
              return invalid("Curve Point ID must be a non-negative integer");
            anchor.point_id = static_cast<std::uint32_t>(point_id);
            std::string point_type;
            if (!read_string(anchor_json, "id", anchor.id, error) ||
                !is_uuid_v7(anchor.id.text()) ||
                !identities.insert(anchor.id.text()).second ||
                !read_string(anchor_json, "point_type", point_type, error))
              return invalid(error.empty()
                                 ? "path anchor is invalid or duplicated"
                                 : error);
            const auto parsed_type = parse_path_point_type(point_type);
            if (!parsed_type)
              return invalid("path point_type is invalid");
            anchor.type = *parsed_type;
            records.push_back({AuthoredRecord::path_point, value.id, {anchor.id}, &anchor_json, anchor_position++});
            const auto* binding = anchor_json.member("binding");
            if (!binding || (binding->kind != Json::Kind::null && binding->kind != Json::Kind::object))
              return invalid("path binding must be an object or null");
            if (binding->kind == Json::Kind::object) {
              PathPointBinding binding_value;
              std::optional<Point> position;
              if (!read_string(*binding, "controller", binding_value.controller, error) ||
                  !is_uuid_v7(binding_value.controller.text()) ||
                  !read_vector(binding->member("bind_position"), position) || !position)
                return invalid("invalid path point binding");
              binding_value.bind_position = *position;
              anchor.binding = binding_value;
            }
            contour.anchors.push_back(std::move(anchor));
          }
          for (const auto &segment : segments->array) {
            if (segment.kind != Json::Kind::string ||
                !is_uuid_v7(segment.string) ||
                !identities.insert(segment.string).second)
              return invalid("path segment id is invalid or duplicated");
            contour.segments.push_back(Uuid{segment.string});
          }
          value.contours.push_back(std::move(contour));
        }
        const auto* profile = node.member("pressure_profile");
        if (!expect_kind(profile, Json::Kind::array, "path pressure_profile", error))
          return invalid(error);
        for (const auto& knot_json : profile->array) {
          PathPressureKnot knot;
          if (knot_json.kind != Json::Kind::object ||
              !read_number(knot_json, "position", knot.position, error) ||
              !read_number(knot_json, "pressure", knot.pressure, error) ||
              !read_number(knot_json, "tilt_x", knot.tilt_x, error) ||
              !read_number(knot_json, "tilt_y", knot.tilt_y, error) ||
              !read_number(knot_json, "velocity", knot.velocity, error) ||
              // Roll is written only when captured.
              (knot_json.member("roll") && !read_number(knot_json, "roll", knot.roll, error)))
            return invalid(error.empty() ? "path pressure knot is invalid" : error);
          value.pressure_profile.push_back(knot);
        }
        if (const auto* tags = node.member("point_selection_tags")) {
          if (!expect_kind(tags, Json::Kind::array, "point selection tags", error))
            return invalid(error);
          for (const auto& json : tags->array) {
            PointSelectionTag tag;
            if (!read_string(json, "id", tag.id, error) ||
                !is_uuid_v7(tag.id.text()) || !identities.insert(tag.id.text()).second ||
                !read_string(json, "name", tag.name, error))
              return invalid("invalid point selection tag identity or name");
            const auto* members = json.member("members");
            if (!expect_kind(members, Json::Kind::array, "tag members", error))
              return invalid(error);
            for (const auto& member : members->array) {
              if (member.kind != Json::Kind::string) return invalid("invalid tag member");
              tag.members.push_back(Uuid{member.string});
            }
            std::ranges::sort(tag.members, {}, &Uuid::text);
            value.point_selection_tags.push_back(std::move(tag));
          }
        } else return invalid("missing point_selection_tags");
        if (!valid_path_intent(value))
          return invalid("editable path intent is invalid");
        if (type == "spline_3d") {
          Spline3DIntent spline;
          static_cast<PathIntent&>(spline) = std::move(value);
          decoded.append(decoded.splines_3d_, std::move(spline));
        } else {
          decoded.append(decoded.paths_, std::move(value));
        }
