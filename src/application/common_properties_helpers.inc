std::string lower(std::string_view value) {
  std::string result(value);
  std::ranges::transform(result, result.begin(), [](unsigned char character) {
    return static_cast<char>(std::tolower(character));
  });
  return result;
}

bool rich_text_property(std::string_view id) noexcept {
  return text_typography_property(id) || id == kBaseFillColor;
}

// `fill` is the text's base fill, the color of characters without their own.
PropertyValue rich_text_value_at(const TextIntent &text, Color fill, std::string_view id,
                                 std::size_t byte) {
  // An end caret belongs to the preceding character, except after a paragraph
  // break. Looking beyond the final span would falsely display base formatting.
  if (byte == text.content.size() && byte && text.content.back() != '\n') {
    --byte;
    while (byte && (static_cast<unsigned char>(text.content[byte]) & 0xc0) == 0x80) --byte;
  }
  if (text_typography_property(id)) {
    const auto value = text_typography_value(text, id, byte);
    if (id == kTextAlignment) return *parse_text_alignment(std::get<std::string>(value));
    return std::visit([](const auto& v) -> PropertyValue { return v; }, value);
  }
  const auto found =
      std::ranges::find_if(text.spans, [&](const TextSpan &span) {
        return span.start <= byte && byte < span.end;
      });
  const TextStyleOverride *style =
      found == text.spans.end() ? nullptr : &found->style;
  const FontRequest font = style && style->font ? style->font->resolve(text.font) : text.font;
  if (id == kTextFontFamily)
    return font.family;
  if (id == kTextFontStyle)
    return font.style;
  if (id == kTextFontWeight)
    return static_cast<double>(font.weight);
  if (id == kTextFontStretch)
    return static_cast<double>(font.stretch);
  if (id == kTextSize)
    return style && style->size ? *style->size : text.size;
  return style && style->color ? *style->color : fill;
}

bool read_text_typography_property(const EditorServices& editor, const Document& frame_document,
                                  const std::vector<Uuid>& owners, PropertyDescriptor& descriptor) {
  const auto* spec = text_typography_property(descriptor.id);
  if (!spec) return false;
  std::optional<PropertyValue> common;
  for (const auto& owner : owners) {
    const auto* text = frame_document.find_text(owner);
    if (!text) continue;
    auto range = std::pair<std::size_t,std::size_t>{0, text->content.size()};
    if (const auto& edit = editor.session.text_edit(); edit && edit->owner == owner)
      range = text_edit_format_range(editor, *text, descriptor.id).value_or(range);
    std::vector<std::size_t> starts{range.first};
    for (const auto& span : text->spans) {
      if (span.start > range.first && span.start < range.second) starts.push_back(span.start);
      if (span.end > range.first && span.end < range.second) starts.push_back(span.end);
    }
    for (const auto start : starts) {
      auto value = rich_text_value_at(*text, base_paint(frame_document, owner).fill.color, descriptor.id, start);
      if (range.first == range.second && !spec->paragraph && editor.session.text_edit() &&
          editor.session.text_edit()->owner == owner) {
        const auto typing = text_typing_value(editor, *text, descriptor.id);
        value = std::visit([](const auto& v) -> PropertyValue { return v; }, typing);
      }
      if (!common) common = value;
      else if (*common != value) { descriptor.mixed = true; return true; }
    }
  }
  descriptor.common_value = std::move(common);
  return true;
}
