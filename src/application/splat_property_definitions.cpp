#include "splat_property_definitions.hpp"

#include "vecto/core/gaussian_splat_intent.hpp"

#include <algorithm>
#include <array>

namespace vecto::core {
namespace {

std::string_view section(std::string_view id) {
  if (id == "splat.opacity" || id == "splat.size" || id == "splat.offset" || id == "splat.view_dependence")
    return "Display";
  if (id == "splat.input_space" || id == "splat.blend_space") return "Color";
  if (id == "splat.light_response" || id == "splat.delight" || id == "splat.captured_specular" ||
      id == "splat.normals" || id == "splat.cast_shadows" || id == "splat.receive_shadows")
    return "Lighting";
  return "Cleanup";
}

// Rows in inspector order; ids missing here sort last.
int rank(std::string_view id) {
  static constexpr std::array<std::string_view, 16> order{
      "splat.opacity", "splat.size", "splat.offset", "splat.view_dependence", "splat.input_space", "splat.blend_space",
      "splat.light_response", "splat.delight", "splat.captured_specular", "splat.normals",
      "splat.cast_shadows", "splat.receive_shadows",
      "splat.min_opacity", "splat.max_size", "splat.crop", "splat.invert_crop"};
  const auto found = std::ranges::find(order, id);
  if (found != order.end()) return static_cast<int>(found - order.begin());
  if (id.starts_with("splat.crop_center.")) return 16;
  if (id.starts_with("splat.crop_size.")) return 17;
  return 18;
}

}  // namespace

void append_splat_property_definitions(std::vector<PropertyDefinition>& out) {
  const auto start = out.size();
  for (const auto& spec : splat_number_specs()) {
    PropertyDefinition property{.id = spec.id, .label = spec.label, .type = PropertyType::number,
                                .minimum = spec.minimum, .maximum = spec.maximum, .step = spec.step,
                                .decimals = 3, .section = section(spec.id)};
    if (spec.id == "splat.opacity" || spec.id == "splat.size" || spec.id == "splat.min_opacity" ||
        spec.id == "splat.light_response" || spec.id == "splat.delight" || spec.id == "splat.captured_specular") {
      property.decimals = 1;
      property.unit = "%";
    }
    if (spec.id == "splat.max_size" || spec.id == "splat.offset") property.unit = "m";
    out.push_back(std::move(property));
  }
  for (const auto& spec : splat_bool_specs()) {
    out.push_back({.id = spec.id, .label = spec.label, .type = PropertyType::boolean, .section = section(spec.id)});
  }
  for (const auto& spec : splat_choice_specs()) {
    PropertyDefinition property{.id = spec.id, .label = spec.label, .type = PropertyType::string,
                                .minimum = 0, .maximum = static_cast<double>(spec.maximum()), .decimals = 0,
                                .section = section(spec.id)};
    for (std::size_t index = 0; index < spec.choices.size() && !spec.choices[index].empty(); ++index) {
      if (index) property.choices += '|';
      property.choices += spec.choices[index];
      property.options.push_back(
          {static_cast<std::int64_t>(index), std::string(spec.choices[index]), std::string(spec.choices[index])});
    }
    out.push_back(std::move(property));
  }
  std::stable_sort(out.begin() + static_cast<std::ptrdiff_t>(start), out.end(),
                   [](const auto& a, const auto& b) { return rank(a.id) < rank(b.id); });
}

}  // namespace vecto::core
