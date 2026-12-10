namespace {
using TG = TextTypographyGroup;
const TextTypographyProperty typography_properties[] = {
    {kTextFontFamily, "Font", TG::toolbar, std::string{"Noto Sans"}},
    {kTextFontStyle, "Style", TG::toolbar, std::string{"Regular"}},
    {kTextFontWeight, "Weight", TG::toolbar, 400.0, 1, 1000, 1},
    {kTextFontStretch, "Font width", TG::advanced, 100.0, 1, 1000, 1},
    {kTextSize, "Size", TG::toolbar, 48.0, 0.01, 10000, 1},
    {kTextAlignment, "Alignment", TG::toolbar, std::string{"start"}, 0, 0, 1, "start|center|end", true},
    {"text.justify", "Justify", TG::toolbar, false, 0, 0, 1, {}, true},
    {"text.capitalization", "Capitalization", TG::character, std::string{"original"}, 0, 0, 1, "original|uppercase|lowercase|title-case"},
    {"text.caps", "Small caps", TG::character, std::string{"normal"}, 0, 0, 1, "normal|small-caps|all-small-caps"},
    {"text.script", "Position", TG::character, std::string{"normal"}, 0, 0, 1, "normal|superscript|subscript"},
    {"text.slant", "Slant", TG::character, 0.0, -80, 80, 1},
    {"text.underline", "Underline", TG::character, false},
    {"text.strikethrough", "Strikethrough", TG::character, false},
    {"text.kerning", "Kerning", TG::spacing, std::string{"metrics"}, 0, 0, 1, "metrics|off|manual"},
    {"text.kerning_adjustment", "Pair adjustment", TG::spacing, 0.0, -1000, 1000, 0.1},
    {kTextTracking, "Letter spacing", TG::spacing, 0.0, -1000, 1000, 0.1},
    {"text.word_spacing", "Word spacing", TG::spacing, 0.0, -1000, 10000, 0.1},
    {kTextLeading, "Line height", TG::spacing, 1.2, 0.01, 100, 0.05},
    {"text.baseline_shift", "Baseline shift", TG::spacing, 0.0, -10000, 10000, 1},
    {"text.scale_x", "Horizontal scale", TG::spacing, 100.0, 1, 1000, 1},
    {"text.scale_y", "Vertical scale", TG::spacing, 100.0, 1, 1000, 1},
    {"text.paragraph_before", "Space before", TG::paragraph, 0.0, 0, 10000, 1, {}, true},
    {"text.paragraph_after", "Space after", TG::paragraph, 0.0, 0, 10000, 1, {}, true},
    {"text.indent_left", "Left indent", TG::paragraph, 0.0, 0, 10000, 1, {}, true},
    {"text.indent_right", "Right indent", TG::paragraph, 0.0, 0, 10000, 1, {}, true},
    {"text.indent_first", "First-line indent", TG::paragraph, 0.0, -10000, 10000, 1, {}, true},
    {"text.tab_interval", "Default tab interval", TG::paragraph, 96.0, 1, 10000, 1, {}, true},
    {"text.tab_stops", "Tab stops", TG::paragraph, std::string{}, 0, 0, 1, {}, true},
    {"text.direction", "Direction", TG::paragraph, std::string{"auto"}, 0, 0, 1, "auto|ltr|rtl", true},
    {"text.ligatures", "Standard ligatures", TG::advanced, true},
    {"text.discretionary_ligatures", "Discretionary ligatures", TG::advanced, false},
    {"text.contextual_alternates", "Contextual alternates", TG::advanced, true},
    {"text.figure_style", "Figures", TG::advanced, std::string{"default"}, 0, 0, 1, "default|lining|old-style"},
    {"text.figure_width", "Figure width", TG::advanced, std::string{"default"}, 0, 0, 1, "default|proportional|tabular"},
    {"text.fractions", "Fractions", TG::advanced, false},
    {"text.slashed_zero", "Slashed zero", TG::advanced, false},
    {"text.stylistic_sets", "Stylistic sets", TG::advanced, std::string{}},
};

} // namespace

