  if (edit.id.starts_with("halftone.")) {
    auto& h = generate.halftone;
    if (edit.id == kHalftoneShapesProperty) {
      const auto* text = std::get_if<std::string>(&edit.value);
      auto shapes = text ? parse_halftone_shape_list(*text) : std::nullopt;
      if (!shapes) return failure("Shape Set takes up to 64 distinct comma-separated object IDs");
      h.shapes = std::move(*shapes);
    } else if (edit.id.starts_with(kHalftoneShapesPrefix)) {
      // Shape Set list: structural and not animated. Add, per-entry replace/remove,
      // clear; document validation refuses targets that are not vector objects.
      const auto* text = std::get_if<std::string>(&edit.value);
      const auto action = std::string_view(edit.id).substr(kHalftoneShapesPrefix.size());
      if (action == "add") {
        if (!text || !is_uuid_v7(*text)) return failure("Choose a Shape Set object");
        if (std::ranges::find(h.shapes, Uuid{*text}) == h.shapes.end()) {
          if (h.shapes.size() >= kHalftoneMaxGlyphs) return failure("Shape Set holds at most 64 objects");
          h.shapes.push_back(Uuid{*text});
        }
      } else if (action == "clear") {
        h.shapes.clear();
      } else {
        const auto entry = object_field_source_entry(edit.id, kHalftoneShapesPrefix);
        const bool remove = edit.id.ends_with(".remove");
        if (!entry || !(remove || edit.id.ends_with(".source")))
          return failure("Invalid Shape Set entry edit");
        if (!remove && (!text || (!text->empty() && !is_uuid_v7(*text))))
          return failure("Choose a Shape Set object");
        // A mixed selection edits only the generators that hold the entry.
        const auto at = std::ranges::find(h.shapes, *entry);
        if (at != h.shapes.end() && (remove || *text != entry->text())) {
          if (remove || text->empty() || std::ranges::find(h.shapes, Uuid{*text}) != h.shapes.end())
            h.shapes.erase(at);
          else
            *at = Uuid{*text};
        }
      }
    } else if (edit.id == "halftone.source" || edit.id == "halftone.custom_shape") {
      const auto* text = std::get_if<std::string>(&edit.value);
      if (!text || (!text->empty() && !is_uuid_v7(*text))) return failure("Invalid Halftone reference");
      (edit.id == "halftone.source" ? h.source : h.custom_shape) =
          text->empty() ? std::nullopt : std::optional{Uuid{*text}};
    } else if (edit.id == "halftone.invert" || edit.id == "halftone.preserve_colors") {
      const auto* value = std::get_if<bool>(&edit.value);
      if (!value) return failure("Halftone option requires a boolean");
      (edit.id == "halftone.invert" ? h.invert : h.preserve_colors) = *value;
    } else if (edit.id == "halftone.shape" || edit.id == "halftone.channel" ||
               edit.id == "halftone.order" || edit.id == "halftone.fit") {
      const auto* text = std::get_if<std::string>(&edit.value);
      if (!text) return failure("Halftone choice requires a name");
      if (edit.id == "halftone.shape") {
        const auto choice = halftone_choice<HalftoneShape>(*text, kHalftoneShapes);
        if (!choice) return failure("Invalid Halftone shape");
        h.shape = *choice;
      } else if (edit.id == "halftone.channel") {
        const auto choice = halftone_choice<HalftoneChannel>(*text, kHalftoneChannels);
        if (!choice) return failure("Invalid Halftone channel");
        h.channel = *choice;
      } else if (edit.id == "halftone.order") {
        const auto choice = parse_halftone_mark<HalftoneGlyphOrder>(*text);
        if (!choice) return failure("Invalid Halftone glyph order");
        h.order = *choice;
      } else {
        const auto choice = parse_halftone_mark<HalftoneGlyphFit>(*text);
        if (!choice) return failure("Invalid Halftone glyph fit");
        h.fit = *choice;
      }
    } else if (edit.id == "halftone.characters" || edit.id == "halftone.font_family" ||
               edit.id == "halftone.font_style") {
      const auto* text = std::get_if<std::string>(&edit.value);
      if (!text) return failure("Halftone text requires a string");
      if (edit.id == "halftone.characters") {
        if (!valid_halftone_characters(*text)) return failure("Character Set must be printable text up to 512 bytes");
        h.characters = *text;
      } else if (edit.id == "halftone.font_family") {
        if (!valid_halftone_font_name(*text, false)) return failure("Choose a font family");
        h.font_family = *text;
      } else {
        if (!valid_halftone_font_name(*text, true)) return failure("Invalid font style");
        h.font_style = *text;
      }
    } else {
      const auto* value = std::get_if<double>(&edit.value);
      bool valid = false;
      visit_halftone_number(h, edit.id, [&](auto& target, double low, double high) {
        using Number = std::remove_cvref_t<decltype(target)>;
        if (!value || !std::isfinite(*value)) return;
        const auto next = edited(double(target), *value, edit.mode);
        valid = std::isfinite(next) && next >= low && next <= high &&
            (!std::is_integral_v<Number> || std::floor(next) == next);
        if (valid) target = static_cast<Number>(next);
      });
      if (!valid) return failure("Halftone value is out of range");
    }
    return success();
  }
