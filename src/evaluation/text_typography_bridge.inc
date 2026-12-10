VectoTextTypography bridge_typography(const TextIntent& text,
    std::optional<std::size_t> byte, std::vector<float>& tabs) {
  const auto value = [&](std::string_view id) { return text_typography_value(text, id, byte); };
  const auto number = [&](std::string_view id) { return static_cast<float>(std::get<double>(value(id))); };
  const auto mode = [&](std::string_view id, std::initializer_list<std::string_view> choices) {
    const auto token = std::get<std::string>(value(id));
    return static_cast<std::uint8_t>(std::distance(choices.begin(), std::find(choices.begin(), choices.end(), token)));
  };
  VectoTextTypography result{};
  result.tracking = number(kTextTracking); result.leading = number(kTextLeading);
  result.word_spacing = number("text.word_spacing"); result.pair_adjustment = number("text.kerning_adjustment");
  result.slant = number("text.slant"); result.baseline_shift = number("text.baseline_shift");
  result.scale_x = number("text.scale_x") / 100; result.scale_y = number("text.scale_y") / 100;
  result.paragraph_before = number("text.paragraph_before"); result.paragraph_after = number("text.paragraph_after");
  result.indent_left = number("text.indent_left"); result.indent_right = number("text.indent_right");
  result.indent_first = number("text.indent_first"); result.tab_interval = number("text.tab_interval");
  result.capitalization = mode("text.capitalization", {"original", "uppercase", "lowercase", "title-case"});
  result.caps = mode("text.caps", {"normal", "small-caps", "all-small-caps"});
  result.script = mode("text.script", {"normal", "superscript", "subscript"});
  result.kerning = mode("text.kerning", {"metrics", "off", "manual"});
  result.alignment = mode(kTextAlignment, {"start", "center", "end"});
  result.justify = std::get<bool>(value("text.justify"));
  result.direction = mode("text.direction", {"auto", "ltr", "rtl"});
  constexpr std::string_view flags[]{"text.ligatures", "text.discretionary_ligatures", "text.contextual_alternates",
      "text.fractions", "text.slashed_zero", "text.underline", "text.strikethrough"};
  for (std::size_t i = 0; i < std::size(flags); ++i) if (std::get<bool>(value(flags[i]))) result.features |= 1u << i;
  result.features |= static_cast<std::uint32_t>(mode("text.figure_style", {"default", "lining", "old-style"})) << 8;
  result.features |= static_cast<std::uint32_t>(mode("text.figure_width", {"default", "proportional", "tabular"})) << 10;
  const auto numbers = [](const std::string& text, const auto& append) {
    std::istringstream stream(text);
    double v{}; char separator{};
    while (stream >> v) { append(v); if (!(stream >> separator)) break; }
  };
  numbers(std::get<std::string>(value("text.tab_stops")), [&](double v) { tabs.push_back(static_cast<float>(v)); });
  numbers(std::get<std::string>(value("text.stylistic_sets")), [&](double v) { result.stylistic_sets |= 1u << (static_cast<unsigned>(v) - 1); });
  result.tab_stops = tabs.data(); result.tab_count = tabs.size();
  return result;
}
