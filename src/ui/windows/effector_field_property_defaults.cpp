#include "effector_field_property_defaults.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/field_commands.hpp"

#include "vecto/core/authored_property.hpp"

namespace vecto::ui::windows {

std::optional<core::PropertyValue> effector_field_default_value(
    std::string_view id, std::optional<core::EffectorKind> effector, std::optional<core::FieldKind> field) {
  using namespace core;
  struct Defaults final {
    Document document;
    std::vector<Uuid> effectors, fields;
  };
  static const auto defaults = [] {
    Defaults result;
    const HierarchyTarget target{result.document.artboards().front().id};
    for (int index = 0; index <= static_cast<int>(EffectorKind::text); ++index)
      result.effectors.push_back(result.document.create_effector(static_cast<EffectorKind>(index), target));
    for (int index = 0; index <= static_cast<int>(kLastFieldKind); ++index)
      result.fields.push_back(result.document.create_field(static_cast<FieldKind>(index), target));
    return result;
  }();
  if (id == kFieldDepthAiModel) return std::string(kDefaultDepthAiModel);
  if (id == kFieldDataSourceSource || id == kFieldDataSourceColumn) return std::string{};
  // Optical Flow analysis inputs are not authored records.
  if (optical_flow_analysis_property(id)) {
    const OpticalFlowAnalysisSettings analysis;
    if (id == kFieldOpticalFlowSmoothness) return analysis.smoothness;
    if (id == kFieldOpticalFlowReferenceFrame) return double(analysis.reference_frame);
    if (id == kFieldOpticalFlowDriftCorrection) return std::string(optical_flow_name(analysis.drift_correction));
    if (id == kFieldOpticalFlowQuality) return std::string(optical_flow_name(analysis.quality));
    return std::string(optical_flow_name(analysis.resolution));
  }
  const auto* definition = find_property_definition(id);
  const auto binding = bind_authored_property(id);
  if (!definition || !binding) return std::nullopt;
  const auto read = [&](const Uuid& owner) -> std::optional<PropertyValue> {
    const auto value = bound_value(binding, defaults.document, owner);
    return value ? presented_property_value(*definition, *value) : std::nullopt;
  };
  // The kind itself resets to the default Field kind.
  if (id == kFieldKind) field = FieldIntent{}.kind;
  if (field)
    if (auto value = read(defaults.fields[static_cast<std::size_t>(*field)])) return value;
  if (effector)
    if (auto value = read(defaults.effectors[static_cast<std::size_t>(*effector)])) return value;
  for (const auto& owner : defaults.effectors)
    if (auto value = read(owner)) return value;
  for (const auto& owner : defaults.fields)
    if (auto value = read(owner)) return value;
  return std::nullopt;
}

}  // namespace vecto::ui::windows
