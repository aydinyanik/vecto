  if (edit.id.starts_with("image_trace.")) {
    if (generate.kind != GenerateModifierKind::image_trace) return failure("Ineligible Image Trace parameter");
    auto& trace = generate.image_trace;
    if (edit.id == "image_trace.mode") {
      const auto* text = std::get_if<std::string>(&edit.value);
      const auto mode = text ? parse_image_trace_mode(*text) : std::nullopt;
      if (!mode) return failure("Invalid Image Trace mode");
      trace.mode = *mode;
    } else if (edit.id == "image_trace.ignore_white") {
      const auto* value = std::get_if<bool>(&edit.value);
      if (!value) return failure("Ignore White requires a Boolean");
      trace.ignore_white = *value;
    } else {
      const auto* value = std::get_if<double>(&edit.value);
      bool valid = false;
      visit_image_trace_number(trace, edit.id, [&](auto& target, double low, double high) {
        using Number = std::remove_cvref_t<decltype(target)>;
        if (!value || !std::isfinite(*value)) return;
        const auto next = edited(double(target), *value, edit.mode);
        valid = std::isfinite(next) && next >= low && next <= high &&
            (!std::is_integral_v<Number> || std::floor(next) == next);
        if (valid) target = static_cast<Number>(next);
      });
      if (!valid) return failure("Image Trace value is out of range");
    }
    return success();
  }
