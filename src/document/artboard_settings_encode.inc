    const auto write_edges = [&](const PageEdges& edges) {
      stream << '[' << decimal(edges.top) << ',' << decimal(edges.right) << ','
             << decimal(edges.bottom) << ',' << decimal(edges.left) << ']';
    };
    stream << "      \"page_settings\": {\"unit\":\"" << length_unit_symbol(artboard.settings.unit)
           << "\",\"ppi\":" << decimal(artboard.settings.resolution_ppi)
           << ",\"profile\":\"" << (artboard.settings.output_icc ? "icc:" + artboard.settings.output_icc->sha256 :
                  std::string(artboard.settings.output_profile ?
                  color_profile_name(*artboard.settings.output_profile) : std::string_view{"document"}))
           << "\",\"bleed\":";
    write_edges(artboard.settings.bleed);
    stream << ",\"margins\":"; write_edges(artboard.settings.margins);
    stream << "},\n";
