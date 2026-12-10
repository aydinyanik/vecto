#include "ray_visibility_section.hpp"

#include "collapsible_attribute_section.hpp"

#include <QtCore/QPointer>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QWidget>

#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace vecto::ui::windows {

CollapsibleAttributeSection* make_ray_visibility_section(InspectorRowFactory& rows, InspectorRefresh& refresh,
                                                         std::span<const core::PropertyDescriptor* const> switches,
                                                         const core::PropertyDescriptor* receive_shadows,
                                                         QWidget* parent) {
  // Rows: Primary | Secondary, Casts Shadows | Receive Shadows, Casts AO | Visible to GI,
  // Reflections | Refractions. A switch the selection does not offer leaves no gap.
  std::vector<const core::PropertyDescriptor*> ordered;
  const auto take = [&](std::string_view suffix) {
    for (const auto* descriptor : switches)
      if (descriptor->id.ends_with(suffix)) ordered.push_back(descriptor);
  };
  take(".primary");
  take(".secondary");
  take(".shadows");
  if (receive_shadows) ordered.push_back(receive_shadows);
  take(".ao");
  take(".diffuse");
  take(".reflections");
  take(".refractions");
  std::string secondary;
  std::vector<QPointer<QWidget>> kinds;
  auto* section = new CollapsibleAttributeSection(QStringLiteral("Visibility"), [&](QWidget* owner) {
    auto* body = new QWidget(owner);
    auto* grid = new QGridLayout(body);
    grid->setContentsMargins(4, 0, 4, 4);
    grid->setHorizontalSpacing(8);
    grid->setVerticalSpacing(4);
    grid->setColumnStretch(0, 1);
    grid->setColumnStretch(1, 1);
    int index = 0;
    for (const auto* descriptor : ordered) {
      auto* field = rows.check(*descriptor, body);
      // Left-aligned at its own width: key and focus feedback stay on the switch.
      grid->addWidget(field, index / 2, index % 2, Qt::AlignLeft | Qt::AlignVCenter);
      ++index;
      if (descriptor->id.ends_with(".secondary")) secondary = descriptor->id;
      else if (descriptor != receive_shadows && !descriptor->id.ends_with(".primary")) kinds.emplace_back(field);
    }
    return body;
  }, parent);
  section->setObjectName(QStringLiteral("RayVisibilitySection"));
  section->setDefaultExpanded(false);
  if (!secondary.empty())
    refresh.bind(secondary, [&refresh, secondary, kinds] {
      const auto* property = refresh.property(secondary);
      const auto* value = property && property->common_value ? std::get_if<bool>(&*property->common_value) : nullptr;
      // Mixed selections keep the kinds editable: some of the objects still use them.
      const bool off = property && !property->mixed && value && !*value;
      for (const auto& field : kinds)
        if (field) field->setEnabled(!off);
    });
  return section;
}

}  // namespace vecto::ui::windows
