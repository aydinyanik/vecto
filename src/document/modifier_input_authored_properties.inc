// fragment-kind: table
// Included by authored_properties.cpp: a modifier's Input tab (modifier_input.hpp).
// Unselected and Contour Match are owner modes; each row's Enabled, Operation and
// Invert are input row channels (input.row.<row id>.<member>). Patterns and the row
// order are structural. Choices are text values that hold until the next key.
constexpr auto modifier_input_unselected = [](auto& document, const Uuid& owner) {
  auto* input = modifier_input_in(document, owner);
  return input && modifier_input_restricts(document, owner) ? &input->unselected : nullptr;
};
constexpr auto modifier_input_contour_match = [](auto& document, const Uuid& owner) {
  auto* input = modifier_input_in(document, owner);
  return input && modifier_input_per_contour(document, owner) ? &input->contour_match : nullptr;
};

template <auto Member>
constexpr AuthoredProperty input_row_flag(std::string_view id) {
  AuthoredProperty property{id, AnimationValueType::boolean};
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* row = input_row_in(document, owner, binding.ids[0]);
    if (!row) return std::nullopt;
    return row->*Member;
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner,
                      const AnimationValue& value) {
    auto* row = input_row_in(document, owner, binding.ids[0]);
    if (!row) return false;
    row->*Member = std::get<bool>(value);
    return true;
  };
  return property;
}
constexpr AuthoredProperty input_row_operation(std::string_view id) {
  AuthoredProperty property{id, AnimationValueType::text};
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* row = input_row_in(document, owner, binding.ids[0]);
    if (!row) return std::nullopt;
    return std::string(input_operation_name(row->operation));
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner,
                      const AnimationValue& value) {
    const auto parsed = parse_input_operation(std::get<std::string>(value));
    auto* row = parsed ? input_row_in(document, owner, binding.ids[0]) : nullptr;
    if (!row) return false;
    row->operation = *parsed;
    return true;
  };
  return property;
}

constexpr AuthoredProperty kModifierInputProperties[]{
    mode_property<modifier_input_unselected, input_unselected_name, parse_input_unselected>(kInputUnselected),
    mode_property<modifier_input_contour_match, input_contour_match_name, parse_input_contour_match>(kInputContourMatch),
};
constexpr AuthoredProperty kInputRowProperties[]{
    input_row_flag<&InputRow::enabled>("input.row.*.enabled"),
    input_row_operation("input.row.*.operation"),
    input_row_flag<&InputRow::invert>("input.row.*.invert"),
};