bool valid_text_number_list(std::string_view text, double high, bool integer) noexcept {
  double previous{};
  while (!text.empty()) {
    const auto separator = text.find(',');
    auto token = text.substr(0, separator);
    while (!token.empty() && token.front() == ' ') token.remove_prefix(1);
    while (!token.empty() && token.back() == ' ') token.remove_suffix(1);
    double value{};
    const auto parsed = std::from_chars(token.data(), token.data() + token.size(), value);
    if (parsed.ec != std::errc{} || parsed.ptr != token.data() + token.size() ||
        !is_finite(value) || value <= previous || value > high ||
        (integer && std::floor(value) != value)) return false;
    previous = value;
    if (separator == std::string_view::npos) return true;
    text.remove_prefix(separator + 1);
    if (text.empty()) return false;
  }
  return true;
}
std::span<const TextTypographyProperty> text_typography_properties() noexcept {
  return typography_properties;
}
const TextTypographyProperty* text_typography_property(std::string_view id) noexcept {
  const auto found = std::ranges::find(typography_properties, id, &TextTypographyProperty::id);
  return found == std::end(typography_properties) ? nullptr : found;
}
bool valid_text_typography_value(std::string_view id, const TextTypographyValue& value) noexcept {
  const auto* spec = text_typography_property(id);
  if (!spec || value.index() != spec->initial.index()) return false;
  if (const auto* number = std::get_if<double>(&value)) {
    if (!is_finite(*number)) return false;
    // These existing intent properties permit finite values beyond the UI's
    // convenient range; unrenderable requests use the evaluator's stale-output path.
    if (id == kTextSize || id == kTextLeading) return *number >= 0;
    if (id == kTextTracking) return true;
    return *number >= spec->minimum && *number <= spec->maximum;
  }
  if (const auto* text = std::get_if<std::string>(&value)) {
    if (!valid_utf8(*text) || text->size() > 4096) return false;
    if (id == kTextFontFamily || id == kTextFontStyle) return !text->empty();
    if (id == "text.tab_stops") return valid_text_number_list(*text, 100000, false);
    if (id == "text.stylistic_sets") return valid_text_number_list(*text, 20, true);
    auto choices = spec->choices;
    while (!choices.empty()) {
      const auto separator = choices.find('|');
      if (choices.substr(0, separator) == *text) return true;
      if (separator == std::string_view::npos) break;
      choices.remove_prefix(separator + 1);
    }
    return false;
  }
  return true;
}

FontRequest text_font_at(const TextIntent& text, std::size_t byte) {
  for (const auto& span : text.spans)
    if (span.start <= byte && byte < span.end && span.style.font)
      return span.style.font->resolve(text.font);
  return text.font;
}

TextTypographyValue text_typography_value(const TextIntent& text, std::string_view id,
                                         std::optional<std::size_t> byte) {
  const TextStyleOverride* style{};
  if (byte) for (const auto& span : text.spans)
    if (span.start <= *byte && *byte < span.end) { style = &span.style; break; }
  static const TextStyleOverride empty;
  return text_style_typography_value(text, id, style ? *style : empty);
}

TextTypographyValue text_style_typography_value(const TextIntent& text, std::string_view id,
                                                const TextStyleOverride& override) {
  const auto* style = &override;
  const auto font = style && style->font ? style->font->resolve(text.font) : text.font;
  if (id == kTextFontFamily) return font.family;
  if (id == kTextFontStyle) return font.style;
  if (id == kTextFontWeight) return font.weight;
  if (id == kTextFontStretch) return static_cast<double>(font.stretch);
  if (id == kTextSize) return style && style->size ? *style->size : text.size;
  if (style) if (const auto found = style->typography.find(id); found != style->typography.end()) return found->second;
  if (id == kTextTracking) return text.tracking;
  if (id == kTextLeading) return text.leading;
  if (id == kTextAlignment) return std::string(text_alignment_name(text.alignment));
  if (const auto found = text.typography.find(id); found != text.typography.end()) return found->second;
  const auto* spec = text_typography_property(id);
  return spec ? spec->initial : TextTypographyValue{0.0};
}

bool set_text_style_typography_value(TextStyleOverride& patch, std::string_view id,
                                     const TextTypographyValue& value) {
  if (!valid_text_typography_value(id, value)) return false;
  if (id.starts_with("text.font.")) {
    if (!patch.font) patch.font.emplace();
    if (id == kTextFontFamily) patch.font->family = std::get<std::string>(value);
    else if (id == kTextFontStyle) patch.font->style = std::get<std::string>(value);
    else if (id == kTextFontWeight) patch.font->weight = std::get<double>(value);
    else patch.font->stretch = static_cast<std::uint16_t>(std::lround(std::get<double>(value)));
  } else if (id == kTextSize) patch.size = std::get<double>(value);
  else patch.typography.insert_or_assign(std::string(id), value);
  return true;
}

