  // SWATCH-001 document swatches, decoded before animation tracks so swatch
  // color tracks validate against their typed address.
  if (const auto* swatches = root.member("swatches")) {
    if (schema < 142 || !expect_kind(swatches, Json::Kind::object, "swatches", error))
      return invalid(error.empty() ? "swatches require schema 142" : error);
    const auto read_color_text = [&](const Json& object, std::string_view key, Color& color) {
      std::string text;
      if (!read_string(object, key, text, error)) return false;
      const auto parsed = decoded_color(text);
      if (parsed) color = *parsed;
      return parsed.has_value();
    };
    // SWATCH-002 resolved link stop arrays: {id, offset, color[, interpolation][, midpoint]}.
    const auto read_stops = [&](const Json* value, std::vector<GradientStop>& stops) {
      if (!value || value->kind != Json::Kind::array) return false;
      for (const auto& encoded : value->array) {
        GradientStop stop;
        if (encoded.kind != Json::Kind::object || !read_string(encoded, "id", stop.id, error) ||
            !read_number(encoded, "offset", stop.offset, error) || !read_color_text(encoded, "color", stop.color))
          return false;
        if (const auto* name = encoded.member("interpolation")) {
          const auto interpolation = name->kind == Json::Kind::string
              ? parse_gradient_stop_interpolation(name->string) : std::nullopt;
          if (!interpolation) return false;
          stop.interpolation = *interpolation;
        }
        if (const auto* midpoint = encoded.member("midpoint")) {
          if (midpoint->kind != Json::Kind::number || !(midpoint->number >= kGradientMidpointMinimum) ||
              !(midpoint->number <= kGradientMidpointMaximum)) return false;
          stop.midpoint = midpoint->number;
        }
        stops.push_back(std::move(stop));
      }
      return true;
    };
    const auto array = [&](std::string_view key) -> const Json* {
      const auto* value = swatches->member(key);
      return expect_kind(value, Json::Kind::array, key, error) ? value : nullptr;
    };
    const auto* groups = array("groups");
    const auto* items = groups ? array("items") : nullptr;
    const auto* links = items ? array("links") : nullptr;
    const auto* recent = links ? array("recent") : nullptr;
    if (!recent) return invalid(error.empty() ? "invalid swatches" : error);
    auto& state = decoded.swatches_.write();
    for (const auto& encoded : groups->array) {
      SwatchGroupIntent group;
      if (encoded.kind != Json::Kind::object || !read_string(encoded, "id", group.id, error) ||
          !read_string(encoded, "name", group.name, error) ||
          !read_bool(encoded, "collapsed", group.collapsed, error))
        return invalid(error.empty() ? "invalid swatch group" : error);
      state.groups.push_back(std::move(group));
    }
    for (const auto& encoded : items->array) {
      SwatchIntent swatch;
      std::string type, kind;
      if (encoded.kind != Json::Kind::object || !read_string(encoded, "id", swatch.id, error) ||
          !read_string(encoded, "name", swatch.name, error) || !read_string(encoded, "type", type, error) ||
          !read_string(encoded, "kind", kind, error) || !read_string(encoded, "group", swatch.group, error) ||
          !is_uuid_v7(swatch.id.text()))
        return invalid(error.empty() ? "invalid swatch" : error);
      const auto parsed_type = parse_swatch_type(type);
      const auto parsed_kind = parse_swatch_kind(kind);
      if (!parsed_type || !parsed_kind) return invalid("invalid swatch type or kind");
      swatch.type = *parsed_type;
      swatch.kind = *parsed_kind;
      // The color and stop values are swatch and swatch stop records; a gradient's
      // color follows its first stop once they are stored.
      records.push_back({AuthoredRecord::swatch, swatch.id, {}, &encoded});
      if (const auto* stops = encoded.member("stops")) {
        if (stops->kind != Json::Kind::array) return invalid("invalid gradient swatch stops");
        for (const auto& stop_json : stops->array) {
          GradientStop stop;
          if (stop_json.kind != Json::Kind::object || !read_string(stop_json, "id", stop.id, error) ||
              !is_uuid_v7(stop.id.text()))
            return invalid(error.empty() ? "invalid gradient swatch stop" : error);
          records.push_back({AuthoredRecord::swatch_stop, swatch.id, {stop.id}, &stop_json});
          swatch.stops.push_back(std::move(stop));
        }
      }
      // SWATCH-003 optional library origin {name, swatch}.
      if (const auto* library = encoded.member("library")) {
        SwatchLibrarySource source;
        if (library->kind != Json::Kind::object || !read_string(*library, "name", source.library, error) ||
            !read_string(*library, "swatch", source.swatch, error) || source.library.empty() ||
            !is_uuid_v7(source.swatch.text()))
          return invalid(error.empty() ? "invalid swatch library source" : error);
        swatch.source = std::move(source);
      }
      state.swatches.push_back(std::move(swatch));
    }
    for (const auto& encoded : links->array) {
      SwatchLink link;
      if (encoded.kind != Json::Kind::object || !read_string(encoded, "owner", link.target.owner, error) ||
          !read_string(encoded, "property", link.target.property, error) ||
          !read_string(encoded, "swatch", link.swatch, error) ||
          !read_color_text(encoded, "resolved", link.resolved))
        return invalid(error.empty() ? "invalid swatch link" : error);
      state.links.push_back(std::move(link));
    }
    if (const auto* gradient_links = swatches->member("gradient_links")) {
      if (schema < 144 || gradient_links->kind != Json::Kind::array)
        return invalid("gradient swatch links require schema 144");
      for (const auto& encoded : gradient_links->array) {
        GradientSwatchLink link;
        if (encoded.kind != Json::Kind::object || !read_string(encoded, "owner", link.target.owner, error) ||
            !read_string(encoded, "property", link.target.property, error) ||
            !read_string(encoded, "swatch", link.swatch, error) ||
            !read_stops(encoded.member("resolved"), link.resolved))
          return invalid(error.empty() ? "invalid gradient swatch link" : error);
        state.gradient_links.push_back(std::move(link));
      }
    }
    for (const auto& encoded : recent->array) {
      const auto color = encoded.kind == Json::Kind::string ? decoded_color(encoded.string) : std::nullopt;
      if (!color) return invalid("invalid recent color");
      state.recent.push_back(*color);
    }
    if (!valid_swatches(decoded)) return invalid("invalid document swatches");
  }
