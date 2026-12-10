#include "parametric_3d_authored_properties.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/parametric_3d.hpp"

#include <algorithm>
#include <string>
#include <vector>

namespace vecto::core {
namespace {

const Parametric3DIntent* source(const Document& document, const Uuid& owner,
                               std::string_view property) noexcept {
  const auto* primitive = document.find_primitive(owner);
  if (!primitive || primitive->kind != PrimitiveKind::parametric_3d ||
      !parametric_3d_uses(primitive->parametric_3d.kind, property)) return nullptr;
  return &primitive->parametric_3d;
}

AuthoredProperty number_property(const Parametric3DNumber& spec) {
  AuthoredProperty property{
      spec.id, spec.integral ? AnimationValueType::integer : AnimationValueType::number,
      spec.minimum, spec.maximum, true, spec.integral};
  property.context = &spec;
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto& number = *static_cast<const Parametric3DNumber*>(binding.property->context);
    const auto* value = source(document, owner, number.id);
    if (!value) return std::nullopt;
    if (number.integral) return std::int64_t(value->*number.member);
    return value->*number.member;
  };
  property.write = [](const PropertyBinding& binding, Document& document,
                      const Uuid& owner, const AnimationValue& value) {
    const auto& number = *static_cast<const Parametric3DNumber*>(binding.property->context);
    if (!source(document, owner, number.id)) return false;
    auto* primitive = document.mutable_find<PrimitiveIntent>(owner);
    const double numeric = number.integral ? double(std::get<std::int64_t>(value)) : std::get<double>(value);
    primitive->parametric_3d.*number.member = std::clamp(numeric, number.minimum, number.maximum);
    return true;
  };
  return property;
}

AuthoredProperty edges_property() {
  AuthoredProperty property{kParametric3DEdges, AnimationValueType::text};
  property.step = true;
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* value = source(document, owner, kParametric3DEdges);
    if (!value) return std::nullopt;
    switch (value->edges) {
      case Parametric3DEdge::none: return std::string("none");
      case Parametric3DEdge::bevel: return std::string("bevel");
      case Parametric3DEdge::fillet: return std::string("fillet");
    }
    return std::nullopt;
  };
  property.write = [](const PropertyBinding&, Document& document,
                      const Uuid& owner, const AnimationValue& value) {
    if (!source(document, owner, kParametric3DEdges)) return false;
    const auto& text = std::get<std::string>(value);
    Parametric3DEdge edge;
    if (text == "none") edge = Parametric3DEdge::none;
    else if (text == "bevel") edge = Parametric3DEdge::bevel;
    else if (text == "fillet") edge = Parametric3DEdge::fillet;
    else return false;
    document.mutable_find<PrimitiveIntent>(owner)->parametric_3d.edges = edge;
    return true;
  };
  return property;
}

AuthoredProperty choice_property(const Parametric3DChoice& choice) {
  AuthoredProperty property{choice.id, AnimationValueType::integer, 0, double(choice.options.size() - 1), false, true};
  property.context = &choice;
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* value = source(document, owner, binding.property->id);
    return value ? std::optional<AnimationValue>(std::int64_t(value->variant)) : std::nullopt;
  };
  property.write = [](const PropertyBinding& binding, Document& document,
                      const Uuid& owner, const AnimationValue& value) {
    if (!source(document, owner, binding.property->id)) return false;
    document.mutable_find<PrimitiveIntent>(owner)->parametric_3d.variant = double(std::get<std::int64_t>(value));
    return true;
  };
  return property;
}

}  // namespace

std::span<const AuthoredProperty> parametric_3d_authored_properties() noexcept {
  static const auto properties = [] {
    std::vector<AuthoredProperty> result;
    result.push_back(edges_property());
    for (const auto& choice : parametric_3d_choices()) result.push_back(choice_property(choice));
    for (const auto& spec : parametric_3d_numbers()) result.push_back(number_property(spec));
    return result;
  }();
  return properties;
}

}  // namespace vecto::core
