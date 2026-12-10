#pragma once

#include "vecto/core/document.hpp"
#include "vecto/core/generated_selection_outputs.hpp"
#include "vecto/core/object_capabilities.hpp"

namespace vecto::core {

inline bool supports_geometry_output(const Document& document, const Uuid& owner) {
  return object_capabilities(document, owner).geometry_output;
}

inline std::vector<GeneratedSelectionOutput> object_selection_outputs(
    const Document& document, const Uuid& owner) {
  if (const auto* generate = document.find_generate_modifier(owner))
    return generated_selection_outputs(generate->kind);
  if (!supports_geometry_output(document, owner)) return {};
  std::vector<GeneratedSelectionOutput> result{{"generated/result", "Result"}};
  result.insert(result.end(), std::begin(kBoundaryOutputs), std::end(kBoundaryOutputs));
  if (const auto* primitive = document.find_primitive(owner)) {
    const auto parts = primitive_part_outputs(primitive->kind);
    result.insert(result.end(), parts.begin(), parts.end());
  }
  // Deformers have an Input tab and so its Unaffected output.
  if (document.find_bend(owner)) result.push_back({"generated/unaffected", "Unaffected"});
  return result;
}

inline bool object_output_property_eligible(
    const Document& document, const Uuid& owner, std::string_view property) {
  if (property == kGeometryOutput) return supports_geometry_output(document, owner);
  if (!property.starts_with(kGeneratedOutputPrefix)) return false;
  for (const auto& output : object_selection_outputs(document, owner))
    if (generated_selection_property(output.key) == property) return true;
  return false;
}

inline bool object_selection_enabled(
    const Document& document, const Uuid& owner, std::string_view key) {
  const auto* object = document.object_of(owner);
  if (!object) return false;
  const auto* value = generated_selection_value(object->selection_outputs, key);
  if (!value || !*value) return false;
  return object_output_property_eligible(document, owner, generated_selection_property(key));
}

}  // namespace vecto::core
