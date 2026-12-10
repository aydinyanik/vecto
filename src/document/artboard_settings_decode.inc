    if (const auto* page = artboard_json.member("page_settings")) {
      std::string unit, profile;
      if (!read_string(*page, "unit", unit, error) || !read_string(*page, "profile", profile, error) ||
          !read_number(*page, "ppi", artboard.settings.resolution_ppi, error))
        return invalid("Invalid artboard print settings");
      if (profile.starts_with("icc:")) {
        artboard.settings.output_icc = resolved_icc_profile(profile);
        if (!valid_icc_reference(artboard.settings.output_icc)) return invalid("Invalid ICC profile reference for artboard output");
      } else if (profile != "document") {
        artboard.settings.output_profile = parse_color_profile(profile);
        if (!artboard.settings.output_profile) return invalid("Invalid artboard output profile");
      }
      const auto unit_parsed = parse_length_unit(unit);
      if (!unit_parsed) return invalid("Invalid artboard unit");
      artboard.settings.unit = *unit_parsed;
      const auto read_edges = [&](const char* key, PageEdges& edges) {
        const auto* array = page->member(key);
        if (!array || array->kind != Json::Kind::array || array->array.size() != 4) return false;
        double* values[]{&edges.top, &edges.right, &edges.bottom, &edges.left};
        for (std::size_t i = 0; i < 4; ++i) {
          if (array->array[i].kind != Json::Kind::number) return false;
          *values[i] = array->array[i].number;
        }
        return true;
      };
      if (!read_edges("bleed", artboard.settings.bleed) || !read_edges("margins", artboard.settings.margins) ||
          !valid_artboard_settings(artboard.settings, artboard.width, artboard.height))
        return invalid("Invalid artboard bleed or margins");
    } else if (schema >= 110) return invalid("Missing artboard page settings");