bool set_text_typography_value(TextIntent& text, std::string_view id,
    const TextTypographyValue& value, std::optional<std::pair<std::size_t, std::size_t>> range) {
  if (!valid_text_typography_value(id, value)) return false;
  if (range) {
    if (range->first == range->second) return true; // collapsed, retained animation anchor
    TextStyleOverride patch;
    if (!set_text_style_typography_value(patch, id, value)) return false;
    return apply_text_style(text, range->first, range->second, std::move(patch));
  }
  if (id == kTextFontFamily) text.font.family = std::get<std::string>(value);
  else if (id == kTextFontStyle) text.font.style = std::get<std::string>(value);
  else if (id == kTextFontWeight) text.font.weight = std::get<double>(value);
  else if (id == kTextFontStretch) text.font.stretch = static_cast<std::uint16_t>(std::lround(std::get<double>(value)));
  else if (id == kTextSize) text.size = std::get<double>(value);
  else if (id == kTextTracking) text.tracking = std::get<double>(value);
  else if (id == kTextLeading) text.leading = std::get<double>(value);
  else if (id == kTextAlignment) text.alignment = *parse_text_alignment(std::get<std::string>(value));
  // The base map holds only values other than the default, so equal texts compare equal.
  else if (const auto* spec = text_typography_property(id); spec && value == spec->initial) text.typography.erase(std::string(id));
  else text.typography.insert_or_assign(std::string(id), value);
  return true;
}

std::pair<std::size_t, std::size_t> text_paragraph_range(
    const TextIntent& text, std::size_t start, std::size_t end) noexcept {
  start = std::min(start, text.content.size()); end = std::min(end, text.content.size());
  const auto before = start ? text.content.rfind('\n', start - 1) : std::string::npos;
  const auto after = text.content.find('\n', end > start ? end - 1 : end);
  return {before == std::string::npos ? 0 : before + 1,
          after == std::string::npos ? text.content.size() : after + 1};
}

std::string text_unranged_property(std::string_view property) {
  if (!property.starts_with("text.range.")) return std::string(property);
  const auto dot = property.find('.', 11);
  return dot == std::string_view::npos ? std::string{} : "text." + std::string(property.substr(dot + 1));
}

std::optional<TextFormattingRange> text_property_range(const TextIntent& text, std::string_view property) {
  if (!property.starts_with("text.range.")) return {};
  const auto dot = property.find('.', 11);
  if (dot == std::string_view::npos) return {};
  return text_formatting_range(text, property.substr(11, dot - 11));
}

std::optional<TextFormattingRange> text_formatting_range(const TextIntent& text, std::string_view id) {
  for (const auto& range : text.formatting_ranges) if (range.id == id) return range;
  TextFormattingRange range{std::string(id)};
  const auto first = id.find(':'); const auto last = id.rfind(':');
  if (first == std::string_view::npos || first == last) return {};
  const auto read = [](std::string_view s, std::size_t& v) {
    const auto result = std::from_chars(s.data(), s.data() + s.size(), v);
    return result.ec == std::errc{} && result.ptr == s.data() + s.size();
  };
  std::size_t serial{};
  if (!read(id.substr(0, first), range.start) || !read(id.substr(first + 1, last - first - 1), range.end) ||
      !read(id.substr(last + 1), serial) || range.start > range.end || range.end > text.content.size() ||
      !utf8_boundary(text.content, range.start) || !utf8_boundary(text.content, range.end)) return {};
  return range;
}

std::string text_range_property(const TextIntent& text, std::size_t start,
    std::size_t end, std::string_view property) {
  for (const auto& range : text.formatting_ranges)
    if (range.start == start && range.end == end)
      return "text.range." + range.id + "." + std::string(property.substr(5));
  const auto id = std::to_string(start) + ":" + std::to_string(end) + ":" + std::to_string(text.formatting_ranges.size());
  return "text.range." + id + "." + std::string(property.substr(5));
}

bool capture_text_property_range(TextIntent& text, std::string_view property) {
  if (!property.starts_with("text.range.")) return true;
  const auto range = text_property_range(text, property);
  if (!range) return false;
  if (std::ranges::none_of(text.formatting_ranges, [&](const auto& r) { return r.id == range->id; }))
    text.formatting_ranges.push_back(*range);
  return true;
}

std::optional<AnimationValue> text_animation_base(const Document& document,
    const Uuid& owner, std::string_view property) {
  const auto* text = document.find_text(owner);
  const auto field = text_unranged_property(property);
  if (!text || !text_typography_property(field)) return {};
  const auto range = text_property_range(*text, property);
  if (property.starts_with("text.range.") && !range) return {};
  return std::visit([](const auto& v) -> AnimationValue { return v; },
      text_typography_value(*text, field, range ? std::optional{range->start} : std::nullopt));
}

