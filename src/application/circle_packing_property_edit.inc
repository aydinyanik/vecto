  if (edit.id.starts_with("circle_packing.")) {
    auto& p = generate.circle_packing;
    if (edit.id == "circle_packing.target") {
      const auto* text = std::get_if<std::string>(&edit.value);
      if (!text || (!text->empty() && !is_uuid_v7(*text))) return failure("Invalid target curve reference");
      p.target = text->empty() ? std::nullopt : std::optional{Uuid{*text}};
      return success();
    }
    bool valid = false;
    visit_circle_packing_number(p, edit.id, [&](auto& number, double low, double high) {
      const auto* value = std::get_if<double>(&edit.value);
      if (!value) return;
      const auto next = edited(number, *value, edit.mode);
      using Number = std::remove_cvref_t<decltype(number)>;
      valid = is_finite(next) && next >= low && next <= high &&
          (!std::is_integral_v<Number> || std::floor(next) == next);
      if (valid) number = static_cast<Number>(next);
    });
    visit_circle_packing_choice(p, edit.id, [&](auto& choice, const auto& names) {
      const auto* text = std::get_if<std::string>(&edit.value);
      if (!text) return;
      const auto found = std::ranges::find(names, *text);
      valid = found != names.end();
      if (valid) choice = static_cast<std::remove_cvref_t<decltype(choice)>>(found - names.begin());
    });
    return valid ? success() : failure("Invalid Circle Packer value");
  }
