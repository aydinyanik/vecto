// Included by authored_properties.cpp: unranged text typography (text.<field>),
// generated from the typography registry when the index is built. Font, size,
// tracking, leading and alignment have dedicated members; the other fields live in
// the sparse typography map, which holds only values other than the registry default. Ranged
// addresses (text.range.<range id>.<field>) bind the range id with '@' and apply
// in the late text_ranges pass; a collapsed range keeps its key and writes nothing.
enum class TextMember : std::uint8_t { map, family, style, weight, stretch, size, tracking, leading, alignment };
enum class TextStringRule : std::uint8_t { none, font, tab_stops, stylistic_sets, choice };

const TextTypographyProperty& text_spec(const PropertyBinding& binding) noexcept {
  return *static_cast<const TextTypographyProperty*>(binding.property->context);
}

// UTF-8 up to 4096 bytes; font names are non-empty, lists ascending, and other
// strings one of the field's stored tokens.
template <TextStringRule Rule>
bool valid_text_string(const TextTypographyProperty& spec, const std::string& text) noexcept {
  if (!valid_utf8(text) || text.size() > 4096) return false;
  if constexpr (Rule == TextStringRule::font) return !text.empty();
  else if constexpr (Rule == TextStringRule::tab_stops) return valid_text_number_list(text, 100000, false);
  else if constexpr (Rule == TextStringRule::stylistic_sets) return valid_text_number_list(text, 20, true);
  else {
    for (auto choices = spec.choices; !choices.empty();) {
      const auto separator = choices.find('|');
      if (choices.substr(0, separator) == text) return true;
      if (separator == std::string_view::npos) break;
      choices.remove_prefix(separator + 1);
    }
    return false;
  }
}

template <TextMember Member>
std::optional<AnimationValue> read_text_typography(const PropertyBinding& binding, const Document& document,
                                                   const Uuid& owner) noexcept {
  const auto* text = document.find_text(owner);
  if (!text) return std::nullopt;
  if constexpr (Member == TextMember::family) return text->font.family;
  else if constexpr (Member == TextMember::style) return text->font.style;
  else if constexpr (Member == TextMember::weight) return text->font.weight;
  else if constexpr (Member == TextMember::stretch) return static_cast<double>(text->font.stretch);
  else if constexpr (Member == TextMember::size) return text->size;
  else if constexpr (Member == TextMember::tracking) return text->tracking;
  else if constexpr (Member == TextMember::leading) return text->leading;
  else if constexpr (Member == TextMember::alignment) return std::string(text_alignment_name(text->alignment));
  else {
    const auto& spec = text_spec(binding);
    const auto found = text->typography.find(spec.id);
    return std::visit([](const auto& value) -> AnimationValue { return value; },
                      found == text->typography.end() ? spec.initial : found->second);
  }
}

template <TextMember Member, TextStringRule Rule>
bool write_text_typography(const PropertyBinding& binding, Document& document, const Uuid& owner,
                           const AnimationValue& value) {
  if constexpr (Rule != TextStringRule::none)
    if (!valid_text_string<Rule>(text_spec(binding), std::get<std::string>(value))) return false;
  auto* text = document.mutable_find<TextIntent>(owner);
  if (!text) return false;
  if constexpr (Member == TextMember::family) text->font.family = std::get<std::string>(value);
  else if constexpr (Member == TextMember::style) text->font.style = std::get<std::string>(value);
  else if constexpr (Member == TextMember::weight) text->font.weight = std::get<double>(value);
  else if constexpr (Member == TextMember::stretch)
    text->font.stretch = static_cast<std::uint16_t>(std::lround(std::get<double>(value)));
  else if constexpr (Member == TextMember::size) text->size = std::get<double>(value);
  else if constexpr (Member == TextMember::tracking) text->tracking = std::get<double>(value);
  else if constexpr (Member == TextMember::leading) text->leading = std::get<double>(value);
  else if constexpr (Member == TextMember::alignment)
    text->alignment = *parse_text_alignment(std::get<std::string>(value));
  else {
    const bool written = std::visit([&](const auto& typed) {
      using T = std::remove_cvref_t<decltype(typed)>;
      if constexpr (std::is_same_v<T, double> || std::is_same_v<T, bool> || std::is_same_v<T, std::string>)
        return set_text_typography_value(*text, text_spec(binding).id, typed);
      else
        return false;
    }, value);
    if (!written) return false;
  }
  return true;
}

template <TextMember Member, TextStringRule Rule = TextStringRule::none>
void bind_text_accessors(AuthoredProperty& property) {
  property.read = read_text_typography<Member>;
  property.write = write_text_typography<Member, Rule>;
}

