        const auto read_text_values = [&](const Json& object, TextTypographyValues& values) {
          const auto* json = object.member("typography");
          if (!json) return true;
          if (json->kind != Json::Kind::object) return false;
          for (const auto& [id, item] : json->object) {
            TextTypographyValue v;
            if (item.kind == Json::Kind::number) v = item.number;
            else if (item.kind == Json::Kind::boolean) v = item.boolean;
            else if (item.kind == Json::Kind::string) v = item.string;
            else return false;
            if (!valid_text_typography_value(id, v)) return false;
            values.emplace(id, std::move(v));
          }
          return true;
        };
        if (const auto* sets = node.member("character_selections")) {
          if (sets->kind != Json::Kind::array) return invalid("invalid Character Selection Sets");
          for (const auto& json : sets->array) {
            CharacterSelectionSet set;
            const auto* ranges = json.member("ranges");
            if (!read_string(json, "id", set.id, error) || !read_string(json, "name", set.name, error) ||
                !ranges || ranges->kind != Json::Kind::array) return invalid("invalid Character Selection Set");
            for (const auto& r : ranges->array) {
              double start{}, end{};
              if (!read_number(r, "start", start, error) || !read_number(r, "end", end, error) ||
                  !serialized_size_offset(start) || !serialized_size_offset(end)) return invalid("invalid character range");
              set.ranges.push_back({static_cast<std::size_t>(start), static_cast<std::size_t>(end)});
            }
            value.character_selections.push_back(std::move(set));
          }
        }
        if (const auto* ranges = node.member("formatting_ranges")) {
          if (ranges->kind != Json::Kind::array) return invalid("invalid text formatting ranges");
          std::set<std::string> range_ids;
          for (const auto& json : ranges->array) {
            TextFormattingRange range;
            double start{}, end{};
            if (!read_string(json, "id", range.id, error) || !range_ids.insert(range.id).second ||
                !read_number(json, "start", start, error) || !read_number(json, "end", end, error) ||
                !serialized_size_offset(start) || !serialized_size_offset(end)) return invalid("invalid text formatting range");
            range.start = static_cast<std::size_t>(start); range.end = static_cast<std::size_t>(end);
            value.formatting_ranges.push_back(std::move(range));
          }
        }
