#pragma once

#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include <span>

namespace vecto::core {

enum class TextTypographyGroup { toolbar, character, spacing, paragraph, advanced };
struct TextTypographyProperty final {
  std::string_view id, label;
  TextTypographyGroup group;
  TextTypographyValue initial;
  double minimum{}, maximum{}, step{1.0};
  // Stored enum tokens in presentation order. Empty means a free font name.
  std::string_view choices{};
  bool paragraph{};
};

[[nodiscard]] std::span<const TextTypographyProperty> text_typography_properties() noexcept;
[[nodiscard]] const TextTypographyProperty* text_typography_property(std::string_view id) noexcept;
[[nodiscard]] bool valid_text_typography_value(std::string_view id, const TextTypographyValue& value) noexcept;
// Comma-separated ascending positive numbers up to high (Tab stops, Stylistic sets).
[[nodiscard]] bool valid_text_number_list(std::string_view text, double high, bool integer) noexcept;
[[nodiscard]] TextTypographyValue text_typography_value(const TextIntent&, std::string_view id,
    std::optional<std::size_t> byte = {});
[[nodiscard]] TextTypographyValue text_style_typography_value(const TextIntent&, std::string_view id,
    const TextStyleOverride&);
[[nodiscard]] bool set_text_style_typography_value(TextStyleOverride&, std::string_view id,
    const TextTypographyValue&);
// A selection inherits its first character; a caret inherits the preceding one.
// Resolve against authored intent when inserting, so sampled values never bake.
[[nodiscard]] TextStyleOverride text_insertion_style(const TextIntent&, std::size_t start,
    std::size_t end, const TextStyleOverride& typing = {});
[[nodiscard]] bool set_text_typography_value(TextIntent&, std::string_view id,
    const TextTypographyValue&, std::optional<std::pair<std::size_t, std::size_t>> range = {});
[[nodiscard]] FontRequest text_font_at(const TextIntent&, std::size_t byte);
[[nodiscard]] std::pair<std::size_t, std::size_t> text_paragraph_range(
    const TextIntent&, std::size_t start, std::size_t end) noexcept;

// A new address carries initial UTF-8 anchors. On first authoring it is captured
// in formatting_ranges; all subsequent reads use those persisted, moving anchors.
[[nodiscard]] std::string text_range_property(const TextIntent&, std::size_t start,
    std::size_t end, std::string_view property);
[[nodiscard]] std::optional<TextFormattingRange> text_property_range(
    const TextIntent&, std::string_view property);
// A persisted range by id, else a start:end:serial id's initial anchors.
[[nodiscard]] std::optional<TextFormattingRange> text_formatting_range(
    const TextIntent&, std::string_view id);
[[nodiscard]] std::string text_unranged_property(std::string_view property);
[[nodiscard]] bool capture_text_property_range(TextIntent&, std::string_view property);
[[nodiscard]] std::optional<AnimationValue> text_animation_base(
    const Document&, const Uuid&, std::string_view property);

} // namespace vecto::core