// Field choices resolve once, here; sampling and writing compare no field names.
AuthoredProperty text_property_of(const TextTypographyProperty& spec) {
  AuthoredProperty property{spec.id};
  property.context = &spec;
  if (std::holds_alternative<bool>(spec.initial)) property.type = AnimationValueType::boolean;
  else if (std::holds_alternative<std::string>(spec.initial)) property.type = AnimationValueType::text;
  else {
    // Size, leading and tracking keep finite values beyond the UI range.
    property.minimum = spec.id == kTextSize || spec.id == kTextLeading ? 0.0
        : spec.id == kTextTracking ? std::numeric_limits<double>::lowest() : spec.minimum;
    property.maximum = spec.id == kTextSize || spec.id == kTextLeading || spec.id == kTextTracking
        ? std::numeric_limits<double>::max() : spec.maximum;
  }
  if (spec.id == kTextFontFamily) bind_text_accessors<TextMember::family, TextStringRule::font>(property);
  else if (spec.id == kTextFontStyle) bind_text_accessors<TextMember::style, TextStringRule::font>(property);
  else if (spec.id == kTextFontWeight) bind_text_accessors<TextMember::weight>(property);
  else if (spec.id == kTextFontStretch) bind_text_accessors<TextMember::stretch>(property);
  else if (spec.id == kTextSize) bind_text_accessors<TextMember::size>(property);
  else if (spec.id == kTextTracking) bind_text_accessors<TextMember::tracking>(property);
  else if (spec.id == kTextLeading) bind_text_accessors<TextMember::leading>(property);
  else if (spec.id == kTextAlignment) bind_text_accessors<TextMember::alignment, TextStringRule::choice>(property);
  else if (spec.id == "text.tab_stops") bind_text_accessors<TextMember::map, TextStringRule::tab_stops>(property);
  else if (spec.id == "text.stylistic_sets") bind_text_accessors<TextMember::map, TextStringRule::stylistic_sets>(property);
  else if (property.type == AnimationValueType::text) bind_text_accessors<TextMember::map, TextStringRule::choice>(property);
  else bind_text_accessors<TextMember::map>(property);
  return property;
}

// text.content: the whole text. A different value replaces all of it, the way the
// Text Content graph write does: the new text takes the first character's style and
// formatting ranges remap. An equal value keeps the authored styles. Records hold
// the content themselves, so the descriptor is an alias.
std::optional<AnimationValue> read_text_content(const PropertyBinding&, const Document& document,
                                                const Uuid& owner) noexcept {
  const auto* text = document.find_text(owner);
  if (!text) return std::nullopt;
  return text->content;
}

bool write_text_content(const PropertyBinding&, Document& document, const Uuid& owner,
                        const AnimationValue& value) {
  const auto* content = std::get_if<std::string>(&value);
  if (!content || !valid_utf8(*content)) return false;
  const auto* source = document.find_text(owner);
  if (!source) return false;
  if (source->content == *content) return true;
  auto replacement = *source;
  if (!replace_text_range(replacement, 0, replacement.content.size(), *content)) return false;
  *document.mutable_find<TextIntent>(owner) = std::move(replacement);
  return true;
}

AuthoredProperty text_content_property() {
  AuthoredProperty property{kTextContent, AnimationValueType::text};
  property.read = read_text_content;
  property.write = write_text_content;
  property.alias = true;
  return property;
}

// text.range.<range id>.<field>: the field of the text style at the range's start,
// written as a style override across the range. The range is a persisted
// formatting range or a start:end:serial id's initial anchors.
AuthoredProperty ranged_text_property_of(const TextTypographyProperty& spec) {
  static std::deque<std::string> ids;
  AuthoredProperty property = text_property_of(spec);
  property.id = ids.emplace_back("text.range.@." + std::string(spec.id.substr(5)));
  property.pass = SamplePass::text_ranges;
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* text = document.find_text(owner);
    const auto range = text ? text_formatting_range(*text, binding.ids[0].text()) : std::nullopt;
    if (!range) return std::nullopt;
    return std::visit([](const auto& value) -> AnimationValue { return value; },
                      text_typography_value(*text, text_spec(binding).id, range->start));
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner,
                      const AnimationValue& value) {
    auto* text = document.mutable_find<TextIntent>(owner);
    const auto range = text ? text_formatting_range(*text, binding.ids[0].text()) : std::nullopt;
    if (!range) return false;
    return std::visit([&](const auto& typed) {
      using T = std::remove_cvref_t<decltype(typed)>;
      if constexpr (std::is_same_v<T, double> || std::is_same_v<T, bool> || std::is_same_v<T, std::string>)
        return set_text_typography_value(*text, text_spec(binding).id, typed, std::pair{range->start, range->end});
      else
        return false;
    }, value);
  };
  return property;
}
