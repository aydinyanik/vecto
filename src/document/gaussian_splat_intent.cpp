// Authored Gaussian Splat settings (gaussian-splats.md 3.2): property specs, validation
// and the shared authored-property entries used by inspector edits, animation and
// persistence.
#include "gaussian_splat_authored_properties.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/gaussian_splat_intent.hpp"
#include "vecto/core/gaussian_splat_source.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/length_unit.hpp"

#include <algorithm>
#include <cmath>
#include <type_traits>
#include <vector>

namespace vecto::core {
namespace {

constexpr double kExtent = 1'000'000;

template <std::size_t Axis>
SplatNumberSpec crop_center_spec() {
  static constexpr std::array<const char*, 3> suffix{"x", "y", "z"};
  return {std::string("splat.crop_center.") + suffix[Axis], std::string("Crop Center ") + "XYZ"[Axis],
          [](GaussianSplatIntent& v) noexcept -> double& { return v.crop_center[Axis]; },
          [](const GaussianSplatIntent& v) noexcept -> const double& { return v.crop_center[Axis]; },
          -kExtent, kExtent, 0.01};
}

template <std::size_t Axis>
SplatNumberSpec crop_size_spec() {
  static constexpr std::array<const char*, 3> suffix{"x", "y", "z"};
  return {std::string("splat.crop_size.") + suffix[Axis], std::string("Crop Size ") + "XYZ"[Axis],
          [](GaussianSplatIntent& v) noexcept -> double& { return v.crop_size[Axis]; },
          [](const GaussianSplatIntent& v) noexcept -> const double& { return v.crop_size[Axis]; },
          0, kExtent, 0.01};
}

}  // namespace

std::span<const SplatNumberSpec> splat_number_specs() {
  static const auto values = [] {
    std::vector<SplatNumberSpec> out;
#define NUMBER(field, label, low, high, step)                                                        \
  out.push_back({"splat." #field, label,                                                            \
                 [](GaussianSplatIntent& v) noexcept -> double& { return v.field; },                 \
                 [](const GaussianSplatIntent& v) noexcept -> const double& { return v.field; },     \
                 low, high, step})
    NUMBER(opacity, "Opacity", 0, 100, 1);
    NUMBER(size, "Splat Size", 0, 400, 1);
    NUMBER(min_opacity, "Min Opacity", 0, 100, 0.1);
    NUMBER(max_size, "Max Splat Size", 0, kExtent, 0.001);
    NUMBER(offset, "Offset", -kExtent, kExtent, 0.001);
    NUMBER(light_response, "Light Response", 0, 100, 1);
    NUMBER(delight, "Delight", 0, 100, 1);
    NUMBER(captured_specular, "Captured Specular", 0, 100, 1);
#undef NUMBER
    // Each vector's axes stay adjacent so the inspector shows them on one row.
    out.push_back(crop_center_spec<0>());
    out.push_back(crop_center_spec<1>());
    out.push_back(crop_center_spec<2>());
    out.push_back(crop_size_spec<0>());
    out.push_back(crop_size_spec<1>());
    out.push_back(crop_size_spec<2>());
    return out;
  }();
  return values;
}

std::span<const SplatBoolSpec> splat_bool_specs() {
  static const std::array values{
#define FLAG(field, label)                                                                         \
  SplatBoolSpec{"splat." #field, label,                                                           \
                [](GaussianSplatIntent& v) noexcept -> bool& { return v.field; },                  \
                [](const GaussianSplatIntent& v) noexcept -> const bool& { return v.field; }}
      FLAG(crop, "Crop"),
      FLAG(invert_crop, "Invert Crop"),
      FLAG(cast_shadows, "Cast Shadows"),
      FLAG(receive_shadows, "Receive Shadows"),
#undef FLAG
  };
  return values;
}

std::span<const SplatChoiceSpec> splat_choice_specs() {
  static const std::array values{
#define CHOICE(field, label, ...)                                                                  \
  SplatChoiceSpec{"splat." #field, label,                                                         \
                  [](GaussianSplatIntent& v) noexcept -> std::int64_t& { return v.field; },        \
                  [](const GaussianSplatIntent& v) noexcept -> const std::int64_t& { return v.field; }, \
                  {__VA_ARGS__}}
      CHOICE(view_dependence, "View-Dependent Color", "Full", "Diffuse Only"),
      CHOICE(input_space, "Input Color Space", "Automatic", "sRGB", "Linear sRGB"),
      CHOICE(blend_space, "Blend Space", "Capture", "Scene Linear"),
      CHOICE(normals, "Normals", "Fast", "Exact"),
#undef CHOICE
  };
  return values;
}

bool splat_capture_srgb(const GaussianSplatIntent& settings, const GaussianSplatSource& source) noexcept {
  const auto space = static_cast<SplatInputSpace>(settings.input_space);
  if (space == SplatInputSpace::automatic) return source.color_space != GaussianSplatColorSpace::linear;
  return space == SplatInputSpace::srgb;
}

bool valid_splat_intent(const GaussianSplatIntent& value) noexcept {
  for (const auto& spec : splat_number_specs()) {
    const double number = spec.read(value);
    if (!std::isfinite(number) || number < spec.minimum || number > spec.maximum) return false;
  }
  for (const auto& spec : splat_choice_specs()) {
    const auto choice = spec.read(value);
    if (choice < 0 || choice > spec.maximum()) return false;
  }
  for (std::size_t axis = 0; axis < 3; ++axis) {
    if (!std::isfinite(value.robust_minimum[axis]) || !std::isfinite(value.robust_maximum[axis])) return false;
    if (value.robust_minimum[axis] > value.robust_maximum[axis]) return false;
  }
  if ((value.gltf_mesh < 0) != (value.gltf_primitive < 0)) return false;
  if (value.gltf_mesh < -1 || value.gltf_mesh > 100000 || value.gltf_primitive < -1 || value.gltf_primitive > 10000) {
    return false;
  }
  if (!valid_field_layers(value.fields)) return false;
  return value.sh_degree >= 0 && value.sh_degree <= 4 && value.lobes >= 0 && value.lobes <= 8;
}

void fit_splat_placement(TransformIntent& transform, const GaussianSplatIntent& splat) noexcept {
  double extent = 0;
  for (std::size_t axis = 0; axis < 3; ++axis) {
    extent = std::max(extent, splat.robust_maximum[axis] - splat.robust_minimum[axis]);
  }
  const double scale = extent > 0 ? length_to_pixels(200, LengthUnit::centimeters) / extent : 1.0;
  transform.scale = {scale, scale};
  transform.spatial.scale_z = scale;
  transform.origin = {0.5 * (splat.robust_minimum[0] + splat.robust_maximum[0]),
                      0.5 * (splat.robust_minimum[1] + splat.robust_maximum[1])};
  transform.spatial.origin_z = 0.5 * (splat.robust_minimum[2] + splat.robust_maximum[2]);
}

namespace {

const ImageIntent* reference(const Document& document, const Uuid& owner) noexcept {
  const auto* image = document.raster.find_image(owner);
  return image && image->splat ? image : nullptr;
}

template <class Spec, class Value>
Value clamped(const Spec& spec, Value value) {
  if constexpr (std::is_same_v<Spec, SplatNumberSpec>) {
    return std::clamp(value, spec.minimum, spec.maximum);
  } else if constexpr (std::is_same_v<Spec, SplatChoiceSpec>) {
    return std::clamp<std::int64_t>(value, 0, spec.maximum());
  } else {
    return value;
  }
}

// `Store` writes the authored base directly (persistence and key bases); otherwise the
// value goes through the raster store's replace path so caches see the change.
template <class Spec, class Value, bool Store>
bool assign(const PropertyBinding& binding, Document& document, const Uuid& owner,
            const AnimationValue& value) {
  const auto* source = reference(document, owner);
  if (!source) return false;
  const auto& spec = *static_cast<const Spec*>(binding.property->context);
  const auto updated = clamped(spec, std::get<Value>(value));
  if constexpr (Store) {
    spec.member(*document.mutable_find<ImageIntent>(owner)->splat) = updated;
    return true;
  } else {
    auto image = *source;
    spec.member(*image.splat) = updated;
    return document.raster.replace_image(owner, image);
  }
}

template <class Spec, class Value>
AuthoredProperty make_property(const Spec& spec, AnimationValueType type) {
  AuthoredProperty property{spec.id, type};
  property.context = &spec;
  property.step = !std::is_same_v<Value, double>;
  if constexpr (std::is_same_v<Spec, SplatNumberSpec>) {
    property.minimum = spec.minimum;
    property.maximum = spec.maximum;
    property.clamp = true;
  } else if constexpr (std::is_same_v<Spec, SplatChoiceSpec>) {
    property.minimum = 0;
    property.maximum = static_cast<double>(spec.maximum());
    property.clamp = true;
  }
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* image = reference(document, owner);
    if (!image) return std::nullopt;
    return static_cast<const Spec*>(binding.property->context)->read(*image->splat);
  };
  property.write = assign<Spec, Value, false>;
  property.store = assign<Spec, Value, true>;
  return property;
}

}  // namespace

std::span<const AuthoredProperty> splat_authored_properties() {
  static const auto properties = [] {
    std::vector<AuthoredProperty> result;
    for (const auto& spec : splat_number_specs()) {
      result.push_back(make_property<SplatNumberSpec, double>(spec, AnimationValueType::number));
    }
    for (const auto& spec : splat_bool_specs()) {
      result.push_back(make_property<SplatBoolSpec, bool>(spec, AnimationValueType::boolean));
    }
    for (const auto& spec : splat_choice_specs()) {
      result.push_back(make_property<SplatChoiceSpec, std::int64_t>(spec, AnimationValueType::integer));
    }
    return result;
  }();
  return properties;
}

}  // namespace vecto::core
