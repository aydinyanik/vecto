#include "parametric_3d_property_definitions.hpp"

#include "vecto/core/parametric_3d.hpp"

namespace vecto::core {

void append_parametric_3d_property_definitions(std::vector<PropertyDefinition>& definitions) {
  for (const auto& spec : parametric_3d_choices()) {
    PropertyDefinition choice{.id = spec.id, .label = spec.label, .type = PropertyType::string,
                              .section = "Shape", .tooltip = spec.help};
    for (std::size_t i = 0; i < spec.options.size(); ++i)
      choice.options.push_back({std::int64_t(i), std::string(spec.options[i].value), std::string(spec.options[i].label)});
    definitions.push_back(std::move(choice));
  }
  for (const std::string_view section : {"Shape", "Slice", "Edges", "Geometry"}) {
    if (section == "Edges")
      definitions.push_back({.id = kParametric3DEdges, .label = "Edges", .type = PropertyType::string,
          .options = {{0, "none", "None"}, {1, "bevel", "Bevel"}, {2, "fillet", "Fillet"}}, .section = "Edges"});
    for (const auto& spec : parametric_3d_numbers()) {
      if (spec.section != section) continue;
      definitions.push_back({.id = spec.id, .label = spec.label, .type = PropertyType::number,
          .minimum = spec.minimum, .maximum = spec.maximum, .step = spec.step,
          .decimals = spec.integral ? 0 : 2, .unit = "", .section = spec.section, .tooltip = spec.help});
    }
  }
}

}  // namespace vecto::core
