#include "cloner_property_defaults.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/document.hpp"

#include "vecto/core/authored_property.hpp"
#include "vecto/core/document_intents.hpp"

namespace vecto::ui::windows {

std::optional<core::PropertyValue> cloner_default_value(std::string_view id, bool points_only) {
  struct Defaults final {
    core::Document document;
    core::Uuid cloner, points;
  };
  static const auto defaults = [] {
    Defaults result;
    const core::HierarchyTarget target{result.document.artboards().front().id};
    result.cloner = result.document.create_generate_modifier(core::GenerateModifierKind::cloner, target);
    result.points = result.document.create_point_generator(target);
    return result;
  }();
  const auto* definition = core::find_property_definition(id);
  const auto binding = core::bind_authored_property(id);
  if (!definition || !binding) return std::nullopt;
  const auto value = core::bound_value(binding, defaults.document,
                                       points_only ? defaults.points : defaults.cloner);
  return value ? core::presented_property_value(*definition, *value) : std::nullopt;
}

}  // namespace vecto::ui::windows
