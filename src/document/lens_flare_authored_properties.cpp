#include "lens_flare_authored_properties.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_node_access.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/profile_animation.hpp"

#include <algorithm>
#include <deque>
#include <string>
#include <utility>

namespace vecto::core {
namespace {
template <class D>
match_const_t<D, LensFlareElement>* element_in(D& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  // A Style's FX, or an FX node member of one of object `owner`'s graphs (CORE-054).
  auto* effects = effect_list_in(document, owner, binding.ids[0]);
  if (!effects) return nullptr;
  const auto effect = std::ranges::find(*effects, binding.ids[0], &EffectEntry::id);
  if (effect == effects->end() || effect->type != EffectType::lens_flare) return nullptr;
  auto& elements = effect->lens_flare.elements;
  const auto element = std::ranges::find(elements, binding.ids[1], &LensFlareElement::id);
  return element == elements.end() ? nullptr : &*element;
}
template <class D>
match_const_t<D, LensFlareGroup>* group_in(D& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  // A Style's FX, or an FX node member of one of object `owner`'s graphs (CORE-054).
  auto* effects = effect_list_in(document, owner, binding.ids[0]);
  if (!effects) return nullptr;
  const auto effect = std::ranges::find(*effects, binding.ids[0], &EffectEntry::id);
  if (effect == effects->end() || effect->type != EffectType::lens_flare) return nullptr;
  auto& groups = effect->lens_flare.groups;
  const auto group = std::ranges::find(groups, binding.ids[1], &LensFlareGroup::id);
  return group == groups.end() ? nullptr : &*group;
}
template <class D>
match_const_t<D, GradientStop>* stop_in(D& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  auto* element = element_in(document, binding, owner);
  if (!element) return nullptr;
  const auto stop = std::ranges::find(element->ramp, binding.ids[2], &GradientStop::id);
  return stop == element->ramp.end() ? nullptr : &*stop;
}

// A response curve point's coordinate (profile_animation_fields.inc), by curve.
struct CurveCoordinate final {
  const LensFlareCurve* curve{};
  std::string_view coordinate;
};
template <class D>
match_const_t<D, SplineProfilePoint>* curve_point_in(D& document, const PropertyBinding& binding, const Uuid& owner,
                                                    const CurveCoordinate& spec) noexcept {
  auto* element = element_in(document, binding, owner);
  if (!element) return nullptr;
  auto& points = (*element).*spec.curve->member;
  const auto point = std::ranges::find(points, binding.ids[2], &SplineProfilePoint::id);
  if (point == points.end()) return nullptr;
  const auto index = std::size_t(point - points.begin());
  return profile_animation_field_used(spec.coordinate, index, points.size()) ? &*point : nullptr;
}
AuthoredProperty curve_property(std::string_view id, const CurveCoordinate& spec, double minimum, double maximum) {
  AuthoredProperty property{id, AnimationValueType::number, minimum, maximum, true};
  property.context = &spec;
  property.finalize = SampleFinalize::effects;
  property.read = [](const PropertyBinding& binding, const Document& doc,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto& spec = *static_cast<const CurveCoordinate*>(binding.property->context);
    const auto* point = curve_point_in(doc, binding, owner, spec);
    std::optional<AnimationValue> value;
    if (point) (void)visit_profile_animation_field(*point, spec.coordinate, [&](const auto& member, double, double) {
      value = double(member);
      return true;
    });
    return value;
  };
  property.write = [](const PropertyBinding& binding, Document& doc, const Uuid& owner, const AnimationValue& value) {
    const auto& spec = *static_cast<const CurveCoordinate*>(binding.property->context);
    auto* point = curve_point_in(doc, binding, owner, spec);
    return point && visit_profile_animation_field(*point, spec.coordinate, [&](auto& member, double, double) {
      member = std::get<double>(value);
      return true;
    });
  };
  return property;
}

// One element member of type T, read and written through the binding's context.
template <class Spec, class T>
AuthoredProperty member_property(std::string_view id, const Spec& spec, AnimationValueType type) {
  AuthoredProperty property{id, type, double(spec.minimum), double(spec.maximum), std::is_floating_point_v<T>};
  property.context = &spec;
  property.finalize = SampleFinalize::effects;
  property.read = [](const PropertyBinding& binding, const Document& doc,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* element = element_in(doc, binding, owner);
    if (!element) return std::nullopt;
    const auto value = (*element).*static_cast<const Spec*>(binding.property->context)->member;
    if constexpr (std::is_integral_v<T>) return static_cast<std::int64_t>(value);
    else return value;
  };
  property.write = [](const PropertyBinding& binding, Document& doc, const Uuid& owner, const AnimationValue& value) {
    auto* element = element_in(doc, binding, owner);
    if (!element) return false;
    auto& member = (*element).*static_cast<const Spec*>(binding.property->context)->member;
    if constexpr (std::is_integral_v<T>) member = static_cast<T>(std::get<std::int64_t>(value));
    else member = std::get<double>(value);
    return true;
  };
  return property;
}

// One group member (Strength, Offset X/Y, Stretch, LF-2b).
AuthoredProperty group_property(std::string_view id, const LensFlareGroupProperty& spec) {
  AuthoredProperty property{id, AnimationValueType::number, spec.minimum, spec.maximum, true};
  property.context = &spec;
  property.finalize = SampleFinalize::effects;
  property.read = [](const PropertyBinding& binding, const Document& doc,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* group = group_in(doc, binding, owner);
    if (!group) return std::nullopt;
    return (*group).*static_cast<const LensFlareGroupProperty*>(binding.property->context)->member;
  };
  property.write = [](const PropertyBinding& binding, Document& doc, const Uuid& owner, const AnimationValue& value) {
    auto* group = group_in(doc, binding, owner);
    if (!group) return false;
    (*group).*static_cast<const LensFlareGroupProperty*>(binding.property->context)->member = std::get<double>(value);
    return true;
  };
  return property;
}

struct Properties final {
  std::deque<std::string> ids;
  std::deque<CurveCoordinate> coordinates;
  std::vector<AuthoredProperty> values;
  Properties() {
    constexpr std::string_view prefix = "effect.*.lens_flare.element.*.";
    const auto id = [&](std::string_view field) -> std::string_view {
      return ids.emplace_back(std::string(prefix) + std::string(field));
    };
    for (const auto& spec : lens_flare_element_properties())
      values.push_back(member_property<LensFlareElementProperty, double>(id(spec.field), spec, AnimationValueType::number));
    for (const auto& spec : lens_flare_element_integers())
      values.push_back(member_property<LensFlareElementInteger, std::int32_t>(id(spec.field), spec, AnimationValueType::integer));

    AuthoredProperty enabled{id("enabled"), AnimationValueType::boolean};
    enabled.step = true;
    enabled.finalize = SampleFinalize::effects;
    enabled.read = [](const PropertyBinding& binding, const Document& doc,
                      const Uuid& owner) noexcept -> std::optional<AnimationValue> {
      const auto* element = element_in(doc, binding, owner);
      return element ? std::optional<AnimationValue>{element->enabled} : std::nullopt;
    };
    enabled.write = [](const PropertyBinding& binding, Document& doc, const Uuid& owner, const AnimationValue& value) {
      auto* element = element_in(doc, binding, owner);
      if (!element) return false;
      element->enabled = std::get<bool>(value);
      return true;
    };
    values.push_back(enabled);

    AuthoredProperty use_aperture{id("use_aperture"), AnimationValueType::boolean};
    use_aperture.step = true;
    use_aperture.finalize = SampleFinalize::effects;
    use_aperture.read = [](const PropertyBinding& binding, const Document& doc,
                           const Uuid& owner) noexcept -> std::optional<AnimationValue> {
      const auto* element = element_in(doc, binding, owner);
      return element ? std::optional<AnimationValue>{element->use_aperture} : std::nullopt;
    };
    use_aperture.write = [](const PropertyBinding& binding, Document& doc, const Uuid& owner, const AnimationValue& value) {
      auto* element = element_in(doc, binding, owner);
      if (!element) return false;
      element->use_aperture = std::get<bool>(value);
      return true;
    };
    values.push_back(use_aperture);

    // Hoop Face Light (LF-2c): a Boolean with Step keys like Use Lens Aperture.
    AuthoredProperty face_light{id("face_light"), AnimationValueType::boolean};
    face_light.step = true;
    face_light.finalize = SampleFinalize::effects;
    face_light.read = [](const PropertyBinding& binding, const Document& doc,
                         const Uuid& owner) noexcept -> std::optional<AnimationValue> {
      const auto* element = element_in(doc, binding, owner);
      return element ? std::optional<AnimationValue>{element->face_light} : std::nullopt;
    };
    face_light.write = [](const PropertyBinding& binding, Document& doc, const Uuid& owner, const AnimationValue& value) {
      auto* element = element_in(doc, binding, owner);
      if (!element) return false;
      element->face_light = std::get<bool>(value);
      return true;
    };
    values.push_back(face_light);

    // Response curve points: "<curve>.point.*.<coordinate>" (shared profile records).
    for (const auto& curve : lens_flare_curves()) {
      const auto coordinate = [&](std::string_view name, double minimum, double maximum) {
        auto& spec = coordinates.emplace_back(CurveCoordinate{&curve, name});
        const auto field = std::string(curve.field) + ".point.*." + std::string(name);
        values.push_back(curve_property(id(field), spec, minimum, maximum));
      };
      coordinate("position", 0., 1.);
      coordinate("value", 0., 1.);
      coordinate("in.x", -1., 0.);
      coordinate("in.y", -1., 1.);
      coordinate("out.x", 0., 1.);
      coordinate("out.y", -1., 1.);
    }

    AuthoredProperty color{id("color"), AnimationValueType::color};
    color.finalize = SampleFinalize::effects;
    color.read = [](const PropertyBinding& binding, const Document& doc,
                    const Uuid& owner) noexcept -> std::optional<AnimationValue> {
      const auto* element = element_in(doc, binding, owner);
      return element ? std::optional<AnimationValue>{element->color} : std::nullopt;
    };
    color.write = [](const PropertyBinding& binding, Document& doc, const Uuid& owner, const AnimationValue& value) {
      auto* element = element_in(doc, binding, owner);
      if (!element) return false;
      element->color = std::get<Color>(value);
      return true;
    };
    values.push_back(color);

    AuthoredProperty offset{id("stop.*.offset"), AnimationValueType::number, 0.0, 1.0, true};
    offset.finalize = SampleFinalize::effects;
    offset.read = [](const PropertyBinding& binding, const Document& doc,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
      const auto* stop = stop_in(doc, binding, owner);
      return stop ? std::optional<AnimationValue>{stop->offset} : std::nullopt;
    };
    offset.write = [](const PropertyBinding& binding, Document& doc, const Uuid& owner, const AnimationValue& value) {
      auto* stop = stop_in(doc, binding, owner);
      if (!stop) return false;
      stop->offset = std::get<double>(value);
      return true;
    };
    values.push_back(offset);

    AuthoredProperty stop_color{id("stop.*.color"), AnimationValueType::color};
    stop_color.finalize = SampleFinalize::effects;
    stop_color.read = [](const PropertyBinding& binding, const Document& doc,
                         const Uuid& owner) noexcept -> std::optional<AnimationValue> {
      const auto* stop = stop_in(doc, binding, owner);
      return stop ? std::optional<AnimationValue>{stop->color} : std::nullopt;
    };
    stop_color.write = [](const PropertyBinding& binding, Document& doc, const Uuid& owner, const AnimationValue& value) {
      auto* stop = stop_in(doc, binding, owner);
      if (!stop) return false;
      stop->color = std::get<Color>(value);
      return true;
    };
    values.push_back(stop_color);

    AuthoredProperty stop_interpolation{id("stop.*.interpolation"), AnimationValueType::text};
    stop_interpolation.finalize = SampleFinalize::effects;
    stop_interpolation.read = [](const PropertyBinding& binding, const Document& doc,
                                 const Uuid& owner) noexcept -> std::optional<AnimationValue> {
      const auto* stop = stop_in(doc, binding, owner);
      if (!stop) return std::nullopt;
      return std::string(gradient_stop_interpolation_name(stop->interpolation));
    };
    stop_interpolation.write = [](const PropertyBinding& binding, Document& doc, const Uuid& owner,
                                  const AnimationValue& value) {
      auto* stop = stop_in(doc, binding, owner);
      const auto parsed = parse_gradient_stop_interpolation(std::get<std::string>(value));
      if (!stop || !parsed) return false;
      stop->interpolation = *parsed;
      return true;
    };
    values.push_back(stop_interpolation);

    AuthoredProperty midpoint{id("stop.*.midpoint"), AnimationValueType::number, kGradientMidpointMinimum,
                              kGradientMidpointMaximum, true};
    midpoint.finalize = SampleFinalize::effects;
    midpoint.read = [](const PropertyBinding& binding, const Document& doc,
                       const Uuid& owner) noexcept -> std::optional<AnimationValue> {
      const auto* stop = stop_in(doc, binding, owner);
      return stop ? std::optional<AnimationValue>{stop->midpoint} : std::nullopt;
    };
    midpoint.write = [](const PropertyBinding& binding, Document& doc, const Uuid& owner, const AnimationValue& value) {
      auto* stop = stop_in(doc, binding, owner);
      if (!stop) return false;
      stop->midpoint = std::get<double>(value);
      return true;
    };
    values.push_back(midpoint);

    // Groups (LF-2b): "effect.*.lens_flare.group.*.<field>".
    const auto group_id = [&](std::string_view field) -> std::string_view {
      return ids.emplace_back("effect.*.lens_flare.group.*." + std::string(field));
    };
    for (const auto& spec : lens_flare_group_properties()) values.push_back(group_property(group_id(spec.field), spec));

    AuthoredProperty group_enabled{group_id("enabled"), AnimationValueType::boolean};
    group_enabled.step = true;
    group_enabled.finalize = SampleFinalize::effects;
    group_enabled.read = [](const PropertyBinding& binding, const Document& doc,
                            const Uuid& owner) noexcept -> std::optional<AnimationValue> {
      const auto* group = group_in(doc, binding, owner);
      return group ? std::optional<AnimationValue>{group->enabled} : std::nullopt;
    };
    group_enabled.write = [](const PropertyBinding& binding, Document& doc, const Uuid& owner,
                             const AnimationValue& value) {
      auto* group = group_in(doc, binding, owner);
      if (!group) return false;
      group->enabled = std::get<bool>(value);
      return true;
    };
    values.push_back(group_enabled);

    AuthoredProperty tint{group_id("tint"), AnimationValueType::color};
    tint.finalize = SampleFinalize::effects;
    tint.read = [](const PropertyBinding& binding, const Document& doc,
                   const Uuid& owner) noexcept -> std::optional<AnimationValue> {
      const auto* group = group_in(doc, binding, owner);
      return group ? std::optional<AnimationValue>{group->tint} : std::nullopt;
    };
    tint.write = [](const PropertyBinding& binding, Document& doc, const Uuid& owner, const AnimationValue& value) {
      auto* group = group_in(doc, binding, owner);
      if (!group) return false;
      group->tint = std::get<Color>(value);
      return true;
    };
    values.push_back(tint);
  }
};
} // namespace

std::span<const AuthoredProperty> lens_flare_authored_properties() {
  static const Properties properties;
  return properties.values;
}
} // namespace vecto::core
