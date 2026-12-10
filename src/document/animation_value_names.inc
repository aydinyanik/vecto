std::string_view animation_interpolation_name(AnimationInterpolation value) noexcept {
  switch (value) {
    case AnimationInterpolation::step: return "step";
    case AnimationInterpolation::linear: return "linear";
    case AnimationInterpolation::spline: return "spline";
  }
  return "step";
}

std::optional<AnimationInterpolation> parse_animation_interpolation(
    std::string_view value) noexcept {
  if (value == "step") return AnimationInterpolation::step;
  if (value == "linear") return AnimationInterpolation::linear;
  if (value == "spline") return AnimationInterpolation::spline;
  return std::nullopt;
}

std::string_view animation_value_type_name(AnimationValueType value) noexcept {
  switch (value) {
    case AnimationValueType::number: return "number";
    case AnimationValueType::integer: return "integer";
    case AnimationValueType::boolean: return "boolean";
    case AnimationValueType::text: return "text";
    case AnimationValueType::reference: return "reference";
    case AnimationValueType::optional_reference: return "optional_reference";
    case AnimationValueType::color: return "color";
  }
  return "number";
}

std::optional<AnimationValueType> parse_animation_value_type(std::string_view value) noexcept {
  if (value == "number") return AnimationValueType::number;
  if (value == "integer") return AnimationValueType::integer;
  if (value == "boolean") return AnimationValueType::boolean;
  if (value == "text") return AnimationValueType::text;
  if (value == "reference") return AnimationValueType::reference;
  if (value == "optional_reference") return AnimationValueType::optional_reference;
  if (value == "color") return AnimationValueType::color;
  return std::nullopt;
}
