#pragma once

#include "vecto/core/text_typography.hpp"

namespace vecto::core {

struct TextEffectorProperty final {
  std::string id, label, section;
  TextEffectorValue initial;
  double minimum{}, maximum{}, step{1};
  std::vector<std::string> choices;
  std::string typography;
};

[[nodiscard]] const std::vector<TextEffectorProperty>& text_effector_properties();
[[nodiscard]] const TextEffectorProperty* text_effector_property(std::string_view id);
[[nodiscard]] std::optional<TextEffectorValue> text_effector_value(
    const EffectorIntent&, std::string_view id);
[[nodiscard]] bool valid_text_effector_value(std::string_view id, const TextEffectorValue&);
[[nodiscard]] bool valid_text_effector(const EffectorIntent&);
[[nodiscard]] bool text_selection_contains(const TextIntent&, std::span<const SelectionSetRef>,
                                           std::size_t start, std::size_t end);
[[nodiscard]] bool text_effector_selected(const TextIntent&, const EffectorIntent&,
                                         std::size_t start, std::size_t end);
[[nodiscard]] double text_effector_number(const EffectorIntent&, std::string_view id);
[[nodiscard]] bool text_effector_switch(const EffectorIntent&, std::string_view id);
[[nodiscard]] std::string text_effector_mode(const EffectorIntent&, std::string_view id);

} // namespace vecto::core
