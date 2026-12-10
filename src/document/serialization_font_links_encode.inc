    stream << ",\n      \"linked_fonts\":[";
    for (std::size_t i = 0; i < text.linked_fonts.size(); ++i) {
      if (i) stream << ',';
      const auto& font = text.linked_fonts[i];
      stream << "{\"family\":\"" << escaped(font.family) << "\",\"resolved_family\":\"" << escaped(font.resolved_family)
             << "\",\"locator\":\"" << escaped(font.locator) << "\",\"digest\":\"" << escaped(font.digest)
             << "\",\"style\":\"" << escaped(font.style)
             << "\",\"relative_path\":" << (font.relative_path ? "true" : "false") << '}';
    }
    stream << ']';
