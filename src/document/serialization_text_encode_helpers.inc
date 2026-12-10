  const auto write_text_values = [&](const auto& values) {
    stream << '{';
    bool first = true;
    for (const auto& [id, value] : values) {
      if (!first) stream << ',';
      first = false;
      stream << '"' << escaped(id) << "\":";
      std::visit([&](const auto& v) {
        using T = std::remove_cvref_t<decltype(v)>;
        if constexpr (std::is_same_v<T, std::string>) stream << '"' << escaped(v) << '"';
        else if constexpr (std::is_same_v<T, bool>) stream << (v ? "true" : "false");
        else if constexpr (std::is_same_v<T, Color>) stream << '"' << color_serialized(v) << '"';
        else stream << decimal(v);
      }, value);
    }
    stream << '}';
  };
  const auto write_text_font_override = [&](const TextFontOverride& font) {
    TextTypographyValues values;
    if (font.family) values.emplace("family", *font.family);
    if (font.style) values.emplace("style", *font.style);
    if (font.weight) values.emplace("weight", *font.weight);
    if (font.stretch) values.emplace("stretch", static_cast<double>(*font.stretch));
    write_text_values(values);
  };
  const auto write_text_ranges = [&](const TextIntent& text) {
    stream << ",\n      \"formatting_ranges\": [";
    bool first = true;
    for (const auto& range : text.formatting_ranges) {
      if (!first) stream << ',';
      first = false;
      stream << "{\"id\":\"" << escaped(range.id) << "\",\"start\":"
             << range.start << ",\"end\":" << range.end << '}';
    }
    stream << ']';
    stream << ",\n      \"character_selections\": [";
    first = true;
    for (const auto& set : text.character_selections) {
      if (!first) stream << ',';
      first = false;
      stream << "{\"id\":\"" << escaped(set.id) << "\",\"name\":\"" << escaped(set.name) << "\",\"ranges\":[";
      bool first_range = true;
      for (const auto& range : set.ranges) {
        if (!first_range) stream << ',';
        first_range = false;
        stream << "{\"start\":" << range.start << ",\"end\":" << range.end << '}';
      }
      stream << "]}";
    }
    stream << ']';
  };
