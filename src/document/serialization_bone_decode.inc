        if (type == "bone") {
          const auto* b = node.member("bone");
          if (!b || b->kind != Json::Kind::object) return invalid("Bone settings are missing");
          auto& bone = value.bone.emplace();
          // Limits and stretch are fields of the group record; IK chains are constraint tags.
          if (!read_number(*b, "length", bone.length, error) ||
              !read_number(*b, "rest_x", bone.rest.position.x, error) || !read_number(*b, "rest_y", bone.rest.position.y, error) ||
              !read_number(*b, "rest_rotation", bone.rest.rotation, error)) return invalid(error);
          // Optional: a pose held by Setup Mode when the file was saved.
          if (b->member("held_x") &&
              (!read_number(*b, "held_x", bone.held_pose.position.x, error) ||
               !read_number(*b, "held_y", bone.held_pose.position.y, error) ||
               !read_number(*b, "held_rotation", bone.held_pose.rotation, error))) return invalid(error);
        }
        // Live Fill (group components share this decoder): fills and their faces;
        // Gap, Expand and each fill's color store once every record is appended.
        if (const auto* live = node.member("live_paint")) {
          const auto* fills = live->kind == Json::Kind::object ? live->member("fills") : nullptr;
          if (!fills || fills->kind != Json::Kind::array || fills->array.size() > 100000) return invalid("Invalid Live Fill");
          auto& paint = value.live_paint.emplace();
          for (const auto& encoded : fills->array) {
            LivePaintFillIntent fill;
            const auto* boundary = encoded.kind == Json::Kind::object ? encoded.member("boundary") : nullptr;
            if (!boundary || boundary->kind != Json::Kind::array || !read_string(encoded, "id", fill.id, error) ||
                !read_number(encoded, "area", fill.area, error)) return invalid("Invalid Live Fill fill");
            for (const auto& key : boundary->array) {
              if (key.kind != Json::Kind::array || key.array.size() != 3 || key.array[0].kind != Json::Kind::string ||
                  key.array[1].kind != Json::Kind::number || key.array[2].kind != Json::Kind::number ||
                  key.array[1].number < 0 || key.array[1].number > 4294967295.0) return invalid("Invalid Live Fill fill");
              fill.boundary.push_back({Uuid{key.array[0].string}, std::uint32_t(key.array[1].number), key.array[2].number != 0});
            }
            std::ranges::sort(fill.boundary);
            records.push_back({AuthoredRecord::live_paint_fill, value.id, {fill.id}, &encoded});
            paint.fills.push_back(std::move(fill));
          }
        }
        // A plain Null's rig shape: its fields store once every record is appended.
        if (const auto* d = node.member("null_display")) {
          if (d->kind != Json::Kind::object || !plain_null(value)) return invalid("Invalid Null display");
          records.push_back({AuthoredRecord::null_display, value.id, {}, d});
        }
