#include "barcode_authored_properties.hpp"

#include "vecto/core/authored_property.hpp"
#include "vecto/core/barcode.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"

namespace vecto::core {
namespace {

std::optional<AnimationValue> read_barcode(const PropertyBinding& binding,
                                         const Document& document, const Uuid& owner) noexcept {
  const auto* primitive = document.find_primitive(owner);
  if (!primitive || primitive->kind != PrimitiveKind::barcode) {
    return std::nullopt;
  }
  const auto& spec = *static_cast<const BarcodeProperty*>(binding.property->context);
  const auto value = spec.read(primitive->barcode.read());
  if (binding.property->type == AnimationValueType::integer) {
    return static_cast<std::int64_t>(std::get<double>(value));
  }
  return std::visit([](const auto& entry) -> AnimationValue { return entry; }, value);
}

bool write_barcode(const PropertyBinding& binding, Document& document,
                   const Uuid& owner, const AnimationValue& value) {
  auto* primitive = document.mutable_find<PrimitiveIntent>(owner);
  if (!primitive || primitive->kind != PrimitiveKind::barcode) {
    return false;
  }
  const auto& spec = *static_cast<const BarcodeProperty*>(binding.property->context);
  BarcodeValue input;
  if (const auto* integer = std::get_if<std::int64_t>(&value)) {
    input = static_cast<double>(*integer);
  } else if (const auto* number = std::get_if<double>(&value)) {
    input = *number;
  } else if (const auto* flag = std::get_if<bool>(&value)) {
    input = *flag;
  } else if (const auto* text = std::get_if<std::string>(&value)) {
    input = *text;
  } else if (const auto* color = std::get_if<Color>(&value)) {
    input = *color;
  } else {
    return false;
  }
  if (!valid_barcode_value(spec, input)) {
    return false;
  }
  auto intent = primitive->barcode.read();
  spec.write(intent, input);
  primitive->barcode.assign(std::move(intent));
  return true;
}

}  // namespace

std::span<const AuthoredProperty> barcode_authored_properties() {
  static const std::vector<AuthoredProperty> properties = [] {
    std::vector<AuthoredProperty> result;
    const BarcodeIntent defaults;
    for (const auto& spec : barcode_properties()) {
      if (spec.id == "primitive.barcode.segments") {
        continue;
      }
      const auto initial = spec.read(defaults);
      const auto type = std::holds_alternative<double>(initial)
          ? (spec.discrete ? AnimationValueType::integer : AnimationValueType::number)
          : std::holds_alternative<bool>(initial) ? AnimationValueType::boolean
          : std::holds_alternative<Color>(initial) ? AnimationValueType::color : AnimationValueType::text;
      result.push_back({spec.id, type, spec.minimum, spec.maximum, false, false,
          read_barcode, write_barcode, false, SamplePass::ordinary, &spec});
    }
    return result;
  }();
  return properties;
}

}  // namespace vecto::core
